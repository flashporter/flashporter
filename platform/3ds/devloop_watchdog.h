/* Adapted from KClough/devloop-3ds (https://github.com/KClough/devloop-3ds).
 * devloop_watchdog.h: restarts the 3DS when a test build freezes or crashes. Call devloop_watchdog()
 * once at the start of main and devloop_alive() in every frame. If the calls stop for longer than the
 * limit, or any thread crashes, it leaves a note in /3ds/devloop.froze, runs your save callback and
 * restarts the console. devloop.py reports the note as a failure. Leave it out of released builds.
 * Include it in one source file only.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <3ds.h>
#include <stdio.h>
#include <string.h>

#define DEVLOOP_FROZE "/3ds/devloop.froze"

#ifndef DEVLOOP_PLAIN
#ifdef AS3_PLAIN
#define DEVLOOP_PLAIN AS3_PLAIN
#else
#define DEVLOOP_PLAIN
#endif
#endif

typedef struct {
	ERRF_ExceptionData data;
	u32 thread;
} devloop_crash;

static DEVLOOP_PLAIN struct {
	volatile u32 beats;
	volatile bool crashed;
	volatile bool paused; /* the HOME Menu is open or the lid is closed */
	u32 limit;            /* seconds */
	char name[64];
	void (*save)(void);
	LightEvent fire;
	aptHookCookie hook;
	devloop_crash crash;
	struct {
		u32 id;
		const char *name;
	} threads[16];
	s32 named;
} devloop_dog;

static DEVLOOP_PLAIN u64 devloop_dog_stack[128]; /* the handler's own: the crashed thread's stack may be the problem */
static DEVLOOP_PLAIN struct {
	ERRF_ExceptionData data; /* the kernel writes here before it calls the handler */
	volatile u32 count;      /* how many threads crashed */
	void (*first)(void);     /* devloop_dog_crashed */
} devloop_dog_raw;
#ifdef __cplusplus
static_assert(__builtin_offsetof(__typeof__(devloop_dog_raw), count) == 92, "devloop_dog_exception uses these offsets");
#else
_Static_assert(__builtin_offsetof(__typeof__(devloop_dog_raw), count) == 92, "devloop_dog_exception uses these offsets");
#endif

static inline void devloop_alive(void)
{
	++devloop_dog.beats;
}

static void devloop_dog_apt(APT_HookType type, void *arg)
{
	(void)arg;
	if (type == APTHOOK_ONSUSPEND || type == APTHOOK_ONSLEEP) {
		devloop_dog.paused = true;
	}
	if (type == APTHOOK_ONRESTORE || type == APTHOOK_ONWAKEUP) {
		devloop_alive();
		devloop_dog.paused = false;
	}
}

/* Optional: names the calling thread for the note. The name must stay valid, so use a string literal. */
static inline void devloop_thread(const char *name)
{
	const u32 i = AtomicPostIncrement(&devloop_dog.named);
	if (i >= sizeof devloop_dog.threads / sizeof devloop_dog.threads[0]) {
		return;
	}
	devloop_dog.threads[i].name = name;
	svcGetThreadId(&devloop_dog.threads[i].id, CUR_THREAD_HANDLE);
}

/* Runs in the crashed thread, which may hold any lock. So it only takes notes; the watchdog's threads do the rest. */
static void devloop_dog_crashed(void)
{
	devloop_dog.crash.data = devloop_dog_raw.data;
	svcGetThreadId(&devloop_dog.crash.thread, CUR_THREAD_HANDLE);
	__dmb();
	devloop_dog.crashed = true;
	for (;;) {
		svcSleepThread(10000000000LL);
	}
}

/* The kernel calls this. All threads share one stack, so only the first crash may use it; later ones just sleep.
 * info points to devloop_dog_raw. */
static __attribute__((naked, target("arm"))) void devloop_dog_exception(ERRF_ExceptionInfo *info, CpuRegisters *regs)
{
	__asm__(
		"add r2, r0, #92\n"
		"1: ldrex r3, [r2]\n"
		"add r3, r3, #1\n"
		"strex r1, r3, [r2]\n"
		"cmp r1, #0\n"
		"bne 1b\n"
		"ldr r2, [r0, #96]\n"
		"cmp r3, #1\n"
		"bxeq r2\n"
		"2: mov r0, #0\n" /* svcSleepThread(4 s) */
		"mov r1, #1\n"
		"svc 0x0A\n"
		"b 2b\n");
}

static int devloop_dog_describe(char *text, size_t size)
{
	static const char *const types[] = {"prefetch abort", "data abort", "undefined instruction", "VFP exception"};
	const ERRF_ExceptionInfo *e = &devloop_dog.crash.data.excep;
	const CpuRegisters *r = &devloop_dog.crash.data.regs;
	char thread[32], address[48] = "", more[64] = "";
	snprintf(thread, sizeof thread, "%lu", (unsigned long)devloop_dog.crash.thread);
	for (u32 i = 0; i < sizeof devloop_dog.threads / sizeof devloop_dog.threads[0]; ++i) {
		if (devloop_dog.threads[i].name && devloop_dog.threads[i].id == devloop_dog.crash.thread) {
			snprintf(thread, sizeof thread, "%s", devloop_dog.threads[i].name);
		}
	}
	if (e->type <= ERRF_EXCEPTION_DATA_ABORT) {
		snprintf(address, sizeof address, ", address %08lx, status %08lx", (unsigned long)e->far, (unsigned long)e->fsr);
	}
	if (devloop_dog_raw.count > 1) {
		snprintf(more, sizeof more, "; %lu threads crashed, the values may be mixed", (unsigned long)devloop_dog_raw.count);
	}
	return snprintf(text, size, "CRASH %s: %s in thread %s, pc %08lx, lr %08lx, sp %08lx%s%s\n", devloop_dog.name,
		e->type <= ERRF_EXCEPTION_VFP ? types[e->type] : "exception", thread, (unsigned long)r->pc,
		(unsigned long)r->lr, (unsigned long)r->sp, address, more);
}

/* Runs apart from the timer: if the card is what hangs, this never ends and the restart comes anyway. */
static void devloop_dog_save(void *arg)
{
	(void)arg;
	LightEvent_Wait(&devloop_dog.fire);
	char text[320];
	const int n = devloop_dog.crashed
		? devloop_dog_describe(text, sizeof text)
		: snprintf(text, sizeof text, "%s: no frame for %lu s\n", devloop_dog.name, (unsigned long)devloop_dog.limit);
	FS_Archive card;
	Handle f;
	if (R_SUCCEEDED(FSUSER_OpenArchive(&card, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) {
		if (R_SUCCEEDED(FSUSER_OpenFile(&f, card, fsMakePath(PATH_ASCII, DEVLOOP_FROZE), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
			u32 written;
			FSFILE_SetSize(f, n);
			FSFILE_Write(f, &written, 0, text, n, FS_WRITE_FLUSH);
			FSFILE_Close(f);
		}
		FSUSER_CloseArchive(card);
	}
	if (devloop_dog.save) {
		devloop_dog.save();
	}
}

static void devloop_dog_watch(void *saver)
{
	u32 last = devloop_dog.beats, still = 0;
	while (still < devloop_dog.limit && !devloop_dog.crashed) {
		svcSleepThread(1000000000LL);
		if (devloop_dog.paused || devloop_dog.beats != last) {
			still = 0;
		} else {
			++still;
		}
		last = devloop_dog.beats;
	}
	LightEvent_Signal(&devloop_dog.fire);
	threadJoin((Thread)saver, 5000000000LL);
	for (;;) {
		PTMSYSM_RebootAsync(3000000000LL);
		svcSleepThread(10000000000LL);
	}
}

/* name: which build this is, for the note. save: may be NULL; runs on a thread of its own and has 5 seconds.
 * Call from the main thread: only its crash handler also covers the threads that have none of their own. */
static inline Result devloop_watchdog(const char *name, u32 seconds, void (*save)(void))
{
	snprintf(devloop_dog.name, sizeof devloop_dog.name, "%s", name);
	devloop_dog.limit = seconds;
	devloop_dog.save = save;
	LightEvent_Init(&devloop_dog.fire, RESET_ONESHOT);
	const Result rc = ptmSysmInit(); /* now, because a frozen program may hold the locks this needs */
	if (R_FAILED(rc)) {
		return rc;
	}
	/* Above the game's threads, or a busy loop would starve them. They sleep all the time. */
	Thread saver = threadCreate(devloop_dog_save, NULL, 8192, 0x18, -2, true);
	if (!saver) {
		return -1;
	}
	if (!threadCreate(devloop_dog_watch, saver, 4096, 0x18, -2, true)) {
		return -1;
	}
	aptHook(&devloop_dog.hook, devloop_dog_apt, NULL);
	devloop_thread("main");
	devloop_dog_raw.first = devloop_dog_crashed;
	/* Not the very end of the stack: Luma3DS checks that this address itself is ours */
	threadOnException(devloop_dog_exception, &devloop_dog_stack[126], &devloop_dog_raw.data);
	return 0;
}
