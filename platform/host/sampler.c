/* A sampling profiler for the PC runner (Windows): a thread stops the main thread about 1000 times a
 * second and notes where it is and which functions it was called from (the return addresses, by
 * the unwind tables of the .exe). At the end it prints the functions where most samples fell (the
 * time spent IN them) and the functions whose callees took most (inclusive time). Needs the
 * program's symbols (cl /Z7, link /DEBUG: tools/port.py host).
 *
 *   game_host.exe ... --profile 1      (platform/flash/host_main.c)
 *
 * While the main thread is stopped the sampler calls nothing that takes a lock (no allocation, no
 * symbol lookup): the stopped thread may hold the heap's lock. Names are looked up at the end.
 * In a file of its own: windows.h defines names (Rectangle...) that clash with the engine's. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void host_profile_start(void);
void host_profile_report(FILE *out);
uint64_t host_now_us(void);
/* a crash (bad memory access, stack overflow) prints the functions on the stack, with their
   names, to stderr before the program ends: the first lines name the function that crashed and
   a recursion shows as the same names again and again */
void host_crash_handler(void);

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "winmm.lib")

#define MAX_SAMPLES 120000
#define DEPTH 96 /* deep enough to reach Stage_enterFrame from a leaf of the game's code */
static DWORD64 (*stacks)[DEPTH]; /* stacks[i][0] = where the thread was, then its callers; 0 ends */
static volatile LONG samples;
static HANDLE target;
static volatile LONG running;
static HANDLE samplerThread;

static DWORD WINAPI sampler(LPVOID arg)
{
	(void)arg;
	timeBeginPeriod(1);
	while (running && samples < MAX_SAMPLES) {
		Sleep(1);
		if (SuspendThread(target) == (DWORD)-1) {
			break;
		}
		CONTEXT c;
		memset(&c, 0, sizeof c);
		c.ContextFlags = CONTEXT_FULL;
		if (GetThreadContext(target, &c)) {
			DWORD64 *s = stacks[samples];
			int n = 0;
			while (n < DEPTH - 1 && c.Rip != 0) {
				s[n++] = c.Rip;
				DWORD64 base = 0;
				PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &base, NULL);
				if (fn == NULL) { /* a leaf function: the return address is on top of the stack */
					c.Rip = *(DWORD64 *)c.Rsp;
					c.Rsp += 8;
				} else {
					void *handler;
					DWORD64 frame;
					RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, fn, &c, &handler, &frame, NULL);
				}
			}
			s[n] = 0;
			samples++;
		}
		ResumeThread(target);
	}
	timeEndPeriod(1);
	return 0;
}

void host_profile_start(void)
{
	stacks = calloc(MAX_SAMPLES, sizeof *stacks);
	if (stacks == NULL) {
		return;
	}
	DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &target, 0, FALSE, DUPLICATE_SAME_ACCESS);
	running = 1;
	samplerThread = CreateThread(NULL, 0, sampler, NULL, 0, NULL);
}

typedef struct Fn { DWORD64 start; char name[96]; uint32_t self, total, lastSample; } Fn;
static Fn *fns;
static int fnCount, fnCap;

static Fn *fn_of(DWORD64 pc)
{
	char buf[sizeof(SYMBOL_INFO) + 256];
	SYMBOL_INFO *s = (SYMBOL_INFO *)buf;
	memset(buf, 0, sizeof buf);
	s->SizeOfStruct = sizeof(SYMBOL_INFO);
	s->MaxNameLen = 255;
	DWORD64 disp = 0, start = pc;
	const char *name = "?";
	if (SymFromAddr(GetCurrentProcess(), pc, &disp, s)) {
		start = s->Address;
		name = s->Name;
	}
	for (int i = 0; i < fnCount; i++)
		if (fns[i].start == start) {
			return &fns[i];
		}
	if (fnCount == fnCap) {
		int grown = fnCap ? fnCap * 2 : 1024;
		Fn *p = realloc(fns, (size_t)grown * sizeof *p);
		if (p == NULL) {
			return NULL;
		}
		fns = p;
		fnCap = grown;
	}
	Fn *f = &fns[fnCount++];
	memset(f, 0, sizeof *f);
	f->start = start;
	f->lastSample = (uint32_t)-1;
	snprintf(f->name, sizeof f->name, "%s", name);
	return f;
}

static int by_self(const void *a, const void *b)
{
	return (int)((const Fn *)b)->self - (int)((const Fn *)a)->self;
}

static int by_total(const void *a, const void *b)
{
	return (int)((const Fn *)b)->total - (int)((const Fn *)a)->total;
}

void host_profile_report(FILE *out)
{
	if (stacks == NULL) {
		return;
	}
	running = 0;
	WaitForSingleObject(samplerThread, 1000);
	SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
	SymInitialize(GetCurrentProcess(), NULL, TRUE);
	/* the same address is looked up once: a small cache from address to function */
	enum { CACHE = 1 << 16 };
	static DWORD64 cacheKey[CACHE];
	static int cacheFn[CACHE];
	/* FLASH_PROFILE_UNDER=Stage_enterFrame: only the samples with that function on the stack. The PC's
	   reference player (Gpu_playSoftwareView) is most of a PC frame and does not run on the 3DS: under
	   the game's own frame the numbers compare with runtime.log's "game" */
	const char *under = getenv("FLASH_PROFILE_UNDER");
	int underFn = -1;
	uint32_t n = 0;
	static int fnOf[DEPTH];
	/* FLASH_PROFILE_CALLERS=dyn_get_in: who calls it (the first caller that is not itself) */
	const char *callersOf = getenv("FLASH_PROFILE_CALLERS");
	int callersFn = -1;
	static int callerCount[1 << 14];
	for (uint32_t i = 0; i < (uint32_t)samples; i++) {
		int depth = 0;
		bool keep = under == NULL;
		for (int d = 0; d < DEPTH && stacks[i][d] != 0; d++, depth++) {
			DWORD64 pc = stacks[i][d];
			uint32_t h = (uint32_t)((pc >> 2) * 2654435761u) & (CACHE - 1);
			if (cacheKey[h] != pc) {
				Fn *f = fn_of(pc);
				if (f == NULL) {
					fnOf[d] = -1;
					break;
				}
				cacheKey[h] = pc;
				cacheFn[h] = (int)(f - fns);
			}
			fnOf[d] = cacheFn[h];
			if (fnOf[d] < 0) {
				break;
			}
			if (!keep) {
				if (underFn < 0 && strcmp(fns[fnOf[d]].name, under) == 0) {
					underFn = fnOf[d];
				}
				keep = fnOf[d] == underFn;
			}
		}
		if (!keep || depth == 0 || fnOf[0] < 0) {
			continue;
		}
		n++;
		if (callersOf != NULL) {
			for (int d = 0; d + 1 < depth; d++) {
				if (callersFn < 0 && strcmp(fns[fnOf[d]].name, callersOf) == 0) {
					callersFn = fnOf[d];
				}
				if (fnOf[d] == callersFn && fnOf[d + 1] != callersFn) {
					if (fnOf[d + 1] < (1 << 14)) {
						callerCount[fnOf[d + 1]]++;
					}
					break;
				}
			}
		}
		for (int d = 0; d < depth; d++) {
			Fn *f = &fns[fnOf[d]];
			if (d == 0) {
				f->self++;
			}
			if (f->lastSample != i) { /* a recursive function counts once per sample */
				f->total++;
				f->lastSample = i;
			}
		}
	}
	if (callersOf != NULL) {
		fprintf(out, "callers of %s:\n", callersOf);
		for (int k = 0; k < fnCount && k < (1 << 14); k++)
			if (callerCount[k] > 0) {
				fprintf(out, "  %6d  %s\n", callerCount[k], fns[k].name);
			}
	}
	if (n == 0) {
		n = 1;
	}
	if (under != NULL) {
		fprintf(out, "only the samples under %s\n", under);
	}
	qsort(fns, (size_t)fnCount, sizeof *fns, by_self);
	fprintf(out, "time IN the function (%u samples, about 1 ms each):\n", n);
	for (int i = 0; i < 45 && i < fnCount && fns[i].self; i++)
		fprintf(out, "  %5.1f%%  %s\n", 100.0 * fns[i].self / n, fns[i].name);
	qsort(fns, (size_t)fnCount, sizeof *fns, by_total);
	fprintf(out, "time in the function and what it calls:\n");
	for (int i = 0; i < 45 && i < fnCount && fns[i].total; i++)
		fprintf(out, "  %5.1f%%  %s\n", 100.0 * fns[i].total / n, fns[i].name);
}
static LONG WINAPI on_crash(EXCEPTION_POINTERS *e)
{
	DWORD code = e->ExceptionRecord->ExceptionCode;
	if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
		code != EXCEPTION_INT_DIVIDE_BY_ZERO) {
		return EXCEPTION_CONTINUE_SEARCH;
	}
	fprintf(stderr, "CRASH %s at %p\n", code == EXCEPTION_STACK_OVERFLOW ? "stack overflow" : "bad memory access",
		e->ExceptionRecord->ExceptionAddress);
	SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
	SymInitialize(GetCurrentProcess(), NULL, TRUE);
	CONTEXT c = *e->ContextRecord;
	char last[128] = "";
	int repeats = 0;
	for (int n = 0; n < 4000 && c.Rip != 0; n++) {
		char buf[sizeof(SYMBOL_INFO) + 128];
		SYMBOL_INFO *s = (SYMBOL_INFO *)buf;
		memset(buf, 0, sizeof buf);
		s->SizeOfStruct = sizeof(SYMBOL_INFO);
		s->MaxNameLen = 127;
		DWORD64 disp = 0;
		const char *name = SymFromAddr(GetCurrentProcess(), c.Rip, &disp, s) ? s->Name : "?";
		IMAGEHLP_LINE64 line;
		memset(&line, 0, sizeof line);
		line.SizeOfStruct = sizeof line;
		DWORD ld = 0;
		bool hasLine = SymGetLineFromAddr64(GetCurrentProcess(), c.Rip, &ld, &line) != 0;
		if (strcmp(name, last) == 0) {
			repeats++;
		} else {
			if (repeats) {
				fprintf(stderr, "    ... %s again %d times\n", last, repeats);
			}
			repeats = 0;
			if (n < 60) {
				fprintf(stderr, "  #%d %s %s:%lu\n", n, name, hasLine ? line.FileName : "", hasLine ? (unsigned long)line.LineNumber : 0ul);
			}
			snprintf(last, sizeof last, "%s", name);
		}
		DWORD64 base = 0;
		PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &base, NULL);
		if (fn == NULL) {
			c.Rip = *(DWORD64 *)c.Rsp;
			c.Rsp += 8;
		} else {
			void *handler;
			DWORD64 frame;
			RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, fn, &c, &handler, &frame, NULL);
		}
	}
	if (repeats) {
		fprintf(stderr, "    ... %s again %d times\n", last, repeats);
	}
	fflush(stderr);
	TerminateProcess(GetCurrentProcess(), code);
	return EXCEPTION_CONTINUE_SEARCH;
}

/* the calls that led here (diagnosis: PC FLASH_VIEW_TRACE) */
void host_print_stack(FILE *out, int depth)
{
	static bool ready;
	if (!ready) {
		SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
		SymInitialize(GetCurrentProcess(), NULL, TRUE);
		ready = true;
	}
	CONTEXT c;
	RtlCaptureContext(&c);
	for (int n = 0; n < depth && c.Rip != 0; n++) {
		char buf[sizeof(SYMBOL_INFO) + 128];
		SYMBOL_INFO *s = (SYMBOL_INFO *)buf;
		memset(buf, 0, sizeof buf);
		s->SizeOfStruct = sizeof(SYMBOL_INFO);
		s->MaxNameLen = 127;
		DWORD64 disp = 0;
		const char *name = SymFromAddr(GetCurrentProcess(), c.Rip, &disp, s) ? s->Name : "?";
		IMAGEHLP_LINE64 line;
		memset(&line, 0, sizeof line);
		line.SizeOfStruct = sizeof line;
		DWORD ld = 0;
		bool hasLine = SymGetLineFromAddr64(GetCurrentProcess(), c.Rip, &ld, &line) != 0;
		fprintf(out, "    %s %s:%lu\n", name, hasLine ? line.FileName : "", hasLine ? (unsigned long)line.LineNumber : 0ul);
		DWORD64 base = 0;
		PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &base, NULL);
		if (fn == NULL) {
			c.Rip = *(DWORD64 *)c.Rsp;
			c.Rsp += 8;
			continue;
		}
		void *handler;
		DWORD64 frame;
		RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, fn, &c, &handler, &frame, NULL);
	}
}

void host_crash_handler(void)
{
#ifdef __SANITIZE_ADDRESS__
	return; /* the address sanitizer reports the crash itself (port.py debug) */
#endif
	ULONG reserve = 256 * 1024; /* room for the handler itself after a stack overflow */
	SetThreadStackGuarantee(&reserve);
	AddVectoredExceptionHandler(1, on_crash);
}

uint64_t host_now_us(void)
{
	static LARGE_INTEGER freq;
	LARGE_INTEGER now;
	if (freq.QuadPart == 0) {
		QueryPerformanceFrequency(&freq);
	}
	QueryPerformanceCounter(&now);
	if (freq.QuadPart <= 0) {
		return 0;
	}
	uint64_t ticks = (uint64_t)now.QuadPart, f = (uint64_t)freq.QuadPart;
	return (ticks / f) * 1000000ULL + ((ticks % f) * 1000000ULL) / f;
}
#else
void host_profile_start(void) {}
void host_profile_report(FILE *out) { (void)out; }
void host_crash_handler(void) {}
void host_print_stack(FILE *out, int depth) { (void)out, (void)depth; }
uint64_t host_now_us(void) { return 0; }
#endif
