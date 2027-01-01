/* AS3 runtime for code translated by tools/as2c (see as3rt.h). */
#include "as3rt.h"
#include "as3rt_internal.h"
#ifdef AS3_ALLOC_STATS
#undef List_new
#undef List_newNums
#undef List_newInts
#undef List_newUints
#undef List_filledInts
#undef List_filledUints
#undef List_of
#undef List_sized
const char *as3_list_file;
int as3_list_line;
/* an Array's blocks under the line that made it (as3rt.h AS3_LIST_SITE) */
#define LIST_ALLOC(size) (as3_alloc_site_of(as3_list_file ? as3_list_file : __FILE__, as3_list_file ? as3_list_line : __LINE__), \
	as3_alloc_obj(size))
#define ITEMS_ALLOC(size) (as3_alloc_site_of(as3_list_file ? as3_list_file : __FILE__, as3_list_file ? as3_list_line : __LINE__), \
	as3_gc_alloc((size), AS3_GC_ANYS | ((size) <= 4096u ? AS3_GC_NEW : 0u)))
#define SHORTS_ALLOC(size) (as3_alloc_site_of(as3_list_file ? as3_list_file : __FILE__, as3_list_file ? as3_list_line : __LINE__), \
	as3_gc_alloc((size), AS3_GC_ATOMIC | AS3_GC_NEW))
#else
#define LIST_ALLOC(size) as3_alloc_obj(size)
#define ITEMS_ALLOC(size) as3_gc_alloc((size), AS3_GC_ANYS | ((size) <= 4096u ? AS3_GC_NEW : 0u))
#define SHORTS_ALLOC(size) as3_gc_alloc((size), AS3_GC_ATOMIC | AS3_GC_NEW)
#endif
#include <errno.h>
#include <stdarg.h>
#include <ctype.h>
#include <time.h>
#ifndef _WIN32
#include <dirent.h>
#include <sys/stat.h>
#else
#include <io.h> /* _findfirst */
#endif

static As3Class builtinMade[32]; /* as3_builtin_class: the classes without a C class object */
static int builtinMadeCount;
#define LIST_LENGTH_MAX 0x08000000u /* the longest list (2^27 items, 1 GB of items): List_setLength */

const As3Class As3List_class = {"Array", NULL, NULL};
const As3Class As3Dict_class = {"Object", NULL, NULL};
const As3Class As3Closure_class = {"Function", NULL, NULL};
const As3Class As3Xml_class = {"XML", NULL, NULL};
/* As3Bytes_class: as3/bytes.c */

const As3ClassInfo *As3_reflectTable;
const As3InterfaceInfo *As3_interfaceTable;
const As3StaticInfo *As3_staticTable;

/* as3rt.h as3_statics_keep / _restore: the bytes of every static of the table, one after the other (malloc: not a
   root of the collector, and what it holds is the values before the first line: no object of the heap) */
static unsigned char *staticsKept;
static const As3StaticInfo *staticsKeptOf;

bool as3_statics_keep(void)
{
	size_t bytes = 0;
	for (const As3StaticInfo *si = As3_staticTable; si != NULL && si->name != NULL; si++) {
		bytes += si->size;
	}
	free(staticsKept);
	staticsKept = malloc(bytes > 0 ? bytes : 1);
	staticsKeptOf = staticsKept != NULL ? As3_staticTable : NULL;
	unsigned char *at = staticsKept;
	for (const As3StaticInfo *si = staticsKeptOf; si != NULL && si->name != NULL; si++) {
		memcpy(at, si->address, si->size);
		at += si->size;
	}
	return staticsKept != NULL;
}

bool as3_statics_restore(void)
{
	if (staticsKept == NULL || staticsKeptOf != As3_staticTable) {
		return false;
	}
	const unsigned char *at = staticsKept;
	for (const As3StaticInfo *si = As3_staticTable; si != NULL && si->name != NULL; si++) {
		/* only what changed is written: a static the translator made a C constant is never stored into */
		if (memcmp((const void *)si->address, at, si->size) != 0) {
			memcpy((void *)si->address, at, si->size);
		}
		at += si->size;
	}
	return true;
}
void (*As3_stepHook)(const char *what);
bool As3_traceOn;
void *As3_traceFile;

void as3_trace(const char *text)
{
	FILE *out = As3_traceFile ? (FILE *)As3_traceFile : stdout;
	fprintf(out, "%s\n", text ? text : "null");
	fflush(out); /* a trace right before a crash must be seen (its buffer is lost on abort) */
}

/* ---- diagnostics ------------------------------------------------------------------------ */

/* a problem that AS3 would ignore silently: each text printed once (a problem in update() would
   otherwise print 60 lines a second) and counted, so the end of the run can sum it up by count, as
   Flash3DS's compatibility report does */
typedef struct WarnRow {
	const char *what, *detail;
	uint32_t count;
} WarnRow;
static WarnRow warnRows[256];
static int warnCount;

void as3_warn(const char *what, const char *detail)
{
	for (int i = 0; i < warnCount; i++)
		if (strcmp(warnRows[i].detail, detail) == 0) {
			warnRows[i].count++;
			return;
		}
	if (warnCount < 256) {
		warnRows[warnCount].what = as3_strdup(what);
		warnRows[warnCount].detail = as3_strdup(detail);
		warnRows[warnCount].count = 1;
		warnCount++;
	}
	as3_report("as3: %s: %s", what, detail);
}

void (*As3_noteHook)(const char *line);

void as3_report(const char *fmt, ...)
{
	char line[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	fprintf(stderr, "%s\n", line);
	if (As3_noteHook != NULL) {
		As3_noteHook(line);
	}
}

void as3_warn_report(FILE *out)
{
	if (out == NULL || warnCount == 0) {
		return;
	}
	/* most seen first (insertion sort: 256 rows at most) */
	int order[256];
	for (int i = 0; i < warnCount; i++) {
		int j = i;
		order[j] = i;
		for (; j > 0; j--) {
			const WarnRow *a = &warnRows[order[j]], *b = &warnRows[order[j - 1]];
			if (a->count < b->count || (a->count == b->count && strcmp(a->detail, b->detail) >= 0)) {
				break;
			}
			int swap = order[j];
			order[j] = order[j - 1];
			order[j - 1] = swap;
		}
	}
	fprintf(out, "as3 warnings by count (%d texts):\n", warnCount);
	for (int i = 0; i < warnCount; i++) {
		const WarnRow *row = &warnRows[order[i]];
		fprintf(out, "%6lu  %s: %s\n", (unsigned long)row->count, row->what, row->detail);
	}
	fflush(out);
}

/* a class by its name: the program's (game/gen/classes.c As3_classTable, the translated library too) */

/* is k a class of the package that the first n characters of name say? */
static bool class_of_package(const As3Class *k, const char *name, size_t n)
{
	return k->qualified != NULL && strncmp(k->qualified, name, n) == 0 && k->qualified[n] == ':' && k->qualified[n + 1] == ':';
}

const As3Class *as3_class_named(const char *name)
{
	if (name == NULL) {
		return NULL;
	}
	/* by a hash of the name: the platform looks up FlxG, DisplayObject, the state... every frame, and a
	   walk of the ~800 classes with strcmp was ~10 % of Snailiad's frame on the 3DS (2026-11-22) */
	enum { BUCKETS = 4096 };
	static const As3Class *table[BUCKETS];
	static bool built;
	if (!built) {
		built = true;
		as3_gc_skip_root(table, sizeof table); /* class tables: no block (as3gc.c) */
		for (int i = 0; As3_classTable[i] != NULL; i++) {
			uint32_t h = as3_fnv1a_str(As3_classTable[i]->name);
			for (uint32_t k = h & (BUCKETS - 1), n = 0; n < BUCKETS; k = (k + 1) & (BUCKETS - 1), n++)
				if (table[k] == NULL) {
					table[k] = As3_classTable[i];
					break;
				} else if (strcmp(table[k]->name, As3_classTable[i]->name) == 0) {
					break; /* the first of a name wins, as the walk did */
				}
		}
	}
	{
		uint32_t h = as3_fnv1a_str(name);
		for (uint32_t k = h & (BUCKETS - 1), n = 0; n < BUCKETS && table[k] != NULL; k = (k + 1) & (BUCKETS - 1), n++)
			if (strcmp(table[k]->name, name) == 0) {
				return table[k];
			}
		for (int i = 0; As3_classTable[i] != NULL; i++) /* more classes than the table holds: the walk */
			if (i >= BUCKETS / 2 && strcmp(As3_classTable[i]->name, name) == 0) {
				return As3_classTable[i];
			}
	}
	/* a full name, as Flash takes it: "mx.core.FlexVersion" or "mx.core::FlexVersion" (the class
	   objects carry the simple name) */
	const char *simple = strstr(name, "::") ? strstr(name, "::") + 2 : strrchr(name, '.') ? strrchr(name, '.') + 1 : NULL;
	if (simple != NULL && *simple) {
		const As3Class *c = as3_class_named(simple);
		size_t n = (size_t)(simple - name) - (simple[-1] == ':' ? 2 : 1);
		if (c == NULL || class_of_package(c, name, n)) {
			return c;
		}
		/* several packages may have a class of this name (T_ClassNamesSame) */
		for (int i = 0; As3_classTable[i] != NULL; i++) {
			const As3Class *k = As3_classTable[i];
			if (strcmp(k->name, simple) == 0 && class_of_package(k, name, n)) {
				return k;
			}
		}
		return c;
	}
	return NULL;
}

/* the name getQualifiedClassName says */
static const char *class_full_name(const As3Class *k)
{
	return k->qualified != NULL ? k->qualified : k->name;
}

/* ApplicationDomain.getQualifiedDefinitionNames (lib/flash/system/ApplicationDomain.as): every class
   and interface of the program, by its name. Flash keeps the player's built-ins in another domain;
   there is one domain here, so the game's and the translated library's definitions are all of it. */
As3List *NativeClasses_names(void)
{
	As3List *out = List_new();
	for (int i = 0; As3_classTable[i] != NULL; i++) {
		List_push(out, any_str(class_full_name(As3_classTable[i])));
	}
	for (int i = 0; As3_interfaceTable != NULL && As3_interfaceTable[i].klass != NULL; i++) {
		List_push(out, any_str(class_full_name(As3_interfaceTable[i].klass)));
	}
	return out;
}
/* the platform's on-screen keyboard (lib_native/NativeKeyboard.as): NULL on a machine without one */
const char *(*NativeKeyboard_openHook)(const char *initial, int32_t maxChars, const char *restrictChars);

const char *NativeKeyboard_open(const char *initial, int32_t maxChars, const char *restrictChars)
{
	return NativeKeyboard_openHook != NULL ? NativeKeyboard_openHook(initial, maxChars, restrictChars) : NULL;
}
As3Try *as3_tryTop;
int32_t as3_argc = -1;
uint32_t as3_displayStamp = 1;
uintptr_t as3_shownLog[AS3_SHOWN_LOG];
uint32_t as3_shownRead = 1;
As3ShownOnce as3_shownOnce[256];
const Any *as3_argv;
void *as3_callee;
#if defined(__SANITIZE_ADDRESS__)
void __sanitizer_print_stack_trace(void);
#endif

void as3_throw(Any error)
{
	/* AS3_TRACE_THROWS=1 (PC): every thrown error, also the ones a try/catch takes: an error caught
	   and ignored can leave a constructor half done without any other sign */
	static int traceThrows = -1;
	if (traceThrows < 0) {
		const char *e = getenv("AS3_TRACE_THROWS");
		traceThrows = e != NULL ? atoi(e) : 0;
	}
	if (traceThrows) {
		fprintf(stderr, "as3: throw %s%s\n", any_String(error), as3_tryTop != NULL ? " (caught)" : "");
#if defined(__SANITIZE_ADDRESS__)
		/* AS3_TRACE_THROWS=2: where it was thrown */
		if (traceThrows == 2) {
			__sanitizer_print_stack_trace();
		}
#else
		if (traceThrows == 2 && as3_gc_stackHook != NULL) { /* (the PC runner without it) */
			as3_gc_stackHook();
		}
#endif
	}
	As3Try *t = as3_tryTop;
	if (t != NULL) {
		as3_tryTop = t->outer;
		t->error = error;
		longjmp(t->jb, 1);
	}
	fflush(stdout); /* what the program printed before the error */
	fprintf(stderr, "as3: uncaught error: %s\n", any_String(error));
	if (as3_problemHook != NULL) {
		as3_problemHook("error", any_String(error));
	}
	abort();
}

Any as3_make_error(const char *type, const char *message, int32_t id);

/* FFDec's push / pop of a decompiled expression (emit.py): a list of any depth, rooted once. It had 64
   places: a 65th value was lost, its pop cleared place 0, and the root was added again each time the
   stack became non-empty (code scan KS-43, pool check @dstack) */
static As3List *dstack;
static As3Dict *globalObject;

void as3_dstack_push(Any v)
{
	if (dstack == NULL) {
		dstack = List_new();
		as3_gc_add_root(&dstack, sizeof dstack);
	}
	List_push(dstack, v);
}

Any as3_dstack_pop(void)
{
	return dstack != NULL && dstack->length > 0 ? List_pop(dstack) : ANY_UNDEF;
}

Any as3_global(void)
{
	if (globalObject == NULL) {
		as3_gc_add_root(&globalObject, sizeof globalObject);
		globalObject = Dict_new();
	}
	return any_obj(globalObject);
}

/* a name no source of the program defines (as2c: emit.py undefined_name): Flash Player's answer, or what the program
   put on the global object under that name (`total = 1` with no such variable: AVM2 findproperty, setproperty) */
Any as3_undefined_name(const char *name)
{
	if (globalObject != NULL && dyn_has(any_obj(globalObject), any_str(name))) {
		return dyn_get(any_obj(globalObject), name);
	}
	as3_throw(as3_make_error("ReferenceError", AS3_CAT("Error #1065: Variable ", name, " is not defined."), 1065));
	return ANY_UNDEF;
}

Any as3_undefined_owner(Any self, const char *name)
{
	return dyn_has(self, any_str(name)) ? self : as3_global();
}

Any as3_undefined_name_in(Any self, const char *name)
{
	return dyn_has(self, any_str(name)) ? dyn_get(self, name) : as3_undefined_name(name);
}

void as3_null_error(void)
{
	as3_throw(as3_make_error("TypeError", "Error #1009: Cannot access a property or method of a null object reference.", 1009));
}

/* a call that leaves out a required parameter: Flash evaluates the arguments it is given and throws
   ArgumentError #1063 before the function runs (avmplus MethodEnv::argcError; as2c emit_calls.arg_count_error) */
Any as3_arg_count_error(const char *method, int32_t expected, int32_t got)
{
	char msg[512];
	snprintf(msg, sizeof msg, "Error #1063: Argument count mismatch on %s. Expected %ld, got %ld.",
		method != NULL ? method : "null", (long)expected, (long)got);
	as3_throw(as3_make_error("ArgumentError", as3_strdup(msg), 1063));
	return ANY_NULL;
}

Any as3_make_error(const char *type, const char *message, int32_t id)
{
	/* the class translated from tools/as2c/lib (Error.as...), found by name; a text when the program has none */
	const As3Class *c = as3_class_named(type);
	if (c != NULL) {
		return as3_newv(c, 2, (Any[]){any_str(message), any_num(id)});
	}
	return any_str(AS3_CAT(type, ": ", message));
}

bool as3_error_is(Any error, const char *type)
{
	if (strcmp(type, "Error") == 0) {
		return true;
	}
	const char *text = any_to_str(error);
	size_t n = strlen(type);
	return text != NULL && strncmp(text, type, n) == 0 && (text[n] == ':' || text[n] == 0);
}

const As3Class *as3_getDefinitionByName(const char *name)
{
	const As3Class *c = name != NULL ? as3_class_named(name) : NULL;
	if (c == NULL && name != NULL) {
		/* the runtime's own top-level classes, which have no class object in the table (code scan KS-30) */
		static const char *const builtin[] = {"Object", "String", "Number", "int", "uint", "Boolean", "Array",
			"Function", "XML", "XMLList", "Class", "ByteArray", "Dictionary", NULL};
		const char *simple = strstr(name, "::") ? strstr(name, "::") + 2 : strrchr(name, '.') ? strrchr(name, '.') + 1 : name;
		for (int i = 0; builtin[i] != NULL; i++)
			if (strcmp(simple, builtin[i]) == 0) {
				c = as3_builtin_class(simple);
			}
	}
	if (c == NULL) {
		as3_throw(as3_make_error("ReferenceError", AS3_CAT("Error #1065: Variable ", name ? name : "null", " is not defined."), 1065));
	}
	return c;
}

int32_t As3_fixedClockMs = -1;

/* A LOOP THAT WAITS FOR THE CLOCK. The clock stands still within a frame, so `while (getTimer() - old < 31) {}` had to buy each
   millisecond with 256 calls. You Only Live Once holds itself at 32 frames a second so (the movie says 50): 62 000 instructions, 93 % of
   its script time, in every frame (2026-12-24, check @wait_loop). Asked again and again with a few instructions in between, the
   clock goes on by itself, and the main loop starts the next frame later instead (as3_waitedTake): the time passes, the processor is free */
#define WAIT_STEPS 32 /* instructions at most between two questions of such a loop */
#define WAIT_SURE 16  /* questions before it is taken for one */
static int32_t waitedMs, waitedNew;

int32_t as3_getTimerPolled(uint32_t steps)
{
	static uint32_t last, polls;
	static int32_t clock = -1;
	if (As3_fixedClockMs < 0) {
		return as3_getTimer();
	}
	polls = clock == As3_fixedClockMs && steps - last <= WAIT_STEPS ? polls + 1 : 0;
	last = steps;
	clock = As3_fixedClockMs;
	const int32_t now = as3_getTimer();
	if (polls >= WAIT_SURE && (polls & 1) == 0) { /* (every second time: what is asked right after the loop is still the same) */
		waitedMs++, waitedNew++;
		return now + 1;
	}
	return now;
}

int32_t as3_waitedTake(void)
{
	const int32_t ms = waitedNew;
	waitedNew = 0;
	return ms;
}

int32_t as3_getTimer(void)
{
	if (As3_fixedClockMs >= 0) {
		static int32_t lastClock = -1;
		static uint32_t sameCount = 0;
		if (As3_fixedClockMs == lastClock) {
			sameCount++;
			/* A busy-wait loop polling getTimer() (e.g. Away3D Max3DSParser while (hasTime()))
			   would hang forever while the deterministic test clock is frozen inside a frame. */
			if (sameCount >= 256u) {
				return As3_fixedClockMs + waitedMs + (int32_t)(sameCount >> 8);
			}
		} else {
			lastClock = As3_fixedClockMs;
			sameCount = 0;
			waitedMs = 0;
		}
		return As3_fixedClockMs + waitedMs;
	}
#ifdef __3DS__
	/* newlib's clock() does not advance on the 3DS: a busy wait on getTimer() never ended there (the
	   as2c test T_Globals hung). The system tick runs at 268 111 856 Hz. */
	extern uint64_t svcGetSystemTick(void);
	return (int32_t)(svcGetSystemTick() / 268111u);
#else
	return (int32_t)((double)clock() * 1000.0 / CLOCKS_PER_SEC);
#endif
}

/* ---- numbers and strings ---------------------------------------------------------------- */

/* THE SHARED NUMBER STRINGS "0".."4095" (a string never changes): one block each, made when first asked.
   Snailiad's mini map names 240 animations of each of its 572 cells "0".."239" (137k strings, 3DS out of
   memory, 2026-11-22); a tile map's CSV is a million such pieces (split). A string that is one of them
   also gives its number back without being read (as3_str_num: Number(piece) of a CSV, 2026-11-26). */
static AS3_PLAIN char smallNum[SMALL_NUMS][SMALL_NUM_SIZE];

const char *small_num_str(int v)
{
	char *s = smallNum[v];
	if (s[0] == 0) {
		snprintf(s, SMALL_NUM_SIZE, "%u", (unsigned)v & (SMALL_NUMS - 1u));
	}
	return s;
}

/* the number of s when s is one of the shared number strings (its first byte), else -1 */
static inline int small_num_of(const char *s)
{
	uintptr_t off = (uintptr_t)s - (uintptr_t)smallNum[0]; /* below the table: wraps to more than its size */
	if (off >= sizeof smallNum) {
		return -1;
	}
	uintptr_t v = off / SMALL_NUM_SIZE;
	return v * SMALL_NUM_SIZE == off ? (int)v : -1;
}

const char *(*as3_num_text)(Number n) = NULL;
uint32_t as3_num_tries; /* as3rt.h */

const char *as3_num_str(Number n)
{
	/* Number.prototype.toString (ECMA-262 9.8.1): the shortest digits that read back as the same double,
	   written without an exponent from 1e-6 to below 1e21, else d.ddde+N / d.ddde-N; -0 is "0". Before,
	   -0 printed "-0" and exponents had two digits ("1.3e-07" for 1.3e-7): found by gen_fuzz.py. */
	if (n >= 0 && n < SMALL_NUMS) { /* (NaN fails both) */
		int i = (int)n;
		if ((Number)i == n) {
			return small_num_str(i); /* 0 and -0: "0" */
		}
	}
	if (isnan(n)) {
		return "NaN";
	}
	if (isinf(n)) {
		return n > 0 ? "Infinity" : "-Infinity";
	}
	if (n == 0) {
		return "0";
	}
	if (as3_num_text != NULL) {
		const char *text = as3_num_text(n);
		if (text != NULL) {
			return text;
		}
	}
	/* a whole number below 2^53 is just its digits (what the search below finds, up to 17 snprintf calls) */
	if (n == as3_floor(n) && fabs(n) < 9007199254740992.0) {
		/* by hand: snprintf took 5% of a frame that made many display objects ("instance" + number, 3DS) */
		char w[24], *q = w + sizeof w - 1;
		*q = 0;
		uint64_t v = (uint64_t)fabs(n);
		while (v > 0xffffffffu) {
			*--q = (char)('0' + (int)(v % 10u));
			v /= 10u;
		}
		for (uint32_t u = (uint32_t)v; u != 0; u /= 10u) { /* (32 bits: the console divides 64 in software) */
			*--q = (char)('0' + (int)(u % 10u));
		}
		if (n < 0) {
			*--q = '-';
		}
		return as3_strdup(q);
	}
	char e[40], digits[24], b[48];
	Number a = fabs(n);
	/* 15 digits are enough for every number that a text of 15 digits or fewer stands for, and then they ARE that text, with zeros after it (they go
	   below); else 16 or 17. (A number under 2.3e-308 has fewer digits than 15 in it: from one on.) @num_str */
	for (int p = a < 2.2250738585072014e-308 ? 0 : 14; p <= 16; p++) {
		as3_num_tries++;
		snprintf(e, sizeof e, "%.*e", p, a);
		if (strtod(e, NULL) == a) {
			break;
		}
	}
	int k = 0;
	const char *q = e;
	for (; *q != 0 && *q != 'e'; q++)
		if (*q >= '0' && *q <= '9') {
			digits[k++] = *q;
		}
	while (k > 1 && digits[k - 1] == '0')
		k--;
	digits[k] = 0;
	int x = *q == 'e' ? atoi(q + 1) + 1 : 1; /* the value is 0.digits * 10^x */
	char *o = b;
	if (n < 0) {
		*o++ = '-';
	}
	if (k <= x && x <= 21) {
		memcpy(o, digits, (size_t)k);
		o += k;
		for (int i = k; i < x; i++)
			*o++ = '0';
	} else if (0 < x && x <= 21) {
		memcpy(o, digits, (size_t)x);
		o += x;
		*o++ = '.';
		memcpy(o, digits + x, (size_t)(k - x));
		o += k - x;
	} else if (-6 < x && x <= 0) {
		*o++ = '0';
		*o++ = '.';
		for (int i = 0; i < -x; i++)
			*o++ = '0';
		memcpy(o, digits, (size_t)k);
		o += k;
	} else {
		*o++ = digits[0];
		if (k > 1) {
			*o++ = '.';
			memcpy(o, digits + 1, (size_t)(k - 1));
			o += k - 1;
		}
		o += sprintf(o, "e%c%d", x - 1 >= 0 ? '+' : '-', abs(x - 1));
	}
	*o = 0;
	return as3_strdup(b);
}

const char *as3_bool_str(bool b)
{
	return b ? "true" : "false";
}

static const As3MethodInfo *find_method(const As3Class *klass, const char *name, const As3Class *scope, bool statics);

static Any callv_this(Any f, Any thisArg, int argc, const Any *argv);

Any (*as3_dict_to_primitive)(Any object, int hint) = NULL;
bool (*as3_dict_call)(Any function, Any thisArg, int argc, const Any *argv, Any *out) = NULL;
Any (*as3_saved_form)(Any value) = NULL;

Any NativeFile_savedForm(Any value)
{
	return as3_saved_form != NULL ? as3_saved_form(value) : value;
}

static uint32_t data_hash(Any v, uint32_t h, int depth)
{
	enum { DEEP = 12 }; /* (an object inside itself ends here) */
	h = (h ^ (uint32_t)v.tag) * 16777619u;
	if (v.tag == ANY_T_STR) {
		for (const char *c = v.u.s; c != NULL && *c != 0; c++) {
			h = (h ^ (uint8_t)*c) * 16777619u;
		}
	} else if (v.tag == ANY_T_NUM) {
		uint32_t words[2];
		memcpy(words, &v.u.n, sizeof words);
		h = ((h ^ words[0]) * 16777619u ^ words[1]) * 16777619u;
	} else if (v.tag == ANY_T_BOOL) {
		h = (h ^ (uint32_t)any_to_bool(v)) * 16777619u;
	} else if (v.tag == ANY_T_OBJ && v.u.p != NULL && depth < DEEP) {
		const As3Class *klass = ((const As3Object *)v.u.p)->klass;
		if (klass == &As3Dict_class) {
			const As3Dict *d = v.u.p;
			for (uint32_t i = 0; i < d->length; i++) {
				if (d->keys[i] != NULL) {
					h = data_hash(any_str(d->keys[i]), h, depth);
					h = data_hash(d->values[i], h, depth + 1);
				}
			}
		} else if (klass == &As3List_class) {
			const As3List *l = v.u.p;
			List_whole(l);
			h = (h ^ l->length) * 16777619u;
			for (uint32_t i = 0; i < l->length; i++) {
				h = data_hash(LIST_AT(l, i), h, depth + 1);
			}
		} else { /* any other object: which one it is (a game with those flushes: XML, ByteArray, Date) */
			h = (h ^ (uint32_t)(uintptr_t)klass) * 16777619u;
		}
	}
	return h;
}

uint32_t NativeFile_dataHash(Any value)
{
	return data_hash(value, 2166136261u, 0);
}

/* an AVM1 object as a primitive (as3_dict_to_primitive), or the object itself */
static Any dict_primitive(const void *object, int hint)
{
	if (as3_dict_to_primitive == NULL || object == NULL || ((const As3Object *)object)->klass != &As3Dict_class) {
		return any_obj(object);
	}
	return as3_dict_to_primitive(any_obj(object), hint);
}

const char *as3_obj_str(const void *object)
{
	if (object == NULL) {
		return "null";
	}
	const As3Object *o = object;
	if (o->klass == &As3Dict_class && as3_dict_to_primitive != NULL) {
		Any v = dict_primitive(object, AS3_HINT_STRING);
		if (v.tag <= ANY_T_STR) {
			return any_String(v);
		}
	}
	if (as3_is_list_class(o->klass)) {
		return List_toString(object);
	}
	if (o->klass == &As3Xml_class) {
		return Xml_toString(object);
	}
	if (as3_is_bytes_class(o->klass)) { /* String(new EmbeddedTextFile()): the text of the file */
		return As3Bytes_text((As3Bytes *)(uintptr_t)object);
	}
	if (o->klass == &As3Dict_class && Dict_has((const As3Dict *)object, "toString")) { /* {toString: function ...} */
		Any f = Dict_gets((As3Dict *)object, "toString");
		if (f.tag == ANY_T_OBJ && f.u.p != NULL && ((const As3Object *)f.u.p)->klass == &As3Closure_class) {
			const char *s = any_to_str(callv_this(f, any_obj(object), 0, NULL));
			return s != NULL ? s : "null";
		}
	}
	if (o->klass != &As3Dict_class && o->klass != &As3Closure_class && find_method(o->klass, "toString", AS3_SCOPE_PUBLIC, false) != NULL) {
		/* the class's own toString() (an Error: "RangeError: text"), as AS3's String(object) */
		const char *s = any_to_str(dyn_callv(any_obj(object), "toString", 0, NULL));
		return s ? s : "null";
	}
	if (o->klass == &As3Closure_class) { /* String(f) of any function is this text in Flash Player (Ruffle function_proto) */
		return "function Function() {}";
	}
	return AS3_CAT("[object ", o->klass->name, "]");
}

/* Number(object), and an object in `<` or `+` with a number: AS3's ToPrimitive with the number hint, the class's
   valueOf() (a Date: its time), else its string read as a number (NaN for most objects, "5" for [5]). The
   address was taken for the number: `new Date(5) < new Date(6)` compared where the two were made (T_Date, false
   in a build with the collector's pool, 2026-11-27) */
Number as3_obj_num(const void *object)
{
	if (object == NULL) {
		return 0;
	}
	const As3Object *o = object;
	if (!as3_is_list_class(o->klass) && o->klass != &As3Xml_class && !as3_is_bytes_class(o->klass) && o->klass != &As3Dict_class &&
		o->klass != &As3Closure_class && find_method(o->klass, "valueOf", AS3_SCOPE_PUBLIC, false) != NULL) {
		Any v = dyn_callv(any_obj(object), "valueOf", 0, NULL);
		if (v.tag <= ANY_T_STR) { /* a primitive */
			return any_to_num(v);
		}
	}
	if (o->klass == &As3Dict_class && as3_dict_to_primitive != NULL) {
		Any v = dict_primitive(object, AS3_HINT_NUMBER);
		if (v.tag <= ANY_T_STR) {
			return any_to_num(v);
		}
	}
	if (o->klass == &As3Dict_class && Dict_has((const As3Dict *)object, "valueOf")) {
		/* {valueOf: function ...}, as {toString: ...} in as3_obj_str: Number(o), o * 2 and new Date(o) use what it
		   gives (Ruffle's date test: new Date({valueOf: ...}) was NaN; T_ObjectValueOf) */
		Any f = Dict_gets((As3Dict *)object, "valueOf");
		if (f.tag == ANY_T_OBJ && f.u.p != NULL && ((const As3Object *)f.u.p)->klass == &As3Closure_class) {
			Any v = callv_this(f, any_obj(object), 0, NULL);
			if (v.tag <= ANY_T_STR) { /* a primitive */
				return any_to_num(v);
			}
		}
	}
	return as3_str_num(as3_obj_str(object));
}

Number as3_str_compare(const char *a, const char *b)
{
	if (a != NULL && b != NULL) {
		int c = strcmp(a, b);
		return c < 0 ? -1 : c > 0 ? 1 : 0;
	}
	return as3_str_num(a) - as3_str_num(b);
}

Number as3_str_num(const char *s)
{
	if (s == NULL) {
		return 0; /* Number(null) */
	}
	int shared = small_num_of(s);
	if (shared >= 0) {
		return (Number)shared; /* one of "0".."4095": its number, unread */
	}
	while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
		s++;
	if (*s == 0) {
		return 0; /* Number("") */
	}
	{
		/* plain whole numbers of up to 9 digits without strtod: a tile map is a million of them (Snailiad's
		   world map, 2026-11-26: strtod was a fifth of its 15 s setup on the 3DS). Anything else (a sign
		   other than one '-', a point, an exponent, more digits) takes the path below. */
		const char *p = s;
		bool neg = *p == '-';
		p += neg;
		int32_t v = 0, n = 0;
		while (*p >= '0' && *p <= '9' && n < 9)
			v = v * 10 + (*p++ - '0'), n++;
		const char *q = p;
		while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')
			q++;
		if (n > 0 && *q == 0 && !(*p >= '0' && *p <= '9') && *p != '.' && *p != 'e' && *p != 'E') {
			return neg ? -(Number)v : (Number)v; /* "-0": -0, as strtod */
		}
	}
	{
		/* a word is a number only as "Infinity" (strtod also reads "inf", "INF", "infinity": code scan KS-39) */
		const char *w = s + (*s == '+' || *s == '-');
		if ((*w >= 'a' && *w <= 'z') || (*w >= 'A' && *w <= 'Z')) {
			if (strncmp(w, "Infinity", 8) != 0) {
				return NAN;
			}
			const char *q = w + 8;
			while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r')
				q++;
			return *q ? NAN : (*s == '-' ? -INFINITY : INFINITY);
		}
	}
	char *end;
	Number v = (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? (Number)strtoul(s, &end, 16) : strtod(s, &end);
	if (end == s) {
		return NAN;
	}
	while (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r')
		end++;
	return *end ? NAN : v;
}

static bool parse_float_space(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

/* 10^e by squaring, as LLVM's powi (Rust's f64::powi): not correctly rounded, and Flash's results show it
   (parseFloat("+100e-100") is 9.999999999999998e-99, not 1e-98) */
static Number parse_float_pow10(uint32_t e)
{
	Number r = 1.0, a = 10.0;
	for (;;) {
		if (e & 1u) {
			r *= a;
		}
		e >>= 1;
		if (e == 0) {
			return r;
		}
		a *= a;
	}
}

/* parseFloat(s): unlike Number(s), it reads the decimal number at the start of s and ignores what follows
   ("3.5e2px" is 350, "12abc" is 12), gives NaN for "" or no digits, and does not read hex ("0x10" is 0). It was
   translated as Number(s), which gave NaN for "3.5e2px" and 0 for "".
   Read as avmplus does, with its quirks (Ruffle's string_to_f64 in core/src/avm2/value.rs, MIT OR Apache-2.0,
   Copyright (c) 2018 Ruffle LLC, as SWFRecomp-CC ports it in SWFModernRuntime/src/avm2/avm2_value.c, MIT,
   Copyright (c) 2024 LittleCube, (c) 2025-2026 PeerInfinity; Ruffle's avm2/parse_float):
   - the digits are summed (result * 10 + digit), or, past 15 digits, read as one integer, then scaled by a
     power of ten that is not correctly rounded: "-22222222.222222222" is -22222222.222222224;
   - the exponent is a 32-bit integer that wraps: "1e4294967297" is 10 and "1e2147483648" is 0;
   - "10e-" is NaN, while "10e" and "10e-x" are 10;
   - with no digits, spaces and then "Infinity" give Infinity, followed by nothing or a space: ".   Infinity"
     and "e10   Infinity" are Infinity, "Infinitya" is NaN.
   It used strtod, which rounds correctly and saturates the exponent. */
Number as3_parseFloat(const char *s)
{
	if (s == NULL) {
		return NAN; /* parseFloat(null): parseFloat("null") */
	}
	while (parse_float_space(*s)) {
		s++;
	}
	bool neg = *s == '-';
	const char *digits = s + (*s == '+' || *s == '-');
	const char *p = digits;
	int total = 0;
	while (*p >= '0' && *p <= '9') {
		p++, total++;
	}
	if (*p == '.') {
		p++;
		while (*p >= '0' && *p <= '9') {
			p++, total++;
		}
	}
	uint32_t exponent = 0; /* wraps as avmplus's int32 does: unsigned, so the wrap is defined in C */
	if (*p == 'e' || *p == 'E') {
		p++;
		bool expNeg = *p == '-';
		p += (*p == '+' || *p == '-');
		if (expNeg && *p == 0) {
			return NAN;
		}
		while (*p >= '0' && *p <= '9') {
			exponent = exponent * 10u + (uint32_t)(*p - '0');
			p++;
		}
		if (expNeg) {
			exponent = 0u - exponent;
		}
	}
	if (total == 0) {
		while (parse_float_space(*p)) {
			p++;
		}
		if (strncmp(p, "Infinity", 8) == 0 && (p[8] == 0 || parse_float_space(p[8]))) {
			return neg ? -INFINITY : INFINITY;
		}
		return NAN;
	}
	Number result = 0.0;
	int32_t decimals = -1;
	if (total > 15) {
		/* one integer of all the digits, rounded once (Ruffle reads a BigInt) */
		char small[64], *text = total < (int)sizeof small ? small : as3_alloc_atomic((size_t)total + 1);
		int n = 0;
		for (const char *q = digits; (*q >= '0' && *q <= '9') || (*q == '.' && decimals < 0); q++) {
			if (*q == '.') {
				decimals = 0;
			} else {
				decimals += decimals >= 0;
				text[n++] = *q;
			}
		}
		text[n] = 0;
		result = strtod(text, NULL);
	} else {
		for (const char *q = digits; (*q >= '0' && *q <= '9') || (*q == '.' && decimals < 0); q++) {
			if (*q == '.') {
				decimals = 0;
			} else {
				decimals += decimals >= 0;
				result = result * 10.0 + (*q - '0');
			}
		}
	}
	int32_t e = (int32_t)exponent;
	if (decimals > 0) {
		e = (int32_t)((uint32_t)e - (uint32_t)decimals);
	}
	if (e > 0) {
		result *= parse_float_pow10((uint32_t)e);
	} else if (e < 0) {
		int64_t down = -(int64_t)e;
		if (down > 307) {
			result /= parse_float_pow10((uint32_t)(down - 307));
			down = 307;
		}
		result /= parse_float_pow10((uint32_t)down);
	}
	return neg ? -result : result;
}

const char *as3_num_toString(Number n, int32_t radix)
{
	if (radix < 2 || radix > 36) {
		as3_throw(as3_make_error("RangeError", "Error #1003: The radix argument is not between 2 and 36.", 1003));
		return as3_num_str(n);
	}
	if (radix == 10 || isnan(n) || isinf(n)) {
		return as3_num_str(n);
	}
	/* Flash writes only the whole part in a radix other than 10 and drops the fraction: (3.75).toString(2) is
	   "11", and a Number between -1 and 1 is "0" without a sign (avmplus MathUtils::convertDoubleToStringRadix,
	   "It will not handle the fractional part"; Ruffle's avm2/number_tostring output recorded in Flash Player:
	   (123.15).toString(2) is "1111011"). It gave the base 10 text, "3.75" (T_RadixFraction). */
	Number v = as3_floor(fabs(n));
	if (v == 0) {
		return "0";
	}
	char b[1100];
	int i = sizeof b - 1;
	b[i] = 0;
	do {
		b[--i] = "0123456789abcdefghijklmnopqrstuvwxyz"[(int)fmod(v, (Number)radix)];
		v = as3_floor(v / radix);
	} while (v > 0 && i > 1);
	if (n < 0) {
		b[--i] = '-';
	}
	return as3_strdup(b + i);
}

const char *as3_num_toFixed(Number n, int32_t digits)
{
	if (digits < 0 || digits > 20) { /* ECMA-262 15.7.4.5: checked first, also for NaN; it was clamped to 0 .. 20 */
		as3_throw(as3_make_error("RangeError", "Error #1002: Number.toPrecision has a range of 1 to 21. Number.toFixed and "
			"Number.toExponential have a range of 0 to 20. Specified value is not within expected range.", 1002));
	}
	if (isnan(n) || fabs(n) >= 1e21) { /* ECMA-262 15.7.4.5: "1e+21", not 22 digits (code scan KS-40) */
		return as3_num_str(n);
	}
	if (n == 0) {
		n = 0; /* -0: "0.00", as Flash (ECMA-262 15.7.4.5: the sign only for x < 0); printf wrote "-0.00" */
	}
	int f = digits;
	char b[64];
	double t = ldexp(fabs(n), f + 1);
	if (t != floor(t) || fmod(t, 2.0) != 1.0) {
		snprintf(b, sizeof b, "%.*f", f, n);
		return as3_strdup(b);
	}
	/* |n| is a tie: it has exactly f + 1 decimals and the last one is 5. printf rounds a tie to the even digit
	   ((2.5).toFixed(0) gave "2", (0.125).toFixed(2) "0.12"); ECMA-262 15.7.4.5 takes the larger n, away from zero
	   ("3", "0.13"). So print the f + 1 decimals (exact), drop the 5 and add one to the last digit left. */
	snprintf(b, sizeof b, "%.*f", f + 1, n);
	size_t len = strlen(b) - (f == 0 ? 2 : 1);
	b[len] = 0;
	size_t i = len;
	bool carry = true;
	while (carry && i > 0 && b[i - 1] != '-') {
		i--;
		if (b[i] == '.') {
			continue;
		}
		if (b[i] == '9') {
			b[i] = '0';
		} else {
			b[i]++;
			carry = false;
		}
	}
	if (carry) { /* 9.95 -> 10.0: one more digit in front */
		memmove(b + i + 1, b + i, len - i + 1);
		b[i] = '1';
	}
	return as3_strdup(b);
}

static const char *ascii_char(unsigned char c);
const char *as3_fromCharCode(int32_t code)
{
	char b[5] = {0};
	uint32_t c = (uint32_t)code & 0xFFFFu; /* AS3: a UTF-16 unit (a surrogate stays alone: as3_surrogate_join) */
	if (c == 0) { /* U+0000: C0 80, so the C string does not end there (emit.py cstr) */
		b[0] = (char)0xC0, b[1] = (char)0x80;
	} else if (c < 0x80) {
		return ascii_char((unsigned char)c); /* the shared one, as charAt gives: no block for each letter of a text put together */
	} else if (c < 0x800) {
		b[0] = (char)(0xC0 | (c >> 6)), b[1] = (char)(0x80 | (c & 63));
	} else {
		b[0] = (char)(0xE0 | (c >> 12)), b[1] = (char)(0x80 | ((c >> 6) & 63)), b[2] = (char)(0x80 | (c & 63));
	}
	return as3_strdup(b);
}

/* toPrecision / toExponential as Flash Player writes them: a port of avmplus MathUtils::convertDoubleToString
   (core/MathUtils.cpp, modes DTOSTR_PRECISION and DTOSTR_EXPONENTIAL), which is not ECMA-262 15.7.4.6/7.
   Checked against Flash-recorded outputs (Ruffle tests/swfs/avm2/number_toprecision, number_toexponential,
   int_toexponential, number_convert_edge_cases; 658 values): toExponential CUTS the digits ((77.1234)
   .toExponential() is "7e+1", (123.15).toExponential(3) "1.231e+2"), toPrecision rounds half up on the exact
   value; below 1 toPrecision never writes an exponent ((1.2315e-8).toPrecision(2) is "0.000000012"); an
   exponent of 0 is not written ((1).toExponential(1) is "1.0"); 0 gives "1e-15", "0.0e-16" and "0.000"; a
   carry out of the first digit is lost ((999995).toPrecision(5) is "0.e+9", Tamarin bug 442974). avmplus's
   digit generator D2A is replaced by the exact decimal digits of the double, which it gives in these modes. */
typedef struct NumDigits {
	char d[800];   /* exact significant digits, trailing zeros removed (a double has at most 767) */
	int len, pos;
	int exp10;     /* exponent of the first digit (avmplus: d2a->expBase10() - 1) */
} NumDigits;

static void num_digits_init(NumDigits *g, double v)
{
	g->len = 0;
	g->pos = 0;
	if (v == 0) {
		g->exp10 = -16; /* D2A's exponent of 0: Flash's "1e-15" / "0.0e-16" */
		return;
	}
	int e2;
	double f = frexp(v, &e2);
	uint64_t m = (uint64_t)ldexp(f, 53);
	e2 -= 53;
	while ((m & 1) == 0) {
		m >>= 1;
		e2++;
	}
	/* m * 2^e2 as a big integer in base 1e9: m * 2^e2, or m * 5^-e2 (the value times 10^-e2) */
	uint32_t limb[100];
	int n = 0;
	while (m > 0) {
		limb[n++] = (uint32_t)(m % 1000000000u);
		m /= 1000000000u;
	}
	int k = e2 < 0 ? -e2 : e2;
	while (k > 0) {
		int step = e2 < 0 ? (k < 13 ? k : 13) : (k < 29 ? k : 29);
		uint64_t mul = 1;
		for (int i = 0; i < step; i++) {
			mul *= e2 < 0 ? 5u : 2u;
		}
		uint64_t carry = 0;
		for (int i = 0; i < n; i++) {
			uint64_t t = (uint64_t)limb[i] * mul + carry;
			limb[i] = (uint32_t)(t % 1000000000u);
			carry = t / 1000000000u;
		}
		while (carry > 0) {
			limb[n++] = (uint32_t)(carry % 1000000000u);
			carry /= 1000000000u;
		}
		k -= step;
	}
	char tmp[16];
	int t = snprintf(tmp, sizeof tmp, "%u", (unsigned)limb[n - 1]);
	memcpy(g->d, tmp, (size_t)t);
	g->len = t;
	for (int i = n - 2; i >= 0; i--) {
		snprintf(g->d + g->len, 10, "%09u", (unsigned)limb[i]);
		g->len += 9;
	}
	g->exp10 = g->len - 1 + (e2 < 0 ? e2 : 0);
	while (g->len > 0 && g->d[g->len - 1] == '0') {
		g->len--;
	}
}

static int num_digits_next(NumDigits *g)
{
	return g->pos < g->len ? g->d[g->pos++] - '0' : 0;
}

#define NUM_DIGITS_DONE(g) ((g)->pos >= (g)->len)

/* mode 'p': toPrecision(precision), 1..21; mode 'e': toExponential(precision), 0..20; value finite */
static const char *num_convert(double value, int mode, int precision)
{
	char buffer[512];
	char *s = buffer;
	bool negative = value < 0.0;
	bool zero = value == 0.0;
	if (negative) {
		value = -value;
		s++;
	}
	NumDigits g;
	num_digits_init(&g, value);
	int exp10 = g.exp10;
	char *const sentinel = s;
	char format; /* 'n' normal, 'e' exponential, 'f' fraction */
	if (mode == 'p') {
		format = exp10 < 0 ? 'f' : exp10 >= precision ? 'e' : 'n';
	} else {
		format = 'e';
		precision++;
	}
	if (format == 'n') {
		int digits = 0;
		*s++ = '0';
		int digit = num_digits_next(&g);
		if (digit > 0) {
			*s++ = (char)(digit + '0');
		}
		while (exp10 > 0) {
			*s++ = (char)(num_digits_next(&g) + '0');
			exp10--;
			digits++;
		}
		if (digits < precision - 1) {
			*s++ = '.';
			for (; digits < precision - 1; digits++) {
				*s++ = (char)(num_digits_next(&g) + '0');
			}
		}
	} else if (format == 'f') {
		*s++ = '0'; /* sentinel */
		*s++ = '0';
		*s++ = '.';
		if (!zero) {
			for (int i = exp10; i < -1; i++) {
				*s++ = '0';
			}
		}
		int i = 0;
		while (!NUM_DIGITS_DONE(&g)) {
			*s++ = (char)(num_digits_next(&g) + '0');
			if (++i >= precision) {
				break;
			}
		}
		while (i++ < precision) {
			*s++ = (char)(num_digits_next(&g) + '0');
		}
		exp10 = 0;
	} else {
		*s++ = (char)(num_digits_next(&g) + '0');
		if (precision > 1) {
			*s++ = '.';
			for (int i = 0; i < precision - 1; i++) {
				*s++ = (char)(num_digits_next(&g) + '0');
			}
		}
	}
	/* avmplus rounds toExponential only when D2A's fast estimate was usable; the recorded outputs never do */
	if (mode == 'p' && num_digits_next(&g) > 4) {
		for (char *p = s - 1; p >= sentinel; p--) {
			if (*p == '.') {
				continue;
			}
			*p = (char)(*p + 1);
			if (*p != '9' + 1) {
				break;
			}
			*p = '0';
		}
	}
	if (exp10 != 0) {
		char *firstNonZero = sentinel;
		while (firstNonZero < s && *firstNonZero == '0') {
			firstNonZero++;
		}
		if (s == firstNonZero) {
			*s++ = '1';
			exp10++;
		} else if (!zero) {
			char *lastNonZero = s;
			while (lastNonZero > firstNonZero && *--lastNonZero == '0') {
			}
			if (firstNonZero == lastNonZero) {
				exp10 += (int)(s - firstNonZero - 1);
				s = lastNonZero + 1;
			}
		}
		s += snprintf(s, 16, exp10 > 0 ? "e+%d" : "e%d", exp10);
	}
	*s = 0;
	s = sentinel;
	if (sentinel[0] == '0' && sentinel[1] != '.' && sentinel[1] != 0) {
		s = sentinel + 1;
	}
	if (negative) {
		*--s = '-';
	}
	return as3_strdup(s);
}

/* Flash's RangeError #1002, as as3_num_toFixed throws it (PR #68): avmplus NumberClass::_convert checks the
   count first, also for NaN and Infinity */
static void num_digits_range_error(void)
{
	as3_throw(as3_make_error("RangeError", "Error #1002: Number.toPrecision has a range of 1 to 21. Number.toFixed and "
		"Number.toExponential have a range of 0 to 20. Specified value is not within expected range.", 1002));
}

/* (n).toExponential(digits), digits 0..20 (else RangeError #1002). No argument is 0 in Flash Player, whose
   Number.as has 0 as the default, not ECMA-262 15.7.4.6's "as many as needed" (Tamarin bug 478804). */
const char *as3_num_toExponential(Number n, int32_t digits)
{
	if (digits < 0 || digits > 20) {
		num_digits_range_error();
	}
	if (!isfinite(n)) {
		return as3_num_str(n);
	}
	return num_convert(n, 'e', (int)digits);
}

/* (n).toPrecision(precision), precision 1..21 (else RangeError #1002). No argument is 0 in Flash Player's
   Number.as, so (42).toPrecision() throws; only an explicit undefined or null gives String(n) (dyn_callv_in). */
const char *as3_num_toPrecision(Number n, int32_t precision)
{
	if (precision < 1 || precision > 21) {
		num_digits_range_error();
	}
	if (!isfinite(n)) {
		return as3_num_str(n);
	}
	return num_convert(n, 'p', (int)precision);
}

/* (n).toPrecision(p) with an untyped p: Flash's Number.as returns String(n) when p == undefined (undefined or
   null), else converts p with int() */
const char *as3_num_toPrecision_any(Number n, Any p)
{
	if (p.tag == ANY_T_UNDEF || p.tag == ANY_T_NULL) {
		return as3_num_str(n);
	}
	return as3_num_toPrecision(n, AS3_INT(any_to_num(p)));
}

/* Strings are UTF-8 here, AS3 counts UTF-16 units: positions and lengths are UTF-16 units. A character
   of 1-3 bytes is one unit; a 4-byte one (outside the BMP: an emoji) is two, a surrogate pair. A position
   in the middle of such a pair cuts it: charAt / substring give the lone surrogate there (3-byte form,
   WTF-8), and joining a high and a low one makes the 4-byte character again (as3.h as3_surrogate_join).
   Before 2026-11-22 an emoji counted as one: every position after it was one off. */
#define UNITS_OF(c) ((((unsigned char)(c) & 0xC0) != 0x80) + ((unsigned char)(c) >= 0xF0))
/* Facts about a long string (>= 64 bytes), kept for the last few: its length in characters and bytes,
   and whether it is all ASCII (then a character position is its byte offset). Valid while the string
   pointer and as3_str_epoch are the same and the string still ends where it did. */
typedef struct StrInfo {
	const char *s;
	uint32_t epoch;
	int32_t chars, bytes;
	bool ascii;
	/* not ASCII: the last position found (byte_of_half), a character boundary. A loop over the
	   characters (charCodeAt(i), i = 0, 1, 2...) goes on from there instead of from the start: Snailiad's
	   save cipher was quadratic over its ciphered (not ASCII) text, 5-8 s on the 3DS (audit 2026-11-26) */
	int32_t curUnits, curByte;
} StrInfo;
static StrInfo strInfo[8];
static unsigned strInfoNext;

static const StrInfo *str_info(const char *s)
{
	for (int i = 0; i < 8; i++) {
		const StrInfo *f = &strInfo[i];
		if (f->s == s && f->epoch == as3_str_epoch && s[f->bytes] == 0 && s[f->bytes - 1] != 0) {
			return f;
		}
	}
	int32_t bytes = 0, chars = 0;
	bool ascii = true;
	for (const unsigned char *p = (const unsigned char *)s; *p != 0; p++, bytes++) {
		chars += UNITS_OF(*p);
		ascii = ascii && *p < 0x80;
	}
	if (bytes < 64) {
		return NULL;
	}
	StrInfo *f = &strInfo[strInfoNext++ % 8];
	f->s = s, f->epoch = as3_str_epoch, f->chars = chars, f->bytes = bytes, f->ascii = ascii;
	f->curUnits = 0, f->curByte = 0;
	return f;
}

/* how many of the first n bytes of s are ASCII characters one after the other (n, or where the text ends or another
   character starts). Four bytes at a time: Naya's Quest asks for the length and the letter of a text for every letter
   of every text it measures, and one new line of talk stood still for half a second in Azahar (2026-12-17) */
static int32_t ascii_run(const char *s, int32_t n)
{
	int32_t i = 0;
#if !defined(__SANITIZE_ADDRESS__) /* (it reads to the end of the last word, past the text's 0) */
	while (i < n && ((uintptr_t)(s + i) & 3) != 0) {
		if ((signed char)s[i] <= 0) {
			return i;
		}
		i++;
	}
	for (; i < n; i += 4) {
		const uint32_t w = as3_load4(s + i);
		if ((((w - 0x01010101u) | w) & 0x80808080u) != 0) {
			break;
		}
	}
	if (i >= n) {
		return n;
	}
#endif
	while (i < n && (signed char)s[i] > 0)
		i++;
	return i;
}

int32_t as3_strlen(const char *s)
{
	if (s == NULL) {
		return 0;
	}
	int32_t n = ascii_run(s, 64), b = n;
	if (n < 64) {
		for (; b < 64 && s[b] != 0; b++)
			n += UNITS_OF(s[b]);
		if (b < 64) {
			return n;
		}
	}
	const StrInfo *f = str_info(s);
	return f != NULL ? f->chars : n;
}

/* byte offset of UTF-16 unit number `units`; *half: that unit is the low half of the 4-byte
   character at the offset (may be NULL: then such a position is the character after it) */
static int32_t byte_of_half(const char *s, int32_t units, bool *half)
{
	if (half != NULL) {
		*half = false;
	}
	StrInfo *from = NULL;
	int32_t b = 0, asked = units;
	if (units <= 64) {
		b = units > 0 ? ascii_run(s, units) : 0;
		units -= b;
	} else {
		StrInfo *f = (StrInfo *)str_info(s);
		if (f != NULL && f->ascii) {
			return units < f->bytes ? units : f->bytes;
		}
		if (f != NULL) {
			from = f;
			if (f->curUnits <= units) {
				b = f->curByte, units -= f->curUnits;
			}
		}
	}
	while (units > 0 && s[b] != 0) {
		int32_t start = b;
		bool wide = (unsigned char)s[b] >= 0xF0;
		b++;
		while (((unsigned char)s[b] & 0xC0) == 0x80)
			b++;
		units -= wide ? 2 : 1;
		if (units < 0) { /* the position is between the two halves of this character */
			if (half == NULL) {
				return b;
			}
			*half = true;
			return start;
		}
	}
	if (from != NULL && units == 0) {
		from->curUnits = asked, from->curByte = b; /* a character boundary: the next call may go on from here */
	}
	return b;
}

static int32_t byte_of(const char *s, int32_t units)
{
	return byte_of_half(s, units, NULL);
}

static int32_t char_of(const char *s, int32_t bytes) /* UTF-16 unit number of byte offset `bytes` */
{
	if (bytes > 64) {
		const StrInfo *f = str_info(s);
		if (f != NULL && f->ascii) {
			return bytes < f->bytes ? bytes : f->bytes;
		}
	}
	int32_t n = 0;
	for (int32_t b = 0; b < bytes && s[b] != 0; b++)
		n += UNITS_OF(s[b]);
	return n;
}

/* the code point of the 4-byte character at p, and its two UTF-16 halves written as 3-byte forms */
static uint32_t wide_code(const unsigned char *p)
{
	return ((p[0] & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
}

static void put_surrogate(char *out, uint32_t unit)
{
	out[0] = (char)0xED, out[1] = (char)(0x80 | ((unit >> 6) & 63)), out[2] = (char)(0x80 | (unit & 63));
}

/* a copy of n bytes (positions found by the C code itself, not AS3 character positions) */
const char *bytes_dup(const char *p, size_t n)
{
	char *out = as3_alloc_atomic_young(n + 1);
	memcpy(out, p, n);
	return out;
}

/* A text built piece by piece, in one block that doubles when it is full: log(n) copies instead of one
   of everything so far per piece. `s = AS3_CAT(s, piece)` in a loop was quadratic: Snailiad's save
   (its XML written out twice, String.fromCharCode.apply for the Base64 text) made ~2200 strings of
   ~5 KB in one frame, 11 MB, and the 3DS ran out of memory at the save point in Mare Carelina
   (2026-11-22). The block is a collector block (an exception thrown by a piece's toString leaks
   nothing); it is the finished string itself. */
void sb_addn(StrBuf *b, const char *s, size_t k)
{
	if (b->len + k + 2 > b->cap) { /* + 1 for the end, + 1 for a joined surrogate pair (3 bytes -> 4) */
		size_t cap = b->cap ? b->cap * 2 : 64;
		while (cap < b->len + k + 2)
			cap *= 2;
		char *p = as3_alloc_atomic_young(cap);
		if (b->len) {
			memcpy(p, b->p, b->len);
		}
		b->p = p, b->cap = cap;
	}
	char *q = b->p + b->len;
	if (k >= 3 && (unsigned char)s[0] == 0xED) {
		as3_surrogate_join(&q, b->p, &s, &k); /* as as3_cat_n joins the pieces */
	}
	memcpy(q, s, k);
	q += k;
	*q = 0;
	b->len = (size_t)(q - b->p);
}

void sb_add(StrBuf *b, const char *s)
{
	if (s == NULL) {
		s = "null"; /* AS3: "a" + null is "anull" (as3_cat_n) */
	}
	sb_addn(b, s, strlen(s));
}

const char *sb_done(const StrBuf *b)
{
	return b->p != NULL ? b->p : "";
}

const char as3_asciiChars[128][2] = {
		{0,0},{1,0},{2,0},{3,0},{4,0},{5,0},{6,0},{7,0},
		{8,0},{9,0},{10,0},{11,0},{12,0},{13,0},{14,0},{15,0},
		{16,0},{17,0},{18,0},{19,0},{20,0},{21,0},{22,0},{23,0},
		{24,0},{25,0},{26,0},{27,0},{28,0},{29,0},{30,0},{31,0},
		{32,0},{33,0},{34,0},{35,0},{36,0},{37,0},{38,0},{39,0},
		{40,0},{41,0},{42,0},{43,0},{44,0},{45,0},{46,0},{47,0},
		{48,0},{49,0},{50,0},{51,0},{52,0},{53,0},{54,0},{55,0},
		{56,0},{57,0},{58,0},{59,0},{60,0},{61,0},{62,0},{63,0},
		{64,0},{65,0},{66,0},{67,0},{68,0},{69,0},{70,0},{71,0},
		{72,0},{73,0},{74,0},{75,0},{76,0},{77,0},{78,0},{79,0},
		{80,0},{81,0},{82,0},{83,0},{84,0},{85,0},{86,0},{87,0},
		{88,0},{89,0},{90,0},{91,0},{92,0},{93,0},{94,0},{95,0},
		{96,0},{97,0},{98,0},{99,0},{100,0},{101,0},{102,0},{103,0},
		{104,0},{105,0},{106,0},{107,0},{108,0},{109,0},{110,0},{111,0},
		{112,0},{113,0},{114,0},{115,0},{116,0},{117,0},{118,0},{119,0},
		{120,0},{121,0},{122,0},{123,0},{124,0},{125,0},{126,0},{127,0},
};

static const char *ascii_char(unsigned char c)
{
	return c < 128 ? as3_asciiChars[c] : "";
}

/* a short piece of a text (2 to 7 bytes), the same String for the same bytes while it is remembered: a game that asks
   `name.substr(0, 3) == "mob"` of every object against every other made thousands of Strings a frame (Hack Slash Crawl's
   fight, 2026-12-24). A String has no identity in AS3: nobody can tell */
static const char *short_piece(const char *from, size_t n)
{
	enum { PIECES = 128 };
	static AS3_PLAIN uint64_t keys[PIECES];
	static const char *kept[PIECES];
	uint64_t key = 0;
	memcpy(&key, from, n);
	const uint32_t h = ((uint32_t)key ^ (uint32_t)(key >> 29)) * 2654435761u >> 25;
	if (kept[h] == NULL || keys[h] != key) {
		char *p = as3_alloc_atomic_young(n + 1);
		memcpy(p, from, n);
		kept[h] = p;
		keys[h] = key;
	}
	return kept[h];
}

/* characters start .. end (end not included). Slow on long texts: counts from the start. */
static const char *substr_bytes(const char *s, int32_t start, int32_t end)
{
	int32_t n = as3_strlen(s);
	if (start < 0) {
		start = 0;
	}
	if (end > n) {
		end = n;
	}
	if (end <= start) {
		return "";
	}
	/* both from the start of s: positions in a long string are then known at once (str_info) */
	bool h0, h1;
	int32_t b0 = byte_of_half(s, start, &h0), b1 = byte_of_half(s, end, &h1);
	if (!h0 && !h1) {
		if (b1 - b0 == 1 && (unsigned char)s[b0] < 128) {
			return ascii_char((unsigned char)s[b0]);
		}
		if (b1 - b0 < 8) {
			return short_piece(s + b0, (size_t)(b1 - b0));
		}
		char *p = as3_alloc_atomic_young((size_t)(b1 - b0) + 1);
		memcpy(p, s + b0, (size_t)(b1 - b0));
		return p;
	}
	/* a cut through a surrogate pair: the low half at the start, the high half at the end */
	char *p = as3_alloc_atomic_young((size_t)(b1 - b0) + 7), *q = p;
	if (h0) {
		uint32_t c = wide_code((const unsigned char *)s + b0) - 0x10000u;
		put_surrogate(q, 0xDC00u + (c & 0x3FF));
		q += 3;
		b0 += 4;
	}
	if (b1 > b0) {
		memcpy(q, s + b0, (size_t)(b1 - b0));
		q += b1 - b0;
	}
	if (h1) {
		uint32_t c = wide_code((const unsigned char *)s + b1) - 0x10000u;
		put_surrogate(q, 0xD800u + (c >> 10));
		q += 3;
	}
	*q = 0;
	return p;
}

const char *as3_str_charAt(const char *s, int32_t i)
{
	if (s == NULL || i < 0) {
		return "";
	}
	if (i < 64 && ascii_run(s, i + 1) == i + 1) {
		return ascii_char((unsigned char)s[i]);
	}
	const StrInfo *f = str_info(s);
	if (f != NULL && f->ascii) {
		return i < f->bytes ? ascii_char((unsigned char)s[i]) : "";
	}
	return (i < as3_strlen(s)) ? substr_bytes(s, i, i + 1) : "";
}

Number as3_str_charCodeAt(const char *s, int32_t i)
{
	if (s == NULL || i < 0) {
		return NAN;
	}
	if (i < 64 && ascii_run(s, i + 1) == i + 1) {
		return s[i];
	}
	if (i >= as3_strlen(s)) {
		return NAN;
	}
	bool half;
	const unsigned char *p = (const unsigned char *)s + byte_of_half(s, i, &half);
	if (p[0] < 0x80) { return p[0]; }
	if (p[0] < 0xE0) { return ((p[0] & 0x1F) << 6) | (p[1] & 0x3F); }
	if (p[0] < 0xF0) { return ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); }
	/* a surrogate pair: its high unit, or its low one */
	uint32_t c = wide_code(p) - 0x10000u;
	return half ? 0xDC00u + (c & 0x3FF) : 0xD800u + (c >> 10);
}

/* as3rt.h As3Text. `must`: a null text throws, as AS3_NN does */
int32_t Text_measure(As3Text *t, bool must)
{
	if (t->s == NULL) {
		if (must) {
			as3_null_error();
		}
		return 0;
	}
	const int32_t n = as3_strlen(t->s);
	const StrInfo *f = n >= 64 ? str_info(t->s) : NULL; /* (known already: a loop in a loop must not read a long text again) */
	t->ascii = f != NULL ? f->ascii : ascii_run(t->s, n) == n;
	t->units = n;
	return n;
}

Number Text_codeSlow(As3Text *t, int32_t i, bool must)
{
	const int32_t n = t->units >= 0 ? t->units : Text_measure(t, must);
	if (i < 0 || i >= n) {
		return NAN;
	}
	if (t->ascii) {
		return (unsigned char)t->s[i];
	}
	if (i < t->atUnits || i - t->atUnits > 64 || i - t->shared > 64) {
		/* far from the last one: str_info's own place may be nearer, and it is told of this one for the next loop over the text */
		bool half;
		const int32_t b = byte_of_half(t->s, i, &half);
		t->shared = i;
		if (half) {
			return as3_str_charCodeAt(t->s, i);
		}
		t->atUnits = i, t->atByte = b;
	}
	const unsigned char *p = (const unsigned char *)t->s + t->atByte;
	int32_t left = i - t->atUnits;
	while (left > 0) {
		const int32_t wide = p[0] >= 0xF0 ? 2 : 1;
		if (wide > left) { /* the low half of a pair */
			return 0xDC00u + ((wide_code(p) - 0x10000u) & 0x3FF);
		}
		left -= wide;
		p++;
		while ((p[0] & 0xC0) == 0x80) {
			p++;
		}
		t->atUnits += wide, t->atByte = (int32_t)(p - (const unsigned char *)t->s);
	}
	if (p[0] < 0x80) { return p[0]; }
	if (p[0] < 0xE0) { return ((p[0] & 0x1F) << 6) | (p[1] & 0x3F); }
	if (p[0] < 0xF0) { return ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); }
	return 0xD800u + ((wide_code(p) - 0x10000u) >> 10);
}

const char *Text_atSlow(As3Text *t, int32_t i, bool must)
{
	if (t->units < 0) {
		(void)Text_measure(t, must);
	}
	return Text_plain(t, i) ? as3_asciiChars[(unsigned char)t->s[i]] : as3_str_charAt(t->s, i);
}

/* the next UTF-16 unit of a UTF-8 text (the low half of a pair is kept in *low), -1 at its end */
static int32_t utf16_next(const unsigned char **p, uint32_t *low)
{
	if (*low != 0) {
		uint32_t u = *low;
		*low = 0;
		return (int32_t)u;
	}
	const unsigned char *c = *p;
	if (c[0] == 0) {
		return -1;
	}
	if (c[0] < 0x80) {
		*p = c + 1;
		return c[0];
	}
	if (c[0] < 0xE0) {
		*p = c + 2;
		return ((c[0] & 0x1F) << 6) | (c[1] & 0x3F);
	}
	if (c[0] < 0xF0) {
		*p = c + 3;
		return ((c[0] & 0x0F) << 12) | ((c[1] & 0x3F) << 6) | (c[2] & 0x3F);
	}
	uint32_t w = wide_code(c) - 0x10000u;
	*p = c + 4;
	*low = 0xDC00u + (w & 0x3FF);
	return (int32_t)(0xD800u + (w >> 10));
}

/* s.localeCompare(other) as Flash Player: no locale rules, the difference of the first two UTF-16 units that
   differ (s's minus other's: "h" against "H" is 32, "a" against "z" -25), else -1, 0 or 1 by length ("h"
   against "hello" is -1). avmplus String::Compare (core/StringObject.cpp) and Flash-recorded values in Ruffle's
   tests/swfs/avm2/string_locale_compare and from_avmplus/ecma3/String/localeCompare_rt. */
int32_t as3_str_localeCompare(const char *s, const char *other)
{
	const unsigned char *a = (const unsigned char *)(s ? s : "");
	const unsigned char *b = (const unsigned char *)(other ? other : "");
	size_t same = 0;
	while (a[same] != 0 && a[same] == b[same]) {
		same++;
	}
	while (same > 0 && (a[same] & 0xC0) == 0x80) {
		same--; /* back to the start of the character that differs: the same place in both texts */
	}
	a += same, b += same;
	uint32_t lowA = 0, lowB = 0;
	for (;;) {
		int32_t x = utf16_next(&a, &lowA), y = utf16_next(&b, &lowB);
		if (x < 0 || y < 0) {
			return x < 0 && y < 0 ? 0 : x < 0 ? -1 : 1;
		}
		if (x != y) {
			return x - y;
		}
	}
}

static int32_t str_index_clamp(Number v, int32_t onNan)
{
	if (isnan(v)) {
		return onNan;
	}
	if (v >= (Number)INT32_MAX) {
		return INT32_MAX;
	}
	if (v <= (Number)INT32_MIN) {
		return INT32_MIN;
	}
	return (int32_t)v;
}

int32_t as3_str_indexOf(const char *s, const char *what, Number fromNum)
{
	if (s == NULL || what == NULL) {
		return -1;
	}
	int32_t n = as3_strlen(s);
	int32_t from = str_index_clamp(fromNum, 0);
	if (from < 0) {
		from = 0;
	}
	if (from > n) {
		from = n; /* clamped, as Flash does (it returned -1: code scan KS-38) */
	}
	const char *p = strstr(s + byte_of(s, from), what);
	return p ? char_of(s, (int32_t)(p - s)) : -1;
}

int32_t as3_str_lastIndexOf(const char *s, const char *what, Number fromNum)
{
	if (s == NULL || what == NULL) {
		return -1;
	}
	int32_t n = (int32_t)strlen(s), m = (int32_t)strlen(what);
	int32_t from = str_index_clamp(fromNum, INT32_MAX);
	int32_t start = from >= as3_strlen(s) ? n : byte_of(s, from);
	for (int32_t i = (start < n - m ? start : n - m); i >= 0; i--)
		if (strncmp(s + i, what, (size_t)m) == 0) {
			return char_of(s, i);
		}
	return -1;
}

const char *as3_str_substr(const char *s, Number startNum, Number lenNum)
{
	int32_t n = as3_strlen(s);
	int32_t start = str_index_clamp(startNum, 0);
	int32_t len = str_index_clamp(lenNum, 0);
	if (start < 0) {
		start = (int64_t)n + (int64_t)start < 0 ? 0 : n + start;
	}
	if (start > n) {
		start = n;
	}
	if (len < 0) {
		len = 0;
	}
	return substr_bytes(s, start, (len > n - start) ? n : start + len);
}

const char *as3_str_substring(const char *s, Number startNum, Number endNum)
{
	int32_t n = as3_strlen(s);
	int32_t start = str_index_clamp(startNum, 0);
	int32_t end = str_index_clamp(endNum, 0);
	if (start < 0) { start = 0; }
	if (end < 0) { end = 0; }
	if (start > n) { start = n; }
	if (end > n) { end = n; }
	if (start > end) {
		int32_t t = start;
		start = end, end = t;
	}
	return substr_bytes(s, start, end);
}

const char *as3_str_slice(const char *s, Number startNum, Number endNum)
{
	int32_t n = as3_strlen(s);
	int32_t start = str_index_clamp(startNum, 0);
	int32_t end = str_index_clamp(endNum, 0);
	if (start < 0) { start = (int64_t)n + (int64_t)start < 0 ? 0 : n + start; }
	if (end < 0) { end = (int64_t)n + (int64_t)end < 0 ? 0 : n + end; }
	return substr_bytes(s, start, end);
}

/* Case mappings of the BMP as Flash Player makes them (its tables are Unicode 5.1's, with its own quirks:
   İ -> i, U+03A2 -> ς, Ⴀ -> ა; a character added to Unicode later stays as it is; ß stays ß):
   ranges of [start, end, kind, delta] - kind 0: c + delta, 1: (c & ~1) | 1, 2: (c + 1) & ~1,
   3: c & ~1. ASCII is the C library's. Made from the pairs of SWFRecomp-CC's
   SWFModernRuntime/src/actionmodern/unicode_case_tables.h (MIT, Copyright (c) 2024 LittleCube,
   (c) 2025-2026 PeerInfinity), which were read from Ruffle's avm1 string_methods test output; checked
   on every BMP character against those pairs, and against Ruffle's avm2 string_case test (T_StringCaseFlash).
   They were python's str.lower / str.upper of a newer Unicode before (2026-12-16). */
static const int32_t lowerCase[] = {
	192,214,0,32,216,222,0,32,256,302,1,0,304,304,
	0,-199,306,310,1,0,313,327,2,0,330,374,1,0,
	376,376,0,-121,377,381,2,0,385,385,0,210,386,388,
	1,0,390,390,0,206,391,391,0,1,393,394,0,205,
	395,395,0,1,398,398,0,79,399,399,0,202,400,400,
	0,203,401,401,0,1,403,403,0,205,404,404,0,207,
	406,406,0,211,407,407,0,209,408,408,0,1,412,412,
	0,211,413,413,0,213,415,415,0,214,416,420,1,0,
	422,422,0,218,423,423,0,1,425,425,0,218,428,428,
	0,1,430,430,0,218,431,431,0,1,433,434,0,217,
	435,437,2,0,439,439,0,219,440,440,0,1,444,444,
	0,1,452,452,0,2,453,453,0,1,455,455,0,2,
	456,456,0,1,458,458,0,2,459,475,2,0,478,494,
	1,0,497,497,0,2,498,500,1,0,502,502,0,-97,
	503,503,0,-56,504,542,1,0,546,562,1,0,902,902,
	0,38,904,906,0,37,908,908,0,64,910,911,0,63,
	913,939,0,32,984,1006,1,0,1012,1012,0,-60,1024,1039,
	0,80,1040,1071,0,32,1120,1152,1,0,1162,1214,1,0,
	1217,1219,2,0,1223,1223,0,1,1227,1227,0,1,1232,1272,
	1,0,1329,1366,0,48,4256,4293,0,48,7680,7828,1,0,
	7840,7928,1,0,7944,7951,0,-8,7960,7965,0,-8,7976,7983,
	0,-8,7992,7999,0,-8,8008,8013,0,-8,8025,8025,0,-8,
	8027,8027,0,-8,8029,8029,0,-8,8031,8031,0,-8,8040,8047,
	0,-8,8072,8079,0,-8,8088,8095,0,-8,8104,8111,0,-8,
	8120,8121,0,-8,8122,8123,0,-74,8124,8124,0,-9,8136,8139,
	0,-86,8140,8140,0,-9,8152,8153,0,-8,8154,8155,0,-100,
	8168,8169,0,-8,8170,8171,0,-112,8172,8172,0,-7,8184,8185,
	0,-128,8186,8187,0,-126,8188,8188,0,-9,8486,8486,0,-7517,
	8490,8490,0,-8383,8491,8491,0,-8262,8544,8559,0,16,9398,9423,
	0,26,65313,65338,0,32
};
static const int32_t upperCase[] = {
	224,246,0,-32,248,254,0,-32,255,255,0,121,257,303,
	3,0,305,305,0,-232,307,311,3,0,314,314,0,-1,
	316,316,0,-1,318,318,0,-1,320,320,0,-1,322,322,
	0,-1,324,324,0,-1,326,326,0,-1,328,328,0,-1,
	331,375,3,0,378,378,0,-1,380,380,0,-1,382,382,
	0,-1,383,383,0,-300,387,389,3,0,392,392,0,-1,
	396,396,0,-1,402,402,0,-1,405,405,0,97,409,409,
	0,-1,417,421,3,0,424,424,0,-1,429,429,0,-1,
	432,432,0,-1,436,436,0,-1,438,438,0,-1,441,441,
	0,-1,445,445,0,-1,447,447,0,56,453,453,0,-1,
	454,454,0,-2,456,456,0,-1,457,457,0,-2,459,459,
	0,-1,460,460,0,-2,462,462,0,-1,464,464,0,-1,
	466,466,0,-1,468,468,0,-1,470,470,0,-1,472,472,
	0,-1,474,474,0,-1,476,476,0,-1,477,477,0,-79,
	479,495,3,0,498,498,0,-1,499,499,0,-2,501,501,
	0,-1,505,543,3,0,547,563,3,0,595,595,0,-210,
	596,596,0,-206,598,599,0,-205,601,601,0,-202,603,603,
	0,-203,608,608,0,-205,611,611,0,-207,616,616,0,-209,
	617,617,0,-211,623,623,0,-211,626,626,0,-213,629,629,
	0,-214,640,640,0,-218,643,643,0,-218,648,648,0,-218,
	650,651,0,-217,658,658,0,-219,837,837,0,84,940,940,
	0,-38,941,943,0,-37,945,971,0,-32,972,972,0,-64,
	973,974,0,-63,976,976,0,-62,977,977,0,-57,981,981,
	0,-47,982,982,0,-54,985,1007,3,0,1008,1008,0,-86,
	1009,1009,0,-80,1010,1010,0,-79,1013,1013,0,-96,1072,1103,
	0,-32,1104,1119,0,-80,1121,1153,3,0,1163,1215,3,0,
	1218,1218,0,-1,1220,1220,0,-1,1224,1224,0,-1,1228,1228,
	0,-1,1233,1273,3,0,1377,1414,0,-48,7681,7829,3,0,
	7835,7835,0,-59,7841,7929,3,0,7936,7943,0,8,7952,7957,
	0,8,7968,7975,0,8,7984,7991,0,8,8000,8005,0,8,
	8017,8017,0,8,8019,8019,0,8,8021,8021,0,8,8023,8023,
	0,8,8032,8039,0,8,8048,8049,0,74,8050,8053,0,86,
	8054,8055,0,100,8056,8057,0,128,8058,8059,0,112,8060,8061,
	0,126,8064,8071,0,8,8080,8087,0,8,8096,8103,0,8,
	8112,8113,0,8,8115,8115,0,9,8126,8126,0,-7205,8131,8131,
	0,9,8144,8145,0,8,8160,8161,0,8,8165,8165,0,7,
	8179,8179,0,9,8560,8575,0,-16,9424,9449,0,-26,65345,65370,
	0,-32
};

static int32_t case_lookup(const int32_t *t, int count, int32_t c)
{
	int lo = 0, hi = count - 1;
	while (lo <= hi) {
		int mid = (lo + hi) >> 1;
		if (c < t[mid * 4]) {
			hi = mid - 1;
		} else if (c > t[mid * 4 + 1]) {
			lo = mid + 1;
		} else {
			int k = t[mid * 4 + 2];
			if (k == 1) {
				return (c & ~1) | 1;
			}
			if (k == 2) {
				return (c + 1) & ~1;
			}
			if (k == 3) {
				return c & ~1;
			}
			return c + t[mid * 4 + 3];
		}
	}
	return c;
}

/* one UTF-8 character: its code point, and how many bytes it took */
static int32_t utf8_char(const unsigned char **pp, int *n)
{
	const unsigned char *p = *pp;
	int32_t c;
	/* a sequence cut short (the string ends, or a byte that is no continuation, in text read from a file):
	   its first byte alone, so the reader never steps over the closing NUL */
	int want = p[0] < 0x80 ? 1 : p[0] < 0xE0 ? 2 : p[0] < 0xF0 ? 3 : 4;
	for (int k = 1; k < want; k++) {
		if ((p[k] & 0xC0) != 0x80) {
			*n = 1;
			*pp += 1;
			return p[0];
		}
	}
	if (p[0] < 0x80) {
		c = p[0], *n = 1;
	} else if (p[0] < 0xE0) {
		c = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F), *n = 2;
	} else if (p[0] < 0xF0) {
		c = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F), *n = 3;
	} else {
		c = (int32_t)wide_code(p), *n = 4;
	}
	*pp += *n;
	return c;
}

static int utf8_put(char *b, int32_t c)
{
	if (c == 0) { /* C0 80, as as3_fromCharCode: not the end of the C string */
		b[0] = (char)0xC0, b[1] = (char)0x80;
		return 2;
	}
	if (c < 0x80) {
		b[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		b[0] = (char)(0xC0 | (c >> 6)), b[1] = (char)(0x80 | (c & 63));
		return 2;
	}
	b[0] = (char)(0xE0 | (c >> 12)), b[1] = (char)(0x80 | ((c >> 6) & 63)), b[2] = (char)(0x80 | (c & 63));
	return 3;
}

static const char *map_case(const char *s, bool upper)
{
	if (s == NULL) {
		s = "";
	}
	bool ascii = true;
	for (const unsigned char *q = (const unsigned char *)s; *q; q++) {
		if (*q >= 0x80) {
			ascii = false;
			break;
		}
	}
	if (ascii) {
		char *p = as3_strdup(s);
		for (char *q = p; *q; q++) {
			*q = (char)(upper ? toupper((unsigned char)*q) : tolower((unsigned char)*q));
		}
		return p;
	}
	const int32_t *t = upper ? upperCase : lowerCase;
	int count = upper ? (int)(sizeof upperCase / sizeof upperCase[0] / 4) : (int)(sizeof lowerCase / sizeof lowerCase[0] / 4);
	StrBuf out = {0};
	const unsigned char *p = (const unsigned char *)s;
	while (*p) {
		const unsigned char *at = p;
		int n;
		int32_t c = utf8_char(&p, &n);
		int32_t mapped = c < 0x80 ? (upper ? toupper((int)c) : tolower((int)c)) : case_lookup(t, count, c);
		if (mapped == c) {
			sb_addn(&out, (const char *)at, (size_t)n);
		} else {
			char b[4];
			int k = utf8_put(b, mapped);
			sb_addn(&out, b, (size_t)k);
		}
	}
	return sb_done(&out);
}

const char *as3_str_toLowerCase(const char *s)
{
	return map_case(s, false);
}

const char *as3_str_toUpperCase(const char *s)
{
	return map_case(s, true);
}

void as3_box_bad_pointer(const void *p)
{
	fprintf(stderr, "as3: pointer %p does not fit in an Array item (47 bits, as3rt.h AnyBox)\n", p);
	abort();
}

const Any *List_anys(const As3List *l)
{
	List_whole(l);
	uint32_t n = l ? l->length : 0;
	Any *out = as3_alloc((n ? n : 1) * sizeof *out); /* scanned: its values keep their objects alive */
	for (uint32_t i = 0; i < n; i++)
		out[i] = LIST_AT(l, i);
	return out;
}

const uint32_t *List_c_uints(const As3List *l)
{
	List_whole(l);
	uint32_t n = l ? l->length : 0;
	uint32_t *out = as3_alloc_atomic((n ? n : 1) * sizeof *out);
	for (uint32_t i = 0; i < n; i++)
		out[i] = AS3_UINT(any_to_num(LIST_AT(l, i)));
	return out;
}

const Number *List_c_nums(const As3List *l)
{
	List_whole(l);
	uint32_t n = l ? l->length : 0;
	Number *out = as3_alloc_atomic((n ? n : 1) * sizeof *out);
	for (uint32_t i = 0; i < n; i++)
		out[i] = any_to_num(LIST_AT(l, i));
	return out;
}

/* flash.geom.Point is {Number x, y} (flash/flash.h); this file does not include flash.h (it declares
   NativeBitmap_new itself), so the two numbers are copied as such */
const struct Point *List_c_points(const As3List *l)
{
	List_whole(l);
	uint32_t n = l ? l->length : 0;
	Number *out = as3_alloc_atomic((n ? n : 1) * 2 * sizeof *out);
	for (uint32_t i = 0; i < n; i++) {
		const Number *p = any_to_obj(LIST_AT(l, i));
		out[2 * i] = p ? p[0] : 0;
		out[2 * i + 1] = p ? p[1] : 0;
	}
	return (const struct Point *)out;
}

/* The AS3 RegExp class of the program (tools/as2c/lib/RegExp.as), when it is linked. In Flash a
   String pattern of match/search is a RegExp; replace keeps a String pattern literal. NULL: the
   class is not in this program, the old C path stays. */
static const As3Class *regexp_class(void)
{
	static const As3Class *klass;
	static bool looked;
	if (!looked) {
		looked = true;
		klass = as3_class_named("RegExp");
	}
	return klass;
}

static bool is_regexp(Any v)
{
	const As3Class *k = regexp_class();
	return k != NULL && v.tag == ANY_T_OBJ && v.u.p != NULL && as3_is(v.u.p, k);
}

static bool is_function(Any v)
{
	return v.tag == ANY_T_OBJ && v.u.p != NULL && ((const As3Object *)v.u.p)->klass == &As3Closure_class;
}

/* the text a String pattern stands for (a null pattern is "null", as RegExp(null)) */
static const char *pattern_text(Any pattern)
{
	const char *s = pattern.tag == ANY_T_NULL ? "null" : any_to_str(pattern);
	return s != NULL ? s : "";
}

/* new RegExp(pattern), the constructor's own coercion (undefined: the empty pattern, null: "null");
   ANY_UNDEF when the class is not linked or makes no object */
static Any regexp_of(Any pattern)
{
	const As3Class *k = regexp_class();
	if (k == NULL) {
		return ANY_UNDEF;
	}
	Any re = as3_newv(k, 1, &pattern);
	return re.tag == ANY_T_OBJ ? re : ANY_UNDEF;
}

/* RegExp.<method>(...); ANY_UNDEF when the class is not linked */
static Any regexp_static(const char *method, int argc, Any *argv)
{
	const As3Class *k = regexp_class();
	return k != NULL ? dyn_callv(any_class(k), method, argc, argv) : ANY_UNDEF;
}

const char *as3_str_replace(const char *s, Any pattern, Any with)
{
	if (s == NULL) {
		return NULL;
	}
	if (is_regexp(pattern)) {
		/* an untyped RegExp: the engine, with $& $1 and a function replacement (RF-38/39) */
		Any args[3] = { any_str(s), pattern, with };
		Any r = regexp_static("stringReplace", 3, args);
		if (r.tag == ANY_T_STR) {
			return r.u.s;
		}
	}
	/* a null pattern or replacement is the String "null" in Flash (it was read through NULL: audit
	   AUD-035, T_AuditArgs) */
	const char *pat = pattern.tag == ANY_T_NULL ? "null" : any_to_str(pattern);
	bool fn = is_function(with);
	const char *w = fn || with.tag == ANY_T_NULL ? "null" : any_to_str(with);
	if (pat == NULL) {
		pat = "";
	}
	if (w == NULL) {
		w = "";
	}
	/* a String pattern is literal in Flash (ECMA-262 String.prototype.replace): no /.../ reading.
	   A RegExp object came in above, through the engine. */
	if (pat[0] == 0 && !fn) { /* "abc".replace("", "-") is "-abc" (it was "abc": code scan KS-34) */
		return AS3_CAT(w, s);
	}
	const char *hit = strstr(s, pat);
	if (hit == NULL) {
		return s;
	}
	StrBuf out = {0};
	const char *p = s;
	sb_addn(&out, p, (size_t)(hit - p));
	if (fn) {
		/* Flash calls the function with (match, index, whole String); its result is the text */
		Any args[3] = { any_str(pat), any_num((Number)char_of(s, (int32_t)(hit - s))), any_str(s) };
		Any r = any_callv(with, 3, args);
		const char *t = r.tag == ANY_T_NULL ? "null" : any_to_str(r);
		sb_add(&out, t != NULL ? t : "");
	} else {
		sb_add(&out, w); /* a String pattern's replacement is literal (Ruffle: no $ substitution) */
	}
	p = hit + strlen(pat);
	sb_add(&out, p);
	return sb_done(&out);
}

/* s.split(separator, limit) with an untyped separator: a RegExp is the engine's split (a RegExp variable that
   is not typed RegExp was read as its "/source/flags" text: "abbabc".split(re) was ["abbabc"]), anything else
   the String it coerces to (T_SplitRegExp) */
As3List *as3_str_split_any(const char *s, Any sep, int32_t limit)
{
	if (sep.tag == ANY_T_UNDEF) {
		return as3_str_split1(s); /* no separator: the whole String, as in the dynamic call */
	}
	if (s != NULL && is_regexp(sep)) {
		Any args[3] = { any_str(s), sep, any_num(limit < 0 ? 4294967295.0 : (Number)limit) };
		Any r = regexp_static("stringSplit", 3, args);
		if (r.tag == ANY_T_OBJ) {
			return (As3List *)r.u.p;
		}
	}
	return as3_str_split(s, any_to_str(sep), limit); /* null is "null", as in Flash */
}

As3List *as3_str_match(const char *s, Any pattern)
{
	Any args[2] = { any_str(s), pattern };
	if (is_regexp(pattern)) {
		/* an untyped RegExp: the engine itself (RF-39: it was read as "/source/flags" text) */
		Any r = regexp_static("stringMatch", 2, args);
		if (r.tag == ANY_T_OBJ) {
			return (As3List *)r.u.p;
		}
		if (r.tag != ANY_T_UNDEF) {
			return NULL;
		}
	}
	if (regexp_class() != NULL) {
		/* a String pattern is a RegExp in Flash (ECMA-262 String.prototype.match) */
		Any re = regexp_of(pattern);
		if (re.tag == ANY_T_OBJ) {
			args[1] = re;
			Any r = regexp_static("stringMatch", 2, args);
			if (r.tag == ANY_T_OBJ) {
				return (As3List *)r.u.p;
			}
			if (r.tag != ANY_T_UNDEF) {
				return NULL;
			}
		}
	}
	const char *re = pattern_text(pattern);
	size_t n = strlen(re);
	char *body = NULL;
	const char *end = n >= 2 && re[0] == '/' ? strrchr(re, '/') : NULL;
	/* "/D(\d+)/g" -> "D(\d+)"; "/a" has no closing slash: it is the pattern itself (the length
	   was computed below zero and the copy ran off the heap: audit AUD-032, T_AuditArgs) */
	if (end != NULL && end != re) {
		size_t len = (size_t)(end - re) - 1;
		body = as3_alloc_atomic(len + 1);
		memcpy(body, re + 1, len);
		body[len] = 0;
		re = body;
	}
	As3Array *found = As3String_match(s, re);
	if (found->length == 0) {
		return NULL; /* Flash: null when nothing matched, not an empty Array (RF-05) */
	}
	As3List *out = List_new();
	for (uint32_t k = 0; k < found->length; k++)
		List_push(out, any_str((const char *)found->items[k]));
	return out;
}

int32_t as3_str_search(const char *s, Any pattern)
{
	Any args[2] = { any_str(s), pattern };
	if (is_regexp(pattern)) {
		Any r = regexp_static("stringSearch", 2, args);
		if (r.tag == ANY_T_NUM) {
			return AS3_INT(r.u.n);
		}
	}
	if (regexp_class() != NULL) {
		Any re = regexp_of(pattern);
		if (re.tag == ANY_T_OBJ) {
			args[1] = re;
			Any r = regexp_static("stringSearch", 2, args);
			if (r.tag == ANY_T_NUM) {
				return AS3_INT(r.u.n);
			}
		}
	}
	return as3_str_indexOf(s, pattern_text(pattern), 0);
}

/* ---- Any ---------------------------------------------------------------------------------- */

Number any_to_num_slow(Any a)
{
	switch (a.tag) {
	case ANY_T_NUM: return a.u.n;
	case ANY_T_BOOL: return a.u.b ? 1 : 0;
	case ANY_T_STR: return as3_str_num(a.u.s);
	case ANY_T_NULL: return 0;
	case ANY_T_UNDEF: return NAN;
	case ANY_T_OBJ: /* ToNumber(ToPrimitive(object)): its valueOf (a Date: its time; {valueOf: f}), else its text read as a
		number: the text of an XML node or of an Array is often a number (T_XmlIndex). Any other object was NaN
		here, its valueOf not asked (T_ObjectValueOf) */
		if (a.u.p == NULL) {
			return 0;
		}
		return as3_obj_num(a.u.p);
	default: return NAN;
	}
}

bool any_to_bool_slow(Any a)
{
	switch (a.tag) {
	case ANY_T_NUM: return as3_truthy(a.u.n);
	case ANY_T_BOOL: return a.u.b;
	case ANY_T_STR: return a.u.s[0] != 0;
	case ANY_T_UNDEF:
	case ANY_T_NULL: return false;
	default: return true; /* every object */
	}
}

/* Number(p) of a value struct (Point, Rectangle, Matrix, ColorTransform): NaN; of a null one 0 (KS-03) */
Number as3_struct_num(const void *p)
{
	return p != NULL ? NAN : 0;
}

const char *any_to_str_slow(Any a)
{
	switch (a.tag) {
	case ANY_T_NUM: return as3_num_str(a.u.n);
	case ANY_T_BOOL: return as3_bool_str(a.u.b);
	case ANY_T_STR: return a.u.s;
	case ANY_T_OBJ: return as3_obj_str(a.u.p);
	case ANY_T_CLASS: return AS3_CAT("[class ", ((const As3Class *)a.u.p)->name, "]");
	case ANY_T_POINT: return AS3_CAT("(x=", as3_num_str(((Number *)a.u.p)[0]), ", y=", as3_num_str(((Number *)a.u.p)[1]), ")");
	case ANY_T_RECT: { /* {x, y, width, height}: Flash's Rectangle.toString (code scan KS-03) */
		const Number *r = a.u.p;
		return AS3_CAT("(x=", as3_num_str(r[0]), ", y=", as3_num_str(r[1]), ", w=", as3_num_str(r[2]), ", h=", as3_num_str(r[3]), ")");
	}
	case ANY_T_MATRIX: case ANY_T_COLOR: {
		Any text;
		return As3_geomCall(a, "toString", 0, NULL, &text) ? text.u.s : "[object]";
	}
	case ANY_T_RAW: return "[object]";
	case ANY_T_NULL: return NULL; /* String(null) is "null", but a null String variable stays null */
	default: return "undefined";
	}
}

bool is_xml(Any v)
{
	return v.tag == ANY_T_OBJ && v.u.p != NULL && ((const As3Object *)v.u.p)->klass == &As3Xml_class;
}

/* an XMLList: here a list whose first item is an XML (an empty list stays an Array) */
static bool is_xml_list(Any v)
{
	if (v.tag != ANY_T_OBJ || v.u.p == NULL || !as3_is_list_class(((const As3Object *)v.u.p)->klass)) {
		return false;
	}
	const As3List *l = v.u.p;
	return l->length > 0 && is_xml(LIST_AT(l, 0));
}

/* E4X [[Equals]] of two nodes (ECMA-357 9.1.1.9, Ruffle avm2/e4x.rs E4XNode::equals): the same name, the same
   attributes in any order, the same text and the same children in order. ADAPTATION: no namespaces (XML_AUDIT
   X-02). An element with text alone and one holding it as its one text node (X-03) are the same: their text is. */
static bool xml_node_eq(const As3Xml *x, const As3Xml *y)
{
	if (x == y) {
		return true;
	}
	if (x->kind != y->kind || strcmp(x->name ? x->name : "", y->name ? y->name : "") != 0 || x->attrCount != y->attrCount ||
		strcmp(x->text ? x->text : "", y->text ? y->text : "") != 0) {
		return false;
	}
	if (x->childList->length != y->childList->length) {
		const As3List *one = x->childList->length == 1 ? x->childList : y->childList;
		uint32_t other = x->childList->length == 1 ? y->childList->length : x->childList->length;
		return other == 0 && one->length == 1 && is_xml(LIST_AT(one, 0)) && ((const As3Xml *)LIST_AT(one, 0).u.p)->kind == XML_TEXT;
	}
	for (uint32_t i = 0; i < x->attrCount; i++) {
		bool found = false;
		for (uint32_t j = 0; j < y->attrCount && !found; j++) {
			found = strcmp(x->attrNames[i], y->attrNames[j]) == 0 && strcmp(x->attrValues[i], y->attrValues[j]) == 0;
		}
		if (!found) {
			return false;
		}
	}
	for (uint32_t i = 0; i < x->childList->length; i++) {
		Any a = LIST_AT(x->childList, i), b = LIST_AT(y->childList, i);
		if (!is_xml(a) || !is_xml(b) || !xml_node_eq(a.u.p, b.u.p)) {
			return false;
		}
	}
	return true;
}

/* E4X equality (ECMA-357 11.5.1) when a side is XML or an XMLList: 1 / 0, or -1 when neither is.
   An XMLList: each item against the other list's, or its one item against the other value. Two XML: their
   text when one is an attribute and the other has simple content (11.5.1 3.a.i), else [[Equals]]
   (xml_node_eq: <p>5</p> == <q>5</q> was true, XML_AUDIT X-04). XML and any other value: ToString of
   both. The number path compared numbers and true / false as numbers: <hasWeaponOne>true</hasWeaponOne>
   == true was false, and Snailiad read every flag of its save as false (a picked-up weapon was gone after
   a restart, 2026-12-02, T_XmlEqualsBool) */
static int e4x_eq(Any a, Any b)
{
	bool la = is_xml_list(a), lb = is_xml_list(b);
	if (la || lb) {
		const As3List *l = la ? a.u.p : b.u.p;
		Any other = la ? b : a;
		if (la && lb) {
			const As3List *m = b.u.p;
			if (l->length != m->length) {
				return 0;
			}
			for (uint32_t i = 0; i < l->length; i++)
				if (!any_eq(LIST_AT(l, i), LIST_AT(m, i))) {
					return 0;
				}
			return 1;
		}
		return l->length == 1 ? any_eq(LIST_AT(l, 0), other) : 0;
	}
	bool xa = is_xml(a), xb = is_xml(b);
	if (!xa && !xb) {
		return -1;
	}
	if (xa && xb) {
		const As3Xml *x = a.u.p, *y = b.u.p;
		if (x == y) {
			return 1;
		}
		bool sx = x->childList->length == 0, sy = y->childList->length == 0;
		if ((x->attribute && sy) || (y->attribute && sx)) {
			return strcmp(x->text ? x->text : "", y->text ? y->text : "") == 0;
		}
		return xml_node_eq(x, y);
	}
	Any other = xa ? b : a;
	const char *sx = Xml_toString(xa ? a.u.p : b.u.p), *so = any_to_str(other);
	return sx != NULL && so != NULL && strcmp(sx, so) == 0;
}

bool any_eq_slow(Any a, Any b)
{
	if (a.tag <= ANY_T_NULL || b.tag <= ANY_T_NULL) {
		return a.tag <= ANY_T_NULL && b.tag <= ANY_T_NULL;
	}
	if (a.tag == ANY_T_STR && b.tag == ANY_T_STR) {
		return strcmp(a.u.s, b.u.s) == 0;
	}
	if (as3_dict_to_primitive != NULL && (a.tag == ANY_T_OBJ) != (b.tag == ANY_T_OBJ)) {
		/* an AVM1 object against a primitive: the object's ToPrimitive (ECMA-262 11.9.3, 20 and 21) */
		Any pa = a.tag == ANY_T_OBJ ? dict_primitive(a.u.p, AS3_HINT_NONE) : a;
		Any pb = b.tag == ANY_T_OBJ ? dict_primitive(b.u.p, AS3_HINT_NONE) : b;
		if (pa.tag != ANY_T_OBJ && pb.tag != ANY_T_OBJ) {
			return any_eq(pa, pb);
		}
	}
	if (a.tag >= ANY_T_OBJ || b.tag >= ANY_T_OBJ) {
		int x = e4x_eq(a, b);
		if (x >= 0) {
			return x == 1;
		}
		/* an Array and a number or Boolean: AS3's ToPrimitive, its text read as a number ([5] == 5, [] == 0) */
		{
			Any o = a.tag >= ANY_T_OBJ ? a : b, v = a.tag >= ANY_T_OBJ ? b : a;
			if ((v.tag == ANY_T_NUM || v.tag == ANY_T_BOOL) && o.tag == ANY_T_OBJ && o.u.p != NULL &&
				as3_is_list_class(((As3Object *)o.u.p)->klass)) {
				const char *so = any_to_str(o);
				return so != NULL && as3_str_num(so) == any_to_num(v);
			}
		}
		/* an XML attribute list compares as its text; everything else by identity */
		if (a.tag == ANY_T_STR || b.tag == ANY_T_STR) {
			const char *sa = any_to_str(a), *sb = any_to_str(b);
			return sa && sb && strcmp(sa, sb) == 0;
		}
		if (a.tag == ANY_T_OBJ && b.tag == ANY_T_OBJ && a.u.p != b.u.p && ((As3Object *)a.u.p)->klass == &As3Closure_class &&
			((As3Object *)b.u.p)->klass == &As3Closure_class) {
			const As3Closure *x = a.u.p, *y = b.u.p;
			return x->length == -1 && y->length == -1 && x->self == y->self && x->fn == y->fn;
		}
		return a.tag >= ANY_T_OBJ && b.tag >= ANY_T_OBJ && a.u.p == b.u.p;
	}
	return any_to_num(a) == any_to_num(b); /* Number, Boolean and numeric Strings */
}

/* AS3 ===: no conversion. Different types are never equal (null !== undefined, "1" !== 1); numbers
   by value (NaN !== NaN), strings by text, objects by identity (a bound method by object + function). */
bool any_strict_eq(Any a, Any b)
{
	if (a.tag >= ANY_T_OBJ && b.tag >= ANY_T_OBJ) {
		if (a.u.p != b.u.p && a.tag == ANY_T_OBJ && b.tag == ANY_T_OBJ && ((As3Object *)a.u.p)->klass == &As3Closure_class &&
			((As3Object *)b.u.p)->klass == &As3Closure_class) {
			const As3Closure *x = a.u.p, *y = b.u.p;
			return x->length == -1 && y->length == -1 && x->self == y->self && x->fn == y->fn;
		}
		return a.u.p == b.u.p;
	}
	if (a.tag != b.tag) {
		return false;
	}
	switch (a.tag) {
	case ANY_T_BOOL: return a.u.b == b.u.b;
	case ANY_T_NUM: return a.u.n == b.u.n;
	case ANY_T_STR: return strcmp(a.u.s, b.u.s) == 0;
	default: return true; /* undefined, null */
	}
}

const char *any_String(Any a)
{
	if (a.tag == ANY_T_UNDEF) {
		return "undefined";
	}
	const char *s = any_to_str(a);
	return s ? s : "null";
}

Any any_add_slow(Any a, Any b)
{
	if (a.tag == ANY_T_OBJ && b.tag == ANY_T_OBJ && a.u.p != NULL && b.u.p != NULL &&
		((const As3Object *)a.u.p)->klass == &As3Xml_class && ((const As3Object *)b.u.p)->klass == &As3Xml_class) {
		return as3_xml_add(a, b); /* two untyped XML values: an XMLList of both (E4X), not their text */
	}
	if (as3_dict_to_primitive != NULL) { /* an AVM1 object: ToPrimitive with no hint, its valueOf first */
		if (a.tag == ANY_T_OBJ) {
			a = dict_primitive(a.u.p, AS3_HINT_NONE);
		}
		if (b.tag == ANY_T_OBJ) {
			b = dict_primitive(b.u.p, AS3_HINT_NONE);
		}
		if (a.tag == ANY_T_NUM && b.tag == ANY_T_NUM) {
			return any_num(a.u.n + b.u.n);
		}
	}
	if (a.tag == ANY_T_STR || b.tag == ANY_T_STR || a.tag == ANY_T_OBJ || b.tag == ANY_T_OBJ) {
		const char *sa = any_to_str(a), *sb = any_to_str(b);
		return any_str(AS3_CAT(sa ? sa : "null", sb ? sb : "null"));
	}
	return any_num(any_to_num(a) + any_to_num(b));
}

/* s + b with s a String and b untyped (as2c emit.py cat_parts): a text when s is one; a null s is no string,
   so the add is AVM2's on (null, b): a number addition unless b is a string or an object. Flixel 1.x's
   arrayToCSV (`var csv:String = null; csv += Data[0]`) made "null26" of Robot Wants Kitty's first tile,
   which parsed as 0: the title's top-left tile was missing (2026-11-27, T_StrNullAny) */
const char *as3_str_add_any(const char *s, Any b)
{
	if (s != NULL) {
		return AS3_CAT(s, any_to_str(b));
	}
	return any_to_str(any_add(ANY_NULL, b));
}

/* a + s, the same the other way round */
const char *as3_any_add_str(Any a, const char *s)
{
	if (s != NULL) {
		return AS3_CAT(any_to_str(a), s);
	}
	return any_to_str(any_add(a, ANY_NULL));
}

const char *any_typeof(Any a)
{
	switch (a.tag) {
	case ANY_T_NUM: return "number";
	case ANY_T_BOOL: return "boolean";
	case ANY_T_STR: return "string";
	case ANY_T_UNDEF: return "undefined";
	case ANY_T_OBJ:
		if (((As3Object *)a.u.p)->klass == &As3Closure_class) { return "function"; }
		if (((As3Object *)a.u.p)->klass == &As3Xml_class) { return "xml"; }
		return "object";
	default: return "object";
	}
}

const char *any_superclassName(Any a)
{
	const As3Class *k = a.tag == ANY_T_CLASS ? a.u.p : a.tag == ANY_T_OBJ ? ((As3Object *)a.u.p)->klass : NULL;
	if (k == NULL) {
		return a.tag <= ANY_T_NULL ? NULL : "Object";
	}
	if (k == &As3Dict_class) {
		return NULL;
	}
	return k->super != NULL ? class_full_name(k->super) : "Object";
}

/* getQualifiedClassName: "package::Class", the class alone in the empty package. It was the class alone for every class whose
   name no other package had, and Demons vs Fairyland takes what follows "::" (T_QualifiedName, 2026-12-23) */
const char *any_qualifiedClassName(Any a)
{
	switch (a.tag) {
	case ANY_T_OBJ: return ((As3Object *)a.u.p)->klass ? class_full_name(((As3Object *)a.u.p)->klass) : "Object";
	case ANY_T_CLASS: return class_full_name(a.u.p);
	case ANY_T_POINT: return "flash.geom::Point";
	case ANY_T_RECT: return "flash.geom::Rectangle";
	case ANY_T_MATRIX: return "flash.geom::Matrix";
	case ANY_T_COLOR: return "flash.geom::ColorTransform";
	default: return any_className(a);
	}
}

const char *any_className(Any a)
{
	switch (a.tag) {
	/* Flash keeps a whole number in an int only in its 29 bits (-2^28 .. 2^28 - 1, Ruffle's int_edge_cases test);
	   any other Number, -0, NaN and the infinities are "Number" (Infinity was "int": T_ClassNameNumber) */
	case ANY_T_NUM: return a.u.n == as3_floor(a.u.n) && a.u.n >= -268435456.0 && a.u.n <= 268435455.0 && !(a.u.n == 0 && signbit(a.u.n)) ? "int" : "Number";
	case ANY_T_BOOL: return "Boolean";
	case ANY_T_STR: return "String";
	case ANY_T_OBJ: return ((As3Object *)a.u.p)->klass ? ((As3Object *)a.u.p)->klass->name : "Object";
	case ANY_T_CLASS: return ((const As3Class *)a.u.p)->name;
	case ANY_T_POINT: return "Point";
	case ANY_T_RECT: return "Rectangle";
	case ANY_T_MATRIX: return "Matrix";
	case ANY_T_COLOR: return "ColorTransform";
	case ANY_T_RAW: return "Object";
	/* Flash names undefined's type "void" (getQualifiedClassName() and getQualifiedClassName(undefined));
	   it was "null" */
	case ANY_T_UNDEF: return "void";
	default: return "null";
	}
}

/* ---- Array ---------------------------------------------------------------------------------- */

/* room for n items; exact: a new list of a known size gets just that (a literal [x] took room for 4:
   Snailiad's mini map makes 137 000 of one item, 3 MB on the 3DS, 2026-11-22). A list that grows by
   push starts at 4 and doubles. */
/* A new list of at most LIST_INSIDE_MAX items, its size known (a literal [x], new Array(3)), is ONE block:
   the items right after the list (list_new_with). Snailiad's mini map has 137 000 one-item lists
   ([i], the frames of an animation): their items were 137 000 more blocks for every collection to mark
   (a 433 ms pause every 3 s on the 3DS, 2026-11-22). The block is scanned word by word as an object is;
   the collector reads a boxed pointer there too (as3gc.c scan). When it grows, the items move to a block
   of their own as for any list. */
#define LIST_INSIDE_MAX 4u
#define LIST_INSIDE_AT ((sizeof(As3List) + 7u) & ~(size_t)7u) /* an AnyBox is 8 bytes: 8-aligned */
static bool list_items_inside(const As3List *l)
{
	return (const char *)l->items == (const char *)l + LIST_INSIDE_AT;
}

As3List *list_new_with(uint32_t n)
{
	if (n == 0 || n > LIST_INSIDE_MAX) {
		return List_new();
	}
	As3List *l = LIST_ALLOC(LIST_INSIDE_AT + n * sizeof(AnyBox));
	l->klass = &As3List_class;
	l->items = (AnyBox *)((char *)l + LIST_INSIDE_AT);
	l->capacity = n;
	return l;
}

void list_reserve_to(As3List *l, uint32_t n, bool exact)
{
	if (n <= l->capacity) {
		return;
	}
	uint32_t cap = l->capacity ? l->capacity : (exact ? n : 4);
	while (cap < n) {
		uint32_t step = cap >= 4096u ? cap >> 2 : (cap >= 512u ? cap >> 1 : cap);
		cap = cap > UINT32_MAX - step ? n : cap + step; /* no wrap to 0 (an endless loop: code scan KS-04) */
	}
	/* a list owns its items alone, and every function here reads l->items again after this: a large
	   block grows in place (as3_gc_grow), without the holes that made Snailiad's map not fit (3DS) */
	size_t each = l->compact == 1 ? sizeof(int16_t) :
		(l->compact == 2 ? sizeof(double) :
		((l->compact == 3 || l->compact == 4 || l->compact == 5) ? sizeof(uint32_t) : sizeof(AnyBox))); /* compact: 1=int16, 2=double, 3=int32, 4=uint32, 5=float32 */
	size_t bytes = 0;
	if (!as3_size_mul(cap, each, &bytes)) {
		as3_gc_no_room(cap); /* 32-bit: the size wraps (a huge index set at once): no small block and a big write */
	}
	void *items;
	void *oldItems = NULL;
	if (l->items != NULL && !list_items_inside(l) && bytes >= 64u * 1024u) {
		items = as3_gc_grow(l->items, bytes);
	} else {
		items = l->compact ? SHORTS_ALLOC(bytes) : ITEMS_ALLOC(bytes);
		if (l->length) {
			memcpy(items, l->items, l->length * each);
		}
		if (l->items != NULL && !list_items_inside(l) && l->capacity * each >= 16u * 1024u) {
			oldItems = l->items;
		}
	}
	AS3_STORE_WB(AnyBox *, l->items, items);
	l->capacity = cap;
	if (oldItems != NULL) {
		as3_gc_drop(oldItems);
	}
}

/* as3rt.h As3List.compact: the short whole numbers become AnyBox items (the list keeps its capacity) */
void list_widen(As3List *l)
{
	if (!l->compact) {
		return;
	}
	uint32_t cap = l->capacity ? l->capacity : 1;
	if (l->length >= 1024u && cap > l->length + 16u) {
		cap = l->length + 1u; /* the item a push is about to write (List_push_slow) has its place */
	}
	size_t bytes = 0;
	if (!as3_size_mul(cap, sizeof(AnyBox), &bytes)) {
		as3_gc_no_room(cap);
	}
	AnyBox *items = ITEMS_ALLOC(bytes); /* zeroed: undefined */
	const int16_t *s = (const int16_t *)(const void *)l->items;
	const double *d = (const double *)(const void *)l->items;
	if (l->compact == 2) {
		for (uint32_t i = 0; i < l->length; i++)
			items[i] = any_box(any_num(d[i]));
	} else if (l->compact == 3) {
		const int32_t *iv = (const int32_t *)(const void *)l->items;
		for (uint32_t i = 0; i < l->length; i++)
			items[i] = any_box(any_num((Number)iv[i]));
	} else if (l->compact == 4) {
		const uint32_t *uv = (const uint32_t *)(const void *)l->items;
		for (uint32_t i = 0; i < l->length; i++)
			items[i] = any_box(any_num((Number)uv[i]));
	} else if (l->compact == 5) {
		const float *fv = (const float *)(const void *)l->items;
		for (uint32_t i = 0; i < l->length; i++)
			items[i] = any_box(any_num((Number)fv[i]));
	} else {
		for (uint32_t i = 0; i < l->length; i++)
			if (s[i] != LIST_SHORT_UNDEF) {
				items[i] = any_box(any_num((Number)s[i]));
			}
	}
	void *oldItems = (!list_items_inside(l) && l->items != NULL) ? l->items : NULL;
	AS3_STORE_WB(AnyBox *, l->items, items);
	l->capacity = cap;
	l->compact = 0;
	if (oldItems != NULL) {
		as3_gc_drop(oldItems);
	}
}

/* Promote an exact-float32 numeric Vector (compact == 5) to full IEEE-754 double (compact == 2). */
void list_widen_num(As3List *l)
{
	if (l->compact != 5) {
		return;
	}
	uint32_t cap = l->capacity ? l->capacity : 1;
	if (l->length >= 1024u && cap > l->length + 16u) {
		cap = l->length + 1u; /* the item a push is about to write (List_push_slow) has its place */
	}
	size_t bytes = 0;
	if (!as3_size_mul(cap, sizeof(double), &bytes)) {
		as3_gc_no_room(cap);
	}
	double *items = (double *)SHORTS_ALLOC(bytes);
	const float *fv = (const float *)(const void *)l->items;
	for (uint32_t i = 0; i < l->length; i++) {
		items[i] = (double)fv[i];
	}
	void *oldItems = (!list_items_inside(l) && l->items != NULL) ? l->items : NULL;
	AS3_STORE_WB(AnyBox *, l->items, items);
	l->capacity = cap;
	l->compact = 2;
	if (oldItems != NULL) {
		as3_gc_drop(oldItems);
	}
}

static void list_reserve(As3List *l, uint32_t n)
{
	list_reserve_to(l, n, false);
}

/* ---- Vector: bounds and fixed length (As3List.vector) ---- */
static void vector_index_error(int32_t i, uint32_t length)
{
	char m[96];
	snprintf(m, sizeof m, "Error #1125: The index %ld is out of range %lu.", (long)i, (unsigned long)length);
	as3_throw(as3_make_error("RangeError", as3_strdup(m), 1125));
}

static void vector_fixed_error(const As3List *l)
{
	if (l != NULL && l->vector == 2) {
		as3_throw(as3_make_error("RangeError", "Error #1126: Cannot change the length of a fixed Vector.", 1126));
	}
}

static As3Dict *dyn_props(void *object, const As3Class *klass, bool create);

#include "list_far.h"

/* an Array index too far to be a place in items: LIST_LENGTH_MAX .. 2^32-2 (As3List.far) */
static bool list_far_index(Number n)
{
	return n >= (Number)LIST_LENGTH_MAX && n <= 4294967294.0 && n == as3_floor(n);
}

/* an Array's item kept by name: a far place, or a number that is no index (a[-1], a[1.5]): Flash's names */
static Any list_named_get(const As3List *l, Number n)
{
	As3Dict *props = dyn_props((void *)l, l->klass, false);
	return props != NULL ? Dict_gets(props, any_to_str(any_num(n))) : ANY_UNDEF;
}

static Any list_named_set(As3List *l, Number n, Any v)
{
	Dict_sets(dyn_props(l, l->klass, true), any_to_str(any_num(n)), v);
	if (list_far_index(n) && n + 1 > (Number)List_length(l)) {
		list_far_of(l)->length = (uint32_t)(n + 1);
	}
	return v;
}

Any List_getMiss(const As3List *l, int32_t i)
{
	if (l != NULL && l->vector) {
		vector_index_error(i, l->length);
	}
	if (l != NULL && (i < 0 || (uint32_t)i >= LIST_LENGTH_MAX)) {
		return list_named_get(l, i);
	}
	const AnyBox *at = l != NULL ? list_far_box(l, (uint32_t)i) : NULL;
	return at != NULL ? any_unbox(*at) : ANY_UNDEF;
}

Any List_getNMiss(As3List *l, Number n)
{
	if (l == NULL || l->vector) {
		return List_get(l, AS3_INT(n));
	}
	return list_named_get(l, n);
}

Any List_setNMiss(As3List *l, Number n, Any v)
{
	if (l == NULL || l->vector) {
		return List_set(l, AS3_INT(n), v);
	}
	return list_named_set(l, n, v);
}

As3List *Vector_make(As3List *l, bool fixed)
{
	l->vector = fixed ? 2 : 1;
	return l;
}

bool Vector_get_fixed(const As3List *l)
{
	return l != NULL && l->vector == 2;
}

void Vector_set_fixed(As3List *l, bool fixed)
{
	if (l != NULL) {
		l->vector = fixed ? 2 : 1;
	}
}

bool as3_is_vector(Any v)
{
	As3List *l;
	if (v.tag != ANY_T_OBJ || v.u.p == NULL) {
		return false;
	}
	l = (As3List *)v.u.p;
	return as3_is(l, &As3List_class) && l->vector != 0;
}

As3List *as3_as_vector(Any v)
{
	return as3_is_vector(v) ? (As3List *)v.u.p : NULL;
}

/* the items from `from` up to `to` are past the list's end now: emptied, as the collector scans the
   whole block (AS3_GC_ANYS), and what they pointed to stayed alive in a list that looked empty (pop,
   shift, splice, length = 0; audit LSCAN-07, 2026-11-25). Short whole numbers hold no pointers. */
static void list_clear_tail(As3List *l, uint32_t from, uint32_t to)
{
	if (l == NULL || l->compact || l->items == NULL) {
		return;
	}
	if (to > l->capacity) {
		to = l->capacity;
	}
	for (uint32_t i = from; i < to; i++)
		list_put_hole(l, i);
}

static void list_sync(As3List *l);

/* the far places (As3List.far) at n or past it go: their names are taken out of the Array's properties */
static void list_drop_far(As3List *l, uint32_t n)
{
	As3Dict *props = dyn_props(l, l->klass, false);
	for (uint32_t i = 0; props != NULL && i < props->length; i++) {
		const char *key = props->keys[i]; /* NULL: a deleted key's hole (Dict_delete keeps the others in place) */
		Number at = key != NULL ? as3_str_num(key) : NAN;
		if (list_far_index(at) && at >= (Number)n && as3_streq(any_to_str(any_num(at)), key)) {
			Dict_delete(props, key);
		}
	}
	l->far = NULL;
}

uint32_t List_setLength(As3List *l, uint32_t n, Any fill)
{
	if (l == NULL) { /* `a.length = n` on a null Array: TypeError #1009, as in Flash (it crashed; audit M3) */
		as3_null_error();
		return 0;
	}
	if (n != l->length) {
		vector_fixed_error(l);
	}
	if (l->far != NULL && l->far->count > 0) {
		if (n == List_length(l)) {
			return n;
		}
		if (n <= l->far->low) {
			list_far_end(l); /* all of them go */
		} else {
			List_whole(l);
		}
	}
	if ((l->far != NULL && l->far->length > n) || (n > LIST_LENGTH_MAX && !l->vector)) {
		/* an Array's far places (As3List.far): a shorter length drops those at or past it; a length past
		   the largest list leaves the items as they are, as Flash's sparse Array */
		list_drop_far(l, n);
		if (n > LIST_LENGTH_MAX) {
			list_far_of(l)->length = n;
			return n;
		}
	}
	if (n > LIST_LENGTH_MAX) {
		/* ADAPTATION: Flash Player keeps a sparse Array of any uint length; ours are dense, so a length
		   past the largest list is RangeError #1005, as new Array(-1). It was an endless loop: the capacity
		   doubled until the uint wrapped to 0 (code scan KS-04, T_ScanLength) */
		char m[96];
		snprintf(m, sizeof m, "Error #1005: Array index is not a positive integer (%u).", (unsigned)n);
		as3_throw(as3_make_error("RangeError", as3_strdup(m), 1005));
	}
	if (n > l->length) {
		if (fill.tag == ANY_T_UNDEF && l->compact >= 2) {
			list_widen(l);
		}
		list_reserve(l, n);
		for (uint32_t i = l->length; i < n; i++) {
			if (fill.tag == ANY_T_UNDEF) {
				list_put_hole(l, i); /* `a.length = 10`: holes, not items set to undefined */
			} else {
				LIST_PUT(l, i, fill);
			}
		}
	} else {
		list_clear_tail(l, n, l->length);
	}
	l->length = n;
	list_sync(l); /* a view of an engine array: `group.members.length = 0` empties the group (code scan KS-37) */
	return n;
}

As3List *List_new(void)
{
	As3List *l = LIST_ALLOC(sizeof *l);
	l->klass = &As3List_class;
	return l;
}

As3List *List_newNums(void)
{
	As3List *l = LIST_ALLOC(sizeof *l);
	l->klass = &As3List_class;
	l->compact = 5; /* start as exact float32; widens to double (2) on first non-exact Number */
	return l;
}

As3List *List_newInts(void)
{
	As3List *l = LIST_ALLOC(sizeof *l);
	l->klass = &As3List_class;
	l->compact = 3;
	return l;
}

As3List *List_newUints(void)
{
	As3List *l = LIST_ALLOC(sizeof *l);
	l->klass = &As3List_class;
	l->compact = 4;
	return l;
}

As3List *List_sized(int32_t length)
{
	As3List *l = list_new_with(length > 0 ? (uint32_t)length : 0);
	if (length > 0) {
		list_reserve_to(l, (uint32_t)length, true);
		l->length = (uint32_t)length; /* as3_alloc zeroes: every item is undefined */
	}
	return l;
}

As3List *List_filled(int32_t length, Any value)
{
	if (length > 0 && value.tag == ANY_T_NUM) {
		As3List *l = list_new_with((uint32_t)length);
		float fv;
		if (list_f32_of(value.u.n, &fv)) {
			l->compact = 5; /* exact float32: halves Vector.<Number> RAM until a non-exact double is written */
			list_reserve_to(l, (uint32_t)length, true);
			float *f = (float *)(void *)l->items;
			if (fv == 0.0f && !signbit(fv)) {
				memset(f, 0, (size_t)length * sizeof(float));
			} else {
				for (int32_t i = 0; i < length; i++) {
					f[i] = fv;
				}
			}
			l->length = (uint32_t)length;
			return l;
		}
		l->compact = 2; /* atomic unboxed double items: no GC scan, direct VFP load/store */
		list_reserve_to(l, (uint32_t)length, true);
		double *d = (double *)(void *)l->items;
		double v = value.u.n;
		if (v == 0.0) {
			memset(d, 0, (size_t)length * sizeof(double));
		} else {
			for (int32_t i = 0; i < length; i++)
				d[i] = v;
		}
		l->length = (uint32_t)length;
		return l;
	}
	As3List *l = List_sized(length);
	for (uint32_t i = 0; i < l->length; i++)
		LIST_PUT(l, i, value);
	return l;
}

As3List *List_filledInts(int32_t length, Any value)
{
	if (length > 0 && value.tag == ANY_T_NUM) {
		As3List *l = list_new_with((uint32_t)length);
		l->compact = 3; /* atomic unboxed int32_t items: half the memory of doubles */
		list_reserve_to(l, (uint32_t)length, true);
		int32_t *iv = (int32_t *)(void *)l->items;
		int32_t v = AS3_INT(value.u.n);
		if (v == 0) {
			memset(iv, 0, (size_t)length * sizeof(int32_t));
		} else {
			for (int32_t i = 0; i < length; i++) {
				iv[i] = v;
			}
		}
		l->length = (uint32_t)length;
		return l;
	}
	if (length <= 0) {
		return List_newInts();
	}
	return List_filled(length, value);
}

As3List *List_filledUints(int32_t length, Any value)
{
	if (length > 0 && value.tag == ANY_T_NUM) {
		As3List *l = list_new_with((uint32_t)length);
		l->compact = 4; /* atomic unboxed uint32_t items: half the memory of doubles */
		list_reserve_to(l, (uint32_t)length, true);
		uint32_t *uv = (uint32_t *)(void *)l->items;
		uint32_t v = (uint32_t)AS3_INT(value.u.n);
		if (v == 0u) {
			memset(uv, 0, (size_t)length * sizeof(uint32_t));
		} else {
			for (int32_t i = 0; i < length; i++) {
				uv[i] = v;
			}
		}
		l->length = (uint32_t)length;
		return l;
	}
	if (length <= 0) {
		return List_newUints();
	}
	return List_filled(length, value);
}

/* new Array(n): n must be a whole number 0 .. 2^32 - 1, else RangeError #1005 (-1 gave an empty
   Array and 1.5 one item: audit LSCAN-12, 2026-11-25) */
As3List *List_newLength(Number n)
{
	if (!(n >= 0 && n <= 4294967295.0 && n == as3_floor(n))) {
		char m[96];
		snprintf(m, sizeof m, "Error #1005: Array index is not a positive integer (%s).", any_to_str(any_num(n)));
		as3_throw(as3_make_error("RangeError", as3_strdup(m), 1005));
	}
	if (n > (Number)LIST_LENGTH_MAX) {
		char m[96];
		snprintf(m, sizeof m, "Error #1005: Array length is too large (%u).", (unsigned)n);
		as3_throw(as3_make_error("RangeError", as3_strdup(m), 1005));
	}
	return List_sized((int32_t)n);
}

As3List *List_new1(Any arg)
{
	if (arg.tag == ANY_T_NUM) {
		return List_newLength(arg.u.n);
	}
	return List_of(1, &arg);
}

As3List *List_ofNums(const Number *items, uint32_t count)
{
	As3List *l = list_new_with(count);
	if (count > 0) {
		l->compact = 2;
		list_reserve_to(l, count, true);
		memcpy(l->items, items, (size_t)count * sizeof(double));
		l->length = count;
	}
	return l;
}

As3List *List_ofStrs(const char *const *items, uint32_t count)
{
	As3List *l = List_sized((int32_t)count);
	for (uint32_t i = 0; i < count; i++)
		LIST_PUT(l, i, any_str(items[i]));
	return l;
}

As3List *List_of(uint32_t count, const Any *items)
{
	As3List *l = list_new_with(count);
	list_reserve_to(l, count, true);
	for (uint32_t i = 0; i < count; i++)
		LIST_PUT(l, i, items[i]);
	l->length = count;
	return l;
}

/* a list made by List_fromArray: copy its items back into the engine array */
static void list_sync(As3List *l)
{
	if (l == NULL || l->source == NULL) {
		return;
	}
	As3Array *a = (As3Array *)l->source;
	As3Array_set_length(a, l->length);
	for (uint32_t i = 0; i < l->length; i++)
		AS3_STORE_WB(void *, a->items[i], any_to_obj(LIST_AT(l, i)));
}

Number List_getNumSlow(const As3List *l, int32_t i)
{
	if (l != NULL && (uint32_t)i < l->length) {
		if (l->compact == 3) {
			return (Number)((const int32_t *)(const void *)l->items)[i];
		}
		if (l->compact == 4) {
			return (Number)((const uint32_t *)(const void *)l->items)[i];
		}
		if (l->compact == 5) {
			return (Number)((const float *)(const void *)l->items)[i];
		}
		if (!l->compact) {
			uint64_t v = l->items[i].v;
			if (v >> 51) {
				uint64_t bits = v ^ ANYBOX_FLIP;
				Number n;
				memcpy(&n, &bits, sizeof bits);
				return n;
			}
		}
	}
	return any_to_num(List_get(l, i));
}

Number List_setNumSlow(As3List *l, int32_t i, Number n)
{
	if (l != NULL && (uint32_t)i < l->length && l->source == NULL) {
		if (l->compact == 5) {
			float f;
			if (list_f32_of(n, &f)) {
				((float *)(void *)l->items)[i] = f;
				return n;
			}
			list_widen_num(l);
			((double *)(void *)l->items)[i] = n;
			return n;
		}
		if (!l->compact) {
			uint64_t bits;
			if (n != n) {
				bits = 0x7FF8000000000000ull;
			} else {
				memcpy(&bits, &n, sizeof bits);
			}
			l->items[i].v = bits ^ ANYBOX_FLIP;
			return n;
		}
	}
	return any_to_num(List_setSlow(l, i, any_num(n)));
}

Any List_setSlow(As3List *l, int32_t i, Any v)
{
	/* a Vector grows only at its end, a fixed one not at all: index errors (#1125) */
	if (l != NULL && l->vector && (i < 0 || (uint32_t)i > l->length || (l->vector == 2 && (uint32_t)i == l->length))) {
		vector_index_error(i, l->length);
	}
	if (l != NULL && (i < 0 || (uint32_t)i >= LIST_LENGTH_MAX)) {
		/* a[-1] = v: the name "-1", as in Flash (it was dropped); a far place by its name, not as billions of
		   empty places (As3List.far) */
		return list_named_set(l, i, v);
	}
	if (l == NULL) {
		return v;
	}
	if (list_far_place(l, (uint32_t)i)) {
		list_far_put(l, (uint32_t)i, v);
		return v;
	}
	int16_t s;
	/* an empty list without items, given a short whole number: short items (as3rt.h As3List.compact) */
	if (l->items == NULL && l->length == 0 && !l->vector && l->source == NULL && v.tag == ANY_T_NUM && list_short_of(v, &s)) {
		l->compact = 1;
	}
	if ((uint32_t)i >= l->length) {
		if (l->compact >= 2 && !l->vector && (uint32_t)i > l->length) {
			list_widen(l);
		}
		list_reserve(l, (uint32_t)i + 1);
		if (l->compact == 1) {
			for (uint32_t k = l->length; k < (uint32_t)i; k++)
				((int16_t *)(void *)l->items)[k] = LIST_SHORT_UNDEF;
		} else if (l->compact == 2) {
			for (uint32_t k = l->length; k < (uint32_t)i; k++)
				((double *)(void *)l->items)[k] = 0.0;
		} else if (l->compact == 3 || l->compact == 4 || l->compact == 5) {
			if ((uint32_t)i > l->length) {
				memset((uint32_t *)(void *)l->items + l->length, 0, ((uint32_t)i - l->length) * sizeof(uint32_t));
			}
		} else {
			memset(l->items + l->length, 0, ((uint32_t)i + 1 - l->length) * sizeof *l->items);
		}
		l->length = (uint32_t)i + 1;
	}
	LIST_PUT(l, i, v);
	list_sync(l);
	if (l->far != NULL && l->far->count > 0 && l->length >= l->far->low) {
		List_whole(l); /* the row has grown up to them */
	}
	return v;
}

/* as3rt.h ANYBOX_T_RECT_IN */
#define RECT_IN_FITS(v, bits) ((v) >= 0 && (v) < (Number)(1u << (bits)) && (v) == (Number)(int32_t)(v))
void List_setNewRect(As3List *l, int32_t i, Number x, Number y, Number w, Number h)
{
	if (l != NULL && !l->vector && l->source == NULL && l->far == NULL && i >= 0 && !list_far_place(l, (uint32_t)i) && RECT_IN_FITS(x, 13) && RECT_IN_FITS(y, 14) &&
		RECT_IN_FITS(w, 10) && RECT_IN_FITS(h, 10)) {
		list_widen(l);
		if ((uint32_t)i >= l->length) {
			list_reserve(l, (uint32_t)i + 1);
			memset(l->items + l->length, 0, ((uint32_t)i + 1 - l->length) * sizeof *l->items);
			l->length = (uint32_t)i + 1;
		}
		l->items[i].v = ((uint64_t)ANYBOX_T_RECT_IN << 47) | ((uint64_t)(uint32_t)x << 34) | ((uint64_t)(uint32_t)y << 20) |
			((uint64_t)(uint32_t)w << 10) | (uint64_t)(uint32_t)h;
		return;
	}
	Number *r = as3_alloc_atomic_young(4 * sizeof(Number)); /* a Rectangle: {x, y, width, height} (as3rt.h ANY_T_RECT) */
	r[0] = x, r[1] = y, r[2] = w, r[3] = h;
	List_set(l, i, any_rect(r));
}

void List_pushNewRect(As3List *l, Number x, Number y, Number w, Number h)
{
	List_whole(l);
	if (l != NULL && !l->vector && l->source == NULL) {
		List_setNewRect(l, (int32_t)l->length, x, y, w, h);
		return;
	}
	Number *r = as3_alloc_atomic_young(4 * sizeof(Number));
	r[0] = x, r[1] = y, r[2] = w, r[3] = h;
	List_push(l, any_rect(r));
}

Any list_item_rect(const As3List *cl, uint32_t i)
{
	As3List *l = (As3List *)cl; /* making the object changes nothing the program can see */
	uint64_t v = l->items[i].v;
	Number *r = as3_alloc_atomic_young(4 * sizeof(Number));
	r[0] = (Number)((v >> 34) & 8191u), r[1] = (Number)((v >> 20) & 16383u);
	r[2] = (Number)((v >> 10) & 1023u), r[3] = (Number)(v & 1023u);
	Any a = any_rect(r);
	LIST_PUT(l, i, a);
	return a;
}

uint32_t List_push_slow(As3List *l, Any v)
{
	List_whole(l);
	if (l != NULL && l->compact == 5 && v.tag == ANY_T_NUM && l->source == NULL &&
		l->length < l->capacity && l->vector != 2) {
		float f;
		if (list_f32_of(v.u.n, &f)) {
			((float *)(void *)l->items)[l->length] = f;
			return ++l->length;
		}
		list_widen_num(l);
		((double *)(void *)l->items)[l->length] = v.u.n;
		return ++l->length;
	}
	/* an Array with room: the item and the length (List_set's checks, growth and sync are not needed;
	   a tile map pushes a million items: Snailiad, 2026-11-26) */
	if (l != NULL && !l->vector && l->source == NULL && l->items != NULL && l->length < l->capacity) {
		LIST_PUT(l, l->length, v);
		return ++l->length;
	}
	vector_fixed_error(l); /* push on a fixed Vector: #1126 */
	List_set(l, (int32_t)l->length, v);
	return l->length;
}

/* push(a, b, c) / unshift(a, b, c): one call, the items already evaluated left to right (as2c; code scan
   KS-05: each push was a statement before the expression, also when a condition skipped it) */
uint32_t List_pushAll(As3List *l, uint32_t n, const Any *items)
{
	List_whole(l);
	/* an Array of values with room for them: two numbers of a path for every lineTo (Graphics) */
	if (l != NULL && !l->vector && !l->compact && l->source == NULL && l->items != NULL && l->capacity - l->length >= n) {
		AnyBox *at = &l->items[l->length];
		for (uint32_t i = 0; i < n; i++) {
			at[i] = any_box(items[i].tag == ANY_T_NUM ? items[i] : as3_wb_any_at(&at[i], items[i]));
		}
		return l->length += n;
	}
	for (uint32_t i = 0; i < n; i++)
		List_push(l, items[i]);
	return l->length;
}

uint32_t List_unshiftAll(As3List *l, uint32_t n, const Any *items)
{
	for (uint32_t i = n; i > 0; i--)
		List_unshift(l, items[i - 1]);
	return l->length;
}

uint32_t List_unshift(As3List *l, Any v)
{
	List_whole(l);
	if (l == NULL) { /* on a null Array: TypeError #1009, as in Flash */
		as3_null_error();
		return 0;
	}
	vector_fixed_error(l);
	list_widen(l); /* items moved: AnyBox items (as3rt.h As3List.compact) */
	list_reserve(l, l->length + 1);
	memmove(l->items + 1, l->items, l->length * sizeof *l->items);
	as3_gc_remember_block(l->items); /* values moved without the barrier (as3gc.c CARDS) */
	LIST_PUT(l, 0, v);
	++l->length;
	list_sync(l);
	return l->length;
}

Any List_pop(As3List *l)
{
	List_whole(l);
	vector_fixed_error(l);
	if (l == NULL || l->length == 0) {
		return ANY_UNDEF;
	}
	Any v = LIST_AT(l, --l->length);
	list_clear_tail(l, l->length, l->length + 1);
	list_sync(l);
	return v;
}

Any List_shift(As3List *l)
{
	List_whole(l);
	vector_fixed_error(l);
	if (l == NULL || l->length == 0) {
		return ANY_UNDEF;
	}
	Any v = LIST_AT(l, 0);
	list_widen(l);
	memmove(l->items, l->items + 1, (l->length - 1) * sizeof *l->items);
	as3_gc_remember_block(l->items); /* values moved without the barrier (as3gc.c CARDS) */
	l->length--;
	list_clear_tail(l, l->length, l->length + 1);
	list_sync(l);
	return v;
}

static bool strict_eq(Any a, Any b)
{
	return any_strict_eq(a, b);
}

/* indexOf of an object (any pointer tag: strict_eq compares the pointers): its boxed bits compared, no item
   unboxed. A rectangle kept in its item (ANYBOX_T_RECT_IN) is no object yet, so it is never this one.
   FlxGroup.add's `members.indexOf(object)` for every member added: a quarter of Snailiad's world setup in
   Azahar (the mini map adds 1 144 sprites to one group, 2026-11-26). -2: not an object, search as before */
static int32_t list_find_object(const As3List *l, Any v, uint32_t from)
{
	if (v.tag < ANY_T_OBJ || v.u.p == NULL || (v.tag == ANY_T_OBJ && ((const As3Object *)v.u.p)->klass == &As3Closure_class)) {
		return -2;
	}
	if (l == NULL || l->compact) {
		return -1; /* short whole numbers only */
	}
	uint64_t want = any_box(v).v;
	for (uint32_t i = from; i < l->length; i++)
		if (l->items[i].v == want) {
			return (int32_t)i;
		}
	return -1;
}

int32_t List_indexOf(const As3List *l, Any v)
{
	List_whole(l);
	int32_t found = list_find_object(l, v, 0);
	if (found != -2) {
		return found;
	}
	for (uint32_t i = 0; l != NULL && i < l->length; i++)
		if (strict_eq(LIST_AT(l, i), v)) {
			return (int32_t)i;
		}
	return -1;
}

int32_t List_lastIndexOf(const As3List *l, Any v)
{
	List_whole(l);
	for (int32_t i = l ? (int32_t)l->length - 1 : -1; i >= 0; i--)
		if (strict_eq(LIST_AT(l, i), v)) {
			return i;
		}
	return -1;
}

/* Array.indexOf(v, fromIndex) / lastIndexOf(v, fromIndex): the start index was dropped (audit AUD-031,
   T_AuditArgs) */
int32_t List_indexOfFrom(const As3List *l, Any v, Number from)
{
	List_whole(l);
	int64_t n = l ? (int64_t)l->length : 0;
	if (from != from) {
		from = 0;
	} else if (isinf(from)) {
		return from < 0 ? List_indexOf(l, v) : -1;
	}
	from = from < 0 ? -as3_floor(-from) : as3_floor(from);
	if (from < 0) {
		from = (Number)n + from < 0 ? 0 : (Number)n + from;
	}
	if (from >= (Number)n) {
		return -1;
	}
	int32_t found = list_find_object(l, v, (uint32_t)(int64_t)from);
	if (found != -2) {
		return found;
	}
	for (int64_t i = (int64_t)from; i < n; i++)
		if (strict_eq(LIST_AT(l, (uint32_t)i), v)) {
			return (int32_t)i;
		}
	return -1;
}

int32_t List_lastIndexOfFrom(const As3List *l, Any v, Number from)
{
	List_whole(l);
	int64_t n = l ? (int64_t)l->length : 0;
	if (n == 0) {
		return -1;
	}
	if (from != from) {
		from = (Number)(n - 1);
	} else if (isinf(from)) {
		if (from < 0) {
			return -1;
		}
		from = (Number)(n - 1);
	} else {
		from = from < 0 ? -as3_floor(-from) : as3_floor(from);
	}
	if (from < 0) {
		from = (Number)n + from;
	}
	if (from < 0) {
		return -1;
	}
	if (from > (Number)(n - 1)) {
		from = (Number)(n - 1);
	}
	for (int64_t i = (int64_t)from; i >= 0; i--)
		if (strict_eq(LIST_AT(l, (uint32_t)i), v)) {
			return (int32_t)i;
		}
	return -1;
}

const char *List_join(const As3List *l, const char *sep)
{
	List_whole(l);
	if (l == NULL || l->length == 0) {
		return "";
	}
	if (l->length == 1) {
		Any a = LIST_AT(l, 0);
		if (a.tag <= ANY_T_NULL) {
			return "";
		}
		if (a.tag == ANY_T_STR) {
			return a.u.s ? a.u.s : "";
		}
		const char *one = any_to_str(a);
		return one ? one : "";
	}
	if (sep == NULL) { /* join(null): "null" between the items, as Flash (audit AUD-035) */
		sep = "null";
	}
	size_t total = 1, seplen = strlen(sep);
	const char **parts = as3_alloc(l->length * sizeof *parts);
	for (uint32_t i = 0; i < l->length; i++) {
		const char *s = LIST_AT(l, i).tag <= ANY_T_NULL ? "" : any_to_str(LIST_AT(l, i));
		parts[i] = s ? s : "";
		total += strlen(parts[i]) + seplen;
	}
	char *out = as3_alloc_atomic_young(total), *q = out;
	for (uint32_t i = 0; i < l->length; i++) {
		if (i) {
			memcpy(q, sep, seplen);
			q += seplen;
		}
		size_t k = strlen(parts[i]);
		memcpy(q, parts[i], k);
		q += k;
	}
	return out;
}

const char *List_toString(const As3List *l)
{
	/* a null Array traced: Flash prints "null" (trace(null)); Array.toString itself never gets NULL
	   (the call is made on the object) */
	if (XmlList_isAttrs(l)) {
		/* a list of attribute nodes is an XMLList here (an Array and an XMLList are one type): its text, the values one after
		   the other. list["@id"] of an untyped list gave "1,2" for "12" */
		return XmlList_toString(l);
	}
	return l == NULL ? "null" : List_join(l, ",");
}

As3List *List_slice(const As3List *l, int32_t start, int32_t end)
{
	List_whole(l);
	int32_t n = l ? (int32_t)l->length : 0;
	if (start < 0) { start = n + start < 0 ? 0 : n + start; }
	if (end < 0) { end = n + end < 0 ? 0 : n + end; }
	if (end > n) { end = n; }
	if (l != NULL && l->compact >= 2) {
		As3List *out = l->compact == 2 ? List_newNums() : (l->compact == 3 ? List_newInts() : (l->compact == 4 ? List_newUints() : List_newNums()));
		if (l->compact == 2) {
			out->compact = 2;
		}
		if (end > start) {
			uint32_t count = (uint32_t)(end - start);
			size_t each = l->compact == 2 ? sizeof(double) : sizeof(uint32_t);
			list_reserve_to(out, count, true);
			memcpy(out->items, (const uint8_t *)(const void *)l->items + (size_t)start * each, (size_t)count * each);
			out->length = count;
		}
		return out;
	}
	As3List *out = List_new();
	for (int32_t i = start; i < end; i++)
		List_push(out, LIST_AT(l, i));
	return out;
}

As3List *List_splice(As3List *l, int32_t start, int32_t deleteCount, const As3List *insert)
{
	return List_spliceTo(l, start, deleteCount, insert, true);
}

/* l.splice(...) as a statement: the same change, no Array of the removed items (as2c, audit 2026-11-26:
   EventDispatcher and SoundChannel made ~5 000 for nothing in Snailiad's play) */
void List_spliceDrop(As3List *l, int32_t start, int32_t deleteCount, const As3List *insert)
{
	List_spliceTo(l, start, deleteCount, insert, false);
}

As3List *List_spliceTo(As3List *l, int32_t start, int32_t deleteCount, const As3List *insert, bool keep)
{
	List_whole(l);
	List_whole(insert);
	if (l == NULL) { /* on a null Array: TypeError #1009, as in Flash */
		as3_null_error();
		return NULL;
	}
	As3List *removed = keep ? List_new() : NULL;
	int32_t n = (int32_t)l->length;
	if (l->vector == 2 && (deleteCount != 0 || (insert != NULL && insert->length != 0))) {
		vector_fixed_error(l); /* (a splice that keeps the length is allowed by Flash; rare: refused too) */
	}
	if (start < 0) { start = n + start < 0 ? 0 : n + start; }
	if (start > n) { start = n; }
	if (deleteCount < 0) { deleteCount = 0; }
	if (deleteCount > n - start) { deleteCount = n - start; }
	for (int32_t i = 0; keep && i < deleteCount; i++)
		List_push(removed, LIST_AT(l, start + i));
	int32_t ins = insert ? (int32_t)insert->length : 0;
	list_widen(l);
	list_reserve(l, (uint32_t)(n - deleteCount + ins));
	memmove(l->items + start + ins, l->items + start + deleteCount, (size_t)(n - start - deleteCount) * sizeof *l->items);
	as3_gc_remember_block(l->items); /* values moved without the barrier (as3gc.c CARDS) */
	for (int32_t i = 0; i < ins; i++)
		LIST_PUT(l, start + i, LIST_AT(insert, i));
	l->length = (uint32_t)(n - deleteCount + ins);
	list_clear_tail(l, l->length, (uint32_t)n);
	list_sync(l);
	return removed;
}

As3List *List_concat(const As3List *l, Any more)
{
	As3List *out = List_slice(l, 0, 0x7fffffff);
	if (more.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)more.u.p)->klass)) {
		const As3List *m = more.u.p;
		List_whole(m);
		if (out->compact >= 2 && out->compact == m->compact && m->length > 0) {
			size_t each = out->compact == 2 ? sizeof(double) : sizeof(uint32_t);
			list_reserve(out, out->length + m->length);
			memcpy((uint8_t *)(void *)out->items + (size_t)out->length * each, m->items, (size_t)m->length * each);
			out->length += m->length;
			return out;
		}
		for (uint32_t i = 0; i < m->length; i++)
			List_push(out, LIST_AT(m, i));
	} else {
		List_push(out, more); /* undefined too: [1, 2].concat(undefined) has 3 items (code scan KS-33) */
	}
	return out;
}

As3List *List_reverse(As3List *l)
{
	List_whole(l);
	for (uint32_t i = 0, j = l->length; i + 1 < j; i++) {
		Any t = LIST_AT(l, i);
		LIST_PUT(l, i, LIST_AT(l, --j));
		LIST_PUT(l, j, t);
	}
	list_sync(l);
	return l;
}

/* The settings of the sort that runs now. A compare function may sort another Array (a nested sort):
   sort_run keeps the outer sort's settings and puts them back (2026-11-22: the inner sort's settings
   stayed, the outer one went on with them and sorted wrongly). Options: 1 CASEINSENSITIVE,
   2 DESCENDING, 4 UNIQUESORT, 8 RETURNINDEXEDARRAY, 16 NUMERIC. */
static const char *sortField;
static uint32_t sortOptions;
static Any sortFn;
static bool sortEqualSeen; /* UNIQUESORT: two items compared equal */
/* sortOn(["z", "t"], [NUMERIC, NUMERIC]): the fields in turn, each with its options (one number: all);
   only the first field was used (audit LSCAN-13, 2026-11-25) */
static const As3List *sortFields, *sortFieldOptions;
static const As3List *sortSource; /* RETURNINDEXEDARRAY: the items are indices into this list */

/* two values by the options (no compare function): -1, 0, 1, DESCENDING applied */
static int sort_cmp_values(Any a, Any b, uint32_t options)
{
	int r;
	if (options & 16) {
		Number x = any_to_num(a), y = any_to_num(b);
		r = x < y ? -1 : x > y ? 1 : 0;
	} else {
		const char *x = any_to_str(a), *y = any_to_str(b);
		x = x ? x : "null", y = y ? y : "null";
		if (options & 1) { /* CASEINSENSITIVE (ASCII letters) */
			while (*x && tolower((unsigned char)*x) == tolower((unsigned char)*y))
				x++, y++;
			r = tolower((unsigned char)*x) - tolower((unsigned char)*y);
		} else {
			r = strcmp(x, y);
		}
		r = r < 0 ? -1 : r > 0 ? 1 : 0;
	}
	return (options & 2) ? -r : r;
}

static int sort_cmp(Any a, Any b)
{
	int r;
	/* the compare function (or a getter) may sort another Array, and leave that sort by an exception it
	   catches itself: the settings of THIS sort are put back after it (audit LSCAN-14, 2026-11-25) */
	const char *field = sortField;
	uint32_t options = sortOptions;
	Any fn = sortFn;
	const As3List *fields = sortFields, *fieldOptions = sortFieldOptions, *source = sortSource;
	if (fn.tag == ANY_T_OBJ) {
		Any args[2] = {a, b};
		/* the sign of what it returns: 0.5 is "greater" (a cast to int made it 0: equal) */
		Number d = any_to_num(any_callv(fn, 2, args));
		r = d > 0 ? 1 : d < 0 ? -1 : 0;
		r = (options & 2) ? -r : r;
	} else if (fields != NULL) {
		r = 0;
		for (uint32_t k = 0; k < fields->length && r == 0; k++) {
			const char *f = any_to_str(LIST_AT(fields, k));
			uint32_t o = fieldOptions != NULL && k < fieldOptions->length ? (uint32_t)any_to_num(LIST_AT(fieldOptions, k)) : options;
			r = sort_cmp_values(dyn_get(a, f ? f : "null"), dyn_get(b, f ? f : "null"), o);
		}
	} else {
		if (field != NULL) {
			a = dyn_get(a, field), b = dyn_get(b, field);
		}
		r = sort_cmp_values(a, b, options);
	}
	sortField = field, sortOptions = options, sortFn = fn;
	sortFields = fields, sortFieldOptions = fieldOptions, sortSource = source;
	if (r == 0) {
		sortEqualSeen = true;
	}
	return r;
}

/* Array.sort / sortOn as Flash does it: undefined items go to the end WITHOUT being given to the
   compare function (Flixel's FlxGroup.sort on a members Array grown with `length =`), the others are
   sorted stably (merge sort: FlxGroup.sort runs every frame in Anodyne, an insertion sort was O(n^2)).
   The work is done in copies: when the compare function throws, the Array is left as it was. */
static int sort_cmp_item(Any a, Any b);
static void merge_sort(AnyBox *a, AnyBox *tmp, uint32_t n)
{
	if (n < 2) {
		return;
	}
	if (n <= 8) { /* short runs: insertion */
		for (uint32_t i = 1; i < n; i++) {
			AnyBox v = a[i];
			uint32_t j = i;
			while (j > 0 && sort_cmp_item(any_unbox(a[j - 1]), any_unbox(v)) > 0) {
				a[j] = a[j - 1];
				j--;
			}
			a[j] = v;
		}
		return;
	}
	uint32_t h = n / 2;
	merge_sort(a, tmp, h);
	merge_sort(a + h, tmp, n - h);
	if (sort_cmp_item(any_unbox(a[h - 1]), any_unbox(a[h])) <= 0) {
		return; /* already in order */
	}
	uint32_t i = 0, j = h, k = 0;
	while (i < h && j < n)
		tmp[k++] = sort_cmp_item(any_unbox(a[i]), any_unbox(a[j])) <= 0 ? a[i++] : a[j++];
	while (i < h)
		tmp[k++] = a[i++];
	while (j < n)
		tmp[k++] = a[j++];
	memcpy(a, tmp, (size_t)n * sizeof *a);
}

/* the settings are taken (sort_begin) and the outer sort's put back (sort_end) around each sort */
typedef struct SortSaved {
	const char *field;
	uint32_t options;
	Any fn;
	bool equalSeen;
	const As3List *source;
	const As3List *fields, *fieldOptions;
} SortSaved;

static Any sort_item(Any a)
{
	return sortSource != NULL ? LIST_AT(sortSource, (uint32_t)a.u.n) : a;
}

static int sort_cmp_item(Any a, Any b)
{
	return sort_cmp(sort_item(a), sort_item(b));
}

/* SORT BY NUMBERS READ ONCE. sortOn("screenDepth", Array.NUMERIC) read the field of both items by its name for every compare:
   a sixth of a race's game code in Big Pixel Racing (Papervision3D sorts every face of the scene; Azahar, 2026-12-22). The
   numbers of all items are read first, then the places are sorted, by the same steps as merge_sort: the same order, equal and
   NaN keys too. ADAPTATION: a getter runs once an item, not once a compare */
typedef struct SortKeys {
	const Number *key; /* width numbers an item */
	uint32_t width;
	const bool *down;
} SortKeys;
#define SORT_FIELDS 4u

static int keys_cmp(const SortKeys *s, uint32_t a, uint32_t b)
{
	const Number *x = &s->key[a * s->width], *y = &s->key[b * s->width];
	for (uint32_t k = 0; k < s->width; k++) {
		if (x[k] < y[k]) {
			return s->down[k] ? 1 : -1;
		}
		if (x[k] > y[k]) {
			return s->down[k] ? -1 : 1;
		}
	}
	sortEqualSeen = true;
	return 0;
}

static void keys_sort(const SortKeys *s, uint32_t *a, uint32_t *tmp, uint32_t n)
{
	if (n <= 8) {
		for (uint32_t i = 1; i < n; i++) {
			uint32_t v = a[i], j = i;
			while (j > 0 && keys_cmp(s, a[j - 1], v) > 0) {
				a[j] = a[j - 1];
				j--;
			}
			a[j] = v;
		}
		return;
	}
	uint32_t h = n / 2;
	keys_sort(s, a, tmp, h);
	keys_sort(s, a + h, tmp, n - h);
	if (keys_cmp(s, a[h - 1], a[h]) <= 0) {
		return;
	}
	uint32_t i = 0, j = h, k = 0;
	while (i < h && j < n) {
		tmp[k++] = keys_cmp(s, a[i], a[j]) <= 0 ? a[i++] : a[j++];
	}
	while (i < h) {
		tmp[k++] = a[i++];
	}
	while (j < n) {
		tmp[k++] = a[j++];
	}
	memcpy(a, tmp, (size_t)n * sizeof *a);
}

/* the first n items of work sorted so; false: not a sort by numbers alone (a compare function, text) */
static bool sort_by_keys(As3List *work, As3List *spare, uint32_t n)
{
	const char *names[SORT_FIELDS];
	bool down[SORT_FIELDS];
	uint32_t width = 1;
	if (sortFn.tag == ANY_T_OBJ || work->compact || spare->compact) {
		return false;
	}
	if (sortFields == NULL) {
		names[0] = sortField, down[0] = (sortOptions & 2) != 0;
		if (!(sortOptions & 16)) {
			return false;
		}
	} else {
		width = sortFields->length;
		if (width == 0 || width > SORT_FIELDS) {
			return false;
		}
		for (uint32_t k = 0; k < width; k++) {
			const char *f = any_to_str(LIST_AT(sortFields, k));
			uint32_t o = sortFieldOptions != NULL && k < sortFieldOptions->length ? (uint32_t)any_to_num(LIST_AT(sortFieldOptions, k)) : sortOptions;
			if (!(o & 16)) {
				return false;
			}
			names[k] = f != NULL ? f : "null", down[k] = (o & 2) != 0;
		}
	}
	/* (a block of the collector: a getter that throws leaves nothing behind) */
	Number *key = as3_alloc_atomic((size_t)n * (width * sizeof(Number) + 2 * sizeof(uint32_t)));
	uint32_t *at = (uint32_t *)(void *)(key + (size_t)n * width), *tmp = at + n;
	const char *field = sortField;
	uint32_t options = sortOptions;
	const As3List *fields = sortFields, *fieldOptions = sortFieldOptions, *source = sortSource;
	for (uint32_t i = 0; i < n; i++) {
		Any item = sort_item(any_unbox(work->items[i]));
		for (uint32_t k = 0; k < width; k++) {
			key[(size_t)i * width + k] = any_to_num(names[k] != NULL ? dyn_get(item, names[k]) : item);
			/* a getter may have sorted another Array (sort_cmp) */
			sortField = field, sortOptions = options, sortFn = ANY_UNDEF;
			sortFields = fields, sortFieldOptions = fieldOptions, sortSource = source;
		}
		at[i] = i;
	}
	sortEqualSeen = false;
	SortKeys s = {key, width, down};
	keys_sort(&s, at, tmp, n);
	for (uint32_t i = 0; i < n; i++) {
		spare->items[i] = work->items[at[i]];
	}
	memcpy(work->items, spare->items, (size_t)n * sizeof *work->items);
	return true;
}

static As3List *sort_run(As3List *l, const SortSaved *outer)
{
	List_whole(l);
	for (uint32_t i = 0; l != NULL && i < l->length; i++)
		(void)LIST_AT(l, i); /* rectangles kept in their items (as3rt.h): made now, the sort moves the boxes */
	As3List *result = l;
	if (l == NULL || (l->length < 2 && !(sortOptions & 8))) {
		goto done;
	}
	uint32_t n = l->length, defined = 0;
	bool indexed = (sortOptions & 8) != 0;
	As3List *work = List_sized((int32_t)n), *tmp = List_sized((int32_t)n);
	for (uint32_t i = 0; i < n; i++)
		if (LIST_AT(l, i).tag != ANY_T_UNDEF) {
			LIST_PUT(work, defined++, indexed ? any_num(i) : LIST_AT(l, i));
		}
	uint32_t undefinedAt = defined;
	if (indexed) {
		for (uint32_t i = 0; i < n; i++)
			if (LIST_AT(l, i).tag == ANY_T_UNDEF) {
				LIST_PUT(work, undefinedAt++, any_num(i));
			}
	}
	sortSource = indexed ? l : NULL;
	sortEqualSeen = false;
	if (!sort_by_keys(work, tmp, defined)) {
		merge_sort(work->items, tmp->items, defined);
	}
	sortSource = NULL;
	if ((sortOptions & 4) && sortEqualSeen) {
		result = NULL; /* UNIQUESORT with equal items: AS3 returns 0 (here null) and leaves the Array */
		goto done;
	}
	if (indexed) { /* RETURNINDEXEDARRAY: the indices in sorted order; the Array stays as it is */
		work->length = n;
		result = work;
		goto done;
	}
	for (uint32_t i = 0; i < defined; i++)
		LIST_PUT(l, i, LIST_AT(work, i));
	for (uint32_t i = defined; i < n; i++)
		LIST_PUT(l, i, ANY_UNDEF);
	list_sync(l);
done:
	sortField = outer->field, sortOptions = outer->options, sortFn = outer->fn;
	sortEqualSeen = outer->equalSeen, sortSource = outer->source;
	sortFields = outer->fields, sortFieldOptions = outer->fieldOptions;
	return result;
}

As3List *List_sort(As3List *l, int argc, ...)
{
	va_list ap;
	SortSaved outer = {sortField, sortOptions, sortFn, sortEqualSeen, sortSource, sortFields, sortFieldOptions};
	va_start(ap, argc);
	sortField = NULL, sortOptions = 0, sortFn = ANY_UNDEF, sortFields = NULL, sortFieldOptions = NULL;
	for (int i = 0; i < argc; i++) {
		Any a = va_arg(ap, Any);
		if (a.tag == ANY_T_NUM) {
			sortOptions = (uint32_t)a.u.n;
		} else if (a.tag == ANY_T_OBJ) {
			sortFn = a;
		}
	}
	va_end(ap);
	return sort_run(l, &outer);
}

As3List *List_sortOn(As3List *l, int argc, ...)
{
	va_list ap;
	SortSaved outer = {sortField, sortOptions, sortFn, sortEqualSeen, sortSource, sortFields, sortFieldOptions};
	va_start(ap, argc);
	sortField = NULL, sortOptions = 0, sortFn = ANY_UNDEF, sortFields = NULL, sortFieldOptions = NULL;
	for (int i = 0; i < argc; i++) {
		Any a = va_arg(ap, Any);
		if (a.tag == ANY_T_STR) {
			sortField = a.u.s;
		} else if (a.tag == ANY_T_NUM) {
			sortOptions = (uint32_t)a.u.n;
		} else if (a.tag == ANY_T_OBJ && a.u.p != NULL && as3_is_list_class(((As3Object *)a.u.p)->klass)) {
			/* the names, then (an Array again) the options of each name; the first one's options are
			   the sort's own (UNIQUESORT, RETURNINDEXEDARRAY) */
			const As3List *names = a.u.p;
			if (sortFields == NULL && i == 0) {
				sortFields = names;
			} else {
				sortFieldOptions = names;
				if (names->length > 0) {
					sortOptions = (uint32_t)any_to_num(LIST_AT(names, 0));
				}
			}
		}
	}
	va_end(ap);
	return sort_run(l, &outer);
}

/* a piece of split that is a number 0..4095 as as3_num_str writes it ("0", "7", "187"; not "07"): its
   shared string, no new block (strings never change). A tile map's CSV is a million such pieces
   (Snailiad's world map: a million blocks in one frame, 2026-11-26) */
static const char *split_small_number(const char *p, size_t n)
{
	if (n == 0 || n > 4 || (p[0] == '0' && n > 1)) {
		return NULL;
	}
	int v = 0;
	for (size_t i = 0; i < n; i++) {
		if (p[i] < '0' || p[i] > '9') {
			return NULL;
		}
		v = v * 10 + (p[i] - '0');
	}
	return v < SMALL_NUMS ? small_num_str(v) : NULL;
}

/* as3rt.h: a row of a tile map's CSV, without a String or an item of 8 bytes for each piece */
As3List *as3_split_nums(Any s, const char *sep, const As3Class *scope)
{
	if (s.tag != ANY_T_STR || s.u.s == NULL) { /* null, or an object with a split of its own */
		return any_to_obj(dyn_callv_in(scope, s, "split", 1, (Any[]){any_str(sep)}));
	}
	static int16_t *row; /* the pieces so far (malloc: no block) */
	static uint32_t room;
	uint32_t n = 0;
	for (const char *p = s.u.s;; p++) {
		/* the spaces around a number: Number() drops them (the rows of Level Up!'s map begin with " \t ", a Windows file's end with \r) */
		while (*p != *sep && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
			p++;
		bool minus = *p == '-';
		const char *q = p + minus, *digits = q;
		int32_t v = 0;
		while ((unsigned)(*q - '0') <= 9u && q - digits < 5)
			v = v * 10 + (*q++ - '0');
		while (*q != *sep && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n'))
			q++;
		bool is = (*q == 0 || *q == *sep) && v <= 32767 && !(minus && v == 0); /* a short whole number ("" is 0) */
		if (is && n == room) {
			uint32_t more = room ? room * 2 : 1024;
			int16_t *r = realloc(row, more * sizeof *row);
			if (r != NULL) {
				row = r, room = more;
			} else {
				is = false;
			}
		}
		if (!is) { /* every piece as the program would read it */
			As3List *pieces = as3_str_split(s.u.s, sep, INT32_MAX), *out = List_new();
			for (uint32_t i = 0; i < pieces->length; i++)
				List_push(out, any_num(any_to_num(List_get(pieces, (int32_t)i))));
			return out;
		}
		row[n++] = (int16_t)(minus ? -v : v);
		p = q;
		if (*p == 0) {
			break;
		}
	}
	As3List *out = List_new();
	out->compact = 1;
	list_reserve_to(out, n, true);
	memcpy(out->items, row, n * sizeof *row);
	out->length = n;
	return out;
}

uint32_t List_pushShorts(As3List *l, const As3List *row, uint32_t i, uint32_t n)
{
	List_whole(l);
	List_whole(row);
	if (row == NULL || row->compact != 1 || row->vector || row == l || l->vector || l->source != NULL) {
		return i;
	}
	if (n > row->length) {
		n = row->length;
	}
	const int16_t *from = (const int16_t *)(const void *)row->items;
	uint32_t end = i;
	while (end < n && from[end] >= 0)
		end++;
	if (end <= i) {
		return i;
	}
	if (l->items == NULL && l->length == 0) {
		l->compact = 1;
	}
	if (l->compact != 1) {
		return i;
	}
	list_reserve(l, l->length + (end - i));
	memcpy((int16_t *)(void *)l->items + l->length, from + i, (end - i) * sizeof *from);
	l->length += end - i;
	return end;
}

/* s.split() without a separator: [s] (code scan KS-13) */
As3List *as3_str_split1(const char *s)
{
	As3List *out = List_new();
	if (s != NULL) {
		List_push(out, any_str(s));
	}
	return out;
}

As3List *as3_str_split(const char *s, const char *sep, int32_t limit)
{
	As3List *out = List_new();
	if (s == NULL) {
		return out;
	}
	/* code scan KS-32: the limit is a uint in AS3 (-1 is 4294967295: no limit), and a null separator is
	   String(null), "null" (split() without one: as3rt.h as3_str_split1) */
	if (limit < 0) {
		limit = INT32_MAX;
	}
	if (sep == NULL) {
		sep = "null";
	}
	size_t k = strlen(sep);
	if (k == 0) {
		/* every character, not every byte ("\u00e4".split("") was 2 pieces: code scan KS-31). ADAPTATION: a
		   character outside the BMP is one piece (Flash splits it into its two UTF-16 halves, which UTF-8
		   text cannot hold) */
		if (*s == 0) { /* Flash: "".split("") is [""], not [] */
			if (limit > 0) {
				List_push(out, any_str(""));
			}
			return out;
		}
		for (int32_t i = 0; s[i] && (int32_t)out->length < limit;) {
			int32_t j = i + 1;
			while (((unsigned char)s[j] & 0xC0) == 0x80)
				j++;
			List_push(out, any_str(bytes_dup(s + i, (size_t)(j - i)))); /* i, j are byte offsets */
			i = j;
		}
		return out;
	}
	/* the pieces counted first: the list is made once at its size, and each piece (a string, never a short
	   number) is written into it directly. Through List_push (growth, boxing, the compact-list checks) a
	   CSV's million pieces were a fifth of Snailiad's world setup in Azahar (2026-11-26). */
	bool noSep = false;
	uint32_t pieces = 1;
	if (k == 1) {
		for (const char *q = s; *q; q++) {
			pieces += *q == sep[0];
		}
		noSep = pieces == 1;
	} else {
		const char *first = strstr(s, sep);
		if (first == NULL) {
			noSep = true;
		} else {
			pieces = 2;
			for (const char *q = first + k; (q = strstr(q, sep)) != NULL && (int32_t)pieces < limit; q += k) {
				pieces++;
			}
		}
	}
	if (limit >= 0 && (int32_t)pieces > limit) {
		pieces = (uint32_t)limit;
	}
	if (noSep && limit >= 1) {
		list_widen(out);
		list_reserve(out, 1);
		out->items[0] = any_box(as3_wb_any_at(&out->items[0], any_str(s)));
		out->length = 1;
		return out;
	}
	list_widen(out);
	list_reserve(out, pieces);
	const char *p = s;
	/* a one-byte separator: the short numbers are read while the separator is looked for. A strchr, the digits
	   read again and a call for every "0" of a CSV were a fifth of that setup again (2026-12-03). The shared
	   number strings are no blocks: no barrier for them. */
	if (k == 1 && pieces > 1) {
		while (out->length < pieces) {
			const char *q = p;
			uint32_t v = 0;
			while ((unsigned)(*q - '0') <= 9u && *q != sep[0] && q - p < 4) /* the separator may be a digit */
				v = v * 10 + (uint32_t)(*q++ - '0');
			bool end = *q == 0;
			if (q == p || !(end || *q == sep[0]) || (p[0] == '0' && q - p > 1) || v >= SMALL_NUMS) {
				while (*q && *q != sep[0])
					q++;
				end = *q == 0;
				const char *piece = bytes_dup(p, (size_t)(q - p));
				out->items[out->length] = any_box(as3_wb_any_at(&out->items[out->length], any_str(piece)));
			} else {
				out->items[out->length] = any_box(any_str(small_num_str((int)v)));
			}
			out->length++;
			if (end) {
				return out;
			}
			p = q + 1;
		}
	}
	while ((int32_t)out->length < limit) {
		const char *hit = k == 1 ? strchr(p, sep[0]) : strstr(p, sep);
		size_t n = hit != NULL ? (size_t)(hit - p) : strlen(p);
		const char *small = split_small_number(p, n);
		const char *piece = small != NULL ? small : bytes_dup(p, n);
		if (out->length < out->capacity && !out->compact) {
			out->items[out->length] = any_box(as3_wb_any_at(&out->items[out->length], any_str(piece)));
			out->length++;
		} else {
			List_push(out, any_str(piece));
		}
		if (hit == NULL) {
			break;
		}
		p = hit + k;
	}
	return out;
}

const int32_t *List_ints(const As3List *l)
{
	List_whole(l);
	if (l == NULL || l->length == 0) {
		return NULL;
	}
	int32_t *out = as3_alloc(l->length * sizeof *out);
	for (uint32_t i = 0; i < l->length; i++)
		out[i] = AS3_INT(any_to_num(LIST_AT(l, i)));
	return out;
}

/* ---- Object as dictionary ---------------------------------------------------------------------- */

static uint32_t str_hash(const char *s)
{
	return as3_fnv1a_str(s);
}

static void dict_rehash(As3Dict *d, uint32_t buckets)
{
	size_t bbytes = buckets * sizeof(int32_t);
	int32_t *nb = buckets <= 256u ? as3_alloc_atomic_young(bbytes) : as3_alloc_atomic(bbytes);
	AS3_STORE_WB(int32_t *, d->buckets, nb);
	d->bucketCount = buckets;
	memset(nb, 0xff, bbytes);
	for (uint32_t i = 0; i < d->length; i++) {
		if (d->keys[i] == NULL) {
			continue;
		}
		uint32_t b = str_hash(d->keys[i]) & (buckets - 1);
		while (nb[b] >= 0)
			b = (b + 1) & (buckets - 1);
		nb[b] = (int32_t)i;
	}
}

/* new Dictionary(true): the entries whose key object the collector cleared go, before any lookup (a new
   object at the same address would find the dead one's entry). Once per collection. */
static void dict_purge(As3Dict *d);

void as3_dict_purge_weak(As3Dict *d)
{
	if (d != NULL && d->weakKeys && d->weakSweep != as3_gc_runs) {
		dict_purge(d);
	}
}

static void dict_purge(As3Dict *d)
{
	d->weakSweep = as3_gc_runs;
	if (d->keyObjects == NULL) {
		return;
	}
	bool gone = false;
	for (uint32_t i = 0; i < d->length; i++) {
		Any k = d->keyObjects[i];
		if (d->keys[i] != NULL && k.tag == ANY_T_RAW && *(void **)k.u.p == NULL) {
			d->keys[i] = NULL; /* a hole, as Dict_delete leaves it */
			d->values[i] = ANY_UNDEF;
			d->keyObjects[i] = ANY_UNDEF;
			gone = true;
		}
	}
	if (gone && d->buckets != NULL) {
		dict_rehash(d, d->bucketCount);
	}
}

static int32_t dict_find(const As3Dict *d, const char *key)
{
	if (d == NULL || key == NULL) {
		return -1;
	}
	if (d->weakKeys && d->weakSweep != as3_gc_runs) {
		dict_purge((As3Dict *)d);
	}
	if (d->buckets == NULL) {
		for (uint32_t i = 0; i < d->length; i++)
			if (d->keys[i] != NULL && (d->keys[i] == key || strcmp(d->keys[i], key) == 0)) {
				return (int32_t)i;
			}
		return -1;
	}
	uint32_t b = str_hash(key) & (d->bucketCount - 1);
	while (d->buckets[b] >= 0) {
		const char *k = d->keys[d->buckets[b]];
		if (k != NULL && (k == key || strcmp(k, key) == 0)) {
			return d->buckets[b];
		}
		b = (b + 1) & (d->bucketCount - 1);
	}
	return -1;
}

As3Dict *Dict_new(void)
{
	As3Dict *d = as3_alloc_obj(sizeof *d);
	d->klass = &As3Dict_class;
	return d;
}

As3Dict *Dict_newWeak(bool weakKeys)
{
	As3Dict *d = Dict_new();
	d->weakKeys = weakKeys;
	d->weakSweep = as3_gc_runs;
	return d;
}

/* the class value and the super() call of AS3 code that extends Dictionary */
const As3Class Dictionary_class = {"Dictionary", &As3Dict_class, NULL, .qualified = "flash.utils::Dictionary"};

void Dictionary_ctor(Dictionary *self, bool weakKeys)
{
	if (self->klass == NULL) {
		self->klass = &Dictionary_class;
	}
	self->weakKeys = weakKeys;
	self->weakSweep = as3_gc_runs;
}

/* the text a value is a key by. An object or a class is keyed by identity: \001 (no string the program makes starts with
   it) and its address, written into b: a look at a Dictionary allocates nothing. Every read made that text with snprintf
   in a block of its own: 15% of Big Pixel Racing's title (Papervision3D looks its layers and matrices up by object, for
   every face; Azahar 2026-12-22) */
#define KEY_ROOM (2 + 2 * sizeof(uintptr_t))
static const char *key_str(Any key, char b[KEY_ROOM])
{
	if (key.tag == ANY_T_STR) {
		return key.u.s;
	}
	if (key.tag == ANY_T_OBJ || key.tag == ANY_T_CLASS) { /* Dictionary: keyed by identity */
		uintptr_t v = (uintptr_t)key.u.p;
		char *o = b;
		*o++ = 1;
		do {
			*o++ = (char)('0' + (v & 63)); /* six bits a letter, the low ones first */
			v >>= 6;
		} while (v != 0);
		*o = 0;
		return b;
	}
	const char *s = any_to_str(key);
	return s ? s : "null";
}

Any Dict_gets(const As3Dict *d, const char *key)
{
	int32_t i = dict_find(d, key);
	return i < 0 ? ANY_UNDEF : d->values[i];
}

Any Dict_get(const As3Dict *d, Any key)
{
	char b[KEY_ROOM];
	return Dict_gets(d, key_str(key, b));
}

void Dict_setHint(As3Dict *d, const char *key, Any value, uint32_t *slot)
{
	if (d == NULL || key == NULL) {
		return;
	}
	if (slot != NULL) {
		uint32_t s = *slot;
		if (!d->weakKeys && s < d->length && d->keys[s] != NULL && (d->keys[s] == key || strcmp(d->keys[s], key) == 0)) {
			AS3_STORE_WB_ANY(d->values[s], value);
			return;
		}
	}
	int32_t i = dict_find(d, key);
	if (i >= 0) {
		AS3_STORE_WB_ANY(d->values[i], value);
		if (slot != NULL) {
			*slot = (uint32_t)i;
		}
		return;
	}
	if (d->length == d->capacity) {
		uint32_t cap = d->capacity ? d->capacity * 2 : 4;
		bool youngBuf = cap <= 64u;
		const char **keys = youngBuf ? as3_alloc_obj(cap * sizeof *keys) : as3_alloc(cap * sizeof *keys);
		if (d->length) {
			memcpy(keys, d->keys, d->length * sizeof *keys);
		}
		Any *values = youngBuf ? as3_alloc_obj(cap * sizeof *values) : as3_alloc(cap * sizeof *values);
		if (d->length) {
			memcpy(values, d->values, d->length * sizeof *values);
		}
		if (d->keyObjects != NULL) {
			Any *objs = youngBuf ? as3_alloc_obj(cap * sizeof *objs) : as3_alloc(cap * sizeof *objs);
			if (d->length) {
				memcpy(objs, d->keyObjects, d->length * sizeof *objs);
			}
			AS3_STORE_WB(Any *, d->keyObjects, objs);
		}
		AS3_STORE_WB(const char **, d->keys, keys);
		AS3_STORE_WB(Any *, d->values, values);
		d->capacity = cap;
	}
	uint32_t at = d->length;
	AS3_STORE_WB(const char *, d->keys[at], key);
	AS3_STORE_WB_ANY(d->values[at], value);
	d->length = at + 1;
	if (d->length > 8 && (d->buckets == NULL || d->length * 2 > d->bucketCount)) {
		uint32_t buckets = 32;
		while (buckets < d->length * 4) {
			buckets *= 2;
		}
		dict_rehash(d, buckets);
	} else if (d->buckets != NULL) {
		uint32_t b = str_hash(key) & (d->bucketCount - 1);
		while (d->buckets[b] >= 0) {
			b = (b + 1) & (d->bucketCount - 1);
		}
		d->buckets[b] = (int32_t)at;
	}
	if (slot != NULL) {
		*slot = at;
	}
}

Any Dict_sets(As3Dict *d, const char *key, Any value)
{
	Dict_setHint(d, key, value, NULL);
	return value;
}

Any Dict_set(As3Dict *d, Any key, Any value)
{
	if (d == NULL) {
		return value;
	}
	char b[KEY_ROOM];
	const char *k = key_str(key, b);
	if (key.tag != ANY_T_OBJ && key.tag != ANY_T_CLASS) {
		Dict_sets(d, k, value);
	} else {
		int32_t i = dict_find(d, k);
		if (i >= 0) {
			AS3_STORE_WB_ANY(d->values[i], value);
			if (!d->weakKeys && d->keyObjects != NULL) {
				return value; /* the entry holds this object already */
			}
		} else {
			Dict_sets(d, as3_strdup(b), value);
			i = (int32_t)d->length - 1;
		}
		if (d->keyObjects == NULL) {
			Any *objs = d->capacity <= 64u ? as3_alloc_obj(d->capacity * sizeof *d->keyObjects)
			                               : as3_alloc(d->capacity * sizeof *d->keyObjects); /* zeroed: ANY_UNDEF */
			AS3_STORE_WB(Any *, d->keyObjects, objs);
		}
		if (d->weakKeys && key.tag == ANY_T_OBJ) {
			/* the key's object held weakly: a cell the collector clears (LSCAN-08); a class is static */
			Any old = d->keyObjects[i];
			void **cell = old.tag == ANY_T_RAW ? old.u.p : as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
			*cell = key.u.p;
			AS3_STORE_WB_ANY(d->keyObjects[i], any_raw(cell));
		} else {
			AS3_STORE_WB_ANY(d->keyObjects[i], key);
		}
	}
	return value;
}

As3Dict *Dict_of(int count, ...)
{
	As3Dict *d = Dict_new();
	va_list ap;
	va_start(ap, count);
	for (int i = 0; i < count; i++) {
		const char *key = va_arg(ap, const char *);
		Any value = va_arg(ap, Any);
		Dict_sets(d, key, value);
	}
	va_end(ap);
	return d;
}

/* A stored undefined value still shadows the prototype. */
bool Dict_tryGet(const As3Dict *d, const char *key, Any *out, uint32_t *slot)
{
	int32_t i = dict_find(d, key);
	if (i < 0) {
		return false;
	}
	*slot = (uint32_t)i;
	*out = d->values[i];
	return true;
}

bool Dict_has(const As3Dict *d, const char *key)
{
	return dict_find(d, key) >= 0;
}

/* the names a program set not enumerable with setPropertyIsEnumerable(name, false), by the dictionary that holds
   the properties (an Object itself, or a dynamic object's dyn_props), with weak keys: a { name: true } dictionary.
   for..in, for each, JSON.stringify and propertyIsEnumerable leave such a name out (avmplus DontEnum); it was a
   no-op (Ruffle's json_stringify) */
static As3Dict *dontEnum;

static As3Dict *dont_enum_names(const As3Dict *props, bool create)
{
	if (props == NULL || (dontEnum == NULL && !create) || props == dontEnum) {
		return NULL;
	}
	if (dontEnum == NULL) {
		dontEnum = Dict_newWeak(true);
		as3_gc_add_root(&dontEnum, sizeof dontEnum);
	}
	as3_dict_purge_weak(dontEnum);
	Any v = Dict_get(dontEnum, any_obj((void *)props));
	if (v.tag == ANY_T_OBJ) {
		return v.u.p;
	}
	if (!create) {
		return NULL;
	}
	As3Dict *names = Dict_new();
	Dict_set(dontEnum, any_obj((void *)props), any_obj(names));
	return names;
}

static bool dont_enum(const As3Dict *names, const char *key)
{
	return names != NULL && key != NULL && Dict_has(names, key);
}

/* setPropertyIsEnumerable on the properties dictionary props: only a property it has (avmplus
   InlineHashtable::setAtomPropertyIsEnumerable leaves a missing name alone) */
static void set_enumerable(As3Dict *props, Any name, Any enumerable)
{
	const char *key = any_to_str(name);
	if (props == NULL || !Dict_has(props, key ? key : "null")) {
		return;
	}
	if (any_to_bool(enumerable)) {
		As3Dict *names = dont_enum_names(props, false);
		if (names != NULL) {
			Dict_delete(names, key ? key : "null");
		}
	} else {
		Dict_sets(dont_enum_names(props, true), key ? key : "null", any_bool(true));
	}
}

uint32_t as3_dictDeletes;

bool Dict_delete(As3Dict *d, const char *key)
{
	int32_t i = dict_find(d, key);
	if (i < 0) {
		return true;
	}
	if (dontEnum != NULL) { /* a property made again later is enumerable, as in Flash */
		As3Dict *names = dont_enum_names(d, false);
		if (names != NULL) {
			Dict_delete(names, key);
		}
	}
	d->keys[i] = NULL; /* a hole: skipped by the loops, never reused */
	as3_dictDeletes++;
	d->values[i] = ANY_UNDEF;
	if (d->keyObjects != NULL) {
		d->keyObjects[i] = ANY_UNDEF;
	}
	if (d->buckets != NULL) {
		dict_rehash(d, d->bucketCount);
	}
	return true;
}

/* ---- Function values ----------------------------------------------------------------------------- */

Any any_as_prim(Any v, char kind)
{
	switch (kind) {
	case 'i':
		/* any_is_int checks the range before the cast: a NaN, an Infinity or 3e9 cast to int32_t is undefined in C (audit L3) */
		return any_is_int(v) && !(v.u.n == 0 && signbit(v.u.n)) ? v : ANY_NULL;
	case 'u':
		return v.tag == ANY_T_NUM && v.u.n >= 0 && v.u.n <= 4294967295.0 && v.u.n == as3_floor(v.u.n) && !(v.u.n == 0 && signbit(v.u.n)) ? v : ANY_NULL;
	case 'n':
		return v.tag == ANY_T_NUM ? v : ANY_NULL;
	case 's':
		return v.tag == ANY_T_STR ? v : ANY_NULL;
	case 'b':
		return v.tag == ANY_T_BOOL ? v : ANY_NULL;
	}
	return ANY_NULL;
}

static Any fromCharCode_thunk(void *self, int argc, const Any *argv)
{
	(void)self;
	StrBuf s = {0};
	for (int i = 0; i < argc; i++)
		sb_add(&s, as3_fromCharCode(AS3_INT(any_to_num(argv[i]))));
	return any_str(sb_done(&s));
}

const char *As3_dataRoot = ".";

/* a folder of this name (not a file). Linux opens a folder with fopen "rb", and ftell then says LONG_MAX: a read asked
   for 2^63 bytes and a save's "is there one?" took the folder for it (@save_old on CI, 2026-12-10). Windows and the
   3DS do not open a folder; a stat that fails (a file system without it) is "not a folder" */
static bool is_folder(const char *path)
{
#ifdef _WIN32
	(void)path;
	return false;
#else
	struct stat st;
	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static FILE *open_file(const char *path)
{
	if (is_folder(path)) {
		return NULL;
	}
	return fopen(path, "rb");
}

static const char *read_whole(const char *path)
{
	FILE *f = open_file(path);
	if (f == NULL) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char *s = as3_alloc_atomic((size_t)(n > 0 ? n : 0) + 1);
	size_t got = n > 0 ? fread(s, 1, (size_t)n, f) : 0;
	s[got] = 0;
	fclose(f);
	return s;
}

/* a name for a file in the data folder: letters, digits, - _ . as they are, any other byte as %XX (a
   SharedObject name may hold / :). Every other byte became '_', so "a/b" and "a_b" were one file (code scan
   KS-42). A name of only those characters has the file name it had. legacy: the old name ('_'),
   NativeFile_readDataLegacy. */
static void data_path(char *out, size_t size, const char *name, bool legacy)
{
	char clean[400];
	size_t k = 0;
	for (const char *p = name ? name : ""; *p && k + 4 < sizeof clean; p++) {
		unsigned char ch = (unsigned char)*p;
		if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.') {
			clean[k++] = (char)ch;
		} else if (legacy) {
			clean[k++] = '_';
		} else {
			k += (size_t)snprintf(clean + k, sizeof clean - k, "%%%02X", ch);
		}
	}
	clean[k] = 0;
	snprintf(out, size, "%s/%s.sol", As3_dataRoot, clean);
}

const char *NativeFile_read(const char *path)
{
	if (path == NULL) {
		return NULL;
	}
	while (path[0] == '.' && path[1] == '/')
		path += 2;
	char full[600];
	as3_embed_path(full, sizeof full, path, "");
	return read_whole(full);
}

/* the same file, whole and binary: a text read stops at a NUL byte and changes what is not UTF-8
   (URLStream reads the game's own files) */
static As3Bytes *file_bytes(FILE *in);
As3Bytes *NativeFile_readBytes(const char *path)
{
	if (path == NULL) {
		return NULL;
	}
	while (path[0] == '.' && path[1] == '/') {
		path += 2;
	}
	char full[600];
	as3_embed_path(full, sizeof full, path, "");
	return file_bytes(open_file(full));
}

/* the whole of an open file, which is closed; NULL: none */
static As3Bytes *file_bytes(FILE *in)
{
	if (in == NULL) {
		return NULL;
	}
	As3Bytes *b = As3Bytes_new();
	long size = 0;
	if (fseek(in, 0, SEEK_END) == 0) {
		size = ftell(in);
	}
	if (size < 0) {
		size = 0;
	}
	rewind(in);
	As3Bytes_set_length(b, (uint32_t)size);
	uint32_t pos = 0;
	uint8_t buf[4096];
	for (;;) {
		size_t got = fread(buf, 1, sizeof buf, in);
		if (got == 0) {
			break;
		}
		if (pos + (uint32_t)got > b->length) {
			As3Bytes_set_length(b, pos + (uint32_t)got);
		}
		As3Bytes_copyIn(b, pos, buf, (uint32_t)got);
		pos += (uint32_t)got;
	}
	if (pos < b->length) {
		As3Bytes_set_length(b, pos);
	}
	fclose(in);
	return b;
}

/* sizeOf and readPart: a file read piece by piece (AIR's FileStream). The last one stays open: on the console opening a
   file of the romfs costs more than reading a few KB of it */
static FILE *partFile;
static char partName[600];
static long partSize;

static bool part_open(const char *path)
{
	while (path != NULL && path[0] == '.' && path[1] == '/') {
		path += 2;
	}
	char full[600];
	if (path == NULL) {
		return false;
	}
	as3_embed_path(full, sizeof full, path, "");
	if (partFile != NULL && strcmp(full, partName) == 0) {
		return true;
	}
	FILE *in = open_file(full);
	if (in == NULL) {
		return false;
	}
	if (partFile != NULL) {
		fclose(partFile);
	}
	partFile = in;
	snprintf(partName, sizeof partName, "%s", full);
	partSize = fseek(in, 0, SEEK_END) == 0 ? ftell(in) : 0;
	return true;
}

int32_t NativeFile_sizeOf(const char *path)
{
	return part_open(path) ? (int32_t)partSize : -1;
}

int32_t NativeFile_textBytes(const char *text)
{
	return text != NULL ? (int32_t)strlen(text) : 0;
}

static bool read_part(const char *path, uint32_t at, As3Bytes *into, uint32_t offset, uint32_t n);
bool NativeFile_readPart(const char *path, uint32_t at, As3Bytes *into, uint32_t offset, uint32_t n)
{
	const bool ok = read_part(path, at, into, offset, n);
	if (!ok) { /* (a clip of the timeline is just not there then) */
		as3_report("%s: %u bytes at %u could not be read (error %d)", path != NULL ? path : "a file", (unsigned)n, (unsigned)at, errno);
	}
	return ok;
}
static bool read_part(const char *path, uint32_t at, As3Bytes *into, uint32_t offset, uint32_t n)
{
	if (into == NULL || !part_open(path) || at > (uint32_t)partSize || n > (uint32_t)partSize - at ||
		fseek(partFile, (long)at, SEEK_SET) != 0) {
		return false;
	}
	if (offset + n > into->length) {
		As3Bytes_set_length(into, offset + n);
	}
	uint8_t buf[4096];
	for (uint32_t done = 0; done < n;) {
		uint32_t some = n - done < sizeof buf ? n - done : (uint32_t)sizeof buf;
		if (fread(buf, 1, some, partFile) != some) {
			return false;
		}
		As3Bytes_copyIn(into, offset + done, buf, some);
		done += some;
	}
	return true;
}

static void save_known(const char *path); /* below */
uint32_t NativeFile_opened;
uint64_t NativeFile_frameUs;
uint32_t NativeFile_frameOps;
static uint64_t save_clock(void)
{
	return as3_gc_now_us != NULL ? as3_gc_now_us() : 0;
}
static void save_timed(uint64_t since)
{
	if (as3_gc_now_us != NULL) {
		NativeFile_frameUs += as3_gc_now_us() - since;
	}
	NativeFile_frameOps++;
}
/* WHAT THE SAVES SAY, IN MEMORY. No other program writes them while this one runs, so a save that was written or read once is known: reading it again
   waits for no write in the background and opens no file (@save_memory). The game's thread alone touches this. text: it was written or read as a text (a read as bytes
   may have what no text has); there false: the file does not exist. Large ones are not kept */
#define KEPT_SAVES 96
#define KEPT_LARGEST (128 * 1024)
#define KEPT_BYTES (512 * 1024)
static struct {
	char *path;
	char *data; /* malloc; NULL with there: it exists, its content is not known */
	size_t size;
	bool there, text;
} keptSaves[KEPT_SAVES];
static int keptCount;
static size_t keptBytes;
static bool keptAll; /* every save there was at the start is listed (NativeFile_scan) */

static bool same_file(const char *a, const char *b) /* (the card's file system does not tell large letters from small ones) */
{
	while (*a != 0 && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
		a++, b++;
	}
	return *a == *b;
}

static int kept_at(const char *path)
{
	for (int i = 0; i < keptCount; i++) {
		if (strcmp(keptSaves[i].path, path) == 0) {
			return i;
		}
	}
	return -1;
}

/* data NULL: there or not, no more is known */
static void kept_put(const char *path, const char *data, size_t size, bool there, bool text)
{
	AS3_SKIP_ROOT_ONCE(keptSaves); /* (all of it from malloc) */
	int i = kept_at(path);
	if (i < 0) {
		if (keptCount == KEPT_SAVES) {
			keptAll = keptAll && !there; /* (one that is there is not listed: the others can not be told from it) */
			return;
		}
		const size_t n = strlen(path) + 1;
		char *own = malloc(n);
		if (own == NULL) {
			keptAll = false;
			return;
		}
		memcpy(own, path, n);
		i = keptCount++;
		keptSaves[i].path = own, keptSaves[i].data = NULL, keptSaves[i].size = 0;
	}
	keptBytes -= keptSaves[i].size;
	free(keptSaves[i].data);
	keptSaves[i].data = NULL, keptSaves[i].size = 0, keptSaves[i].there = there, keptSaves[i].text = text;
	if (data != NULL && size <= KEPT_LARGEST && keptBytes + size <= KEPT_BYTES && (keptSaves[i].data = malloc(size + 1)) != NULL) {
		memcpy(keptSaves[i].data, data, size);
		keptSaves[i].data[size] = 0;
		keptSaves[i].size = size, keptBytes += size;
	}
}

static bool save_failed(const char *path);
/* what is known of a file: -1 nothing, 0 it is not there, 1 *data is what it says */
static int kept_look(const char *path, bool asText, const char **data, size_t *size)
{
	const int i = kept_at(path);
	if (i >= 0) {
		if (save_failed(path)) {
			return -1; /* (the card has what it had before that write) */
		}
		if (!keptSaves[i].there) {
			return 0;
		}
		if (keptSaves[i].data == NULL || (asText && !keptSaves[i].text)) {
			return -1;
		}
		*data = keptSaves[i].data, *size = keptSaves[i].size;
		return 1;
	}
	if (!keptAll) {
		return -1;
	}
	for (int k = 0; k < keptCount; k++) {
		if (keptSaves[k].there && same_file(keptSaves[k].path, path)) {
			return -1;
		}
	}
	return 0;
}

static const char *data_read_file(const char *name, bool legacy);
static const char *data_read(const char *name, bool legacy)
{
	uint64_t t0 = save_clock();
	const char *text = data_read_file(name, legacy);
	save_timed(t0);
	return text;
}
static const char *data_read_file(const char *name, bool legacy)
{
	char path[600];
	data_path(path, sizeof path, name, legacy);
	const char *data = NULL;
	size_t size = 0;
	const int known = kept_look(path, true, &data, &size);
	if (known == 0) {
		return NULL;
	}
	if (known > 0) {
		char *copy = as3_alloc_atomic(size + 1);
		memcpy(copy, data, size + 1);
		return copy;
	}
	NativeFile_settle();
	NativeFile_opened++;
	const char *text = read_whole(path);
	if (text == NULL) {
		/* a write stopped between its two renames (power off): the previous file is <name>.sol.old */
		char old[620];
		snprintf(old, sizeof old, "%s.old", path);
		text = read_whole(old);
	} else if (!legacy) {
		save_known(path);
	}
	kept_put(path, text, text != NULL ? strlen(text) : 0, text != NULL, true);
	return text;
}

/* the file under the name the data folder gave it before KS-42 (every other byte '_'): SharedObject reads a
   save of an older name with it (`localPath + "_" + name`, localPath "/"). Not for File: "a/b" would read
   the file "a_b". */
const char *NativeFile_readDataLegacy(const char *name)
{
	return data_read(name, true);
}

const char *NativeFile_readData(const char *name)
{
	return data_read(name, false);
}

/* the saves there are, looked for once: a name that is not among them needs no look at the card */
void NativeFile_scan(void)
{
	const char *names = NativeFile_dataNames();
	keptAll = true;
	while (names != NULL && *names != 0) {
		const char *end = strchr(names, '\n');
		const size_t n = end != NULL ? (size_t)(end - names) : strlen(names);
		char name[400], path[600];
		if (n < sizeof name) {
			memcpy(name, names, n);
			name[n] = 0;
			data_path(path, sizeof path, name, false);
			if (kept_at(path) < 0) {
				kept_put(path, NULL, 0, true, false);
			}
		} else {
			keptAll = false;
		}
		names = end != NULL ? end + 1 : NULL;
	}
}

/* a file of the data folder, open to be read (the previous one when a write was stopped, as data_read_file) */
static FILE *data_open(const char *name)
{
	NativeFile_settle();
	char path[600], old[620];
	data_path(path, sizeof path, name, false);
	NativeFile_opened++;
	FILE *f = open_file(path);
	if (f == NULL) {
		snprintf(old, sizeof old, "%s.old", path);
		f = open_file(old);
	}
	return f;
}

As3Bytes *NativeFile_readDataBytes(const char *name)
{
	uint64_t t0 = save_clock();
	char path[600];
	data_path(path, sizeof path, name, false);
	const char *data = NULL;
	size_t size = 0;
	const int known = kept_look(path, false, &data, &size);
	As3Bytes *b = NULL;
	if (known > 0) {
		b = As3Bytes_new();
		As3Bytes_set_length(b, (uint32_t)size);
		As3Bytes_copyIn(b, 0, data, (uint32_t)size);
	} else if (known < 0) {
		b = file_bytes(data_open(name));
	}
	save_timed(t0);
	return b;
}

int32_t NativeFile_dataSize(const char *name)
{
	char path[600];
	data_path(path, sizeof path, name, false);
	const char *data = NULL;
	size_t size = 0;
	const int known = kept_look(path, false, &data, &size);
	if (known >= 0) {
		return known == 0 ? -1 : (int32_t)size;
	}
	FILE *f = data_open(name);
	if (f == NULL) {
		return -1;
	}
	long n = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
	fclose(f);
	return (int32_t)n;
}

/* the name data_path made the file name `file` from is put on a line of its own; not one of its files: nothing */
static void data_name(StrBuf *out, const char *file)
{
	size_t n = strlen(file);
	if (n < 4 || strcmp(file + n - 4, ".sol") != 0) {
		return;
	}
	if (out->len > 0) {
		sb_add(out, "\n");
	}
	for (size_t i = 0; i < n - 4; i++) {
		unsigned code;
		char one[2] = {file[i], 0};
		if (file[i] == '%' && i + 2 < n && sscanf(file + i + 1, "%2X", &code) == 1) {
			one[0] = (char)code;
			i += 2;
		}
		sb_add(out, one);
	}
}

const char *NativeFile_dataNames(void)
{
	StrBuf out = {0};
	NativeFile_settle();
#ifdef _WIN32
	char all[600];
	struct _finddata_t found;
	snprintf(all, sizeof all, "%s/*.sol", As3_dataRoot);
	intptr_t h = _findfirst(all, &found);
	if (h != -1) {
		do {
			data_name(&out, found.name);
		} while (_findnext(h, &found) == 0);
		_findclose(h);
	}
#else
	DIR *d = opendir(As3_dataRoot);
	if (d != NULL) {
		for (struct dirent *e; (e = readdir(d)) != NULL;) {
			data_name(&out, e->d_name);
		}
		closedir(d);
	}
#endif
	return sb_done(&out);
}

/* the new text goes to <name>.sol.new first and takes the old file's place only when it was written
   and closed whole: "wb" on the save itself emptied it at once, and a short write (card full, removed)
   left a piece of the new save instead of the old one (audit EKT-01, 2026-11-25) */
static bool write_file(const char *path, const char *text, size_t n)
{
	char tmp[620], old[620];
	snprintf(tmp, sizeof tmp, "%s.new", path);
	snprintf(old, sizeof old, "%s.old", path);
	FILE *f = fopen(tmp, "wb");
	if (f == NULL) {
		return false;
	}
	bool ok = fwrite(text ? text : "", 1, n, f) == n;
	ok = fflush(f) == 0 && ok;
	ok = fclose(f) == 0 && ok;
	if (!ok) {
		remove(tmp);
		return false;
	}
	/* rename does not replace a file on Windows (nor on every 3DS file system): the old one steps
	   aside to .old, the new one takes its name, then .old goes. With no <name>.sol, a .old there is
	   the last good save (readData reads it): it stays until the new one has taken its place. Before,
	   it was removed first, and a failed rename then left no save at all (audit DS-01, 2026-11-26). */
	FILE *cur = open_file(path);
	bool had = false;
	if (cur != NULL) {
		fclose(cur);
		remove(old);
		had = rename(path, old) == 0;
	}
	if (rename(tmp, path) != 0) {
		if (had) {
			rename(old, path);
		}
		remove(tmp);
		return false;
	}
	remove(old);
	return true;
}

/* the saves that wait for the background (as3rt.h): the files written in this run, each with its newest text */
void (*NativeFile_wake)(void);
void (*NativeFile_guard)(int lock, bool take);
#define SAVES 16
static struct {
	char path[600];
	char *volatile text; /* waits; NULL: nothing */
	size_t size;         /* its bytes */
	volatile bool failed;
} saves[SAVES];
static int saveCount;
static volatile bool saveBusy;

static void save_guard(int lock, bool take)
{
	if (NativeFile_guard != NULL) {
		NativeFile_guard(lock, take);
	}
}

/* a save read whole in this run: the card is there, so its first write goes to the background too (only the first
   write of a file the run has not read is made at once, to tell a missing card at once). ADAPTATION: a failure of that
   write is told by the next flush (as for any write in the background). Microputt saved its high score at the score
   card: eight file operations on the card in that frame, ~150 ms in Azahar (2026-12-18; T: @save_queue) */
static void save_known(const char *path)
{
	int at = 0;
	while (at < saveCount && strcmp(saves[at].path, path) != 0)
		at++;
	if (at < saveCount || saveCount >= SAVES) {
		return;
	}
	snprintf(saves[at].path, sizeof saves[at].path, "%s", path);
	saves[at].failed = false;
	save_guard(0, true);
	saveCount++;
	save_guard(0, false);
}

bool NativeFile_writeWaiting(void)
{
	save_guard(1, true); /* (a write of the other thread ends first) */
	save_guard(0, true);
	int at = 0;
	while (at < saveCount && saves[at].text == NULL)
		at++;
	char *text = NULL;
	size_t size = 0;
	if (at < saveCount) {
		saveBusy = true;
		text = saves[at].text;
		size = saves[at].size;
		saves[at].text = NULL;
	}
	save_guard(0, false);
	bool any = text != NULL;
	if (any) {
		if (!write_file(saves[at].path, text, size)) {
			saves[at].failed = true;
		}
		free(text);
		saveBusy = false;
	}
	save_guard(1, false);
	return any;
}

void NativeFile_settle(void)
{
	while (NativeFile_writeWaiting()) {
	}
}

bool NativeFile_unsaved(void)
{
	for (int i = 0; i < saveCount; i++)
		if (saves[i].text != NULL) {
			return true;
		}
	return saveBusy;
}

/* did the last write of this file in the background fail? */
static bool save_failed(const char *path)
{
	for (int i = 0; i < saveCount; i++) {
		if (strcmp(saves[i].path, path) == 0) {
			return saves[i].failed;
		}
	}
	return false;
}

static bool write_data(const char *name, const char *text, size_t size);
static bool writeRaw; /* what is written are bytes, perhaps no text */
bool NativeFile_writeData(const char *name, const char *text)
{
	uint64_t t0 = save_clock();
	bool ok = write_data(name, text ? text : "", text ? strlen(text) : 0);
	save_timed(t0);
	return ok;
}

bool NativeFile_writeDataBytes(const char *name, As3Bytes *bytes)
{
	size_t n = bytes != NULL ? bytes->length : 0;
	char *copy = malloc(n + 1);
	if (copy == NULL) {
		return false;
	}
	if (n > 0) {
		As3Bytes_copyOut(bytes, 0, copy, (uint32_t)n);
	}
	uint64_t t0 = save_clock();
	writeRaw = true;
	bool ok = write_data(name, copy, n);
	writeRaw = false;
	save_timed(t0);
	free(copy);
	return ok;
}

static bool write_data(const char *name, const char *text, size_t size)
{
	AS3_SKIP_ROOT_ONCE(saves); /* paths, texts from malloc */
	char path[600];
	data_path(path, sizeof path, name, false);
	int at = 0;
	while (at < saveCount && strcmp(saves[at].path, path) != 0)
		at++;
	/* the first write of a file waits too. ADAPTATION: Flash tells a failed flush at once (Error #2130); here the next
	   flush tells it. A 3DS program runs from its card, so the card is there; that first write in the game's frame was
	   ~136 ms in Azahar (Microputt's first high score, at its score card, 2026-12-18; T: @save_queue) */
	if (NativeFile_wake != NULL && at == saveCount) {
		save_known(path);
	}
	if (NativeFile_wake != NULL && at < saveCount && !saves[at].failed) {
		char *copy = malloc(size + 1);
		if (copy != NULL) {
			memcpy(copy, text, size);
			save_guard(0, true);
			char *before = saves[at].text;
			saves[at].text = copy;
			saves[at].size = size;
			save_guard(0, false);
			free(before);
			NativeFile_wake();
			kept_put(path, text, size, true, memchr(text, 0, size) == NULL && !writeRaw);
			return true;
		}
	}
	NativeFile_settle();
	save_guard(1, true);
	bool ok = write_file(path, text, size);
	save_guard(1, false);
	if (ok) {
		kept_put(path, text, size, true, memchr(text, 0, size) == NULL && !writeRaw);
	}
	if (at < saveCount) {
		saves[at].failed = !ok;
	} else if (ok && NativeFile_wake != NULL && saveCount < SAVES) {
		snprintf(saves[at].path, sizeof saves[at].path, "%s", path);
		save_guard(0, true);
		saveCount++;
		save_guard(0, false);
	}
	return ok;
}

/* File.deleteFile / moveTo: the file goes (it was emptied before, and an empty file still exists;
   audit AUD-039, T_AuditFile) */
bool NativeFile_deleteData(const char *name)
{
	NativeFile_settle();
	char path[600];
	data_path(path, sizeof path, name, false);
	char old[620];
	snprintf(old, sizeof old, "%s.old", path);
	bool hadOld = remove(old) == 0; /* else readData would bring it back */
	const bool gone = remove(path) == 0;
	kept_put(path, NULL, 0, false, false);
	return gone || hadOld;
}

/* SharedObject's text form of a ByteArray: its bytes as lower-case hex digits, at once. The AS3 loop made a
   two-character string per byte and an Array of them (Snailiad's save: 40 % of the save frame's
   allocations; audit, 2026-11-26) */
const char *NativeFile_hexOf(Any bytes)
{
	static const char digits[] = "0123456789abcdef";
	As3Bytes *b = bytes.tag == ANY_T_OBJ && bytes.u.p != NULL && as3_is_bytes_class(((As3Object *)bytes.u.p)->klass) ? bytes.u.p : NULL;
	if (b == NULL) {
		return NULL;
	}
	char *out = as3_alloc_atomic((size_t)b->length * 2 + 1);
	for (uint32_t i = 0; i < b->length; i++) {
		unsigned char c = (unsigned char)As3Bytes_get(b, (int32_t)i);
		out[i * 2] = digits[c >> 4];
		out[i * 2 + 1] = digits[c & 15];
	}
	out[(size_t)b->length * 2] = '\0';
	return out;
}

static int hex_digit(unsigned char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* ... and back: `count` bytes from the hex digits at UTF-16 position `at` of s, in a new ByteArray at
   position 0. null when one of them is not a hex digit or the text ends first: the caller then reads them
   as before (parseInt's rules for such text) */
Any NativeFile_bytesOfHex(const char *s, int32_t at, int32_t count)
{
	if (s == NULL || at < 0 || count < 0) {
		return ANY_NULL;
	}
	int32_t b0 = byte_of(s, at);
	size_t len = strlen(s);
	if ((size_t)b0 > len || len - (size_t)b0 < (size_t)count * 2) {
		return ANY_NULL;
	}
	const unsigned char *p = (const unsigned char *)s + b0;
	for (int32_t i = 0; i < count * 2; i++)
		if (hex_digit(p[i]) < 0) {
			return ANY_NULL;
		}
	As3Bytes *out = As3Bytes_new();
	As3Bytes_set_length(out, (uint32_t)count);
	for (int32_t i = 0; i < count; i++)
		As3Bytes_set(out, i, hex_digit(p[i * 2]) << 4 | hex_digit(p[i * 2 + 1]));
	out->position = 0;
	return any_obj(out);
}

/* lib EventDispatcher: an error no listener caught. Flash Player (release) goes on silently; one line
   on stderr per different message (the first 50), so a test still sees it */
void NativeErrorLog_uncaught(Any error)
{
	/* each different message once with the time it first came, then again at its 10th, 100th, 1000th...
	   time, with the count: a message that comes every frame is told apart from one that came once
	   (audit OF-02, 2026-11-25). The texts are the C heap's (a static array is not a collector root). */
	static char *seen[50];
	static uint32_t times[50];
	static int seenCount;
	const char *text = any_String(error);
	text = text != NULL ? text : "null";
	for (int i = 0; i < seenCount; i++)
		if (strcmp(seen[i], text) == 0) {
			uint32_t n = ++times[i];
			if (n == 10 || n == 100 || n == 1000 || n == 10000 || n == 100000) {
				fprintf(stderr, "as3: uncaught error in an event listener, %lu times so far (now t=%ld ms): %s\n",
					(unsigned long)n, (long)as3_getTimer(), text);
			}
			return;
		}
	if (seenCount >= 50) {
		return;
	}
	size_t len = strlen(text);
	seen[seenCount] = malloc(len + 1);
	if (seen[seenCount] == NULL) {
		return;
	}
	memcpy(seen[seenCount], text, len + 1);
	times[seenCount++] = 1;
	fprintf(stderr, "as3: uncaught error in an event listener (Flash Player goes on; first at t=%ld ms): %s\n",
		(long)as3_getTimer(), text);
	if (as3_problemHook != NULL) {
		as3_problemHook("error", text);
	}
}

void NativeGc_frameEnd(void)
{
	as3_gc_minor_at_safe_point();
}
void NativeGc_markBegin(void)
{
	as3_gc_test_marking(true);
}
bool NativeGc_asked(void)
{
	return as3_gc_asked;
}
void NativeGc_markEnd(void)
{
	as3_gc_test_marking(false);
}
Number As3_memoryShown = -1;
Number NativeGc_memoryUsed(void)
{
	if (As3_memoryShown >= 0) {
		return As3_memoryShown;
	}
	return (Number)as3_gc_lastLiveKB * 1024 + (Number)as3_gc_sinceLast;
}
Number NativeGc_memoryTaken(void)
{
	Number used = NativeGc_memoryUsed(), taken = as3_gc_paged_alloc != NULL ? (Number)as3_gc_pool_bytes() : 0;
	return taken > used ? taken : used;
}
/* as3rt.h: the wall clock of a recorded play */
int64_t As3_dateStart = -1;
void (*as3_problemHook)(const char *kind, const char *text);

/* as3rt.h NativeText_lang: two tables (the console's English, the chosen language), each its file's copy with the
   ids and the texts in it, sorted by id; a cache of the answers by the id's address (as2c writes each id as a string
   literal: one address a place), so a text set every frame is looked up once */
typedef struct {
	char *data;
	const char **ids, **texts;
	uint32_t count;
} LangTable;
static LangTable langTables[2];
/* the tables before the last NativeText_setTable of each slot: a text the game took from one may still be in an object
   until the game is started again (platform/flash: a language chosen), so they go one table later */
static LangTable langOld[2];
static bool langAny;
#define LANG_CACHE 1024u
static struct {
	const char *id, *text; /* text NULL: no table has the id */
} langCache[LANG_CACHE];
char NativeText_language[8];

static void lang_unescape(char *s)
{
	char *w = s;
	for (const char *r = s; *r; r++) {
		if (r[0] == '\\' && r[1] != 0) {
			r++;
			*w++ = *r == 'n' ? '\n' : *r == 't' ? '\t' : *r == 'r' ? '\r' : *r;
		} else {
			*w++ = *r;
		}
	}
	*w = 0;
}

bool NativeText_setTable(int slot, const char *text)
{
	if (slot < 0 || slot > 1) {
		return false;
	}
	LangTable *t = &langTables[slot];
	LangTable *old = &langOld[slot];
	free(old->data), free(old->ids), free(old->texts);
	*old = *t;
	memset(t, 0, sizeof *t);
	memset(langCache, 0, sizeof langCache);
	langAny = langTables[0].count + langTables[1].count > 0;
	if (text == NULL || text[0] == 0) {
		return true;
	}
	size_t n = strlen(text);
	uint32_t lines = 1;
	for (size_t i = 0; i < n; i++) {
		lines += text[i] == '\n';
	}
	t->data = malloc(n + 1);
	t->ids = malloc(sizeof *t->ids * lines);
	t->texts = malloc(sizeof *t->texts * lines);
	if (t->data == NULL || t->ids == NULL || t->texts == NULL) {
		free(t->data), free(t->ids), free(t->texts);
		memset(t, 0, sizeof *t);
		return false;
	}
	memcpy(t->data, text, n + 1);
	for (char *line = t->data; line != NULL && *line;) {
		char *end = strchr(line, '\n');
		if (end != NULL) {
			*end = 0;
		}
		size_t len = strlen(line);
		if (len > 0 && line[len - 1] == '\r') {
			line[len - 1] = 0;
		}
		if (line[0] != 0 && line[0] != '#') {
			char *tab = strchr(line, '\t');
			if (tab == NULL) {
				fprintf(stderr, "lang: a line without a tab: %.60s\n", line);
				free(t->data), free(t->ids), free(t->texts);
				memset(t, 0, sizeof *t);
				langAny = langTables[0].count + langTables[1].count > 0;
				return false;
			}
			*tab = 0;
			lang_unescape(tab + 1);
			t->ids[t->count] = line;
			t->texts[t->count++] = tab + 1;
		}
		line = end != NULL ? end + 1 : NULL;
	}
	langAny = langTables[0].count + langTables[1].count > 0;
	return true;
}

static const char *lang_find(const LangTable *t, const char *id)
{
	uint32_t lo = 0, hi = t->count;
	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2;
		int d = strcmp(t->ids[mid], id);
		if (d == 0) {
			return t->texts[mid];
		}
		if (d < 0) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	return NULL;
}

/* the tables' text of id (the chosen language, then en), NULL when neither names it */
static const char *lang_text(const char *id)
{
	if (!langAny || id == NULL) {
		return NULL;
	}
	uint32_t h = (uint32_t)(((uintptr_t)id >> 2) * 2654435761u) % LANG_CACHE;
	for (uint32_t k = 0; k < 8; k++) {
		uint32_t i = (h + k) % LANG_CACHE;
		if (langCache[i].id == id) {
			return langCache[i].text;
		}
		if (langCache[i].id == NULL) {
			const char *found = lang_find(&langTables[1], id);
			if (found == NULL) {
				found = lang_find(&langTables[0], id);
			}
			langCache[i].id = id;
			langCache[i].text = found;
			return found;
		}
	}
	/* (a full neighbourhood: looked up without the cache) */
	const char *found = lang_find(&langTables[1], id);
	if (found == NULL) {
		found = lang_find(&langTables[0], id);
	}
	return found;
}

const char *NativeText_lang(const char *id, const char *text)
{
	const char *found = lang_text(id);
	return found != NULL ? found : text;
}

/* the n-th (from 1) part of a chain that is not a literal ('V' in mask), as text; NULL: there is none */
static const char *lang_hole(const As3List *list, const char *mask, long n, bool *found)
{
	long seen = 0;
	for (uint32_t i = 0; i < list->length && mask[i] != 0; i++) {
		if (mask[i] == 'V' && ++seen == n) {
			*found = true;
			const char *s = any_String(LIST_AT(list, i));
			return s != NULL ? s : "";
		}
	}
	*found = false;
	return NULL;
}

const char *NativeText_langParts(const char *id, Any parts, const char *mask)
{
	if (parts.tag != ANY_T_OBJ || !as3_is_list_class(((const As3Object *)parts.u.p)->klass) || mask == NULL) {
		return "";
	}
	const As3List *list = parts.u.p;
	const char *found = lang_text(id);
	if (found == NULL) { /* the code's own text: the parts joined, as its "+" did */
		const char *s = "";
		for (uint32_t i = 0; i < list->length; i++) {
			s = AS3_CAT(s, any_to_str(LIST_AT(list, i)));
		}
		return s;
	}
	/* the table's text, "{n}" the n-th part that is not a literal; "{{" a "{" */
	size_t len = 0;
	for (int pass = 0; pass < 2; pass++) {
		char *out = pass == 1 ? as3_alloc_atomic_young(len + 1) : NULL;
		size_t at = 0;
		for (const char *p = found; *p;) {
			const char *piece = p;
			size_t k = 1;
			if (p[0] == '{' && p[1] == '{') {
				p += 2;
			} else if (p[0] == '{' && p[1] >= '1' && p[1] <= '9') {
				char *end;
				long n = strtol(p + 1, &end, 10);
				bool foundHole = false;
				const char *hole = *end == '}' ? lang_hole(list, mask, n, &foundHole) : NULL;
				if (foundHole) {
					piece = hole != NULL ? hole : "";
					k = strlen(piece);
					p = end + 1;
				} else {
					p++;
				}
			} else {
				p++;
			}
			if (out != NULL) {
				memcpy(out + at, piece, k);
			}
			at += k;
		}
		if (out != NULL) {
			out[at] = 0;
			return out;
		}
		len = at;
	}
	return found;
}

void NativeText_useLanguage(const char *code)
{
	snprintf(NativeText_language, sizeof NativeText_language, "%s", code != NULL ? code : "");
}

#ifdef _WIN32
/* declared here: <windows.h> has a Rectangle and a Point of its own */
__declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned int codePage, unsigned long flags, const char *text,
	int length, wchar_t *out, int room);
__declspec(dllimport) int __stdcall WideCharToMultiByte(unsigned int codePage, unsigned long flags,
	const wchar_t *text, int length, char *out, int room, const char *missing, int *usedMissing);

/* the PC program's fopen reads a path in the ANSI code page, an embedded file's name is UTF-8 (FFDec's
   `§1_png§.png`, T_EmbedName): the name in that code page; unchanged when it is ASCII or does not fit it.
   The 3DS and Linux take UTF-8 as it is. */
static const char *ansi_name(const char *name, char *out, int room)
{
	const char *p = name;
	while (*p != '\0' && (unsigned char)*p < 128) {
		p++;
	}
	wchar_t wide[512];
	if (*p != '\0' && MultiByteToWideChar(65001, 0, name, -1, wide, 512) > 0 &&
		WideCharToMultiByte(0, 0, wide, -1, out, room, NULL, NULL) > 0) {
		return out;
	}
	return name;
}
#endif

const char *as3_embed_rel(const char *name)
{
	while (name[0] == '/' || (name[0] == '.' && name[1] == '/'))
		name += name[0] == '/' ? 1 : 2;
	return name;
}

/* ROMFS file names made by makerom on Linux: it writes a UTF-8 name's byte count where the UTF-16 length
   belongs (oschar.c os_strlen), so a name with a byte >= 128 (Naya's Quest's § sound and picture names) gets an
   entry the console's ROMFS never finds (libctru compares name lengths; 2026-12-19). tools/port.py safe_romfs,
   for a .cia, stages every file under its ASCII name with bytes outside printable ASCII (and %) as %XX;
   as3_embed_path tries that name before the name as written. */
static void embed_safe_rel(char *out, size_t room, const char *rel)
{
	static const char hex[] = "0123456789ABCDEF";
	size_t k = 0;
	for (const unsigned char *p = (const unsigned char *)rel; *p != 0; p++) {
		unsigned char c = *p;
		if (c >= 32 && c < 127 && c != '%') {
			if (k + 1 >= room) {
				break;
			}
			out[k++] = (char)c;
		} else {
			if (k + 3 >= room) {
				break;
			}
			out[k++] = '%', out[k++] = hex[c >> 4], out[k++] = hex[c & 15];
		}
	}
	out[k] = 0;
}

void as3_embed_path(char *out, size_t room, const char *name, const char *suffix)
{
	const char *raw = as3_embed_rel(name);
	const char *rel = raw;
	char safe[600];
	embed_safe_rel(safe, sizeof safe, raw);
	bool safeDiff = strcmp(safe, raw) != 0;
#ifdef _WIN32
	char ansi[512];
	rel = ansi_name(rel, ansi, sizeof ansi);
#endif
	if (NativeText_language[0] != 0) {
		if (safeDiff) {
			snprintf(out, room, "%s/lang/%s/%s%s", Embed_root, NativeText_language, safe, suffix);
			FILE *f = fopen(out, "rb");
			if (f != NULL) {
				fclose(f);
				return;
			}
		}
		snprintf(out, room, "%s/lang/%s/%s%s", Embed_root, NativeText_language, rel, suffix);
		FILE *f = fopen(out, "rb");
		if (f != NULL) {
			fclose(f);
			return;
		}
	}
	if (safeDiff) {
		snprintf(out, room, "%s/%s%s", Embed_root, safe, suffix);
		FILE *f = fopen(out, "rb");
		if (f != NULL) {
			fclose(f);
			return;
		}
	}
	snprintf(out, room, "%s/%s%s", Embed_root, rel, suffix);
}

Number NativeClock_now(void)
{
	/* seconds from the C library; the milliseconds within the second from the frame clock */
	if (As3_dateStart >= 0) {
		return (Number)(As3_dateStart + as3_getTimer());
	}
	return (Number)time(NULL) * 1000.0 + (Number)(as3_getTimer() % 1000);
}

Any as3_fromCharCode_value(void)
{
	return any_fn4(NULL, (void *)as3_fromCharCode, fromCharCode_thunk, 0);
}

As3List *List_toVector(const As3List *src, const char *t)
{
	List_whole(src);
	int kind = 0; /* 0 = other, 1 = Number, 2 = int, 3 = uint, 4 = String, 5 = Boolean */
	if (strcmp(t, "Number") == 0) {
		kind = 1;
	} else if (strcmp(t, "int") == 0) {
		kind = 2;
	} else if (strcmp(t, "uint") == 0) {
		kind = 3;
	} else if (strcmp(t, "String") == 0) {
		kind = 4;
	} else if (strcmp(t, "Boolean") == 0) {
		kind = 5;
	}
	uint32_t n = src != NULL ? src->length : 0;
	if (kind == 1) {
		As3List *out = Vector_make(List_newNums(), false);
		if (n > 0) {
			if (src->compact == 5) {
				list_reserve_to(out, n, true);
				memcpy(out->items, src->items, (size_t)n * sizeof(float));
				out->length = n;
				return out;
			}
			out->compact = 2;
			list_reserve_to(out, n, true);
			double *dst = (double *)(void *)out->items;
			if (src->compact == 2) {
				memcpy(dst, src->items, (size_t)n * sizeof(double));
			} else if (src->compact == 3) {
				const int32_t *si = (const int32_t *)(const void *)src->items;
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = (Number)si[i];
				}
			} else if (src->compact == 4) {
				const uint32_t *su = (const uint32_t *)(const void *)src->items;
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = (Number)su[i];
				}
			} else {
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = any_to_num(LIST_AT(src, i));
				}
			}
			out->length = n;
		}
		return out;
	}
	if (kind == 2) {
		As3List *out = Vector_make(List_newInts(), false);
		if (n > 0) {
			list_reserve_to(out, n, true);
			int32_t *dst = (int32_t *)(void *)out->items;
			if (src->compact == 3 || src->compact == 4) {
				memcpy(dst, src->items, (size_t)n * sizeof(int32_t));
			} else if (src->compact == 5) {
				const float *sf = (const float *)(const void *)src->items;
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = AS3_INT((Number)sf[i]);
				}
			} else if (src->compact == 2) {
				const double *sd = (const double *)(const void *)src->items;
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = AS3_INT(sd[i]);
				}
			} else {
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = AS3_INT(any_to_num(LIST_AT(src, i)));
				}
			}
			out->length = n;
		}
		return out;
	}
	if (kind == 3) {
		As3List *out = Vector_make(List_newUints(), false);
		if (n > 0) {
			list_reserve_to(out, n, true);
			uint32_t *dst = (uint32_t *)(void *)out->items;
			if (src->compact == 3 || src->compact == 4) {
				memcpy(dst, src->items, (size_t)n * sizeof(uint32_t));
			} else if (src->compact == 5) {
				const float *sf = (const float *)(const void *)src->items;
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = (uint32_t)AS3_INT((Number)sf[i]);
				}
			} else if (src->compact == 2) {
				const double *sd = (const double *)(const void *)src->items;
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = (uint32_t)AS3_INT(sd[i]);
				}
			} else {
				for (uint32_t i = 0; i < n; i++) {
					dst[i] = (uint32_t)AS3_INT(any_to_num(LIST_AT(src, i)));
				}
			}
			out->length = n;
		}
		return out;
	}
	As3List *out = Vector_make(List_new(), false);
	if (n > 0) {
		list_reserve_to(out, n, true);
		for (uint32_t i = 0; i < n; i++) {
			Any v = LIST_AT(src, i);
			if (kind == 4) {
				v = any_str(any_coerce_str(v));
			} else if (kind == 5) {
				v = any_bool(any_to_bool(v));
			}
			List_push(out, v);
		}
	}
	return out;
}

Any as3_as_value(Any value, Any classValue)
{
	return as3_is_value(value, classValue) ? value : ANY_NULL;
}

void *as3_cast_fail(Any value, const char *name)
{
	const char *what = any_to_str(value);
	as3_throw(as3_make_error("TypeError", AS3_CAT("Error #1034: Type Coercion failed: cannot convert ", what != NULL ? what : "null", " to ", name, "."), 1034));
	return NULL;
}

bool as3_is_value(Any value, Any classValue)
{
	/* a class the runtime names by a string, or its class object without a C class (as3_builtin_class:
	   int, String...; code scan KS-07) */
	const char *n = classValue.tag == ANY_T_STR ? classValue.u.s :
		classValue.tag == ANY_T_CLASS && (const As3Class *)classValue.u.p >= builtinMade &&
		(const As3Class *)classValue.u.p < builtinMade + builtinMadeCount ? ((const As3Class *)classValue.u.p)->name : NULL;
	if (classValue.tag == ANY_T_CLASS && classValue.u.p == (void *)&As3Dict_class) {
		n = "Object";
	}
	if (n != NULL) {
		if (!strcmp(n, "Number")) { return value.tag == ANY_T_NUM; }
		if (!strcmp(n, "int")) { return any_is_int(value); }
		if (!strcmp(n, "uint")) { return value.tag == ANY_T_NUM && value.u.n >= 0 && value.u.n <= 4294967295.0 && value.u.n == as3_floor(value.u.n); }
		if (!strcmp(n, "String")) { return value.tag == ANY_T_STR; }
		if (!strcmp(n, "Boolean")) { return value.tag == ANY_T_BOOL; }
		if (!strcmp(n, "Object")) { return value.tag != ANY_T_UNDEF && value.tag != ANY_T_NULL; }
		if (!strcmp(n, "Dictionary")) { return value.tag == ANY_T_OBJ && as3_is(value.u.p, &As3Dict_class); }
	}
	const void *k = any_to_classref(classValue);
	if (n != NULL && strcmp(n, "Class") == 0) {
		return value.tag == ANY_T_CLASS;
	}
	if (k != NULL && any_is_geom(value)) { /* no class of its own: by the name */
		const char *name = ((const As3Class *)k)->name;
		return name != NULL && strcmp(name, any_className(value)) == 0;
	}
	if (k == NULL || value.tag != ANY_T_OBJ) {
		return false;
	}
	if (as3_is(value.u.p, (const As3Class *)k)) {
		return true;
	}
	for (const As3InterfaceInfo *i = As3_interfaceTable; i != NULL && i->klass != NULL; i++) {
		if (i->klass == k) {
			return i->is(value.u.p);
		}
	}
	return false;
}

Any any_fn4(const void *self, void *fn, As3Thunk thunk, int32_t length)
{
	if (fn == NULL) {
		return ANY_NULL;
	}
	As3Closure *c = as3_alloc_obj(sizeof *c);
	c->klass = &As3Closure_class;
	c->self = (void *)self;
	c->fn = fn;
	c->thunk = thunk;
	c->length = length;
	return any_obj(c);
}

/* new Function(): a function that does nothing and answers undefined, as in Flash. new Function("body")
   is EvalError #1066 there, since Flash Player compiles no code at run time (avmplus FunctionClass) */
static void fn_empty(void *penv)
{
	(void)penv;
}

static Any fn_empty_thunk(void *penv, int argc, const Any *argv)
{
	(void)penv, (void)argc, (void)argv;
	return ANY_UNDEF;
}

Any as3_new_function(int32_t argc)
{
	if (argc > 0) {
		as3_throw(as3_make_error("EvalError", "Error #1066: The form function('function body') is not supported.", 1066));
	}
	return any_fn4(NULL, (void *)fn_empty, fn_empty_thunk, 0);
}

/* a built-in method taken as a value (arr.splice, "x".charAt): bound to its object, like the translated
   methods' closures; calling it (also through call / apply) dispatches the method on that object */
typedef struct As3BoundMethod {
	AS3_OBJECT_FIELDS
	Any object;
	const char *name;
} As3BoundMethod;
static const As3Class as3_bound_method_class = {"Function", NULL, NULL};

static Any bound_method_thunk(void *self, int argc, const Any *argv)
{
	As3BoundMethod *m = self;
	return dyn_callv_in(AS3_SCOPE_ALL, m->object, m->name, argc, argv);
}

Any as3_bound_method(Any object, const char *name)
{
	As3BoundMethod *m = as3_alloc_obj(sizeof *m);
	m->klass = &as3_bound_method_class;
	m->object = object;
	m->name = name;
	return any_fn4(m, (void *)as3_bound_method, bound_method_thunk, -1);
}

/* A static method as a value (`FlxU.solveXCollision`, self NULL): one Function for each method, as in
   Flash (`C.m === C.m`). Flixel's collide gave two of them to the quad tree at every call: 219 936 new
   closures in a Snailiad replay (audit CALLBACK_CARPISMA_FONT_SES, 2026-11-26). A method of an object is
   not kept here (that would keep the object alive), nor a function expression (any_fn4 with its length:
   each evaluation is a new Function in AS3). The table is a root; a slot taken by another method is
   replaced (the old value stays valid wherever it was kept). */
enum { STATIC_FNS = 128 };
static As3Closure *staticFns[STATIC_FNS];

Any any_fn3(const void *self, void *fn, As3Thunk thunk)
{
	if (self != NULL || fn == NULL) {
		return any_fn4(self, fn, thunk, -1);
	}
	static bool rooted = false;
	if (!rooted) {
		as3_gc_add_root(staticFns, sizeof staticFns);
		rooted = true;
	}
	uintptr_t h = (uintptr_t)fn;
	As3Closure **slot = &staticFns[(h >> 2 ^ h >> 9) % STATIC_FNS];
	As3Closure *c = *slot;
	/* its thunk is filled in at its first call (callv_this): a NULL one asked for is the same method */
	if (c == NULL || c->fn != fn || (thunk != NULL && c->thunk != thunk)) {
		c = any_fn4(NULL, fn, thunk, -1).u.p;
		*slot = c;
	}
	return any_obj(c);
}

/* ---- NativeWeak (tools/as2c/lib_native/NativeWeak.as): a listener whose object is held weakly ------
   A method closure (length -1: made by any_fn3 for obj.method) is kept as its function plus a weak cell
   (as3gc.c AS3_GC_WEAK) for its object: once nothing else holds the object, the collection clears the
   cell and the listener is gone (flash.events.EventDispatcher: useWeakReference, and the Stage's method
   listeners). A function expression is not a method closure: NULL, the caller keeps it strongly. */
typedef struct WeakListener {
	void **cell;    /* AS3_GC_WEAK block: the object */
	void *fn;
	As3Thunk thunk;
} WeakListener;

Any NativeWeak_hold(Any listener)
{
	if (listener.tag != ANY_T_OBJ || listener.u.p == NULL || ((As3Object *)listener.u.p)->klass != &As3Closure_class) {
		return ANY_NULL;
	}
	As3Closure *c = listener.u.p;
	if (c->length != -1 || c->self == NULL) {
		return ANY_NULL;
	}
	WeakListener *w = as3_alloc(sizeof *w);
	w->cell = as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
	*w->cell = c->self;
	w->fn = c->fn;
	w->thunk = c->thunk;
	return any_raw(w);
}

Any NativeWeak_get(Any holder)
{
	WeakListener *w = holder.tag == ANY_T_RAW ? holder.u.p : NULL;
	if (w == NULL || *w->cell == NULL) {
		return ANY_NULL;
	}
	return any_fn3(*w->cell, w->fn, w->thunk);
}

bool NativeWeak_same(Any holder, Any listener)
{
	WeakListener *w = holder.tag == ANY_T_RAW ? holder.u.p : NULL;
	if (w == NULL || listener.tag != ANY_T_OBJ || listener.u.p == NULL || ((As3Object *)listener.u.p)->klass != &As3Closure_class) {
		return false;
	}
	As3Closure *c = listener.u.p;
	return *w->cell != NULL && c->self == *w->cell && c->fn == w->fn;
}

Any NativeWeak_cell(Any o)
{
	if (o.tag != ANY_T_OBJ || o.u.p == NULL) {
		return ANY_NULL;
	}
	void **cell = as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
	*cell = o.u.p;
	return any_raw(cell);
}

Any NativeWeak_peek(Any cell)
{
	void *p = cell.tag == ANY_T_RAW && cell.u.p != NULL ? *(void **)cell.u.p : NULL;
	return p != NULL ? any_obj(p) : ANY_NULL;
}

bool NativeWeak_reached(Any o)
{
	return o.tag != ANY_T_OBJ || as3_gc_reached(o.u.p);
}

int32_t NativeWeak_collections(void)
{
	return (int32_t)as3_gc_runs;
}

void NativeWeak_ask(void)
{
	as3_gc_asked = true;
}

/* A NAME NOBODY DECLARED IS A PLACE ON THE GLOBAL OBJECT, FOR EVER. Waterlollies' plants write `n = leafs[i]` in every frame: the scene
   was long gone from the timeline, but its own last leaf held it, and it went on drawing two 720x576 canvases to the end of the
   film, or until a collection came just when `n` was a leaf already taken out (in two of seven plays in Azahar it did not: 25 -> 2
   fps, 2026-12-25). Such a name is laid aside for one whole collection between two frames: what something else holds is put back */
#ifdef _MSC_VER
#define ASIDE_NOINLINE __declspec(noinline)
#else
#define ASIDE_NOINLINE __attribute__((noinline))
#endif
#define ASIDE_MOST 8
static const char *asideNames[ASIDE_MOST];
static int asideCount;

Any NativeWeak_globals(bool make)
{
	return make ? as3_global() : globalObject != NULL ? any_obj(globalObject) : ANY_NULL;
}

static ASIDE_NOINLINE void aside_take(void ***cells)
{
	for (int i = 0; i < asideCount; i++) {
		const Any v = Dict_get(globalObject, any_str(asideNames[i]));
		cells[i] = NULL;
		if (v.tag == ANY_T_OBJ && v.u.p != NULL) {
			cells[i] = as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
			*cells[i] = v.u.p;
			Dict_set(globalObject, any_str(asideNames[i]), ANY_NULL);
		}
	}
}

static void aside_run(void (*collect)(void))
{
	void **cells[ASIDE_MOST];
	if (asideCount == 0 || globalObject == NULL) {
		return;
	}
	aside_take(cells);
	as3_gc_cause = "a scene held by a name nobody declared";
	collect();
	for (int i = 0; i < asideCount; i++) {
		if (cells[i] != NULL && *cells[i] != NULL) {
			Dict_set(globalObject, any_str(asideNames[i]), any_obj(*cells[i]));
		}
	}
	asideCount = 0;
}

static void aside_now(void)
{
	aside_run(as3_gc_collect);
}

/* (the tests' collector may be off, or in the middle of a marking) */
static void aside_whole(void)
{
	as3_gc_test_marking(true);
	as3_gc_test_marking(false);
}

void NativeGc_globalsAside(void)
{
	as3_gc_test_marking(false);
	aside_run(aside_whole);
}

void NativeWeak_globalAside(const char *name)
{
	static bool rooted;
	if (!rooted) {
		rooted = true;
		as3_gc_add_root(asideNames, sizeof asideNames);
	}
	if (asideCount < ASIDE_MOST) {
		asideNames[asideCount++] = name;
		as3_gc_aside = aside_now;
	}
}

/* (one that marks now may have reached it already) */
int32_t NativeWeak_surelyAt(void)
{
	return (int32_t)as3_gc_runs + (as3_gc_marking ? 2 : 1);
}

static Any as3_this_next = {0};

Any as3_take_this(void)
{
	Any t = as3_this_next;
	as3_this_next = ANY_UNDEF;
	return t;
}

static As3Closure *closure_of(Any a)
{
	if (a.tag == ANY_T_OBJ && ((As3Object *)a.u.p)->klass == &As3Closure_class) {
		return a.u.p;
	}
	return NULL;
}

void *as3_closure_self(Any a)
{
	As3Closure *c = closure_of(a);
	return c ? c->self : NULL;
}

void *as3_closure_fn(Any a)
{
	As3Closure *c = closure_of(a);
	return c ? c->fn : NULL;
}

static void as3_tramp0(void *closure)
{
	any_callv(any_obj(closure), 0, NULL);
}

static bool as3_tramp2(void *closure, void *a, void *b)
{
	Any args[2] = {any_obj(a), any_obj(b)};
	return any_to_bool(any_callv(any_obj(closure), 2, args));
}

static void as3_trampAnim(void *closure, const char *name, uint32_t frame, uint32_t index)
{
	Any args[3] = {any_str(name), any_num(frame), any_num(index)};
	any_callv(any_obj(closure), 3, args);
}

As3CallbackRaw as3_to_callback(Any f, int kind)
{
	As3CallbackRaw r = {NULL, NULL};
	As3Closure *c = closure_of(f);
	if (c == NULL) {
		return r;
	}
	r.self = c;
	r.fn = kind == 0 ? (void *)as3_tramp0 : kind == 2 ? (void *)as3_tramp2 : (void *)as3_trampAnim;
	return r;
}

Any as3_callback_value(void *self, void *fn)
{
	if (fn == NULL) {
		return ANY_NULL;
	}
	if (fn == (void *)as3_tramp0 || fn == (void *)as3_tramp2 || fn == (void *)as3_trampAnim) {
		return any_obj(self); /* the closure itself: `tile.callback == TileData.conveyer` compares it */
	}
	return any_fn3(self, fn, NULL);
}

/* the thunk of a method, from the reflection table. Remembered by the function's address: the search
   goes over every method of every class, and it ran at the first call of every new method closure
   (Flixel's collide hands the quad tree a new one each time, PlayState binds a dozen each frame): 5 %
   of Snailiad's play in Azahar (callv_this, 2026-11-26). */
enum { THUNK_CACHE = 1024 };
static struct {
	void *fn;
	As3Thunk thunk;
} thunkCache[THUNK_CACHE];

static As3Thunk thunk_of_fn(void *fn)
{
	AS3_SKIP_ROOT_ONCE(thunkCache); /* code */
	uintptr_t h = (uintptr_t)fn;
	uint32_t k = (uint32_t)((h >> 2) ^ (h >> 12)) % THUNK_CACHE;
	if (thunkCache[k].fn == fn && fn != NULL) {
		return thunkCache[k].thunk;
	}
	As3Thunk found = NULL;
	for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL && found == NULL; ci++)
		for (uint32_t i = 0; i < ci->methodCount; i++)
			if (ci->methods[i].fn == fn) {
				found = ci->methods[i].thunk;
				break;
			}
	thunkCache[k].fn = fn;
	thunkCache[k].thunk = found;
	return found;
}

static Any callv_this(Any f, Any thisArg, int argc, const Any *argv);

Any any_callv(Any f, int argc, const Any *argv)
{
	return callv_this(f, ANY_UNDEF, argc, argv);
}

/* Function.length of a function value */
static int32_t closure_length(As3Closure *c)
{
	if (c->length >= 0) {
		return c->length;
	}
	for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL; ci++)
		for (uint32_t i = 0; i < ci->methodCount; i++)
			if (ci->methods[i].fn == c->fn) {
				return ci->methods[i].length;
			}
	return 0;
}

static bool is_builtin_class(const void *k);
static Any builtin_new(const As3Class *k, int argc, const Any *argv, bool *found);

/* A Class held in a variable and called converts, as Villager(unit) in the source does: a built-in one makes its value, a
   game's class or interface gives the object itself, null for nothing, else TypeError #1034 (Battle Panic, T_CallClassValue) */
static Any class_called(Any klass, int argc, const Any *argv)
{
	if (is_builtin_class(klass.u.p)) {
		bool found;
		Any made = builtin_new(klass.u.p, argc, argv, &found);
		if (found) {
			return made;
		}
	}
	if (argc == 0 || argv[0].tag <= ANY_T_NULL) {
		return ANY_NULL;
	}
	if (!as3_is_value(argv[0], klass)) {
		as3_cast_fail(argv[0], ((const As3Class *)klass.u.p)->name);
	}
	return argv[0];
}

static Any callv_this(Any f, Any thisArg, int argc, const Any *argv)
{
	if (f.tag == ANY_T_CLASS && f.u.p != NULL) {
		return class_called(f, argc, argv);
	}
	As3Closure *c = closure_of(f);
	if (c == NULL) {
		Any out = ANY_UNDEF;
		if (as3_dict_call != NULL && f.tag == ANY_T_OBJ && as3_dict_call(f, thisArg, argc, argv, &out)) {
			return out;
		}
		as3_warn("call of a value that is not a function", any_to_str(f) ? any_to_str(f) : "null");
		return ANY_UNDEF;
	}
	if (c->thunk == NULL) {
		c->thunk = thunk_of_fn(c->fn);
	}
	if (c->thunk != NULL) {
		as3_this_next = thisArg;
		as3_callee = c;
		Any r = c->thunk(c->self, argc, argv);
		as3_this_next = ANY_UNDEF;
		return r;
	}
	if (argc == 0) { /* no description of the function: only the plain callback shape can be called */
		((void (*)(void *))c->fn)(c->self);
		return ANY_UNDEF;
	}
	as3_warn("call of a function value with arguments, but as2c made no thunk for it", "any_call");
	return ANY_UNDEF;
}

/* ---- Math functions as values --------------------------------------------------------------------- */

static Number m_floor(Number a) { return as3_floor(a); }
static Number m_ceil(Number a) { return ceil(a); }
static Number m_round(Number a) { return Math_round(a); }
static Number m_abs(Number a) { return fabs(a); }
static Number m_sqrt(Number a) { return sqrt(a); }
static Number m_sin(Number a) { return sin(a); }
static Number m_cos(Number a) { return cos(a); }
static Number m_tan(Number a) { return tan(a); }
static Number m_asin(Number a) { return asin(a); }
static Number m_acos(Number a) { return acos(a); }
static Number m_atan(Number a) { return atan(a); }
static Number m_exp(Number a) { return exp(a); }
static Number m_log(Number a) { return log(a); }
static Number m_atan2(Number a, Number b) { return atan2(a, b); }
static Number m_pow(Number a, Number b) { return Math_pow(a, b); }
static Number m_min(Number a, Number b) { return Math_min(a, b); }
static Number m_max(Number a, Number b) { return Math_max(a, b); }

static Any math_thunk1(void *self, int argc, const Any *argv)
{
	Number (*f)(Number) = (Number (*)(Number))self;
	return any_num(f(argc > 0 ? any_to_num(argv[0]) : NAN));
}

static Any math_thunk2(void *self, int argc, const Any *argv)
{
	Number (*f)(Number, Number) = (Number (*)(Number, Number))self;
	return any_num(f(argc > 0 ? any_to_num(argv[0]) : NAN, argc > 1 ? any_to_num(argv[1]) : NAN));
}

static Any math_random_thunk(void *self, int argc, const Any *argv)
{
	(void)self, (void)argc, (void)argv;
	return any_num(Math_random());
}

Any as3_math_fn(const char *name)
{
	static const struct { const char *name; void *fn; int args; } fns[] = {
		{"floor", (void *)m_floor, 1}, {"ceil", (void *)m_ceil, 1}, {"round", (void *)m_round, 1},
		{"abs", (void *)m_abs, 1}, {"sqrt", (void *)m_sqrt, 1}, {"sin", (void *)m_sin, 1},
		{"cos", (void *)m_cos, 1}, {"tan", (void *)m_tan, 1}, {"asin", (void *)m_asin, 1},
		{"acos", (void *)m_acos, 1}, {"atan", (void *)m_atan, 1}, {"exp", (void *)m_exp, 1},
		{"log", (void *)m_log, 1}, {"atan2", (void *)m_atan2, 2}, {"pow", (void *)m_pow, 2},
		{"min", (void *)m_min, 2}, {"max", (void *)m_max, 2},
	};
	if (name != NULL && strcmp(name, "random") == 0) {
		return any_fn4(NULL, (void *)Math_random, math_random_thunk, 0);
	}
	for (size_t i = 0; name != NULL && i < sizeof fns / sizeof fns[0]; i++)
		if (strcmp(fns[i].name, name) == 0) {
			/* the C function travels as the closure's self: the thunk calls it */
			return any_fn4(fns[i].fn, fns[i].fn, fns[i].args == 1 ? math_thunk1 : math_thunk2, fns[i].args);
		}
	return ANY_UNDEF;
}

/* ---- XML: as3xml.c (its own file, 2026-12-07) ------------------------------------------------ */

/* ---- ByteArray ----------------------------------------------------------------------------------------- */

/* ---- reflection ------------------------------------------------------------------------------------------ */

static const As3ClassInfo *info_of(const As3Class *klass)
{
	/* the table is searched once per class. Room for the classes of a large game (Big Pixel Racing's filled the 256
	   places there were: every look at a class after that went through all of them and the table, 5% of a race; Azahar,
	   2026-12-22); the place is of the product's high bits (its low ones are only the address's own) */
	enum { SLOT_BITS = 11, SLOTS = 1 << SLOT_BITS };
	static const As3Class *keys[SLOTS];
	static const As3ClassInfo *values[SLOTS];
	uint32_t h = (uint32_t)((uint32_t)((uintptr_t)klass >> 3) * 2654435761u) >> (32 - SLOT_BITS);
	for (uint32_t n = 0; n < SLOTS; n++, h = (h + 1) & (SLOTS - 1)) {
		if (keys[h] == klass) {
			return values[h];
		}
		if (keys[h] == NULL) {
			break;
		}
	}
	const As3ClassInfo *found = NULL;
	for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL; ci++)
		if (ci->klass == klass) {
			found = ci;
			break;
		}
	/* the engine's own classes (flash/flash.c: BitmapData) */
	for (const As3ClassInfo *ci = As3_engineReflectTable; found == NULL && ci != NULL && ci->klass != NULL; ci++)
		if (ci->klass == klass) {
			found = ci;
		}
	if (keys[h] == NULL) {
		keys[h] = klass;
		values[h] = found;
	}
	return found;
}

/* the reflection entry of a class (bytes.c: AMF3 writes an object's public variables) */
const As3ClassInfo *as3_class_info(const As3Class *klass)
{
	return info_of(klass);
}

/* an object of a dynamic class: where its run-time properties are (As3Dict *_dyn), else NULL */
static As3Dict **dyn_slot(void *object, const As3Class *klass)
{
	for (const As3Class *k = klass; k != NULL; k = k->super) {
		const As3ClassInfo *ci = info_of(k);
		if (ci != NULL && ci->dynOffset != 0) {
			return (As3Dict **)((char *)object + ci->dynOffset);
		}
	}
	return NULL;
}

/* the run-time properties of an object of a dynamic class (create: make the dictionary), or NULL */
static As3Dict *listProps; /* the dynamic properties of Arrays, by the list (weak keys): dyn_props */

static As3Dict *dyn_props(void *object, const As3Class *klass, bool create)
{
	As3Dict **slot = dyn_slot(object, klass);
	if (slot == NULL && as3_is_list_class(klass)) {
		As3List *list = object;
		if (list->callee != NULL) { /* a call's `arguments`: now a property like the others */
			Any fn = any_obj(list->callee);
			list->callee = NULL;
			As3Dict *props = dyn_props(object, klass, true);
			Dict_set(props, any_str("callee"), fn);
			set_enumerable(props, any_str("callee"), any_bool(false)); /* no loop visits it */
		}
		/* an Array is a dynamic class: a.foo = 3 is kept (it was lost with a warning: code scan KS-28) */
		if (listProps == NULL) {
			if (!create) {
				return NULL;
			}
			listProps = Dict_newWeak(true);
			as3_gc_add_root(&listProps, sizeof listProps);
		}
		Any v = Dict_get(listProps, any_obj(object));
		if (v.tag == ANY_T_OBJ) {
			return v.u.p;
		}
		if (!create) {
			return NULL;
		}
		As3Dict *d = Dict_new();
		Dict_set(listProps, any_obj(object), any_obj(d));
		return d;
	}
	if (slot == NULL) {
		return NULL;
	}
	if (*slot == NULL && create) {
		AS3_STORE_WB(As3Dict *, *slot, Dict_new());
	}
	return *slot;
}

/* can the code of class `scope` reach a member of class `owner` by name (Flash's namespaces)?
   A private member: only its own class. Protected and internal: taken as reachable (the code of a
   subclass or of the same package, nearly always). hasOwnProperty / in: public members only. */
static bool reachable(char access, const As3Class *owner, const As3Class *scope)
{
	if (access == 0 || scope == AS3_SCOPE_ALL) {
		return true;
	}
	if (scope == AS3_SCOPE_PUBLIC) {
		return false;
	}
	return access != 'p' || scope == owner;
}

/* the field called name of klass or of a superclass that the code of `scope` reaches: a private
   field of a subclass is passed over (the superclass's field of the same name is the one Flash finds) */
/* Lookups by name, remembered: a member read or call by name (dyn_get_in, dyn_callv_in: untyped code,
   `obj[name]`, Flixel's FlxG.keys["LEFT"]) searched every field of the class and of each superclass with
   strcmp, every time. Robot Wants Kitty spent more than half of its game time there (PC --profile,
   2026-11-21: dyn_get_in, find_field, strcmp, strncpy). The class tables never change, so a result (also
   "not there") stays true; the key is the name's TEXT (a name made at run time may be freed and its
   memory reused for another name). */
/* FIND_NO_READ, FIND_NO_WRITE: no field, method, getter (setter) of the class has the name: the object's own property is
   next. Icarus Needs asks its page for 30 of its children by name in every frame, and each was looked for in six ways, one
   of them through every field of MovieClip (a fifth of the frame in Azahar, 2026-12-22) */
enum { FIND_SLOTS = 2048, FIND_NAME = 48, FIND_NO_READ = 7, FIND_NO_WRITE = 8 };
typedef struct {
	const As3Class *klass, *scope;
	uint8_t kind; /* 1 field, 2 static field, 3 method, 4 static method, FIND_NO_READ, FIND_NO_WRITE */
	char name[FIND_NAME];
	const void *result;
} FindCache;
static FindCache findCache[FIND_SLOTS];

static FindCache *find_slot(const As3Class *klass, const char *name, int kind, const As3Class *scope, bool *hit)
{
	uint32_t h = as3_fnv1a_str(name);
	h ^= (uint32_t)((uintptr_t)klass >> 3) * 2654435761u ^ (uint32_t)((uintptr_t)scope >> 3) * 40503u ^ (uint32_t)kind;
	FindCache *e = &findCache[h & (FIND_SLOTS - 1)];
	*hit = e->kind == kind && e->klass == klass && e->scope == scope && strcmp(e->name, name) == 0;
	return e;
}

static void find_remember(FindCache *e, const As3Class *klass, const char *name, int kind, const As3Class *scope, const void *result)
{
	AS3_SKIP_ROOT_ONCE(findCache);
	if (strlen(name) >= FIND_NAME) {
		return; /* a long name: not remembered */
	}
	e->klass = klass, e->scope = scope, e->kind = (uint8_t)kind, e->result = result;
	strcpy(e->name, name);
}

static const As3FieldInfo *find_field_slow(const As3Class *klass, const char *name, bool statics, const As3Class *scope);
static const As3MethodInfo *find_method_slow(const As3Class *klass, const char *name, const As3Class *scope, bool statics);

static const As3FieldInfo *find_field(const As3Class *klass, const char *name, bool statics, const As3Class *scope)
{
	bool hit;
	int kind = statics ? 2 : 1;
	FindCache *e = find_slot(klass, name, kind, scope, &hit);
	if (hit) {
		return e->result;
	}
	const As3FieldInfo *f = find_field_slow(klass, name, statics, scope);
	find_remember(e, klass, name, kind, scope, f);
	return f;
}

static const As3MethodInfo *find_method(const As3Class *klass, const char *name, const As3Class *scope, bool statics)
{
	bool hit;
	int kind = statics ? 4 : 3;
	FindCache *e = find_slot(klass, name, kind, scope, &hit);
	if (hit) {
		return e->result;
	}
	const As3MethodInfo *m = find_method_slow(klass, name, scope, statics);
	find_remember(e, klass, name, kind, scope, m);
	return m;
}

/* the class itself declares a getter or a setter of this name ("get_x", "set_x") */
static bool declares_accessor(const As3ClassInfo *ci, const char *name)
{
	for (uint32_t i = 0; ci != NULL && i < ci->methodCount; i++) {
		const char *m = ci->methods[i].name;
		if (!ci->methods[i].isStatic && (m[0] == 'g' || m[0] == 's') && m[1] == 'e' && m[2] == 't' && m[3] == '_' &&
				strcmp(m + 4, name) == 0) {
			return true;
		}
	}
	return false;
}

/* `over`: a field is not found when a class between klass and the field's own one has a getter or a setter of its name:
   DisplayObject.x is a field of the engine, `override public function set x` of a game's class replaces it. (The physics of
   Big Pixel Racing moves its cars with userData.x = ..: they stood still, 2026-12-22, T_DynAccessorOver) */
static const As3FieldInfo *field_of(const As3Class *klass, const char *name, bool statics, const As3Class *scope, bool over)
{
	bool replaced = false;
	for (const As3Class *k = klass; k != NULL; k = k->super) {
		const As3ClassInfo *ci = info_of(k);
		for (uint32_t i = 0; ci != NULL && i < ci->fieldCount; i++)
			if ((ci->fields[i].address != NULL) == statics && strcmp(ci->fields[i].name, name) == 0 &&
				reachable(ci->fields[i].access, k, scope)) {
				return replaced ? NULL : &ci->fields[i];
			}
		replaced = replaced || (over && !statics && declares_accessor(ci, name));
	}
	return NULL;
}

static const As3FieldInfo *find_field_slow(const As3Class *klass, const char *name, bool statics, const As3Class *scope)
{
	return field_of(klass, name, statics, scope, true);
}

/* lib_native/NativeReflect.as: the public instance variables of the object's class, the parents' first.
   for...in lists only dynamic properties; Flash's SharedObject (AMF) also stores these, so a save
   object of a class of the game (LevelUp's SavData) was written empty (audit AUD-041, T_AuditSave) */
Any NativeReflect_publicVars(Any object)
{
	As3List *out = List_new();
	if (object.tag != ANY_T_OBJ || object.u.p == NULL) {
		return any_obj(out);
	}
	const As3Class *chain[64];
	int n = 0;
	for (const As3Class *k = ((As3Object *)object.u.p)->klass; k != NULL && n < 64; k = k->super)
		chain[n++] = k;
	while (n-- > 0) {
		const As3ClassInfo *ci = info_of(chain[n]);
		for (uint32_t i = 0; ci != NULL && i < ci->fieldCount; i++)
			if (ci->fields[i].address == NULL && ci->fields[i].access == 0) {
				List_push(out, any_str(ci->fields[i].name));
			}
	}
	return any_obj(out);
}

static const As3MethodInfo *find_method_slow(const As3Class *klass, const char *name, const As3Class *scope, bool statics)
{
	for (const As3Class *k = klass; k != NULL; k = k->super) {
		const As3ClassInfo *ci = info_of(k);
		for (uint32_t i = 0; ci != NULL && i < ci->methodCount; i++)
			if (ci->methods[i].isStatic == statics && strcmp(ci->methods[i].name, name) == 0 &&
				reachable(ci->methods[i].access, k, scope)) {
				return &ci->methods[i];
			}
	}
	return NULL;
}

static Any field_read(const As3FieldInfo *f, void *base)
{
	void *p = f->address ? f->address : (char *)base + f->offset;
	switch (f->type) {
	case 'i': return any_num(*(int32_t *)p);
	case 'u': return any_num(*(uint32_t *)p);
	case 'n': return any_num(*(Number *)p);
	case 'b': return any_bool(*(bool *)p);
	case 's': return any_str(*(const char **)p);
	case 'K': return any_classref(*(const void **)p);
	case 'o': return any_obj(*(void **)p);
	case 'a': return *(Any *)p;
	case 'F': return as3_callback_value(((void **)p)[0], ((void **)p)[1]);
	case 'I': case 'U': return any_obj(List_ofInts(*(const int32_t **)p, *(uint32_t *)((char *)base + f->size), f->type == 'U'));
	case 'C': return any_obj(List_ofPointers(*(void *const **)p, *(uint32_t *)((char *)base + f->size)));
	case 'A': return any_obj(List_fromArray(p)); /* an engine array in place (FlxGroup.members) */
	case 'B': return *(void **)p ? any_obj(List_fromArray(*(void **)p)) : ANY_NULL;
	case 'p': return any_point(*(void **)p);
	case 'q': return any_rect(*(void **)p);
	case 'm': return any_matrix(*(void **)p);
	case 't': return any_colorTransform(*(void **)p);
	case 'r': return any_raw(*(void **)p);
	/* a struct stored in place: its address is the value */
	case 'P': return any_point(p);
	case 'R': return any_rect(p);
	case 'M': return any_matrix(p);
	case 'T': return any_colorTransform(p);
	case 'v': return any_raw(p);
	default: return ANY_UNDEF;
	}
}

/* the last name of an AS3 type: "flash.geom.Point" or "mx.core::Point" -> "Point" */
static bool as3_type_named(const char *declared, const char *simple)
{
	if (declared == NULL) {
		return true;
	}
	const char *colon = strstr(declared, "::");
	const char *dot = strrchr(declared, '.');
	const char *last = colon != NULL ? colon + 2 : dot != NULL ? dot + 1 : declared;
	return strcmp(last, simple) == 0;
}

/* a value written into a field of a known type: the class it must be (Flash throws #1034 on a wrong one) */
static bool field_value_ok(const As3FieldInfo *f, Any v, void *o)
{
	if (f->as3type == NULL) {
		return true;
	}
	int tag = f->type == 'P' || f->type == 'p' ? ANY_T_POINT : f->type == 'R' || f->type == 'q' ? ANY_T_RECT :
		f->type == 'M' || f->type == 'm' ? ANY_T_MATRIX : f->type == 'T' || f->type == 't' ? ANY_T_COLOR : 0;
	if (tag != 0) {
		if (v.tag == tag) {
			return as3_type_named(f->as3type, any_className(v));
		}
		if (v.tag != ANY_T_OBJ || o == NULL) {
			return false;
		}
		const As3Class *want = as3_class_named(f->as3type);
		if (want != NULL) {
			return as3_is(o, want);
		}
		/* the declared class is not in the class table: its name, on the value's class or a parent of it
		   (a subclass instance is that type too) */
		for (const As3Class *k = ((const As3Object *)o)->klass; k != NULL; k = k->super) {
			if (k->name != NULL && as3_type_named(f->as3type, k->name)) {
				return true;
			}
		}
		return false;
	}
	/* another struct stored in place: its class is not in the value, at least its size must fit */
	return f->size == 0 || (o != NULL && as3_gc_size(o) >= f->size);
}

/* a field written by name: what it may be of a display object (as3rt.h as3_displayStamp). The public ones: x, y, scaleX, scaleY move it;
   visible, bitmapData, the states of a button are its content */
static void field_shown(const As3FieldInfo *f, const void *base)
{
	const char *n = f->name;
	switch (f->type) {
	case 'n':
		if (((n[0] == 'x' || n[0] == 'y') && n[1] == '\0') || strcmp(n, "scaleX") == 0 || strcmp(n, "scaleY") == 0) {
			as3_shown(base);
		}
		break;
	case 'b':
		if (strcmp(n, "visible") == 0) {
			as3_shown_in(base);
		}
		break;
	case 'o': case 'r': case 'p': case 'q': case 'm': case 't': case 'v':
		as3_shown_in(base);
		break;
	default:
		break;
	}
}

static void field_write_now(const As3FieldInfo *f, void *base, Any v);
static void field_write(const As3FieldInfo *f, void *base, Any v)
{
	field_write_now(f, base, v);
	if (f->address == NULL) {
		field_shown(f, base);
	}
}

static void field_write_now(const As3FieldInfo *f, void *base, Any v)
{
	void *p = f->address ? f->address : (char *)base + f->offset;
	switch (f->type) {
	case 'i': *(int32_t *)p = AS3_INT(any_to_num(v)); break;
	case 'u': *(uint32_t *)p = AS3_UINT(any_to_num(v)); break;
	case 'n': *(Number *)p = any_to_num(v); break;
	case 'b': *(bool *)p = any_to_bool(v); break;
	/* the write barrier (as3.h): a field of an object (a static is a global: scanned again at the end) */
	case 's': AS3_STORE_WB(const char *, *(const char **)p, any_coerce_str(v)); break;
	case 'K': AS3_STORE_WB(const void *, *(const void **)p, any_to_classref(v)); break;
	case 'o': case 'r': AS3_STORE_WB(void *, *(void **)p, any_to_obj(v)); break;
	case 'p': case 'q': case 'm': case 't': {
		if (v.tag != ANY_T_NULL && v.tag != ANY_T_UNDEF && !field_value_ok(f, v, any_to_obj(v))) {
			as3_throw(as3_make_error("TypeError", "Error #1034: Type Coercion failed", 1034));
			break;
		}
		AS3_STORE_WB(void *, *(void **)p, any_to_obj(v));
		break;
	}
	case 'F': {
		As3CallbackRaw cb = as3_to_callback(v, 2); /* the kind only chooses the trampoline: see field_read */
		AS3_STORE_WB(void *, ((void **)p)[0], cb.self);
		((void **)p)[1] = cb.fn;
		break;
	}
	case 'a': AS3_STORE_WB_ANY(*(Any *)p, v); break;
	case 'v': case 'P': case 'R': case 'M': case 'T': {
		void *o = any_to_obj(v);
		if (o != NULL) {
			if (!field_value_ok(f, v, o)) {
				as3_throw(as3_make_error("TypeError", "Error #1034: Type Coercion failed", 1034));
				break;
			}
			memcpy(p, o, f->size);
		}
		break;
	}
	}
}

static const As3Class *class_of(Any object, bool *isClass)
{
	*isClass = object.tag == ANY_T_CLASS;
	if (object.tag == ANY_T_CLASS) {
		/* a static member by name: the class's statics must be set first (Anodyne's dialogue,
		   NPC_Data_EN[name] read through describeType, was undefined: the class was never used before) */
		const As3ClassInfo *ci = info_of(object.u.p);
		if (ci != NULL && ci->staticInit != NULL) {
			ci->staticInit();
		}
		return object.u.p;
	}
	if (object.tag == ANY_T_OBJ) {
		return ((As3Object *)object.u.p)->klass;
	}
	return NULL;
}

static void missing(const char *what, Any object, const char *name)
{
	as3_warn(what, AS3_CAT(object.tag == ANY_T_UNDEF ? "undefined" : any_className(object), ".", name));
	/* Flash: a member of null or undefined (read, write or call) is TypeError #1009 (the event dispatch
	   catches it, as Flash Player does); other misses stay warnings (a member the engine lacks) */
	if (strstr(what, "on null/undefined") != NULL) {
		as3_null_error();
	}
}

/* ---- class objects and prototypes ----------------------------------------------------------
   AVM2: a class object is a dynamic object (Math.NaN = Number.NaN adds a property to it), and every
   class has a prototype object: a property an object's class does not declare is looked for there
   (Array.prototype.copy = function () {...}; then [1, 2].copy(), `this` the array). Made the first
   time a program uses them; a program that never does pays nothing. */
typedef struct ClassExtra {
	const As3Class *klass;
	As3Dict *props; /* the class object's own dynamic properties */
	As3Dict *proto; /* its prototype object */
} ClassExtra;
static ClassExtra *classExtra; /* grown on demand; this pointer is the GC root that reaches the entries */
static int classExtraCount, classExtraCap;
static bool classExtraRooted;

static void builtin_proto_fill(const As3Class *k, As3Dict *proto);

static ClassExtra *class_extra(const As3Class *k, bool create)
{
	for (int i = 0; i < classExtraCount; i++)
		if (classExtra[i].klass == k) {
			return &classExtra[i];
		}
	if (!create) {
		return NULL;
	}
	if (!classExtraRooted) {
		as3_gc_add_root(&classExtra, sizeof classExtra);
		classExtraRooted = true;
	}
	if (classExtraCount == classExtraCap) {
		int cap = classExtraCap ? classExtraCap * 2 : 16;
		ClassExtra *grown = as3_realloc(classExtra, sizeof *grown * (size_t)cap);
		if (grown == NULL) {
			return NULL; /* no memory: the caller takes NULL, it never crashes */
		}
		classExtra = grown;
		classExtraCap = cap;
	}
	ClassExtra *e = &classExtra[classExtraCount++];
	e->klass = k;
	AS3_STORE_WB(As3Dict *, e->props, Dict_new());
	AS3_STORE_WB(As3Dict *, e->proto, Dict_new());
	builtin_proto_fill(k, e->proto);
	return e;
}

/* an object's own run-time properties (an Object's members, a.foo = 3 on an Array or a dynamic class's object)
   and a class's prototype object, NULL when it has none. AVM1's for (k in o) reads both (avm1.c Avm1_enumerate2). */
As3Dict *as3_own_props(Any object)
{
	if (object.tag != ANY_T_OBJ || object.u.p == NULL) {
		return NULL;
	}
	const As3Class *k = ((As3Object *)object.u.p)->klass;
	return k == &As3Dict_class ? object.u.p : dyn_props(object.u.p, k, false);
}

As3Dict *as3_class_prototype(const As3Class *k)
{
	ClassExtra *e = class_extra(k, false);
	return e != NULL ? e->proto : NULL;
}

static Any builtin_method_thunk(void *self, int argc, const Any *argv);

/* an engine function (a built-in method of a prototype), not one the game made */
bool as3_is_builtin_fn(Any value)
{
	return value.tag == ANY_T_OBJ && value.u.p != NULL && ((As3Object *)value.u.p)->klass == &As3Closure_class &&
		((As3Closure *)value.u.p)->thunk == builtin_method_thunk;
}

const As3Class *as3_builtin_class(const char *name)
{
	if (strcmp(name, "Array") == 0) {
		return &As3List_class;
	}
	if (strcmp(name, "Object") == 0) {
		return &As3Dict_class;
	}
	if (strcmp(name, "Function") == 0) {
		return &As3Closure_class;
	}
	if (strcmp(name, "XML") == 0) {
		return &As3Xml_class;
	}
	if (strcmp(name, "ByteArray") == 0) {
		return &As3Bytes_class;
	}
	for (int i = 0; i < builtinMadeCount; i++)
		if (strcmp(builtinMade[i].name, name) == 0) {
			return &builtinMade[i];
		}
	if (builtinMadeCount == 32) {
		return NULL;
	}
	builtinMade[builtinMadeCount].name = name;
	static const char *const inPackage[] = {"flash.geom::Point", "flash.geom::Rectangle", "flash.geom::Matrix",
		"flash.geom::ColorTransform", "flash.utils::Dictionary"};
	for (size_t i = 0; i < sizeof inPackage / sizeof inPackage[0]; i++)
		if (strcmp(strstr(inPackage[i], "::") + 2, name) == 0) {
			builtinMade[builtinMadeCount].qualified = inPackage[i];
		}
	return &builtinMade[builtinMadeCount++];
}

/* a class object of as3_builtin_class (String, int, Object, Array...): a Class value, not a file path
   (any_classref; code scan KS-07: `var c:Class = String; trace(c)` printed the struct's bytes) */
static bool is_builtin_class(const void *k)
{
	if (k == &As3List_class || k == &As3Dict_class || k == &As3Closure_class || k == &As3Xml_class || k == &As3Bytes_class) {
		return true;
	}
	return (const As3Class *)k >= builtinMade && (const As3Class *)k < builtinMade + builtinMadeCount;
}

/* the built-in methods on the prototypes of String and Array (String.prototype.charCodeAt read as a
   value, then called with .call(s, i)): a function that calls the built-in method on its `this` */
static const char *const STRING_METHODS[] = {"charAt", "charCodeAt", "indexOf", "lastIndexOf", "split", "substr", "substring",
	"slice", "toLowerCase", "toUpperCase", "replace", "toString", "valueOf", NULL};
static const char *const ARRAY_METHODS[] = {"push", "pop", "shift", "unshift", "indexOf", "lastIndexOf", "join", "splice", "slice",
	"concat", "reverse", "toString", "sort", "sortOn", "insertAt", "removeAt", "forEach", "map", "filter", "some", "every",
	"toLocaleString", NULL};

/* a built-in method of an untyped String, Array or Vector read as a value (list.push.apply(list, more)); undefined: no such one */
static Any builtin_method_value(Any object, const char *const *names, const char *name)
{
	for (int i = 0; names[i] != NULL; i++) {
		if (strcmp(names[i], name) == 0) {
			return as3_bound_method(object, names[i]);
		}
	}
	return ANY_UNDEF;
}
static int protoBypass; /* the next dyn_callv calls the built-in method, not a prototype's */

static Any builtin_method_thunk(void *self, int argc, const Any *argv)
{
	Any t = as3_take_this();
	protoBypass = 1;
	return dyn_callv_in(AS3_SCOPE_ALL, t, (const char *)self, argc, argv);
}

/* Object.prototype.toString (and toLocaleString, the same function in Flash) called on any value, as in
   `Object.prototype.toString.call(e)`: "[object Name]" of the class the value really is, never the class's own
   toString ("[object TypeError]" for an error, where e.toString() is "TypeError: Error #..."). Reading it
   gave undefined, then TypeError #1009 at .call (Ruffle's avm2/constructprop_method) */
static Any object_tostring_thunk(void *self, int argc, const Any *argv)
{
	(void)self, (void)argc, (void)argv;
	Any t = as3_take_this();
	bool isClass = false;
	const As3Class *k = t.tag == ANY_T_STR ? as3_builtin_class("String") : t.tag == ANY_T_BOOL ? as3_builtin_class("Boolean") :
		t.tag == ANY_T_NUM ? as3_builtin_class("Number") : class_of(t, &isClass);
	if (k == NULL) {
		return any_str("[object Object]"); /* (null and undefined: the global object in Flash) */
	}
	return any_str(isClass ? AS3_CAT("[class ", k->name, "]") : AS3_CAT("[object ", k->name, "]"));
}

/* Object.prototype's other methods as values (.call(o, ...)): the object's own one, called on `this` */
static const char *const OBJECT_METHODS[] = {"valueOf", "hasOwnProperty", "propertyIsEnumerable", "isPrototypeOf",
	"setPropertyIsEnumerable", NULL};

static void builtin_proto_fill(const As3Class *k, As3Dict *proto)
{
	const char *const *names = k == &As3List_class ? ARRAY_METHODS : k == as3_builtin_class("String") ? STRING_METHODS :
		k == &As3Dict_class ? OBJECT_METHODS : NULL;
	for (int i = 0; names != NULL && names[i] != NULL; i++)
		Dict_sets(proto, names[i], any_fn3(names[i], (void *)builtin_method_thunk, builtin_method_thunk));
	if (k == &As3Dict_class) {
		Any f = any_fn3(NULL, (void *)object_tostring_thunk, object_tostring_thunk);
		Dict_sets(proto, "toString", f);
		Dict_sets(proto, "toLocaleString", f);
	}
}

/* a prototype's property for an object of class k (its class's, then its superclasses'), not one of
   the built-in methods above (those are the class's own methods, called directly) */
static bool proto_find(const As3Class *k, const char *name, Any *out)
{
	if (classExtraCount == 0) {
		return false;
	}
	for (; k != NULL; k = k->super) {
		ClassExtra *e = class_extra(k, false);
		if (e == NULL || !Dict_has(e->proto, name)) {
			continue;
		}
		Any v = Dict_gets(e->proto, name);
		if (v.tag == ANY_T_OBJ && v.u.p != NULL && ((As3Object *)v.u.p)->klass == &As3Closure_class &&
			(((As3Closure *)v.u.p)->thunk == builtin_method_thunk || ((As3Closure *)v.u.p)->thunk == object_tostring_thunk)) {
			return false;
		}
		*out = v;
		return true;
	}
	return false;
}

const char *const *as3_geom_names(int tag, int *count)
{
	static const char *const box[] = {"x", "y", "width", "height"};
	static const char *const matrix[] = {"a", "b", "c", "d", "tx", "ty"};
	static const char *const color[] = {"redMultiplier", "greenMultiplier", "blueMultiplier", "alphaMultiplier",
		"redOffset", "greenOffset", "blueOffset", "alphaOffset"};
	*count = tag == ANY_T_POINT ? 2 : tag == ANY_T_RECT ? 4 : tag == ANY_T_MATRIX ? 6 : tag == ANY_T_COLOR ? 8 : 0;
	return tag == ANY_T_MATRIX ? matrix : tag == ANY_T_COLOR ? color : box;
}

/* a member of a geometry value: the structs are plain Numbers */
static Number *struct_member(Any object, const char *name)
{
	int count;
	const char *const *names = as3_geom_names(object.tag, &count);
	for (int i = 0; i < count; i++)
		if (strcmp(name, names[i]) == 0) {
			return (Number *)object.u.p + i;
		}
	return NULL;
}

/* left, top, right, bottom of a Rectangle held as an Object: 0..3, else -1 (T_PushRect) */
static int rect_edge(Any object, const char *name)
{
	static const char *const names[] = {"left", "top", "right", "bottom"};
	for (int i = 0; object.tag == ANY_T_RECT && i < 4; i++)
		if (strcmp(name, names[i]) == 0) {
			return i;
		}
	return -1;
}

/* the getters that are no plain Number of the struct: Point.length; a Rectangle's topLeft, bottomRight and size, each a
   new Point as in Flash (T_JsonPoint). false: no such getter */
static bool struct_getter(Any object, const char *name, Any *out)
{
	const Number *r = object.u.p;
	if (object.tag == ANY_T_POINT && strcmp(name, "length") == 0) {
		*out = any_num(sqrt(r[0] * r[0] + r[1] * r[1]));
		return true;
	}
	if (object.tag == ANY_T_COLOR && strcmp(name, "color") == 0) {
		return As3_geomCall(object, "get color", 0, NULL, out);
	}
	if (object.tag != ANY_T_RECT) {
		return false;
	}
	Number x, y;
	if (strcmp(name, "topLeft") == 0) {
		x = r[0], y = r[1];
	} else if (strcmp(name, "bottomRight") == 0) {
		x = r[0] + r[2], y = r[1] + r[3];
	} else if (strcmp(name, "size") == 0) {
		x = r[2], y = r[3];
	} else {
		return false;
	}
	Number *p = as3_alloc_atomic(2 * sizeof *p); /* flash.h Point */
	p[0] = x, p[1] = y;
	*out = any_point(p);
	return true;
}

/* flash.utils.Proxy (tools/as2c/lib/flash/utils/Proxy.as): an object of a subclass of it gets the names its class
   does not declare through its getProperty, setProperty, callProperty, hasProperty, deleteProperty and, for for..in
   and for each, nextNameIndex / nextName / nextValue. A name is passed as a QName with the public namespace (""), as
   Flash passes `p.name` (Ruffle's avm2/proxy_* tests). ADAPTATION: as2c drops namespaces, so a name in another
   namespace (p.ns::name, or a flash_proxy member) is not told apart. Before, such a read or call was "no such member" */
static const As3Class *proxy_base(void)
{
	static const As3Class *base;
	static bool looked;
	if (!looked) {
		looked = true;
		for (int i = 0; As3_classTable[i] != NULL; i++) {
			const As3ClassInfo *ci = info_of(As3_classTable[i]);
			/* the library's Proxy: called Proxy, with no superclass, and declaring getProperty and nextValue */
			if (strcmp(As3_classTable[i]->name, "Proxy") == 0 && As3_classTable[i]->super == NULL && ci != NULL) {
				bool get = false, next = false;
				for (uint32_t j = 0; j < ci->methodCount; j++) {
					get = get || strcmp(ci->methods[j].name, "getProperty") == 0;
					next = next || strcmp(ci->methods[j].name, "nextValue") == 0;
				}
				if (get && next) {
					base = As3_classTable[i];
				}
			}
		}
	}
	return base;
}

static bool is_proxy(const As3Class *k)
{
	const As3Class *base = proxy_base();
	for (; base != NULL && k != NULL; k = k->super) {
		if (k == base) {
			return true;
		}
	}
	return false;
}

static Any proxy_call(Any object, const char *method, int argc, const Any *argv)
{
	const As3MethodInfo *m = find_method(((As3Object *)object.u.p)->klass, method, AS3_SCOPE_ALL, false);
	if (m == NULL || m->thunk == NULL) {
		missing("Proxy method", object, method);
		return ANY_UNDEF;
	}
	return m->thunk(object.u.p, argc, argv);
}

static Any proxy_name(const char *name)
{
	const As3Class *q = as3_class_named("QName");
	if (q == NULL) {
		return any_str(name);
	}
	Any args[2] = {any_str(""), any_str(name)};
	return as3_newv(q, 2, args);
}

/* the QName of an attribute: Proxy.isAttribute tells it by this mark */
static Any proxy_attribute(const char *name)
{
	Any q = proxy_name(name);
	if (q.tag == ANY_T_OBJ) {
		dyn_set(q, "attributeName", any_bool(true));
	}
	return q;
}

static void proxy_there(Any proxy)
{
	if (proxy.tag != ANY_T_OBJ || proxy.u.p == NULL) {
		as3_throw(as3_make_error("TypeError", "Error #1009: Cannot access a property or method of a null object reference.", 1009));
	}
}

Any as3_proxyAttribute(Any proxy, const char *name)
{
	proxy_there(proxy);
	Any q = proxy_attribute(name);
	return proxy_call(proxy, "getProperty", 1, &q);
}

Any as3_proxySetAttribute(Any proxy, const char *name, Any value)
{
	proxy_there(proxy);
	Any args[2] = {proxy_attribute(name), value};
	proxy_call(proxy, "setProperty", 2, args);
	return value;
}

Any as3_proxyDescendants(Any proxy, const char *name)
{
	proxy_there(proxy);
	Any q = proxy_name(name);
	return proxy_call(proxy, "getDescendants", 1, &q);
}

Any dyn_get(Any object, const char *name)
{
	return dyn_get_in(AS3_SCOPE_ALL, object, name);
}

static bool plain_instance(const As3Class *k);
static Any get_in(As3DynSite *getterSite, const As3Class *scope, Any object, const char *name);
Any dyn_get_in(const As3Class *scope, Any object, const char *name)
{
	return get_in(NULL, scope, object, name);
}

/* getterSite: the place of the program (dyn_get_site_slow), told when the member is a getter of the object's class; or NULL */
static Any get_in(As3DynSite *getterSite, const As3Class *scope, Any object, const char *name)
{
	bool isClass;
	if (any_is_geom(object) || object.tag == ANY_T_RAW) {
		Number *m = struct_member(object, name);
		int edge = m == NULL ? rect_edge(object, name) : -1;
		if (edge >= 0) {
			const Number *r = object.u.p;
			return any_num(edge < 2 ? r[edge] : r[edge - 2] + r[edge]);
		}
		Any got;
		if (m == NULL && struct_getter(object, name, &got)) {
			return got;
		}
		if (m == NULL) {
			as3_warn("no such member (read) on an engine struct", name);
		}
		return m ? any_num(*m) : ANY_UNDEF;
	}
	const As3Class *k = class_of(object, &isClass);
	if (k == NULL) {
		if (object.tag == ANY_T_STR) {
			if (strcmp(name, "length") == 0) {
				return any_num(as3_strlen(object.u.s));
			}
			Any pf;
			if (classExtraCount != 0 && proto_find(as3_builtin_class("String"), name, &pf)) {
				return pf;
			}
			return builtin_method_value(object, STRING_METHODS, name);
		}
		if (object.tag == ANY_T_NUM || object.tag == ANY_T_BOOL) {
			Any pf;
			if (classExtraCount != 0 && proto_find(as3_builtin_class(object.tag == ANY_T_NUM ? "Number" : "Boolean"), name, &pf)) {
				return pf;
			}
			return ANY_UNDEF;
		}
		missing("member read on null/undefined", object, name);
		return ANY_UNDEF;
	}
	if (!isClass) {
		if (k == &As3Dict_class) {
			return Dict_gets(object.u.p, name);
		}
		if (as3_is_list_class(k)) {
			As3List *l = object.u.p;
			if (strcmp(name, "length") == 0) {
				return any_num(List_length(l));
			}
			if (strcmp(name, "fixed") == 0 && l->vector) {
				return any_bool(Vector_get_fixed(l));
			}
			/* an XMLList (a list of XML elements): list.name = the children called name of every element. An Array of XML
			   objects that has names of its own too (levels["Level1"] = xml: Relic of War, 2026-12-23) is none */
			As3Dict *props = dyn_props(l, k, false);
			bool xml = l->length > 0 && props == NULL;
			for (uint32_t i = 0; xml && i < l->length; i++)
				xml = LIST_AT(l, i).tag == ANY_T_OBJ && LIST_AT(l, i).u.p != NULL && ((const As3Object *)LIST_AT(l, i).u.p)->klass == &As3Xml_class;
			if (xml && name[0] == '@') { /* list["@id"]: the attributes of every element (XmlList_attrList) */
				return any_obj(XmlList_attrList(l, name + 1));
			}
			if (xml) {
				As3List *out = List_new();
				for (uint32_t i = 0; i < l->length; i++) {
					As3List *c = Xml_child(LIST_AT(l, i).u.p, name);
					for (uint32_t j = 0; j < c->length; j++)
						List_push(out, LIST_AT(c, j));
				}
				return any_obj(out);
			}
			/* an Array's own dynamic property (a.foo = 3: code scan KS-28) */
			if (props != NULL && Dict_has(props, name)) {
				return Dict_gets(props, name);
			}
			return builtin_method_value(object, ARRAY_METHODS, name);
		}
		if (k == &As3Closure_class && strcmp(name, "length") == 0) {
			return any_num(closure_length(object.u.p));
		}
		if (k == &As3Xml_class) {
			/* o["@id"], o["@*"]: the attributes as an XMLList, not a child element called "@id" (XML_AUDIT X-01) */
			return any_obj(name[0] == '@' ? Xml_attrList(object.u.p, name + 1) : Xml_child(object.u.p, name));
		}
		if (as3_is_bytes_class(k)) {
			/* an untyped ByteArray (Snailiad's save code reads data.length through `*`: "no such member
			   (read): ByteArray.length" and the game stopped, 2026-11-21) */
			As3Bytes *b = object.u.p;
			char *end = NULL;
			long index = strtol(name, &end, 10);
			if (end != name && *end == '\0') {
				return any_num(As3Bytes_get(b, (int32_t)index));
			}
			if (strcmp(name, "length") == 0) {
				return any_num(b->length);
			}
			if (strcmp(name, "position") == 0) {
				return any_num(b->position);
			}
			if (strcmp(name, "bytesAvailable") == 0) {
				return any_num(As3Bytes_get_bytesAvailable(b));
			}
			if (strcmp(name, "endian") == 0) {
				return any_str(b->endian != NULL ? b->endian : "bigEndian");
			}
			if (strcmp(name, "objectEncoding") == 0) {
				return any_num(b->objectEncoding);
			}
		}
		Any native = as3_native_get(k, object.u.p, name);
		if (native.tag != ANY_T_UNDEF) {
			return native;
		}
	}
	bool none = false;
	if (!isClass) {
		(void)find_slot(k, name, FIND_NO_READ, scope, &none);
	}
	if (!none) {
		const As3FieldInfo *f = find_field(k, name, isClass, scope);
		if (f == NULL && !isClass) {
			f = find_field(k, name, true, scope); /* a static read through an instance (constants) */
		}
		if (f != NULL) {
			return field_read(f, object.u.p);
		}
		const As3MethodInfo *m = find_method(k, name, scope, isClass);
		if (m != NULL) {
			if (strncmp(name, "get_", 4) != 0) {
				/* a property with a getter is listed as method "get_name" */
			}
			return any_fn3(isClass ? NULL : object.u.p, m->fn, m->thunk);
		}
		char accessor[96];
		snprintf(accessor, sizeof accessor, "get_%s", name); /* not a new string each read */
		const As3MethodInfo *g = find_method(k, accessor, scope, isClass);
		if (g != NULL && g->thunk != NULL) {
			if (getterSite != NULL && !isClass && plain_instance(k)) {
				getterSite->get = g->thunk;
				getterSite->getKlass = k;
			}
			return g->thunk(isClass ? NULL : object.u.p, 0, NULL);
		}
		if (!isClass && (f = field_of(k, name, false, scope, false)) != NULL) { /* (a class replaces the setter only) */
			return field_read(f, object.u.p);
		}
		if (!isClass) {
			find_remember(find_slot(k, name, FIND_NO_READ, scope, &none), k, name, FIND_NO_READ, scope, NULL);
		}
	}
	if (isClass) {
		if (strcmp(name, "prototype") == 0) {
			ClassExtra *e = class_extra(k, true);
			return e != NULL ? any_obj(e->proto) : ANY_NULL;
		}
		ClassExtra *e = class_extra(k, false);
		if (e != NULL && Dict_has(e->props, name)) {
			return Dict_gets(e->props, name);
		}
	} else {
		if (is_proxy(k)) {
			Any qn = proxy_name(name);
			return proxy_call(object, "getProperty", 1, &qn);
		}
		Any v;
		if (proto_find(k, name, &v)) {
			return v;
		}
		if (strcmp(name, "constructor") == 0 && (dyn_slot(object.u.p, k) == NULL || dyn_props(object.u.p, k, false) == NULL ||
				!Dict_has(dyn_props(object.u.p, k, false), name))) {
			return any_class(k); /* Object.prototype's: the class of the object */
		}
	}
	if (!isClass && (dyn_slot(object.u.p, k) != NULL || as3_is_list_class(k))) {
		/* a dynamic class (an Array too): a property it never got reads as undefined (no error) */
		As3Dict *props = dyn_props(object.u.p, k, false);
		return props != NULL ? Dict_gets(props, name) : ANY_UNDEF;
	}
	missing("no such member (read)", object, name);
	return ANY_UNDEF;
}

Any dyn_set(Any object, const char *name, Any value)
{
	return dyn_set_in(AS3_SCOPE_ALL, object, name, value);
}

static Any set_in(As3DynSite *site, const As3Class *scope, Any object, const char *name, Any value);
static void site_learn(As3DynSite *site, const As3Class *k, const void *hit);
Any dyn_set_in(const As3Class *scope, Any object, const char *name, Any value)
{
	return set_in(NULL, scope, object, name, value);
}

/* site: the place of the program (dyn_set_site), told of the field or the setter that the object's class has; or NULL. Alter writes
   640 times a frame by name, each was looked for anew (2027-01-01) */
static Any set_in(As3DynSite *site, const As3Class *scope, Any object, const char *name, Any value)
{
	bool isClass;
	if (any_is_geom(object) || object.tag == ANY_T_RAW) {
		Number *m = struct_member(object, name);
		if (m != NULL) {
			*m = any_to_num(value);
		} else if (rect_edge(object, name) >= 0) {
			int edge = rect_edge(object, name);
			Number *r = object.u.p, v = any_to_num(value);
			if (edge < 2) { /* the other side stays where it is */
				r[edge + 2] += r[edge] - v;
				r[edge] = v;
			} else {
				r[edge] = v - r[edge - 2];
			}
		} else if (object.tag == ANY_T_COLOR && strcmp(name, "color") == 0) {
			Any none;
			As3_geomCall(object, "set color", 1, &value, &none);
		} else {
			as3_warn("no such member (write) on an engine struct", name);
		}
		return value;
	}
	const As3Class *k = class_of(object, &isClass);
	if (k == NULL) {
		if (object.tag == ANY_T_STR || object.tag == ANY_T_NUM || object.tag == ANY_T_BOOL) {
			return value;
		}
		missing("member write on null/undefined", object, name);
		return value;
	}
	if (!isClass && k == &As3Dict_class) {
		return Dict_sets(object.u.p, name, value);
	}
	if (!isClass && as3_is_list_class(k)) {
		As3List *l = object.u.p;
		if (strcmp(name, "length") == 0) {
			/* `a.length = n` on an Array or Vector in an untyped variable: the list grows or shrinks, as a typed one
			   (emit_expressions.py). It was a dynamic property that a read of length never saw (audit M4) */
			Number n = any_to_num(value);
			if (!(n >= 0 && n <= (l->vector ? (Number)LIST_LENGTH_MAX : 4294967295.0) && n == as3_floor(n))) {
				as3_throw(as3_make_error("RangeError", "Error #1005: Array length is not a valid integer.", 1005));
				return value;
			}
			Any fill = ANY_UNDEF;
			if (l->vector) {
				/* ADAPTATION: the list does not keep a Vector's element type, so its first item tells the default (0,
				   false or null; T_DynamicVectorLength). An empty Vector gets null, read as 0 or false where one is wanted */
				Any first = l->length > 0 ? List_get(l, 0) : ANY_NULL;
				fill = first.tag == ANY_T_NUM ? any_num(0) : first.tag == ANY_T_BOOL ? any_bool(false) : ANY_NULL;
			}
			List_setLength(l, (uint32_t)n, fill);
			return value;
		}
		if (strcmp(name, "fixed") == 0 && l->vector) {
			Vector_set_fixed(l, any_to_bool(value));
			return value;
		}
	}
	if (!isClass && as3_is_bytes_class(k)) {
		As3Bytes *b = object.u.p;
		char *end = NULL;
		long index = strtol(name, &end, 10);
		if (end != name && *end == '\0') {
			As3Bytes_set(b, (int32_t)index, AS3_INT(any_to_num(value)));
			return value;
		}
		if (strcmp(name, "length") == 0) {
			As3Bytes_set_length(b, (uint32_t)any_to_num(value));
			return value;
		}
		if (strcmp(name, "position") == 0) {
			b->position = (uint32_t)any_to_num(value);
			return value;
		}
		if (strcmp(name, "endian") == 0) {
			AS3_STORE_WB(const char *, b->endian, any_to_str(value));
			return value;
		}
		if (strcmp(name, "objectEncoding") == 0) {
			b->objectEncoding = (uint32_t)any_to_num(value);
			return value;
		}
	}
	bool none = false;
	if (!isClass) {
		(void)find_slot(k, name, FIND_NO_WRITE, scope, &none);
	}
	if (!none) {
		const As3FieldInfo *f = find_field(k, name, isClass, scope);
		const bool kept = site != NULL && !isClass && plain_instance(k);
		if (f != NULL) {
			if (kept) {
				site_learn(site, k, f);
			}
			field_write(f, object.u.p, value);
			return value;
		}
		char accessor[96];
		snprintf(accessor, sizeof accessor, "set_%s", name);
		const As3MethodInfo *s = find_method(k, accessor, scope, isClass);
		if (s != NULL && s->thunk != NULL) {
			if (kept) {
				site->setKlass = k, site->set = s->thunk;
			}
			s->thunk(isClass ? NULL : object.u.p, 1, &value);
			return value;
		}
		if (!isClass && (f = field_of(k, name, false, scope, false)) != NULL) { /* (a class replaces the getter only) */
			field_write(f, object.u.p, value);
			return value;
		}
		if (!isClass) {
			find_remember(find_slot(k, name, FIND_NO_WRITE, scope, &none), k, name, FIND_NO_WRITE, scope, NULL);
		}
	}
	if (!isClass && is_proxy(k)) {
		Any args[2] = {proxy_name(name), value};
		proxy_call(object, "setProperty", 2, args);
		return value;
	}
	if (!isClass) {
		As3Dict *props = dyn_props(object.u.p, k, true);
		if (props != NULL) {
			return Dict_sets(props, name, value);
		}
	} else {
		ClassExtra *e = class_extra(k, true); /* a class object is dynamic */
		if (e != NULL) {
			return Dict_sets(e->props, name, value);
		}
	}
	missing("no such member (write)", object, name);
	return value;
}

Any dyn_callv(Any object, const char *name, int argc, const Any *argv)
{
	return dyn_callv_in(AS3_SCOPE_ALL, object, name, argc, argv);
}

/* a class whose instances dyn_get_in / dyn_callv_in treat by their own rules before the class tables */
static bool plain_instance(const As3Class *k)
{
	return k != NULL && k != &As3Dict_class && !as3_is_list_class(k) && k != &As3Xml_class && k != &As3Closure_class &&
		!as3_is_bytes_class(k) && !as3_is_native_class(k);
}

/* native classes of a layer (as3rt.h): the registry */
enum { NATIVE_MAX = 16 };
static const As3Class *nativeKlass[NATIVE_MAX];
static As3NativeGet nativeGet[NATIVE_MAX];
static unsigned nativeCount;

void as3_native_class(const As3Class *klass, As3NativeGet get)
{
	if (klass == NULL) {
		return;
	}
	for (unsigned i = 0; i < nativeCount; i++) {
		if (nativeKlass[i] == klass) {
			nativeGet[i] = get;
			return;
		}
	}
	if (nativeCount < NATIVE_MAX) {
		nativeKlass[nativeCount] = klass;
		nativeGet[nativeCount] = get;
		nativeCount++;
	}
}

bool as3_is_native_class(const As3Class *klass)
{
	for (unsigned i = 0; i < nativeCount; i++) {
		if (nativeKlass[i] == klass) {
			return true;
		}
	}
	return false;
}

Any as3_native_get(const As3Class *klass, const void *object, const char *name)
{
	for (unsigned i = 0; i < nativeCount; i++) {
		if (nativeKlass[i] == klass && nativeGet[i] != NULL) {
			return nativeGet[i](object, name);
		}
	}
	return ANY_UNDEF;
}

/* as3rt.h As3DynSite.at: the place of `name` in a plain Object's keys, -1 if it has no such key */
static int32_t dict_site_find(As3DynSite *site, const As3Dict *d, const char *name)
{
	uint32_t i = site->at;
	if (i < d->length && d->keys[i] != NULL && (d->keys[i] == name || strcmp(d->keys[i], name) == 0)) {
		return (int32_t)i;
	}
	int32_t j = dict_find(d, name);
	if (j >= 0) {
		site->at = (uint32_t)j;
	}
	return j;
}

/* A place of the program that sees several classes in turn (the objects of a Flixel state: 8 particles, their emitter,
   an enemy, 8 particles..): what it found for the classes before the last one. The key is the place and the class, so
   no name is compared. Before, every change of class was a search in findCache by the name's text: a quarter of Robot
   Wants Kitty's frame in Azahar (2026-12-03). A place always has one name, one scope and one kind (field or method). */
enum { SITE_WAYS = 512 };
static struct { const As3DynSite *site; const As3Class *klass; const void *hit; } siteWays[SITE_WAYS];
static inline uint32_t site_way(const As3DynSite *site, const As3Class *k)
{
	uint32_t h = (uint32_t)((uintptr_t)site >> 2) * 2654435761u ^ (uint32_t)((uintptr_t)k >> 2) * 40503u;
	return (h ^ h >> 15) & (SITE_WAYS - 1);
}
/* the site's hit for k, put into the site; false: not known */
static inline bool site_recall(As3DynSite *site, const As3Class *k)
{
	uint32_t w = site_way(site, k);
	if (siteWays[w].site != site || siteWays[w].klass != k || k == NULL) {
		return false;
	}
	site->klass = k, site->hit = siteWays[w].hit;
	return true;
}
static void site_learn(As3DynSite *site, const As3Class *k, const void *hit)
{
	AS3_SKIP_ROOT_ONCE(siteWays);
	uint32_t w = site_way(site, k);
	siteWays[w].site = site, siteWays[w].klass = k, siteWays[w].hit = hit;
	site->klass = k, site->hit = hit;
}

Any dyn_get_site_slow(As3DynSite *site, const As3Class *scope, Any object, const char *name)
{
	if (object.tag == ANY_T_OBJ && object.u.p != NULL) {
		const As3Class *k = ((As3Object *)object.u.p)->klass;
		if (k == &As3Dict_class) { /* dyn_get_in: Dict_gets */
			int32_t i = dict_site_find(site, object.u.p, name);
			return i < 0 ? ANY_UNDEF : ((const As3Dict *)object.u.p)->values[i];
		}
		if ((k == site->klass && k != NULL) || site_recall(site, k)) {
			return field_read(site->hit, object.u.p);
		}
		if (k == site->getKlass && k != NULL) {
			return site->get(object.u.p, 0, NULL);
		}
		if (plain_instance(k)) {
			const As3FieldInfo *f = find_field(k, name, false, scope);
			if (f != NULL) {
				site_learn(site, k, f);
				return field_read(f, object.u.p);
			}
		}
	}
	return get_in(site, scope, object, name);
}

uint32_t List_seek_site(As3DynSite *site, const As3Class *scope, const As3List *l, uint32_t i, uint32_t n, const char *name, const char *key)
{
	if (l == NULL || key == NULL || l->compact) {
		return i;
	}
	uint32_t end = n < l->length ? n : l->length;
	/* a key that is a short number ("187"): its shared string. Two different shared number strings are different
	   numbers: an item whose name is one is not read at all */
	const char *shared = small_num_of(key) >= 0 ? key : split_small_number(key, strnlen(key, 5));
	const As3Class *klass = NULL; /* the last item's class, its field a plain String one at `offset` */
	size_t offset = 0;
	const AnyBox *items = l->items;
	for (; i < end; i++) {
		uint64_t v = items[i].v;
		if ((uint32_t)(v >> 47) != ANY_T_OBJ) {
			return i;
		}
		const As3Object *o = (const As3Object *)(uintptr_t)(v & ANYBOX_PTR);
		if (o->klass != klass || klass == NULL) {
			if (o->klass != site->klass || site->klass == NULL) {
				const As3FieldInfo *f = plain_instance(o->klass) ? find_field(o->klass, name, false, scope) : NULL;
				if (f == NULL) {
					return i;
				}
				site->klass = o->klass, site->hit = f;
			}
			const As3FieldInfo *f = (const As3FieldInfo *)site->hit;
			if (f->address != NULL || f->type != 's') {
				return i;
			}
			klass = o->klass, offset = f->offset;
		}
		const char *s = *(const char *const *)((const char *)o + offset);
		if (s == key || s == shared) {
			return i; /* (a null name is never the key) */
		}
		if (s == NULL || (shared != NULL && (uintptr_t)s - (uintptr_t)smallNum[0] < sizeof smallNum)) {
			continue;
		}
		if (s[0] == key[0] && strcmp(s, key) == 0) {
			return i;
		}
	}
	return i;
}

Any dyn_set_site(As3DynSite *site, const As3Class *scope, Any object, const char *name, Any value)
{
	if (object.tag == ANY_T_OBJ && object.u.p != NULL && ((As3Object *)object.u.p)->klass == &As3Dict_class) {
		As3Dict *d = object.u.p; /* dyn_set_in: Dict_sets */
		int32_t i = dict_site_find(site, d, name);
		if (i >= 0) {
			AS3_STORE_WB_ANY(d->values[i], value);
			return value;
		}
		return Dict_sets(d, name, value);
	}
	if (object.tag == ANY_T_OBJ && object.u.p != NULL) {
		const As3Class *k = ((As3Object *)object.u.p)->klass;
		if (k != NULL && (k == site->klass || site_recall(site, k))) {
			field_write(site->hit, object.u.p, value);
			return value;
		}
		if (k != NULL && k == site->setKlass) {
			site->set(object.u.p, 1, &value);
			return value;
		}
	}
	return set_in(site, scope, object, name, value);
}

/* A String's method on an untyped value (entity.etype.substr(0, 3), each against each in Hack Slash Crawl): up to twelve names were
   compared at every call. The place remembers which one it is; every other form goes the long way (dyn_callv_in). */
static const struct StringSite { const char *name; int fewest; } STRING_SITE[] = {
	{"substr", 1}, {"substring", 1}, {"charAt", 0}, {"charCodeAt", 0}, {"indexOf", 1}, {"split", 1}, {NULL, 0}};
static bool string_site(As3DynSite *site, const char *s, const char *name, int argc, const Any *argv, Any *out)
{
	const struct StringSite *m = site->hit;
	if (site->klass != (const As3Class *)STRING_SITE) {
		for (m = STRING_SITE; m->name != NULL && strcmp(m->name, name) != 0; m++) {
		}
		site->klass = (const As3Class *)STRING_SITE, site->hit = m;
	}
	if (m->name == NULL || argc < m->fewest || s == NULL || classExtraCount != 0) {
		return false;
	}
	for (int i = 0; i < argc; i++) {
		if (argv[i].tag != (i == 0 && m->fewest == 1 && m - STRING_SITE >= 4 ? ANY_T_STR : ANY_T_NUM) || (argv[i].tag == ANY_T_STR && argv[i].u.s == NULL)) {
			return false;
		}
	}
	const Number n0 = argc > 0 && argv[0].tag == ANY_T_NUM ? argv[0].u.n : 0.0;
	const Number n1 = argc > 1 ? argv[1].u.n : (Number)0x7fffffff;
	const int32_t i0 = argc > 0 && argv[0].tag == ANY_T_NUM ? AS3_INT(argv[0].u.n) : 0;
	const int32_t i1 = argc > 1 ? AS3_INT(argv[1].u.n) : 0x7fffffff;
	switch (m - STRING_SITE) {
	case 0: *out = any_str(as3_str_substr(s, n0, n1)); break;
	case 1: *out = any_str(as3_str_substring(s, n0, n1)); break;
	case 2: *out = any_str(as3_str_charAt(s, i0)); break;
	case 3: *out = any_num(as3_str_charCodeAt(s, i0)); break;
	case 4: *out = any_num(as3_str_indexOf(s, argv[0].u.s, argc > 1 ? n1 : 0.0)); break;
	default: *out = any_obj(as3_str_split_any(s, argv[0], i1)); break;
	}
	return true;
}

Any dyn_callv_site(As3DynSite *site, const As3Class *scope, Any object, const char *name, int argc, const Any *argv)
{
	Any made;
	if (object.tag == ANY_T_STR && string_site(site, object.u.s, name, argc, argv, &made)) {
		protoBypass = 0;
		return made;
	}
	if (object.tag == ANY_T_OBJ && object.u.p != NULL) {
		const As3Class *k = ((As3Object *)object.u.p)->klass;
		if ((k == site->klass && k != NULL) || site_recall(site, k)) {
			protoBypass = 0;
			return ((const As3MethodInfo *)site->hit)->thunk(object.u.p, argc, argv);
		}
		if (plain_instance(k)) {
			const As3MethodInfo *m = find_method(k, name, scope, false);
			if (m != NULL && m->thunk != NULL) {
				site_learn(site, k, m);
				protoBypass = 0;
				return m->thunk(object.u.p, argc, argv);
			}
		}
	}
	return dyn_callv_in(scope, object, name, argc, argv);
}

/* forEach ('o'), filter ('i'), map ('m'), some ('s'), every ('e'): callback(item, index, array), `this` in it is thisObject */
static Any list_each(As3List *l, char kind, Any callback, Any thisObject)
{
	List_whole(l);
	As3List *out = kind == 'm' || kind == 'i' ? List_new() : NULL;
	uint32_t n = l->length;
	for (uint32_t i = 0; i < n; i++) {
		Any item = List_get(l, (int32_t)i);
		Any args[3] = {item, any_num(i), any_obj(l)};
		Any r = callv_this(callback, thisObject, 3, args);
		if (kind == 'm') {
			List_push(out, r);
		} else if (kind == 'i') {
			if (any_to_bool(r)) {
				List_push(out, item);
			}
		} else if (kind == 's' ? any_to_bool(r) : kind == 'e' && !any_to_bool(r)) {
			return any_bool(kind == 's');
		}
	}
	return out != NULL ? any_obj(out) : kind == 'o' ? ANY_UNDEF : any_bool(kind == 'e');
}

Any dyn_callv_in(const As3Class *scope, Any object, const char *name, int argc, const Any *argv)
{
	bool isClass;
	if (any_is_geom(object) && argc == 0 && strcmp(name, "toString") == 0) {
		return any_str(any_to_str(object)); /* o.toString() of a Point / Rectangle held as an Object (KS-03) */
	}
	Any geom;
	if (any_is_geom(object) && As3_geomCall(object, name, argc, argv, &geom)) {
		return geom;
	}
	if (any_is_geom(object) || object.tag == ANY_T_RAW) {
		as3_warn("method call by name on an engine struct (not supported)", name);
		return ANY_UNDEF;
	}
	bool useProto = protoBypass == 0;
	protoBypass = 0;
	if (object.tag == ANY_T_STR) {
		/* String methods on an untyped value (a method the program put on String.prototype first) */
		Any pf;
		if (useProto && classExtraCount != 0 && proto_find(as3_builtin_class("String"), name, &pf)) {
			return callv_this(pf, object, argc, argv);
		}
		const char *s = object.u.s;
		Any a0 = argc > 0 ? argv[0] : ANY_UNDEF;
		bool noSecond = argc <= 1 || argv[1].tag == ANY_T_UNDEF;
		Number n0 = argc > 0 ? any_to_num(argv[0]) : 0.0;
		Number n1 = noSecond ? (Number)0x7fffffff : any_to_num(argv[1]);
		int32_t i0 = argc > 0 ? AS3_INT(n0) : 0;
		int32_t i1 = noSecond ? 0x7fffffff : AS3_INT(n1);
		const char *a0s = a0.tag == ANY_T_NULL ? "null" : any_to_str(a0);
		if (a0s == NULL) {
			a0s = "";
		}
		if (strcmp(name, "toString") == 0 || strcmp(name, "toXMLString") == 0 || strcmp(name, "valueOf") == 0) { return object; }
		if (strcmp(name, "concat") == 0) {
			const char *r = s;
			for (int i = 0; i < argc; i++) {
				const char *part = argv[i].tag == ANY_T_NULL ? "null" : any_to_str(argv[i]);
				r = AS3_CAT(r, part != NULL ? part : "");
			}
			return any_str(r);
		}
		if (strcmp(name, "indexOf") == 0) { return any_num(as3_str_indexOf(s, a0s, noSecond ? 0.0 : n1)); }
		if (strcmp(name, "lastIndexOf") == 0) { return any_num(as3_str_lastIndexOf(s, a0s, n1)); }
		if (strcmp(name, "split") == 0) { /* no separator (undefined): the whole String */
			return any_obj(argc == 0 || a0.tag == ANY_T_UNDEF ? as3_str_split1(s) : as3_str_split_any(s, a0, i1));
		}
		if (strcmp(name, "charAt") == 0) { return any_str(as3_str_charAt(s, i0)); }
		if (strcmp(name, "charCodeAt") == 0) { return any_num(as3_str_charCodeAt(s, i0)); }
		if (strcmp(name, "substr") == 0) { return any_str(as3_str_substr(s, n0, n1)); }
		if (strcmp(name, "substring") == 0) { return any_str(as3_str_substring(s, n0, n1)); }
		if (strcmp(name, "slice") == 0) { return any_str(as3_str_slice(s, n0, n1)); }
		if (strcmp(name, "toLowerCase") == 0) { return any_str(as3_str_toLowerCase(s)); }
		if (strcmp(name, "toUpperCase") == 0) { return any_str(as3_str_toUpperCase(s)); }
		/* the locale forms: Flash uses the system locale, the console has none; the plain mapping
		   (Level Up!'s HUD calls toLocaleUpperCase on an untyped value) */
		if (strcmp(name, "toLocaleLowerCase") == 0) { return any_str(as3_str_toLowerCase(s)); }
		if (strcmp(name, "toLocaleUpperCase") == 0) { return any_str(as3_str_toUpperCase(s)); }
		/* localeCompare: Flash's difference of UTF-16 units (as3_str_localeCompare). No argument, undefined
		   and null compare with "undefined" and "null", as in a SWF of version 11 or later. ADAPTATION: an
		   older SWF's Flash Player answers 1 for "" and 0 for any other text there (avmplus bug 585791
		   compatibility); the runtime does not know the SWF version. It was missing: undefined, and the sort
		   it served kept its order. */
		if (strcmp(name, "localeCompare") == 0) {
			return any_num(as3_str_localeCompare(s, a0.tag == ANY_T_NULL ? "null" : any_to_str(a0)));
		}
		if (strcmp(name, "replace") == 0 && argc > 1) { return any_str(as3_str_replace(s, argv[0], argv[1])); }
		if (strcmp(name, "search") == 0) { return any_num(as3_str_search(s, a0)); }
		if (strcmp(name, "match") == 0) { return any_obj(as3_str_match(s, a0)); }
		as3_warn("no such String method", name);
		return ANY_UNDEF;
	}
	if (object.tag == ANY_T_NUM) {
		Any pf;
		if (useProto && classExtraCount != 0 && proto_find(as3_builtin_class("Number"), name, &pf)) {
			return callv_this(pf, object, argc, argv);
		}
		if (strcmp(name, "toString") == 0) {
			return any_str(as3_num_toString(object.u.n, argc > 0 && argv[0].tag != ANY_T_UNDEF ? AS3_INT(any_to_num(argv[0])) : 10));
		}
		if (strcmp(name, "toFixed") == 0) {
			return any_str(as3_num_toFixed(object.u.n, argc > 0 && argv[0].tag != ANY_T_UNDEF ? AS3_INT(any_to_num(argv[0])) : 0));
		}
		if (strcmp(name, "toExponential") == 0 || strcmp(name, "toPrecision") == 0) {
			/* no argument is Flash's default 0: a RangeError for toPrecision; an explicit undefined or null gives
			   String(n) there (as3_num_toPrecision_any), 0 for toExponential */
			if (name[2] == 'P' && argc > 0) {
				return any_str(as3_num_toPrecision_any(object.u.n, argv[0]));
			}
			int32_t d = argc > 0 ? AS3_INT(any_to_num(argv[0])) : 0;
			return any_str(name[2] == 'E' ? as3_num_toExponential(object.u.n, d) : as3_num_toPrecision(object.u.n, d));
		}
		if (strcmp(name, "toLocaleString") == 0) {
			return any_str(as3_num_str(object.u.n));
		}
		if (strcmp(name, "valueOf") == 0) {
			return object;
		}
		as3_warn("no such Number method", name);
		return ANY_UNDEF;
	}
	if (object.tag == ANY_T_BOOL) {
		Any pf;
		if (useProto && classExtraCount != 0 && proto_find(as3_builtin_class("Boolean"), name, &pf)) {
			return callv_this(pf, object, argc, argv);
		}
		if (strcmp(name, "toString") == 0 || strcmp(name, "toLocaleString") == 0) {
			return any_str(as3_bool_str(object.u.b));
		}
		if (strcmp(name, "valueOf") == 0) {
			return object;
		}
		as3_warn("no such Boolean method", name);
		return ANY_UNDEF;
	}
	const As3Class *k = class_of(object, &isClass);
	if (k == NULL) {
		missing("method call on null/undefined", object, name);
		return ANY_UNDEF;
	}
	if (!isClass && as3_is_bytes_class(k)) {
		bool handled = false;
		Any r = As3Bytes_dyncall(object.u.p, name, argc, argv, &handled);
		if (handled) {
			return r;
		}
	}
	if (!isClass) {
		if (k == &As3Dict_class) {
			As3Dict *d = object.u.p;
			if (!Dict_has(d, name)) {
				/* Object.prototype's methods */
				if (strcmp(name, "hasOwnProperty") == 0 || strcmp(name, "propertyIsEnumerable") == 0) {
					const char *key = argc > 0 && any_to_str(argv[0]) ? any_to_str(argv[0]) : "null";
					return any_bool(argc > 0 && Dict_has(d, key) && (name[0] == 'h' || !dont_enum(dont_enum_names(d, false), key)));
				}
				if (strcmp(name, "setPropertyIsEnumerable") == 0) {
					set_enumerable(d, argc > 0 ? argv[0] : ANY_UNDEF, argc > 1 ? argv[1] : ANY_UNDEF);
					return ANY_UNDEF;
				}
				if (strcmp(name, "isPrototypeOf") == 0) {
					return any_bool(false);
				}
				if (strcmp(name, "valueOf") == 0) {
					return object;
				}
				if (strcmp(name, "toString") == 0 || strcmp(name, "toLocaleString") == 0) {
					return any_str("[object Object]");
				}
			}
			return callv_this(Dict_gets(d, name), object, argc, argv);
		}
		if (as3_is_list_class(k)) {
			As3List *l = object.u.p;
			Any pf;
			if (useProto && proto_find(&As3List_class, name, &pf)) {
				return callv_this(pf, object, argc, argv);
			}
			if (strcmp(name, "push") == 0) {
				for (int i = 0; i < argc; i++)
					List_push(l, argv[i]);
				return any_num(l->length);
			}
			if (strcmp(name, "pop") == 0) { return List_pop(l); }
			if (strcmp(name, "shift") == 0) { return List_shift(l); }
			if (strcmp(name, "indexOf") == 0 && argc > 0) { return any_num(argc > 1 ? List_indexOfFrom(l, argv[0], any_to_num(argv[1])) : List_indexOf(l, argv[0])); }
			if (strcmp(name, "join") == 0) { return any_str(List_join(l, argc > 0 && argv[0].tag != ANY_T_UNDEF ? (argv[0].tag == ANY_T_NULL ? "null" : any_to_str(argv[0])) : ",")); }
			if (strcmp(name, "splice") == 0 && argc > 0) {
				int32_t start = AS3_INT(any_to_num(argv[0]));
				int32_t del = argc > 1 && argv[1].tag != ANY_T_UNDEF ? AS3_INT(any_to_num(argv[1])) : 0x7fffffff;
				return any_obj(List_splice(l, start, del, argc > 2 ? List_of((uint32_t)argc - 2, argv + 2) : NULL));
			}
			if (strcmp(name, "toString") == 0) { return any_str(List_toString(l)); }
			if (strcmp(name, "toLocaleString") == 0) {
				/* each item's toLocaleString, joined with ","; a String has none of its own and gives Object's,
				   "[object String]", as in Flash (Ruffle's array_tolocalestring test; T_ObjectProtoMethods) */
				StrBuf out = {0};
				for (uint32_t i = 0; i < l->length; i++) {
					Any v = LIST_AT(l, i);
					if (i > 0) {
						sb_addn(&out, ",", 1);
					}
					if (v.tag == ANY_T_STR) {
						sb_addn(&out, "[object String]", 15);
					} else if (v.tag != ANY_T_UNDEF && v.tag != ANY_T_NULL) {
						/* an object's own toLocaleString (or Object's); a Number's is its toString. One that gives
						   null adds "null", as Flash's `out += x.toLocaleString()` (avmplus Array.as); strlen(NULL)
						   crashed (T_ObjectProtoMethods) */
						sb_add(&out, any_to_str(v.tag == ANY_T_OBJ || v.tag == ANY_T_CLASS ? dyn_callv(v, "toLocaleString", 0, NULL) : v));
					}
				}
				return any_str(sb_done(&out));
			}
			/* Kingdom's Castle.morph: ARCHER_POSITIONS[i].slice() on an untyped element */
			if (strcmp(name, "slice") == 0) {
				return any_obj(List_slice(l, argc > 0 ? AS3_INT(any_to_num(argv[0])) : 0,
					argc > 1 && argv[1].tag != ANY_T_UNDEF ? AS3_INT(any_to_num(argv[1])) : 0x7fffffff));
			}
			if (strcmp(name, "concat") == 0) {
				As3List *out = List_slice(l, 0, 0x7fffffff);
				for (int i = 0; i < argc; i++)
					out = List_concat(out, argv[i]);
				return any_obj(out);
			}
			if (strcmp(name, "sort") == 0) {
				return any_obj(argc > 1 ? List_sort(l, 2, argv[0], argv[1]) : argc > 0 ? List_sort(l, 1, argv[0]) : List_sort(l, 0));
			}
			if (strcmp(name, "sortOn") == 0 && argc > 0) {
				return any_obj(argc > 1 ? List_sortOn(l, 2, argv[0], argv[1]) : List_sortOn(l, 1, argv[0]));
			}
			if (strcmp(name, "insertAt") == 0 && argc > 1) {
				List_splice(l, AS3_INT(any_to_num(argv[0])), 0, List_of(1, argv + 1));
				return ANY_UNDEF;
			}
			if (strcmp(name, "removeAt") == 0 && argc > 0) {
				As3List *gone = List_splice(l, AS3_INT(any_to_num(argv[0])), 1, NULL);
				return gone->length > 0 ? LIST_AT(gone, 0) : ANY_UNDEF;
			}
			if (argc > 0 && (strcmp(name, "forEach") == 0 || strcmp(name, "map") == 0 || strcmp(name, "filter") == 0 || strcmp(name, "some") == 0 ||
					strcmp(name, "every") == 0)) {
				return list_each(l, name[0] == 'f' ? name[1] : name[0], argv[0], argc > 1 ? argv[1] : ANY_UNDEF);
			}
			if (strcmp(name, "reverse") == 0) { return any_obj(List_reverse(l)); }
			if (strcmp(name, "unshift") == 0) {
				for (int i = argc - 1; i >= 0; i--)
					List_unshift(l, argv[i]);
				return any_num(l->length);
			}
			if (strcmp(name, "lastIndexOf") == 0 && argc > 0) { return any_num(argc > 1 ? List_lastIndexOfFrom(l, argv[0], any_to_num(argv[1])) : List_lastIndexOf(l, argv[0])); }
			/* XMLList methods (E4X): over every XML node of the list (SaveData: xml.vars.child(name).length()) */
			if (strcmp(name, "length") == 0) { return any_num(l->length); }
			if (strcmp(name, "child") == 0 || strcmp(name, "children") == 0 || strcmp(name, "elements") == 0 ||
				strcmp(name, "descendants") == 0 || strcmp(name, "text") == 0) {
				As3List *out = List_new();
				const char *what = argc > 0 ? any_to_str(argv[0]) : "*";
				for (uint32_t i = 0; i < l->length; i++) {
					Any it = LIST_AT(l, i);
					if (it.tag != ANY_T_OBJ || it.u.p == NULL || ((As3Object *)it.u.p)->klass != &As3Xml_class) {
						continue;
					}
					As3Xml *x = it.u.p;
					As3List *part = strcmp(name, "child") == 0 ? Xml_child(x, what ? what : "null") :
						strcmp(name, "children") == 0 ? Xml_children(x) : strcmp(name, "elements") == 0 ? Xml_elements(x, what ? what : "*") :
						strcmp(name, "descendants") == 0 ? Xml_descendants(x, what ? what : "*") : Xml_text(x);
					for (uint32_t j = 0; j < part->length; j++)
						List_push(out, LIST_AT(part, j));
				}
				return any_obj(out);
			}
			if (strcmp(name, "toXMLString") == 0) {
				const char *s = "";
				for (uint32_t i = 0; i < l->length; i++) {
					Any it = LIST_AT(l, i);
					const char *one = it.tag == ANY_T_OBJ && it.u.p && ((As3Object *)it.u.p)->klass == &As3Xml_class ? Xml_toXMLString(it.u.p) : any_to_str(it);
					s = i ? AS3_CAT(s, "\n", one ? one : "") : (one ? one : "");
				}
				return any_str(s);
			}
			if (is_xml_list(object)) {
				if (strcmp(name, "contains") == 0) { return any_bool(XmlList_contains(l, argc > 0 ? argv[0] : ANY_UNDEF)); }
				if (strcmp(name, "copy") == 0) { return any_obj(XmlList_copy(l)); }
				if (strcmp(name, "normalize") == 0) { return any_obj(XmlList_normalize(l)); }
				if (strcmp(name, "hasSimpleContent") == 0) { return any_bool(XmlList_hasSimpleContent(l)); }
				if (strcmp(name, "hasComplexContent") == 0) { return any_bool(XmlList_hasComplexContent(l)); }
				static const char *const ofOne[] = {"appendChild", "prependChild", "insertChildAfter", "insertChildBefore", "setChildren", "replace",
					"setName", "setLocalName", "name", "localName", "nodeKind", "parent", "childIndex"};
				for (size_t i = 0; l->length == 1 && i < sizeof ofOne / sizeof *ofOne; i++) {
					if (strcmp(name, ofOne[i]) == 0) { /* a method of XML on a list of one element is that element's (ECMA-357 11.2.2.1) */
						return dyn_callv_in(scope, LIST_AT(l, 0), name, argc, argv);
					}
				}
			}
		}
		if (k == &As3Xml_class) {
			As3Xml *x = object.u.p;
			if (strcmp(name, "appendChild") == 0 && argc > 0) { return any_obj(Xml_appendChild(x, argv[0])); }
			if (strcmp(name, "name") == 0) { return Xml_name(x) ? any_str(Xml_name(x)) : ANY_NULL; }
			if (strcmp(name, "children") == 0) { return any_obj(Xml_children(x)); }
			if (strcmp(name, "toString") == 0) { return any_str(Xml_toString(x)); }
			if (strcmp(name, "toXMLString") == 0) { return any_str(Xml_toXMLString(x)); }
			if (strcmp(name, "attribute") == 0 && argc > 0) { return any_str(Xml_attr(x, any_to_str(argv[0]))); }
			if (strcmp(name, "child") == 0 && argc > 0) { return any_obj(Xml_child(x, any_to_str(argv[0]))); }
			if (strcmp(name, "elements") == 0) { return any_obj(Xml_elements(x, argc > 0 ? any_to_str(argv[0]) : "*")); }
			if (strcmp(name, "attributes") == 0) { return any_obj(Xml_attributes(x)); }
			if (strcmp(name, "copy") == 0) { return any_obj(Xml_copy(x)); }
			if (strcmp(name, "length") == 0) { return any_num(1); }
			if (strcmp(name, "localName") == 0) { return Xml_localName(x) ? any_str(Xml_localName(x)) : ANY_NULL; }
			if (strcmp(name, "nodeKind") == 0) { return any_str(Xml_nodeKind(x)); }
			if (strcmp(name, "hasSimpleContent") == 0) { return any_bool(Xml_hasSimpleContent(x)); }
			if (strcmp(name, "hasComplexContent") == 0) { return any_bool(Xml_hasComplexContent(x)); }
			if (strcmp(name, "parent") == 0) { return x->parentNode != NULL ? any_obj(x->parentNode) : ANY_UNDEF; } /* (undefined in Flash) */
			if (strcmp(name, "childIndex") == 0) { return any_num(Xml_childIndex(x)); }
			if (strcmp(name, "hasOwnProperty") == 0 && argc > 0) { return any_bool(Xml_hasOwnProperty(x, any_to_str(argv[0]))); }
			if (strcmp(name, "text") == 0) { return any_obj(Xml_text(x)); }
			if (strcmp(name, "setName") == 0 && argc > 0) { Xml_setName(x, any_to_str(argv[0])); return ANY_UNDEF; }
			if (strcmp(name, "setLocalName") == 0 && argc > 0) { Xml_setLocalName(x, any_to_str(argv[0])); return ANY_UNDEF; }
			if (strcmp(name, "contains") == 0) { return any_bool(Xml_contains(x, argc > 0 ? argv[0] : ANY_UNDEF)); }
			if (strcmp(name, "prependChild") == 0 && argc > 0) { return any_obj(Xml_prependChild(x, argv[0])); }
			if (strcmp(name, "setChildren") == 0 && argc > 0) { return any_obj(Xml_setChildren(x, argv[0])); }
			if (strcmp(name, "normalize") == 0) { return any_obj(Xml_normalize(x)); }
			if (strcmp(name, "replace") == 0 && argc > 1) { return any_obj(Xml_replace(x, argv[0], argv[1])); }
			if (strncmp(name, "insertChild", 11) == 0 && argc > 1) {
				As3Xml *r = strcmp(name + 11, "After") == 0 ? Xml_insertChildAfter(x, argv[0], argv[1]) :
					strcmp(name + 11, "Before") == 0 ? Xml_insertChildBefore(x, argv[0], argv[1]) : NULL;
				return r != NULL ? any_obj(r) : ANY_UNDEF;
			}
		}
		if (k == &As3Closure_class && strcmp(name, "call") == 0) {
			return callv_this(object, argc > 0 ? argv[0] : ANY_UNDEF, argc > 0 ? argc - 1 : 0, argv + 1);
		}
		if (k == &As3Closure_class && strcmp(name, "apply") == 0) {
			/* f.apply(thisArg, args): the items of args as the arguments (thisArg: `this` of a function expression; a method closure keeps its object) */
			As3List *l = NULL;
			if (argc > 1 && argv[1].tag == ANY_T_OBJ && argv[1].u.p != NULL &&
				as3_is_list_class(((const As3Object *)argv[1].u.p)->klass)) {
				l = argv[1].u.p;
			}
			return callv_this(object, argc > 0 ? argv[0] : ANY_UNDEF, l ? (int)l->length : 0, l ? List_anys(l) : NULL);
		}
	}
	const As3MethodInfo *m = find_method(k, name, scope, isClass);
	if (m != NULL) {
		if (m->thunk != NULL) {
			return m->thunk(isClass ? NULL : object.u.p, argc, argv);
		}
		missing("method has no thunk (as2c: its parameters are not simple)", object, name);
		return ANY_UNDEF;
	}
	/* a field that holds a function */
	const As3FieldInfo *f = find_field(k, name, isClass, scope);
	if (f != NULL) {
		return callv_this(field_read(f, object.u.p), object, argc, argv);
	}
	char accessor[96];
	snprintf(accessor, sizeof accessor, "get_%s", name);
	const As3MethodInfo *g = find_method(k, accessor, scope, isClass);
	if (g != NULL && g->thunk != NULL) { /* a getter that gives a function */
		return callv_this(g->thunk(isClass ? NULL : object.u.p, 0, NULL), object, argc, argv);
	}
	if (isClass) {
		ClassExtra *e = class_extra(k, false);
		if (e != NULL && Dict_has(e->props, name)) { /* Math.isNaN = function... then Math.isNaN(x) */
			return callv_this(Dict_gets(e->props, name), object, argc, argv);
		}
	} else {
		if (is_proxy(k)) {
			Any *args = as3_alloc(((size_t)argc + 1) * sizeof *args);
			args[0] = proxy_name(name);
			for (int i = 0; i < argc; i++)
				args[i + 1] = argv[i];
			return proxy_call(object, "callProperty", argc + 1, args);
		}
		Any pf;
		if (useProto && proto_find(k, name, &pf)) {
			return callv_this(pf, object, argc, argv);
		}
		if (dyn_slot(object.u.p, k) != NULL || as3_is_list_class(k)) { /* a function stored in a dynamic object's property */
			As3Dict *props = dyn_props(object.u.p, k, false);
			if (props != NULL && Dict_has(props, name)) {
				return callv_this(Dict_gets(props, name), object, argc, argv);
			}
		}
	}
	/* Object.prototype's other methods, inherited by every object and class: reached only when the class declares no
	   own one. ES4Class.toString() is "[class ES4Class]", [1, 2].valueOf() the Array itself (Ruffle's class_to_string,
	   class_value_of and array_valueof tests); they were "no such method" and undefined (T_ObjectProtoMethods) */
	if (argc == 0 && strcmp(name, "valueOf") == 0) {
		return object;
	}
	if (argc == 0 && strcmp(name, "toString") == 0) {
		return any_str(any_to_str(object));
	}
	if (argc == 0 && strcmp(name, "toLocaleString") == 0) {
		/* Object.prototype.toLocaleString is Object's toString, not the class's own: "[object X]" even when X
		   declares a toString (avmplus Object.as: prototype.toString = prototype.toLocaleString = _toString(this),
		   ScriptObject::implToString); it gave the class's toString (T_ObjectProtoMethods) */
		return any_str(isClass ? AS3_CAT("[class ", k->name, "]") : AS3_CAT("[object ", k->name, "]"));
	}
	if (strcmp(name, "isPrototypeOf") == 0) {
		return any_bool(false);
	}
	if (!isClass && strcmp(name, "propertyIsEnumerable") == 0 && argc > 0) {
		/* the properties a dynamic object was given at run time; a declared member is not enumerable. An Array's
		   items are, its length is not (avmplus ArrayObject::getAtomPropertyIsEnumerable); [1, 2].propertyIsEnumerable(0)
		   was false (T_ObjectProtoMethods) */
		const char *key = any_to_str(argv[0]);
		if (key == NULL) {
			key = "null";
		}
		Number i = as3_str_num(key);
		if (as3_is_list_class(k) && !isnan(i) && i >= 0 && i == as3_floor(i) && i < 4294967295.0 && as3_streq(any_to_str(any_num(i)), key)) {
			return any_bool(dyn_has_in(scope, object, any_str(key)));
		}
		As3Dict *props = dyn_props(object.u.p, k, false);
		return any_bool(props != NULL && Dict_has(props, key) && !dont_enum(dont_enum_names(props, false), key));
	}
	if (!isClass && strcmp(name, "setPropertyIsEnumerable") == 0 && (dyn_slot(object.u.p, k) != NULL || as3_is_list_class(k))) {
		/* a dynamic object's run-time property; an Array's item stays enumerable */
		set_enumerable(dyn_props(object.u.p, k, false), argc > 0 ? argv[0] : ANY_UNDEF, argc > 1 ? argv[1] : ANY_UNDEF);
		return ANY_UNDEF;
	}
	/* Object.prototype.hasOwnProperty, inherited by every object: reached only when the class
	   declares no own one (a native method such as Graphics.lineStyle counts as a member, as in
	   Flash) */
	if (!isClass && strcmp(name, "hasOwnProperty") == 0 && argc > 0) {
		return any_bool(dyn_has_in(scope, object, argv[0]));
	}
	missing("no such method", object, name);
	return ANY_UNDEF;
}

Any dyn_index(Any object, Any key)
{
	return dyn_index_in(AS3_SCOPE_ALL, object, key);
}

/* a number that is a byte's place. An untyped ByteArray's [i] went by the NAME of the place ("1234567"): a text
   made and read for every byte, 13 s for 500 000 sound samples on the 3DS (Level Up!'s song, 2026-12-04) */
static bool byte_index(const As3Class *k, Any key, int32_t *index)
{
	if (key.tag != ANY_T_NUM || !(key.u.n >= 0 && key.u.n < 2147483647.0) || !as3_is_bytes_class(k)) {
		return false;
	}
	*index = (int32_t)key.u.n;
	return *index == key.u.n;
}

/* an Array index: a whole number 0 .. 2^32-2, as in Flash. The number key (list_index_key: a[k], a[k] = v) and
   the text key (list_index_text: "k" in a, delete a["k"]) both go by this one rule; a place from LIST_LENGTH_MAX on is
   kept by its name (As3List.far). They had different limits (2^31-1 and 2^32-1): after a[2147483647] = v,
   "2147483647" in a was false */
static bool list_index_number(Number n)
{
	return n >= 0 && n <= 4294967294.0 && n == as3_floor(n);
}

/* a canonical Array/Vector index key: a list_index_number, or its decimal text ("1", not "01"/"1.5") */
static bool list_index_key(Any key, uint32_t *out)
{
	Number n;
	if (key.tag == ANY_T_NUM) {
		n = key.u.n;
	} else if (key.tag == ANY_T_STR && key.u.s != NULL) {
		n = as3_str_num(key.u.s);
		if (isnan(n) || !as3_streq(any_to_str(any_num(n)), key.u.s)) {
			return false;
		}
	} else {
		return false;
	}
	if (!list_index_number(n)) {
		return false;
	}
	*out = (uint32_t)n;
	return true;
}

/* text that names an Array's item: a list_index_number written as such ("1", not "1.5", "01" nor "1e0");
   n is the text's number. Any other text is a dynamic property's name, as in Flash (audit LSCAN-04, L2) */
static bool list_index_text(const char *s, Number n)
{
	return !isnan(n) && list_index_number(n) && as3_streq(any_to_str(any_num(n)), s);
}

Any dyn_index_in(const As3Class *scope, Any object, Any key)
{
	if (object.tag == ANY_T_OBJ) {
		const As3Class *k = ((As3Object *)object.u.p)->klass;
		int32_t at;
		uint32_t listAt;
		if (as3_is_list_class(k) && list_index_key(key, &listAt)) {
			return List_getN(object.u.p, listAt);
		}
		if (k == &As3Dict_class) {
			return Dict_get(object.u.p, key);
		}
		if (k == &As3Xml_class && key.tag == ANY_T_NUM) {
			return key.u.n == 0 ? object : ANY_UNDEF;
		}
		if (byte_index(k, key, &at)) { /* after the lists and the Dictionary: they are far more often here */
			return any_num(As3Bytes_get(object.u.p, at));
		}
	}
	if (object.tag == ANY_T_STR && key.tag == ANY_T_NUM) {
		return any_str(as3_str_charAt(object.u.s, AS3_INT(key.u.n)));
	}
	const char *name = any_to_str(key);
	return dyn_get_in(scope, object, name ? name : "null");
}

/* as3rt.h */
Any dyn_index_joined(const As3Class *scope, Any object, const char *left, Number n)
{
	typedef struct Joined {
		const As3Class *klass, *scope;
		const char *left;
		const As3FieldInfo *field;
		uint32_t n;
	} Joined;
	enum { PLACES = 256, LARGEST = 1000 };
	static Joined known[PLACES];
	Joined *at = NULL;
	if (object.tag == ANY_T_OBJ && object.u.p != NULL && n >= 0 && n < LARGEST) {
		const uint32_t i = (uint32_t)n;
		const As3Class *k = ((As3Object *)object.u.p)->klass;
		if ((Number)i == n && k != NULL) {
			at = &known[(i * 7 + (uint32_t)((uintptr_t)left >> 2) * 31 + (uint32_t)((uintptr_t)k >> 4) * 17) % PLACES];
			if (at->klass == k && at->left == left && at->n == i && at->scope == scope) {
				return field_read(at->field, object.u.p);
			}
			if (!plain_instance(k)) {
				at = NULL;
			}
		}
	}
	const char *name = AS3_CAT(left, as3_num_str(n));
	if (at != NULL) {
		const As3Class *k = ((As3Object *)object.u.p)->klass;
		const As3FieldInfo *f = find_field(k, name, false, scope);
		if (f != NULL) {
			*at = (Joined){k, scope, left, f, (uint32_t)n};
			return field_read(f, object.u.p);
		}
	}
	return dyn_index_in(scope, object, any_str(name));
}

Any dyn_call_index_in(const As3Class *scope, Any object, Any key, int argc, const Any *argv)
{
	if (key.tag == ANY_T_STR && key.u.s != NULL) {
		return dyn_callv_in(scope, object, key.u.s, argc, argv);
	}
	return callv_this(dyn_index_in(scope, object, key), object, argc, argv);
}

Any dyn_index_set(Any object, Any key, Any value)
{
	return dyn_index_set_in(AS3_SCOPE_ALL, object, key, value);
}

Any dyn_index_set_in(const As3Class *scope, Any object, Any key, Any value)
{
	if (object.tag == ANY_T_OBJ) {
		const As3Class *k = ((As3Object *)object.u.p)->klass;
		int32_t at;
		uint32_t listAt;
		if (as3_is_list_class(k) && list_index_key(key, &listAt)) {
			return List_setN(object.u.p, listAt, value);
		}
		if (k == &As3Dict_class) {
			return Dict_set(object.u.p, key, value);
		}
		if (byte_index(k, key, &at)) {
			As3Bytes_set(object.u.p, at, AS3_INT(any_to_num(value)));
			return value;
		}
	}
	const char *name = any_to_str(key);
	return dyn_set_in(scope, object, name ? name : "null", value);
}

bool dyn_has(Any object, Any name)
{
	return dyn_has_in(AS3_SCOPE_ALL, object, name);
}

bool dyn_has_in(const As3Class *scope, Any object, Any name)
{
	const char *n = any_to_str(name);
	bool isClass;
	if (any_is_geom(object) || object.tag == ANY_T_RAW) {
		return n != NULL && struct_member(object, n) != NULL;
	}
	const As3Class *k = class_of(object, &isClass);
	if (k == NULL || n == NULL) {
		return false;
	}
	if (!isClass) {
		/* a Dictionary's object key by its identity, as d[key] stores it (audit LSCAN-03) */
		if (k == &As3Dict_class) {
			char b[KEY_ROOM];
			return Dict_has(object.u.p, key_str(name, b));
		}
		if (k == &As3Xml_class) {
			return Xml_hasOwnProperty(object.u.p, n);
		}
		if (as3_is_list_class(k)) {
			/* an index is a whole number written as such ("1", not "0.5" nor "01"); "length" is there;
			   any other name is a dynamic property (audit LSCAN-04) */
			Number i = as3_str_num(n);
			if (list_index_text(n, i) && (i < LIST_LENGTH_MAX || ((As3List *)object.u.p)->vector)) {
				const As3List *l = object.u.p;
				return i < l->length ? list_has_item(l, (uint32_t)i) : i < LIST_LENGTH_MAX && list_far_has(l, (uint32_t)i);
			}
			if (strcmp(n, "length") == 0) {
				return true;
			}
		}
	}
	if (!isClass && is_proxy(k) && find_field(k, n, false, scope) == NULL && find_method(k, n, scope, false) == NULL &&
		find_method(k, AS3_CAT("get_", n), scope, false) == NULL) {
		/* `name in p` passes the name as it was given (a String), not a QName (Ruffle's proxy_hasproperty) */
		return any_to_bool(proxy_call(object, "hasProperty", 1, &name));
	}
	if (!isClass) {
		As3Dict *props = dyn_props(object.u.p, k, false);
		if (props != NULL && Dict_has(props, n)) {
			return true;
		}
	}
	return find_field(k, n, isClass, scope) != NULL || find_method(k, n, scope, isClass) != NULL ||
		find_method(k, AS3_CAT("get_", n), scope, isClass) != NULL;
}

/* E4X delete x.name / delete x.@name: every child element of that name, or the attribute, goes. On an
   XMLList, from each XML in it. It did nothing before: Snailiad's save deletes <mapData> before it appends
   the new one, and the save grew one more each time (audit AUD-001, T_AuditXml) */
static bool xml_delete(As3Xml *x, const char *name)
{
	if (x == NULL || name == NULL) {
		return false;
	}
	if (name[0] == '@') {
		if (strcmp(name, "@*") == 0) { /* every attribute, not one called "*" (XML_AUDIT X-01) */
			x->attrCount = 0;
			return true;
		}
		for (uint32_t i = 0; i < x->attrCount; i++)
			if (strcmp(x->attrNames[i], name + 1) == 0) {
				for (uint32_t j = i + 1; j < x->attrCount; j++) {
					AS3_STORE_WB(const char *, x->attrNames[j - 1], x->attrNames[j]);
					AS3_STORE_WB(const char *, x->attrValues[j - 1], x->attrValues[j]);
				}
				x->attrCount--;
				return true;
			}
		return true;
	}
	bool all = strcmp(name, "*") == 0, nodes = x->childList->length > 0;
	As3List *kept = List_new();
	for (uint32_t i = 0; i < x->childList->length; i++) {
		As3Xml *c = LIST_AT(x->childList, i).u.p;
		if (all || (c->kind == XML_ELEMENT && strcmp(c->name, name) == 0)) { /* a text node has no name; x.* takes it too */
			c->parentNode = NULL;
		} else {
			List_push(kept, LIST_AT(x->childList, i));
		}
	}
	AS3_STORE_WB(As3List *, x->childList, kept);
	if (all) {
		x->text = ""; /* <s>hi</s>: its text was its one child (X-03) */
	} else if (nodes) {
		Xml_retext(x); /* text is its text nodes together */
	}
	return true;
}

bool dyn_delete(Any object, Any key)
{
	if (is_xml(object) && key.tag == ANY_T_STR) {
		return xml_delete(object.u.p, key.u.s);
	}
	if (object.tag == ANY_T_OBJ && object.u.p != NULL && key.tag == ANY_T_STR && as3_is_list_class(((As3Object *)object.u.p)->klass)) {
		As3List *l = object.u.p;
		bool xmlList = l->length > 0 && dyn_props(l, l->klass, false) == NULL; /* (get_in's rule) */
		for (uint32_t i = 0; i < l->length; i++)
			xmlList = xmlList && is_xml(LIST_AT(l, i));
		if (xmlList) {
			for (uint32_t i = 0; i < l->length; i++)
				xml_delete(LIST_AT(l, i).u.p, key.u.s);
			return true;
		}
	}
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)object.u.p)->klass) && key.tag == ANY_T_NUM) {
		/* delete xmlList[i]: the node leaves its XMLList too (an XMLList from children() is a copy) */
		As3List *list = object.u.p;
		uint32_t listAt;
		if (!list_index_key(key, &listAt)) {
			listAt = 0xffffffffu;
		}
		Any item = listAt != 0xffffffffu ? List_getN(list, listAt) : ANY_UNDEF;
		As3Xml *x = item.tag == ANY_T_OBJ && item.u.p != NULL && ((As3Object *)item.u.p)->klass == &As3Xml_class ? item.u.p : NULL;
		if (x != NULL) {
			if (listAt != 0xffffffffu && listAt < list->length) {
				List_splice(list, (int32_t)listAt, 1, NULL);
			}
			if (x->parentNode != NULL) {
				As3Xml *parent = x->parentNode;
				As3List *siblings = parent->childList;
				bool gone = siblings == list;
				if (!gone) {
					int32_t at = List_indexOf(siblings, item);
					if (at >= 0) {
						List_splice(siblings, at, 1, NULL);
						gone = true;
					}
				}
				if (gone && x->kind == XML_TEXT) {
					Xml_retext(parent); /* text is its text nodes together (X-03) */
				} else if (!gone && x->kind == XML_TEXT && siblings->length == 0) { /* the one text of <s>hi</s> */
					parent->text = "";
				}
				x->parentNode = NULL;
			}
			return true;
		}
	}
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)object.u.p)->klass) && (key.tag == ANY_T_NUM || key.tag == ANY_T_STR)) {
		/* delete a[i] on an Array: the item becomes a hole, the length stays (audit LSCAN-10) */
		As3List *l = object.u.p;
		Number i = key.tag == ANY_T_NUM ? key.u.n : as3_str_num(key.u.s);
		/* a far place (As3List.far) is a named property: deleted below, the length stays */
		if (l->vector == 0 && !isnan(i) && i >= 0 && i == as3_floor(i) && i < (Number)LIST_LENGTH_MAX &&
		    (key.tag == ANY_T_NUM || as3_streq(any_to_str(any_num(i)), key.u.s))) {
			if (i < l->length) {
				list_put_hole(l, (uint32_t)i);
				list_sync(l);
			} else if (list_far_has(l, (uint32_t)i)) {
				list_far_box(l, (uint32_t)i)->v = 0;
			}
			return true;
		}
	}
	if (object.tag == ANY_T_OBJ && ((As3Object *)object.u.p)->klass == &As3Dict_class) {
		char b[KEY_ROOM];
		return Dict_delete(object.u.p, key_str(key, b)) /* an object key: by identity */;
	}
	if (object.tag == ANY_T_OBJ && object.u.p != NULL && is_proxy(((As3Object *)object.u.p)->klass)) {
		const As3Class *k = ((As3Object *)object.u.p)->klass;
		const char *n = any_to_str(key);
		n = n != NULL ? n : "null";
		if (find_field(k, n, false, AS3_SCOPE_ALL) != NULL || find_method(k, n, AS3_SCOPE_ALL, false) != NULL) {
			return false; /* a declared member is not deleted, and deleteProperty is not asked (proxy_deleteproperty) */
		}
		Any qn = proxy_name(n);
		return any_to_bool(proxy_call(object, "deleteProperty", 1, &qn));
	}
	if (object.tag == ANY_T_OBJ) {
		As3Dict *props = dyn_props(object.u.p, ((As3Object *)object.u.p)->klass, false);
		if (props != NULL) {
			return Dict_delete(props, any_to_str(key));
		}
	}
	return false;
}

/* for..in (names) or for each (values) over a Proxy: nextNameIndex from 0 until it gives 0 */
static As3List *proxy_enumerate(Any object, bool values)
{
	As3List *out = List_new();
	Any index = any_num(0);
	for (;;) {
		index = any_num(AS3_INT(any_to_num(proxy_call(object, "nextNameIndex", 1, &index))));
		if (index.u.n <= 0) {
			return out;
		}
		List_push(out, proxy_call(object, values ? "nextValue" : "nextName", 1, &index));
	}
}

/* for each over an Array: the list itself; one with named properties (types["hero"] = ...): its items, then those
   (Hack Slash Crawl's kinds of creatures, 2026-12-23) */
As3List *list_values(As3List *l)
{
	const As3Dict *d = l == NULL || l->vector ? NULL : dyn_props(l, l->klass, false);
	uint32_t n = 0;
	const uint32_t *places = l != NULL ? list_far_places(l, &n) : NULL;
	if ((d == NULL || d->length == 0) && n == 0) {
		return l;
	}
	As3List *out = List_new();
	for (uint32_t i = 0; i < l->length; i++) {
		if (list_has_item(l, i)) {
			List_push(out, List_get(l, (int32_t)i));
		}
	}
	for (uint32_t i = 0; i < n; i++) {
		List_push(out, List_get(l, (int32_t)places[i]));
	}
	if (d == NULL) {
		return out;
	}
	const As3Dict *hidden = dont_enum_names(d, false);
	for (uint32_t i = 0; i < d->length; i++) {
		if (d->keys[i] != NULL && !dont_enum(hidden, d->keys[i])) {
			List_push(out, d->values[i]);
		}
	}
	return out;
}

As3List *any_values(Any object)
{
	if (object.tag != ANY_T_OBJ) {
		return NULL;
	}
	const As3Class *k = ((As3Object *)object.u.p)->klass;
	if (is_proxy(k)) {
		return proxy_enumerate(object, true);
	}
	if (as3_is_list_class(k)) {
		return list_values(object.u.p);
	}
	if (k == &As3Xml_class) { /* for each over one XML node visits that node (an XMLList of one) */
		As3List *one = List_new();
		List_push(one, object);
		return one;
	}
	As3List *out = List_new();
	const As3Dict *d = k == &As3Dict_class ? object.u.p : dyn_props(object.u.p, k, false);
	as3_dict_purge_weak((As3Dict *)d);
	const As3Dict *hidden = dont_enum_names(d, false);
	if (d != NULL) {
		for (uint32_t i = 0; i < d->length; i++)
			if (d->keys[i] != NULL && !dont_enum(hidden, d->keys[i])) {
				List_push(out, d->values[i]);
			}
	}
	return out;
}

/* == of one of these is not identity alone (e4x_eq, a bound method's object and function) */
static bool eq_by_content(const As3Class *k)
{
	return k == &As3Closure_class || k == &As3Xml_class || is_proxy(k) || as3_is_list_class(k);
}

/* THE SEARCH THAT GAMES WRITE THEMSELVES: for each (o in list) { if (o == v) { .. } } (as2c emit_stmt.py s_ForIn). The next item from i
   that may be == v; what is before it is certainly not. None: the last item there is, so the loop variable ends with it as in Flash.
   A path search asks "is it in the list" for each neighbour of each step, millions of times: any_eq with its XML, number and text rules
   for each item stood for seconds at every level of Infectonator (Azahar, 2026-12-23) */
uint32_t List_skipTo(const As3List *l, uint32_t i, Any v)
{
	if (l->compact || v.tag != ANY_T_OBJ || v.u.p == NULL || eq_by_content(((const As3Object *)v.u.p)->klass)) {
		return i;
	}
	uint64_t want = any_box(v).v;
	const As3Class *plain = NULL; /* a class already looked at */
	uint32_t last = l->length - 1;
	for (uint32_t n = i; n < l->length; n++) {
		uint64_t b = l->items[n].v;
		if (b == want) {
			return n;
		}
		if (b == 0) { /* a hole */
			continue;
		}
		if ((b >> 47) == ANY_T_OBJ) {
			const As3Class *k = ((const As3Object *)(uintptr_t)(b & ANYBOX_PTR))->klass;
			if (k != plain) {
				if (eq_by_content(k)) {
					return n;
				}
				plain = k;
			}
		} else if ((b >> 47) != ANY_T_NULL && (b >> 47) != ANYBOX_T_UNDEF_SET) {
			return n; /* a number, a text: == turns the object into one */
		}
		last = n;
	}
	return last;
}

/* THE PLACES 0, 1, 2 ... OF A FULL SHORT ARRAY ARE THE SAME FOR EVERY ONE OF ITS LENGTH: one list for all, that nobody writes (only the
   loops of tools/as2c emit_stmt.py read it). Each loop had a new one, two or three blocks: Alter's physics runs 2200 a frame, a good
   part of its 1.8 MB (Azahar, 2026-12-24; T_ForInShared). NULL: not such an Array */
enum { PLACES_MOST = 64 };
static As3List *places_shared(const As3List *l)
{
	static As3List *shared[PLACES_MOST + 1];
	const uint32_t n = l->length;
	uint32_t far = 0;
	if (n > PLACES_MOST) {
		return NULL;
	}
	list_far_places(l, &far);
	const As3Dict *named = far > 0 || l->vector ? NULL : dyn_props((void *)l, l->klass, false);
	if (far > 0 || (named != NULL && named->length > 0)) {
		return NULL;
	}
	for (uint32_t i = 0; i < n; i++) {
		if (!list_has_item(l, i)) {
			return NULL;
		}
	}
	if (shared[n] == NULL) {
		static bool rooted;
		if (!rooted) {
			rooted = true;
			as3_gc_add_root(shared, sizeof shared);
		}
		As3List *made = List_new();
		for (uint32_t i = 0; i < n; i++) {
			List_push(made, any_num(i));
		}
		shared[n] = made;
	}
	return shared[n];
}

As3List *any_keys(Any object)
{
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)object.u.p)->klass) && !is_proxy(((As3Object *)object.u.p)->klass)) {
		As3List *same = places_shared(object.u.p);
		if (same != NULL) {
			return same;
		}
	}
	As3List *out = List_new();
	if (object.tag != ANY_T_OBJ) {
		return out;
	}
	const As3Class *k = ((As3Object *)object.u.p)->klass;
	if (is_proxy(k)) {
		return proxy_enumerate(object, false);
	}
	if (as3_is_list_class(k)) {
		for (uint32_t i = 0; i < ((As3List *)object.u.p)->length; i++)
			if (list_has_item((As3List *)object.u.p, i)) { /* a hole is not enumerated; a set undefined is (LSCAN-11) */
				List_push(out, any_num(i));
			}
		uint32_t n = 0;
		const uint32_t *places = list_far_places(object.u.p, &n);
		for (uint32_t i = 0; i < n; i++) {
			List_push(out, any_num(places[i]));
		}
	}
	if (!as3_is_list_class(k) || !((As3List *)object.u.p)->vector) {
		/* a Dictionary / Object, or the run-time properties of a dynamic class's object (an Array's too) */
		const As3Dict *d = k == &As3Dict_class ? object.u.p : dyn_props(object.u.p, k, false);
		if (d != NULL && d->weakKeys && d->weakSweep != as3_gc_runs) {
			dict_purge((As3Dict *)d);
		}
		const As3Dict *hidden = dont_enum_names(d, false);
		for (uint32_t i = 0; d != NULL && i < d->length; i++) {
			if (d->keys[i] == NULL || dont_enum(hidden, d->keys[i])) {
				continue;
			}
			Any key = d->keyObjects != NULL ? d->keyObjects[i] : ANY_UNDEF;
			if (key.tag == ANY_T_RAW) { /* a weak key's cell (LSCAN-08) */
				void *live = *(void **)key.u.p;
				if (live == NULL) {
					/* A preceding List_push can collect a key after dict_purge. */
					continue;
				}
				key = any_obj(live);
			}
			List_push(out, key.tag != ANY_T_UNDEF ? key : any_str(d->keys[i]));
		}
	}
	return out;
}

/* A property removed before a for..in loop comes to it is not visited, as in Flash Player and ECMA-262 (Immortall's
   collision loop, 2026-12-23). A list is only looked at; an object only when anything was deleted since the loop began. */
bool any_key_gone(Any object, const As3List *keys, uint32_t i, uint32_t deletes)
{
	if (object.tag != ANY_T_OBJ) {
		return false;
	}
	const As3Class *k = ((As3Object *)object.u.p)->klass;
	if (as3_is_list_class(k)) {
		const As3List *l = object.u.p;
		if (LIST_AT(keys, i).tag == ANY_T_STR) { /* a named property of an Array */
			return deletes != as3_dictDeletes && !dyn_has(object, LIST_AT(keys, i));
		}
		Number at = any_to_num(LIST_AT(keys, i));
		return at >= l->length ? !list_far_has(l, (uint32_t)at) : !list_has_item(l, (uint32_t)at);
	}
	if (deletes == as3_dictDeletes || is_proxy(k)) {
		return false;
	}
	return !dyn_has(object, LIST_AT(keys, i));
}

static bool is_real_class(const void *k)
{
	if (is_builtin_class(k)) {
		return true;
	}
	for (int i = 0; As3_classTable[i] != NULL; i++) {
		if (As3_classTable[i] == k) {
			return true;
		}
	}
	/* interfaces are classes too: a classref to one is not an embed path (T_JooIs: x is IFoo) */
	for (int i = 0; As3_interfaceTable != NULL && As3_interfaceTable[i].klass != NULL; i++) {
		if (As3_interfaceTable[i].klass == k) {
			return true;
		}
	}
	for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL; ci++) {
		if (ci->klass == k) {
			return true;
		}
	}
	extern const As3ClassInfo *const As3_engineReflectTable;
	for (const As3ClassInfo *ci = As3_engineReflectTable; ci != NULL && ci->klass != NULL; ci++) {
		if (ci->klass == k) {
			return true;
		}
	}
	return false;
}

/* [Embed] Class values: one real class object per asset path, so `data is Class` is true and
   `new data` gives the embedded object (as3_newv). Its name is the path, so trace is safe. */
typedef struct EmbedClass {
	As3Class klass;
	const char *path;
	struct EmbedClass *next;
} EmbedClass;
static EmbedClass *embedClasses; /* a list: the 257th path of a table of 256 came back as a String, not a Class */

static const char *embed_class_path(const As3Class *klass)
{
	for (const EmbedClass *e = embedClasses; e != NULL; e = e->next) {
		if (&e->klass == klass) {
			return e->path;
		}
	}
	return NULL;
}

Any any_embed_class(const char *path)
{
	static bool rooted;
	if (!rooted) {
		as3_gc_add_root(&embedClasses, sizeof embedClasses);
		rooted = true;
	}
	for (EmbedClass *e = embedClasses; e != NULL; e = e->next) {
		if (e->path == path || strcmp(e->path, path) == 0) {
			return any_class(&e->klass);
		}
	}
	EmbedClass *e = as3_alloc(sizeof *e);
	memset(e, 0, sizeof *e);
	e->klass.name = path;
	e->path = path;
	e->next = embedClasses;
	embedClasses = e;
	return any_class(&e->klass);
}

Any any_classref(const void *klass)
{
	if (klass == NULL) {
		return ANY_NULL;
	}
	return is_real_class(klass) ? any_class(klass) : any_embed_class((const char *)klass);
}

const void *any_to_classref(Any a)
{
	if (a.tag == ANY_T_STR) {
		return a.u.s;
	}
	const void *k = any_to_obj(a);
	/* an embed's C value is the path of its file (the comment above): the runtime object of
	   any_classref gives the path back, so a Class value read and compared is the same */
	const char *path = k != NULL ? embed_class_path(k) : NULL;
	return path != NULL ? path : k;
}

/* `new c(...)` on a Class value that holds a built-in class (as3_builtin_class: `var c:Class = Array`,
   getDefinitionByName("String")): what `new Array(...)`, `new String(...)` give when written out (emit.py new_class).
   These classes are in no class table, so as3_newv read them as an [Embed] file's path (audit M1).
   Found is false for a built-in class without a constructor here (Function) */
static Any builtin_new(const As3Class *k, int argc, const Any *argv, bool *found)
{
	*found = true;
	if (k == &As3List_class) {
		if (argc == 1) {
			return any_obj(List_new1(argv[0]));
		}
		As3List *l = List_new();
		for (int i = 0; i < argc; i++) {
			List_push(l, argv[i]);
		}
		return any_obj(l);
	}
	if (k == &As3Dict_class) {
		/* new Object(v) gives v itself when it is a value */
		return argc > 0 && !any_is_null(argv[0]) ? argv[0] : any_obj(Dict_new());
	}
	if (k == &As3Xml_class) {
		return any_obj(argc > 0 ? Xml_new(argv[0]) : Xml_parse(""));
	}
	if (k == &As3Bytes_class) {
		return any_obj(As3Bytes_new());
	}
	const char *name = k->name != NULL ? k->name : "";
	if (strcmp(name, "String") == 0) {
		return any_str(argc > 0 ? any_String(argv[0]) : ""); /* new String(null) is "null" */
	}
	if (strcmp(name, "Dictionary") == 0) {
		return any_obj(argc > 0 && any_to_bool(argv[0]) ? Dict_newWeak(true) : Dict_new());
	}
	if (strcmp(name, "Number") == 0) {
		return any_num(argc > 0 ? any_to_num(argv[0]) : 0);
	}
	if (strcmp(name, "int") == 0) {
		return any_num(argc > 0 ? AS3_INT(any_to_num(argv[0])) : 0);
	}
	if (strcmp(name, "uint") == 0) {
		return any_num(argc > 0 ? AS3_UINT(any_to_num(argv[0])) : 0);
	}
	if (strcmp(name, "Boolean") == 0) {
		return any_bool(argc > 0 && any_to_bool(argv[0]));
	}
	const bool point = strcmp(name, "Point") == 0;
	if (point || strcmp(name, "Rectangle") == 0) { /* (T_FullNameBesideLocal) */
		Number v[4] = {0, 0, 0, 0};
		for (int i = 0; i < argc && i < (point ? 2 : 4); i++) {
			v[i] = any_to_num(argv[i]);
		}
		return point ? any_point(as3_copy(v, 2 * sizeof v[0])) : any_rect(as3_copy(v, sizeof v));
	}
	*found = false;
	return ANY_NULL;
}

Any as3_newv(const void *klass, int argc, const Any *argv)
{
	const As3Class *k = klass;
	if (k == NULL) {
		as3_warn("new on a null class", "as3_new");
		return ANY_NULL;
	}
	if (is_builtin_class(k)) {
		bool found;
		Any made = builtin_new(k, argc, argv, &found);
		if (!found) {
			as3_warn("new on a built-in class value: not supported", k->name);
		}
		return made;
	}
	{
		/* An AS3 `Class` value is either a real class or an [Embed] (in C: the path of the file).
		   `new EmbeddedImage()` gives a Bitmap. Real classes are the ones in the class tables. */
		if (!is_real_class(k)) {
			const char *embed = embed_class_path(k);
			return Embed_object(embed != NULL ? embed : (const char *)klass);
		}
	}
	const As3MethodInfo *m = find_method(k, "$new", AS3_SCOPE_ALL, true);
	if (m != NULL && m->thunk != NULL) {
		return m->thunk(NULL, argc, argv);
	}
	if (k->construct != NULL && argc == 0) {
		return any_obj(k->construct());
	}
	as3_warn("new on a class value: no constructor thunk", k->name);
	return ANY_NULL;
}

/* `new f(...)` where f is a value of no known class (`new (o.f)()`, `var f:* = ...; new f()`): a Class value
   goes to as3_newv. A function expression or `new Function()` builds an object, as a constructor function
   does in Flash: a new Object is `this` in the call, and the call's result is used when it is an object.
   A method of a class is not a constructor (TypeError #1064), and any other value, null and undefined
   included, is TypeError #1007. Before, as3_newv read such a value as an [Embed] file's path */
static const char *closure_name(const As3Closure *c)
{
	for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL; ci++)
		for (uint32_t i = 0; i < ci->methodCount; i++)
			if (ci->methods[i].fn == c->fn) {
				return ci->methods[i].name;
			}
	return "function";
}

Any as3_new_value(Any klass, int argc, const Any *argv)
{
	if (klass.tag == ANY_T_CLASS || klass.tag == ANY_T_STR) { /* a String: an [Embed] path, as before */
		return as3_newv(any_to_classref(klass), argc, argv);
	}
	As3Closure *c = closure_of(klass);
	if (c == NULL) {
		as3_throw(as3_make_error("TypeError", "Error #1007: Instantiation attempted on a non-constructor.", 1007));
	}
	if (c->length < 0) {
		const char *name = closure_name(c);
		as3_throw(as3_make_error("TypeError", AS3_CAT("Error #1064: Cannot call method ", name != NULL ? name : "function", " as constructor."), 1064));
	}
	Any made = any_obj(Dict_new());
	Any r = callv_this(klass, made, argc, argv);
	return r.tag == ANY_T_OBJ || r.tag == ANY_T_CLASS ? r : made;
}

/* ---- small helpers for translated code ------------------------------------------------------------------- */

void *as3_copy(const void *value, size_t size)
{
	void *p = as3_alloc(size);
	memcpy(p, value, size);
	return p;
}

/* ADAPTATION: the game uses ByteArray.writeObject + readObject only to make a deep copy of an
   Object tree (AMF serialisation in Flash). The bytes are never looked at, so the tree itself is kept. */
Any any_deep_copy(Any value)
{
	if (value.tag != ANY_T_OBJ) {
		return value;
	}
	const As3Class *k = ((As3Object *)value.u.p)->klass;
	if (as3_is_list_class(k)) {
		const As3List *l = value.u.p;
		List_whole(l);
		As3List *out = List_sized((int32_t)l->length);
		for (uint32_t i = 0; i < l->length; i++)
			List_set(out, (int32_t)i, any_deep_copy(LIST_AT(l, i)));
		return any_obj(out);
	}
	if (k == &As3Dict_class) {
		const As3Dict *d = value.u.p;
		As3Dict *out = Dict_new();
		as3_dict_purge_weak((As3Dict *)d);
		for (uint32_t i = 0; i < d->length; i++)
			if (d->keys[i] != NULL) {
				Dict_sets(out, d->keys[i], any_deep_copy(d->values[i]));
			}
		return any_obj(out);
	}
	if (k == &As3Xml_class) {
		return any_obj(Xml_copy(value.u.p));
	}
	return value;
}

/* a public getter or setter of an object of this class (label "get_" or "set_" and the name), in it or a class it extends */
static bool has_accessor(const As3Class *klass, const char *label)
{
	for (const As3Class *k = klass; k != NULL; k = k->super) {
		const As3ClassInfo *ci = info_of(k);
		for (uint32_t i = 0; ci != NULL && i < ci->methodCount; i++)
			if (!ci->methods[i].isStatic && ci->methods[i].access == 0 && strcmp(ci->methods[i].name, label) == 0) {
				return true;
			}
	}
	return false;
}

/* describeType(object), steps: the public variables of its class and of the classes it extends (base class first) */
static void describe_variables(As3Xml *type, const As3Class *klass)
{
	if (klass == NULL) {
		return;
	}
	describe_variables(type, klass->super);
	const As3ClassInfo *ci = info_of(klass);
	for (uint32_t i = 0; ci != NULL && i < ci->fieldCount; i++)
		if (ci->fields[i].address == NULL && ci->fields[i].access == 0) {
			As3Xml *v = xml_new("variable");
			xml_add_attr(v, "name", ci->fields[i].name);
			Xml_appendChild(type, any_obj(v));
		}
}

/* ... then its public getters, once each (an override is listed where the getter was first declared); "readwrite"
   when the object also has its setter */
static void describe_getters(As3Xml *type, const As3Class *klass, const As3Class *own)
{
	if (klass == NULL) {
		return;
	}
	describe_getters(type, klass->super, own);
	const As3ClassInfo *ci = info_of(klass);
	for (uint32_t i = 0; ci != NULL && i < ci->methodCount; i++) {
		const As3MethodInfo *m = &ci->methods[i];
		if (m->isStatic || m->access != 0 || strncmp(m->name, "get_", 4) != 0 || has_accessor(klass->super, m->name)) {
			continue;
		}
		char setter[256];
		snprintf(setter, sizeof setter, "set_%s", m->name + 4);
		As3Xml *a = xml_new("accessor");
		xml_add_attr(a, "name", m->name + 4);
		xml_add_attr(a, "access", has_accessor(own, setter) ? "readwrite" : "readonly");
		Xml_appendChild(type, any_obj(a));
	}
}

/* describeType(object): its public variables, then its public getters (accessor, access readonly or readwrite), from
   the reflection table. JSON.stringify writes these before the dynamic properties, as Flash does (Ruffle's
   json_stringify_order test: variables, then getters, then dynamic properties; T_JsonClass). A const is listed as a
   variable: the table does not tell them apart. */
static void describe_instance(As3Xml *type, const As3Class *klass)
{
	describe_variables(type, klass);
	describe_getters(type, klass, klass);
}

As3Xml *as3_describeType(Any klass)
{
	As3Xml *type = xml_new("type");
	xml_add_attr(type, "name", any_qualifiedClassName(klass));
	const char *base = klass.tag == ANY_T_CLASS ? "Class" : any_superclassName(klass);
	if (base != NULL) {
		xml_add_attr(type, "base", base);
	}
	if (klass.tag == ANY_T_OBJ && ((As3Object *)klass.u.p)->klass != NULL) {
		describe_instance(type, ((As3Object *)klass.u.p)->klass);
		return type;
	}
	if (klass.tag != ANY_T_CLASS) {
		return type;
	}
	const As3ClassInfo *ci = info_of(klass.u.p);
	if (ci == NULL) {
		as3_warn("describeType: class has no reflection table", ((const As3Class *)klass.u.p)->name);
	}
	for (uint32_t i = 0; ci != NULL && i < ci->fieldCount; i++)
		if (ci->fields[i].address != NULL) {
			As3Xml *v = xml_new("variable");
			xml_add_attr(v, "name", ci->fields[i].name);
			Xml_appendChild(type, any_obj(v));
		}
	return type;
}

As3List *List_fromArray(const struct As3Array *array)
{
	const As3Array *a = (const As3Array *)array;
	As3List *l = List_new();
	for (uint32_t i = 0; a != NULL && i < a->length; i++)
		List_push(l, any_obj(a->items[i]));
	l->source = (struct As3Array *)a; /* after the pushes: they must not write back */
	return l;
}

As3List *List_ofPointers(void *const *items, uint32_t count)
{
	As3List *l = List_sized((int32_t)(items != NULL ? count : 0));
	for (uint32_t i = 0; items != NULL && i < count; i++)
		LIST_PUT(l, i, any_obj(items[i]));
	return l;
}

As3List *List_ofInts(const int32_t *items, uint32_t count, bool isUnsigned)
{
	As3List *l = List_sized((int32_t)(items != NULL ? count : 0));
	for (uint32_t i = 0; items != NULL && i < count; i++)
		LIST_PUT(l, i, any_num(isUnsigned ? (Number)(uint32_t)items[i] : (Number)items[i]));
	return l;
}

/* `new EmbeddedClass()` where the class is only known at run time (`new CSV_Data.minimap_csv[name]`):
   a picture gives a Bitmap, any other file a ByteArray, as Flash does (flash/flash.c Flash_embed_object) */
Any Embed_object(const char *embedName)
{
	if (as3_embed_object == NULL) {
		as3_throw(as3_make_error("Error", "embedded assets need the Flash layer", 1000));
	}
	return as3_embed_object(embedName);
}

/* ---- Math.random() --------------------------------------------------------------
 * ADAPTATION: Flash's Math.random algorithm is not documented; this is a seeded
 * generator (xorshift64*) so runs are reproducible. A game that defines its own
 * Math_random (Kingdom: game/Utils.c) builds with -DAS3_GAME_MATH_RANDOM.
 * (Math is AS3, not Flash: it lives in the runtime, 2026-12-07) */
#ifndef AS3_GAME_MATH_RANDOM
static uint64_t math_random_state = 0x853c49e6748fea9bULL;

void Math_random_seed(uint32_t seed)
{
	math_random_state = 0x853c49e6748fea9bULL ^ seed;
}

/* as3.h: where the sequence is: two runs that took another number of random numbers differ here */
uint32_t Math_random_where(void)
{
	return (uint32_t)(math_random_state ^ math_random_state >> 32);
}

Number Math_random(void)
{
	math_random_state ^= math_random_state >> 12;
	math_random_state ^= math_random_state << 25;
	math_random_state ^= math_random_state >> 27;
	uint64_t r = math_random_state * 2685821657736338717ULL;
	return (Number)(r >> 11) / 9007199254740992.0;
}
#endif

