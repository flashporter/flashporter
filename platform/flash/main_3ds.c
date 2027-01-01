/* Nintendo 3DS program of a game translated WITH ITS OWN Flixel (tools/port.py; the translator is
 * tools/as2c). THE SAME FILE FOR EVERY SUCH GAME; the game's settings are in
 * Flash_game (translated/game/flash_game.c, written by port.py).
 *
 * The program is a Flash program: flash_port.c plays the Flash Player (stage, events, frames).
 *
 *   top screen    : the stage, scaled to fit 400 x 240 (StageScaleMode.SHOW_ALL), drawn on the CPU
 *                   (Flash_render) and shown through one texture; with Flash_game.focus a 1:1
 *                   400 x 240 window of a larger stage that keeps the player in view (Flash_fit)
 *   lower screen  : the same picture at 4/5 size; the stylus is the mouse there (MouseEvent)
 *   buttons       : Flash key codes (Flash_keyMap / Flash_game.keys); SELECT + START quits
 *   frame rate    : the SWF's frameRate (ENTER_FRAME that many times a second; the screen at 60 Hz)
 *   getTimer()    : the time the program has run (steps longer than 100 ms are cut to 100 ms)
 *
 * Files on the SD card (PORT_DATA_ROOT, e.g. sdmc:/3ds/kingdom):
 *   *.sol         SharedObject data
 *   runtime.log   start-up info and a speed line every STAT_FRAMES frames
 *   autotest.txt  scripted input for emulator tests (platform/common/script.h): one Flash frame per
 *                 screen frame, getTimer() = frame * 1000 / frameRate (the same as the PC runner),
 *                 "freeze N" writes screen_top.bmp / screen_bottom.bmp, "dump_every N" seq_*.bmp
 */
#include <3ds.h>
#include "platform/3ds/clock3ds.h"
#include <citro2d.h>
#include <citro3d.h>
#include <malloc.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <signal.h>
#include <string.h>
#include "flash_port.h"
#include "../../as3/as3rt.h"
#include "../../flash/media.h"
#include "../../flash/sound_backend.h"
#include "../../flash/readahead.h"
#include "../../flash/foresee.h"
#include "../common/joblog.h"
#ifdef PORT_JOB_LOG
JobRecord JobLog_ring[JOB_RING];
uint32_t JobLog_head, JobLog_now, JobLog_depth;
uint64_t JobLog_keeps[8];
int JobLog_keepAt;
uint64_t JobLog_us(void)
{
	return svcGetSystemTick() * 1000 / (SYSCLOCK_ARM11 / 1000);
}
/* between two frames: what is complete goes to the file. all: also a few (the end) */
static void joblog_write(bool all)
{
	static FILE *out;
	static uint32_t tail;
	static JobRecord some[1024];
	if (out == NULL && (out = fopen(PORT_DATA_ROOT "/jobs.bin", "wb")) == NULL) {
		return;
	}
	while (all || JobLog_head - tail >= 1024) {
		uint32_t n = 0;
		while (n < 1024 && __atomic_load_n(&JobLog_ring[tail % JOB_RING].seq, __ATOMIC_ACQUIRE) == tail + 1) {
			some[n++] = JobLog_ring[tail++ % JOB_RING];
		}
		if (n == 0) {
			if (JobLog_head - tail > JOB_RING) {
				tail = JobLog_head - JOB_RING / 2; /* (lost: the numbers tell) */
				continue;
			}
			break;
		}
		fwrite(some, sizeof *some, n, out);
	}
	if (all) {
		fflush(out);
	}
}
#endif
#include "../../flash/filters.h"
#include "../common/script.h"
#include "../common/frame_capture.h"
#include "../3ds/opendsp.h"
#include "../3ds/screen3ds.h"
#include "../3ds/gpu3ds.h"
#include "../3ds/asynclog.h"
#include "../3ds/plays.h"
#include "../common/playlog.h"
#ifdef DEVLOOP
#include "../3ds/devloop_return.h"
#include "../3ds/devloop_watchdog.h"
#ifndef DEVLOOP_WATCHDOG_SEC
#define DEVLOOP_WATCHDOG_SEC 60
#endif
#endif

typedef struct {
	u64 total, peak;
	uint32_t count, over;
	uint32_t drawFrame, uploadKB, commands, gameFrame;
} RenderBudget;

static void render_report(FILE *out, RenderBudget *b)
{
	if (b->count != 0) {
		fprintf(out, "   render budget: %lu of %lu over 8 ms, total %.2f ms max %.2f ms"
			" at draw frame %lu upload %lu KB commands %lu, game frame %lu\n", (unsigned long)b->over,
			(unsigned long)b->count, b->total * (1000.0 / SYSCLOCK_ARM11), b->peak * (1000.0 / SYSCLOCK_ARM11),
			(unsigned long)b->drawFrame, (unsigned long)b->uploadKB, (unsigned long)b->commands, (unsigned long)b->gameFrame);
		memset(b, 0, sizeof *b);
	}
}

/* a speed line in runtime.log every this many Flash frames: 60 under a test script; every 600 when a person plays (its
   ~10 lines of numbers are ~1 ms of one frame), with the drawing profile in every 150th frame instead of every 30th.
   The slow frames have their line either way */
static uint32_t statFrames = 60, profEvery;
#define STAT_FRAMES statFrames
#ifndef PROF_EVERY /* PORT_CFLAGS=-DPROF_EVERY=1: every slow frame line has its drawing times too */
#define PROF_EVERY 30 /* the drawing profile is taken in every PROF_EVERY-th frame (6 was a clock read per drawing call in a sixth of all frames: audit PF-16) */
#endif
#define PROF_FRAMES ((double)STAT_FRAMES / profEvery)

#ifndef PORT_DATA_ROOT
#define PORT_DATA_ROOT "sdmc:/3ds/flash-game"
#endif

/* translated code nests deep (closures, dynamic calls) */
u32 __stacksize__ = 1024 * 1024;
/* The linear heap (GPU-visible: sounds up to 512 KB, sound stream buffers, textures when video memory is
   full, citro3d's command buffers) is 32 MB by default, and 30 of them stayed free. The translated
   games' short sounds are at most ~5 MB (Anodyne); the rest goes to the heap, where the program's
   objects are: Snailiad's world map needs it (OUT OF MEMORY entering the game, 2026-11-22). 16 MB were left then; since
   the pictures are packed every game has 38 MB of heap or more, and Fear Less!, whose sheets take 10 MB of textures,
   had 1.8 MB of linear memory: 24 (22 games played for 5000 frames, 2026-12-03). */
#ifndef PORT_LINEAR_HEAP_KB /* PORT_CFLAGS=-DPORT_LINEAR_HEAP_KB=4096: a small one, to test what happens when it is full (gpu.c linear_give) */
#define PORT_LINEAR_HEAP_KB (32 * 1024)
#endif
u32 __ctru_linear_heap_size = PORT_LINEAR_HEAP_KB * 1024;

/* THE HEAP'S PLACE is 96 MB of addresses (OS_HEAP_AREA), and libctru gives the heap all the memory the linear heap
   leaves. With 24 MB of linear heap a game of less than ~4 MB of code got 98 MB: the console refuses that, and the
   program ended before main (svcBreak; Canabalt, Collisions Demo and EZPlatformer on a New 3DS, 2026-12-04). Azahar
   allows more, so no emulator run shows it. What does not fit goes to the linear heap.
   (port.py links with --wrap=__system_allocateHeaps)
   THE 64 MB APPLICATION REGION (an Old 3DS, or a New 3DS whose Homebrew Launcher runs in 64 MB mode: the same .3dsx got
   64 MB or 124 MB on the user's New 3DS, by how it was started) leaves ~56 MB for both heaps. 24 MB of linear heap left
   31 MB of heap: Snailiad ran out of memory where its world is made (its mini map: 240 animations a tile, ~18 MB), and
   LevelUp had 2.8 MB left. Those runs used 11 MB of linear heap at most (2026-12-11), and a full linear heap only gives
   textures back (gpu.c linear_give): there it is PORT_SMALL_LINEAR_HEAP_KB. */
#ifndef PORT_SMALL_LINEAR_HEAP_KB
#define PORT_SMALL_LINEAR_HEAP_KB (12 * 1024)
#endif
/* PORT_CFLAGS=-DPORT_SIM_LEFT_KB=56328: the heaps as if only that much were left for them (the 64 MB region of a real
   console; Azahar always gives 124 MB), to try the small region in the emulator. The number can also be written into the
   .3dsx, behind the mark: tools/azahar/azahar_farm.py does it, so both memories are tried with one build. 0: no limit */
#ifndef PORT_SIM_LEFT_KB
#define PORT_SIM_LEFT_KB 0
#endif
static const volatile struct {
	char mark[16];
	u32 kb;
} simLeft __attribute__((used)) = {"FP_SIM_LEFT_KB=", PORT_SIM_LEFT_KB};
extern u32 __ctru_heap_size;
void __real___system_allocateHeaps(void);
void __wrap___system_allocateHeaps(void)
{
	Handle limits = 0;
	s64 most = 0, used = 0;
	ResourceLimitType type = RESLIMIT_COMMIT;
	if (__ctru_heap_size == 0 && R_SUCCEEDED(svcGetResourceLimit(&limits, CUR_PROCESS_HANDLE))) {
		if (R_SUCCEEDED(svcGetResourceLimitLimitValues(&most, limits, &type, 1)) &&
			R_SUCCEEDED(svcGetResourceLimitCurrentValues(&used, limits, &type, 1))) {
			const u32 place = 94u << 20; /* a little under it: 94.1 MB were given on the console (Anodyne) */
			u32 left = (u32)(most - used) & ~0xfffu;
			const u32 only = simLeft.kb * 1024u;
			if (only != 0 && left > only) {
				left = only;
			}
			if (left > place && left - place > __ctru_linear_heap_size) {
				__ctru_linear_heap_size = left - place;
			} else if (left < (64u << 20) && __ctru_linear_heap_size > PORT_SMALL_LINEAR_HEAP_KB * 1024u) {
				__ctru_linear_heap_size = PORT_SMALL_LINEAR_HEAP_KB * 1024u;
			}
			if (only != 0) {
				__ctru_heap_size = left - __ctru_linear_heap_size; /* libctru would give the heap all the rest */
			}
		}
		svcCloseHandle(limits);
	}
	__real___system_allocateHeaps();
}

static FILE *rlog;

#include "platform/common/rowshare.h"
#include "platform/3ds/framelead.h"
#include "platform/3ds/onepage.h"

/* Synchronous row jobs only. No GC, I/O, or GPU calls on the helper.
   Core two is available to applications on New hardware. The file
   reader retains its own queue and never blocks a join on an SD read. */
typedef void (*PixelJob)(void *, int32_t, int32_t);
static struct {
	Thread thread;
	LightEvent start, done;
	RowShare job; /* (the game does what the helper has not taken: its core may be busy) */
	volatile bool quit;
} pixels;

static void pixel_worker(void *unused)
{
	(void)unused;
#ifdef DEVLOOP
	devloop_thread("pixels");
#endif
	for (;;) {
		LightEvent_Wait(&pixels.start);
		if (pixels.quit) {
			return;
		}
		JOB_BEGIN(jobHelp);
		while (RowShare_step(&pixels.job)) {
			if (RowShare_done(&pixels.job)) {
				LightEvent_Signal(&pixels.done);
			}
		}
		JOB_END(jobHelp, JOB_HELP, 0, 0, 0, 0);
	}
}

static void pixel_split(PixelJob fn, void *ctx, int32_t rows)
{
	RowShare_open(&pixels.job, fn, ctx, rows);
	lead_giveWay = true; /* (framelead.h: no picture is packed meanwhile) */
	LightEvent_Signal(&pixels.start);
	while (RowShare_step(&pixels.job)) {
	}
	while (!RowShare_done(&pixels.job)) { /* (a part the helper is at; the event may be of an earlier job) */
		LightEvent_Wait(&pixels.done);
	}
	lead_giveWay = false;
}

static void pixel_begin(void)
{
	bool available = false;
	APT_CheckNew3DS(&available);
	if (!available) {
		return;
	}
	s32 priority = 0x30;
	svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
	LightEvent_Init(&pixels.start, RESET_ONESHOT);
	LightEvent_Init(&pixels.done, RESET_ONESHOT);
	pixels.thread = threadCreate(pixel_worker, NULL, 24 * 1024, priority, 2, false);
	if (pixels.thread) {
		FlashParallel_split = pixel_split;
	}
}

static void pixel_end(void)
{
	if (pixels.thread) {
		FlashParallel_split = NULL;
		pixels.quit = true;
		LightEvent_Signal(&pixels.start);
		threadJoin(pixels.thread, UINT64_MAX);
		threadFree(pixels.thread);
		pixels.thread = NULL;
	}
}

/* A RECORDED PLAY (platform/3ds/plays.h): without autotest.txt the input and the clock of every frame are kept, with the
   save files the play began with. A problem a person met once is then played again as often as needed (Snailiad: out
   of memory in Mare Carelina, reached only by playing, 2026-11-22). */
static FILE *recFile;
static uint32_t gameFrame; /* the frame that runs (problem) */
#include "platform/common/framepace.h"
static uint32_t slowFrames, slowLongest; /* of the whole play (the log's last line) */


/* something went wrong: in runtime.log, and with the recorded play */
static void problem(const char *kind, const char *text)
{
	if (rlog != NULL) {
		fprintf(rlog, "PROBLEM at frame %lu: %s: %s\n", (unsigned long)gameFrame, kind, text);
		fflush(rlog);
	}
	if (recFile == NULL) {
		return;
	}
	PlayLog_flush();
	Plays_problem(gameFrame, kind, text);
}

/* called by the log's thread: the game's loop stands still. Its thread is not writing the recording then (a game that
   goes on in this very moment could break one line of it) */
static void stuck(uint32_t frame, int seconds)
{
	char text[80];
	snprintf(text, sizeof text, "no new frame for %d s after frame %lu", seconds, (unsigned long)frame);
	problem("stuck", text);
}

/* the saves (as3rt.h NativeFile_wake): a thread writes them while the game goes on. Above the game's thread, as the
   log's: it waits for the card nearly all the time, and a game that hangs would never let it finish a save. */
static LightLock saveLocks[2];
static LightEvent saveWake;

static void save_guard(int lock, bool take)
{
	if (take) {
		LightLock_Lock(&saveLocks[lock]);
	} else {
		LightLock_Unlock(&saveLocks[lock]);
	}
}

static void save_wake(void)
{
	LightEvent_Signal(&saveWake);
}

static void saves_main(void *arg)
{
	(void)arg;
#ifdef DEVLOOP
	devloop_thread("saves");
#endif
	for (;;) {
		LightEvent_Wait(&saveWake);
		NativeFile_settle();
	}
}

static void saves_start(void)
{
	LightLock_Init(&saveLocks[0]);
	LightLock_Init(&saveLocks[1]);
	LightEvent_Init(&saveWake, RESET_ONESHOT);
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	if (threadCreate(saves_main, NULL, 16 * 1024, prio > 0x19 ? prio - 1 : prio, -2, true) != NULL) {
		NativeFile_guard = save_guard;
		NativeFile_wake = save_wake;
		NativeFile_scan();
	}
}

/* the program is ending itself: its thread may hold a lock, so the saves' own thread is waited for, not helped */
static void saves_crash(void)
{
	for (int i = 0; i < 60 && NativeFile_unsaved(); i++) {
		svcSleepThread(50000000LL);
	}
}

/* abort() (an AS3 error nobody caught, no memory, the collector's checks) ends the program at once: what the log's thread
   has not written yet would be lost */
static void on_abort(int sig)
{
	(void)sig;
	fflush(stderr);
	problem("crash", "the program ended itself (abort): the last lines of runtime.log and stderr.txt say why");
	AsyncLog_crash();
	saves_crash();
}

/* the HOME menu and sleep: aptMainLoop returns only after them; the game gets Event.DEACTIVATE and
   then Event.ACTIVATE at the next frame, as a Flash game whose window lost and got back the focus (its
   focus listeners pause the sounds, clear the held keys: audit OT-09, 2026-11-25) */
static volatile bool appWasAway;
/* Report once after return. No extra card writes in the hook. The user's time away is excluded. */
static volatile struct {
	bool sleep;
	u64 flush, logs, saves;
} awayTicks;

static void apt_hook(APT_HookType type, void *param)
{
	(void)param;
	if (type == APTHOOK_ONSUSPEND || type == APTHOOK_ONSLEEP) {
		u64 start = svcGetSystemTick();
		Lead_pause(true);
		AsyncLog_away(true);
		fflush(stderr);
		PlayLog_flush(); /* the HOME menu may close the program: the recording so far is on the card */
		if (rlog != NULL) {
			fflush(rlog);
		}
		u64 flushed = svcGetSystemTick();
		AsyncLog_sync();
		u64 synced = svcGetSystemTick();
		NativeFile_settle();
		awayTicks.sleep = type == APTHOOK_ONSLEEP;
		awayTicks.flush = flushed - start;
		awayTicks.logs = synced - flushed;
		awayTicks.saves = svcGetSystemTick() - synced;
		appWasAway = true;
	} else if (type == APTHOOK_ONRESTORE || type == APTHOOK_ONWAKEUP) {
		Lead_pause(false);
		AsyncLog_away(false);
	}
}

static size_t linearLowest = (size_t)-1; /* the least free linear memory seen after a frame */

static void note(const char *line)
{
	if (rlog) {
		fprintf(rlog, "%s\n", line);
		fflush(rlog);
	}
}

extern u32 __ctru_heap_size;
/* diagnosis (runtime.log at an OUT OF MEMORY): malloc's own view of the heap */
extern char *fake_heap_start, *fake_heap_end;

/* THE HEAP MAP (runtime.log at an OUT OF MEMORY): newlib's malloc chunks walked from the start of the heap
   to its top chunk: the free memory by the size of its holes, the largest holes with what lies on either
   side of them (as3_gc_memory_kind: P the collector's pool, B its large blocks, ? other C memory), and a
   picture of the heap, a letter for each MAP_CELL bytes (what fills most of it; . free). Snailiad's NEW
   GAME found no room for 1.9 MB with 33 MB free in holes (Azahar, 2026-12-02): where are the holes? */
#define MAP_CELL (512u << 10)
static void heap_map(void)
{
	char said[700];
	Heap3ds_say(said, sizeof said);
	note(said);
	extern char *__malloc_sbrk_base;
	extern void *__malloc_av_[];
	char *p = __malloc_sbrk_base, *top = __malloc_av_[2];
	if (p == NULL || p == (char *)-1 || top == NULL || top < p) {
		return;
	}
	if (((uintptr_t)p + 8u) & 7u) {
		p += 8u - (((uintptr_t)p + 8u) & 7u);
	}
	char *start = p;
	static const size_t edge[] = {16u << 10, 64u << 10, 256u << 10, 1u << 20, 2u << 20};
	enum { BUCKETS = 6, LARGEST = 6, CELLS = 256 };
	uint32_t count[BUCKETS] = {0};
	size_t bytes[BUCKETS] = {0}, used[3] = {0};
	struct Hole {
		char *at;
		size_t size, beforeSize, afterSize;
		char before, after;
	} largest[LARGEST];
	memset(largest, 0, sizeof largest);
	static uint32_t cell[CELLS][4]; /* KB of P, B, ?, free in each cell */
	AS3_SKIP_ROOT_ONCE(cell);
	memset(cell, 0, sizeof cell);
	size_t cellBytes = MAP_CELL;
	while ((size_t)(top - start) / cellBytes >= CELLS)
		cellBytes *= 2;
	/* the other C memory by the size of its blocks: a size tells whose they are */
	enum { SIZES = 512, SHOWN = 14 };
	static AS3_PLAIN struct { uint32_t size, count; } other[SIZES];
	memset(other, 0, sizeof other);
	char *prev = NULL;
	size_t prevSize = 0;
	char prevKind = '?';
	bool lost = false;
	for (uint32_t guard = 0; p < top && guard < 4000000u; guard++) {
		size_t size = ((size_t *)p)[1] & ~(size_t)3;
		if (size < 16 || p + size > top) {
			lost = true;
			break;
		}
		char *next = p + size;
		bool inUse = next < top ? (((size_t *)next)[1] & 1u) != 0 : true;
		char kind = inUse ? as3_gc_memory_kind(p + 8, size - 8) : '.';
		int k = kind == 'P' ? 0 : kind == 'B' ? 1 : kind == '?' ? 2 : 3;
		size_t c0 = (size_t)(p - start) / cellBytes, c1 = (size_t)(next - 1 - start) / cellBytes;
		for (size_t c = c0; c <= c1 && c < CELLS; c++) {
			char *lo = start + c * cellBytes, *hi = lo + cellBytes;
			char *a = p > lo ? p : lo, *b = next < hi ? next : hi;
			cell[c][k] += (uint32_t)((size_t)(b - a) / 1024u);
		}
		if (inUse) {
			used[k] += size;
			for (uint32_t i = 0, at = (uint32_t)(size / 8) % SIZES; k == 2 && i < 64; i++, at = (at + 1) % SIZES) {
				if (other[at].count == 0 || other[at].size == size) {
					other[at].size = (uint32_t)size, other[at].count++;
					break;
				}
			}
		} else {
			int bk = 0;
			while (bk < BUCKETS - 1 && size >= edge[bk])
				bk++;
			count[bk]++, bytes[bk] += size;
			/* its place among the largest (the one after it is read below, when the walk gets there) */
			int at = LARGEST;
			while (at > 0 && largest[at - 1].size < size)
				at--;
			if (at < LARGEST) {
				memmove(&largest[at + 1], &largest[at], sizeof largest[0] * (size_t)(LARGEST - 1 - at));
				largest[at] = (struct Hole){p, size, prevSize, 0, prev != NULL ? prevKind : '-', '-'};
			}
		}
		for (int i = 0; i < LARGEST; i++)
			if (largest[i].at != NULL && largest[i].at + largest[i].size == p) {
				largest[i].after = kind, largest[i].afterSize = size;
			}
		prev = p, prevSize = size, prevKind = kind;
		p = next;
	}
	size_t topSize = ((size_t *)top)[1] & ~(size_t)3;
	char line[300];
	snprintf(line, sizeof line, "heap map: in use pool %lu KB, large blocks %lu KB, other %lu KB; top chunk %lu KB%s",
		(unsigned long)(used[0] / 1024), (unsigned long)(used[1] / 1024), (unsigned long)(used[2] / 1024),
		(unsigned long)(topSize / 1024), lost ? " (the walk lost its way: what follows is partial)" : "");
	note(line);
	int at = snprintf(line, sizeof line, "   other C memory (KB: blocks x bytes):");
	for (int n = 0; n < SHOWN && at < (int)sizeof line - 32; n++) {
		int most = 0;
		for (int i = 1; i < SIZES; i++) {
			most = (uint64_t)other[i].size * other[i].count > (uint64_t)other[most].size * other[most].count ? i : most;
		}
		if (other[most].count == 0) {
			break;
		}
		at += snprintf(line + at, sizeof line - (size_t)at, " %lu: %lux%lu", (unsigned long)((uint64_t)other[most].size * other[most].count / 1024), (unsigned long)other[most].count,
			(unsigned long)other[most].size);
		other[most].count = 0, other[most].size = 0;
	}
	note(line);
	snprintf(line, sizeof line, "   free holes: <16K %lu (%lu KB), <64K %lu (%lu KB), <256K %lu (%lu KB), <1M %lu (%lu KB), <2M %lu (%lu KB), >=2M %lu (%lu KB)",
		(unsigned long)count[0], (unsigned long)(bytes[0] / 1024), (unsigned long)count[1], (unsigned long)(bytes[1] / 1024),
		(unsigned long)count[2], (unsigned long)(bytes[2] / 1024), (unsigned long)count[3], (unsigned long)(bytes[3] / 1024),
		(unsigned long)count[4], (unsigned long)(bytes[4] / 1024), (unsigned long)count[5], (unsigned long)(bytes[5] / 1024));
	note(line);
	int n = snprintf(line, sizeof line, "   largest holes (before|hole|after):");
	for (int i = 0; i < LARGEST && largest[i].at != NULL && n < (int)sizeof line - 40; i++)
		n += snprintf(line + n, sizeof line - (size_t)n, " %c%lu|%lu|%c%lu", largest[i].before,
			(unsigned long)(largest[i].beforeSize / 1024), (unsigned long)(largest[i].size / 1024), largest[i].after,
			(unsigned long)(largest[i].afterSize / 1024));
	note(line);
	char map[CELLS + 1];
	size_t cells = (size_t)(top - start) / cellBytes + 1;
	if (cells > CELLS) {
		cells = CELLS;
	}
	for (size_t c = 0; c < cells; c++) {
		int best = 3;
		for (int k = 0; k < 3; k++)
			if (cell[c][k] > cell[c][best]) {
				best = k;
			}
		map[c] = "PB?."[best];
	}
	map[cells] = 0;
	snprintf(line, sizeof line, "   heap picture, %lu KB a letter (P pool, B large blocks, ? other, . free):", (unsigned long)(cellBytes / 1024));
	note(line);
	for (size_t c = 0; c < cells; c += 100) {
		snprintf(line, sizeof line, "   %.100s", map + c);
		note(line);
	}
}

/* where the program was: the words on the stack that look like return addresses into the code
   (arm-none-eabi-addr2line -f -e build/translated/3ds/<name>.elf <addresses>). From the caller's frame on: the own one
   holds what older calls left there, and the first 36 words were all of printf (Samorost 1, 2026-12-22) */
static __attribute__((noinline)) void stack_report(void)
{
	static char calls[1500];
	int n = snprintf(calls, sizeof calls, "stack:");
	const u32 *sp = (const u32 *)__builtin_frame_address(0);
	extern char __exidx_end[]; /* the end of the code (3dsx.ld) */
	int found = 0;
	for (int i = 0; i < 4096 && found < 150 && n < (int)sizeof calls - 12; i++) {
		u32 v = sp[i];
		if (v >= 0x00100000u && v < (u32)(uintptr_t)__exidx_end && (v & 1u) == 0) {
			n += snprintf(calls + n, sizeof calls - (size_t)n, " %08lx", (unsigned long)v);
			found++;
		}
	}
	note(calls);
}

static void heap_report(void)
{
	static int told;
	if (told++ < 3) {
		problem("memory", "out of memory, or it had to be cleared at once (runtime.log)");
	}
	struct mallinfo mi = mallinfo();
	char line[300];
	char *top = sbrk(0);
	/* fake_heap_end is malloc's line (platform/common/pages.h): the KB under it are free for either */
	snprintf(line, sizeof line, "heap: arena %lu KB, in use %lu KB, free inside %lu KB, top %p of %p..%p (%lu KB never taken)",
		(unsigned long)(mi.arena / 1024), (unsigned long)(mi.uordblks / 1024), (unsigned long)(mi.fordblks / 1024), (void *)top,
		(void *)fake_heap_start, (void *)fake_heap_end, (unsigned long)((size_t)(fake_heap_end - top) / 1024));
	note(line);
	heap_map();
	as3_gc_pool_report(note);
	Bitmap_report(note);
	stack_report();
}

/* where malloc's memory ends now */
static char *malloc_end(void)
{
	return sbrk(0);
}

/* the linear memory as the huge blocks' place (as3.h). What textures and sounds may still want stays free */
#define LINEAR_LEFT_MIN ((size_t)8 << 20)
/* a block this small is asked for only when the heap is full of small holes: less has to stay free. Each one stopped the game
   for a collection that found nothing, 100 times 160 ms (Super Mario 63, Azahar, 2026-12-22) */
#define LINEAR_SMALL_BLOCK ((size_t)128 << 10)
#define LINEAR_LEFT_SMALL ((size_t)2 << 20)
#ifdef PORT_LINEAR_CHECK
void LinearCheck_all(const char *when, uint32_t by);
void LinearCheck_huge(const void *p);
void LinearCheck_byCollector(void);
#define HUGE_MADE(p) LinearCheck_huge(p)
#else
#define HUGE_MADE(p) ((void)0)
#endif
#include "platform/common/never_full.h"
static void *vram_a_align(size_t size, size_t align)
{
	return vramMemAlignAt(size, align, VRAM_ALLOC_A);
}

static void *huge_alloc(size_t bytes, size_t back, bool last)
{
	if (!last) {
		size_t left = bytes < LINEAR_SMALL_BLOCK ? LINEAR_LEFT_SMALL : LINEAR_LEFT_MIN;
		size_t align = (bytes >= 16384u && (bytes & 16383u) == 0) ? 16384u : 128u;
		void *early = linearSpaceFree() + back >= bytes + left ? linearMemAlign(bytes, align) : NULL;
		HUGE_MADE(early);
		return early;
	}
	FT_START(ftFallback, FT_HEAP_FALLBACK, 0, 0, bytes, 128);
	void *p = Gpu3ds_linearAlloc(bytes);
	FT_STOP(ftFallback, p ? FT_OK : FT_FAILED, p ? bytes : 0);
	HUGE_MADE(p);
	static int said;
	if (p != NULL && said++ >= 20) {
		return p;
	}
	char line[120];
	snprintf(line, sizeof line, "a block of %lu KB found no room in the heap: %s", (unsigned long)(bytes / 1024),
		p != NULL ? "in linear memory" : "nor in linear memory");
	note(line);
	return p;
}

static bool pages_unmap(uintptr_t at, size_t bytes)
{
	u32 out = 0;
	return R_SUCCEEDED(svcControlMemory(&out, (u32)at, 0, (u32)bytes, MEMOP_FREE, (MemPerm)0));
}

static bool pages_map(uintptr_t at, size_t bytes)
{
	u32 out = 0;
	return R_SUCCEEDED(svcControlMemory(&out, (u32)at, 0, (u32)bytes, MEMOP_ALLOC, (MemPerm)(MEMPERM_READ | MEMPERM_WRITE)));
}

static uint64_t clock_us(void);
/* ONE HEAP OF PAGES for every block of a page or more (platform/3ds/onepage.c, platform/common/pages.h; as3.h as3_gc_paged_alloc): all the addresses
   but malloc's first MALLOC_MOST, up to a little under the main thread's stack (the end of the system's heap addresses, 0x10000000) */
#define MALLOC_MOST ((uintptr_t)16 << 20) /* more than its small blocks ever were: 1 to 3 MB */
static void pages_begin(void)
{
	const uintptr_t start = ((uintptr_t)malloc_end() + MALLOC_MOST + 0xfffu) & ~(uintptr_t)0xfffu, end = (uintptr_t)fake_heap_end, to = 0x0fe00000u;
	if (start < end && to > end) {
		fake_heap_end = (char *)start;
		Heap3ds_pages(&(PagesSystem){pages_unmap, pages_map, start, to, end, &fake_heap_end, malloc_end});
		as3_gc_paged_alloc = Heap3ds_take, as3_gc_paged_grow = Heap3ds_grow, as3_gc_paged_room = Heap3ds_room, as3_gc_paged_has = Heap3ds_has, as3_gc_paged_free = Heap3ds_open;
	}
}

static uint64_t clock_us(void);
static uint32_t free_memory_kb(void);
static bool in_linear(const void *p)
{
	extern u32 __ctru_linear_heap, __ctru_linear_heap_size;
	return (u32)(uintptr_t)p - __ctru_linear_heap < __ctru_linear_heap_size;
}

/* the two places outside malloc: linear memory and the pages */
static bool spare_has(const void *p)
{
	return in_linear(p) || Heap3ds_has(p);
}

static void spare_free(void *p)
{
	if (Heap3ds_has(p)) {
		Heap3ds_give(p);
	} else {
#ifdef PORT_LINEAR_CHECK
		LinearCheck_byCollector();
#endif
		linearFree(p);
	}
}

static uint32_t free_memory_kb(void)
{
	struct mallinfo mi = mallinfo();
	size_t used = (size_t)mi.uordblks + Heap3ds_held(); /* (mallinfo does not count the pages) */
	return used < __ctru_heap_size ? (uint32_t)((__ctru_heap_size - used) / 1024) : 0;
}

/* the program's global variables for the memory collector: .data starts on the 4 KB page after
   .ARM.exidx and .bss ends at __bss_end__ (devkitARM 3dsx.ld) */
extern char __exidx_end[], __bss_end__[];
extern char __start_as3plain[], __stop_as3plain[]; /* (the linker makes these names for a section called as3plain) */
static uint64_t clock_us(void)
{
	/* a multiply, not a 64-bit division (3 % of Level Up!'s frame in __aeabi_uldivmod) */
	return (uint64_t)((double)svcGetSystemTick() * (1000000.0 / SYSCLOCK_ARM11));
}

static uint32_t gc_clock_ms(void)
{
	/* the system tick times a constant: osGetTime divides 64-bit numbers (__aeabi_ldivmod), and the
	   collector reads the clock every few marking pieces: 4 % of Snailiad's play (2026-11-26). Only
	   differences of this clock are used. */
	return (uint32_t)(uint64_t)((double)svcGetSystemTick() * (1000.0 / SYSCLOCK_ARM11)); /* (through 64 bits: it wraps, no overflow) */
}

static void script_clock(int32_t ms)
{
	As3_fixedClockMs = ms;
}

static uint32_t read_buttons(void)
{
	u32 held = hidKeysHeld();
	static const struct { u32 key; uint32_t button; } map[] = {
		{KEY_A, PORT_BTN_A}, {KEY_B, PORT_BTN_B}, {KEY_X, PORT_BTN_X}, {KEY_Y, PORT_BTN_Y},
		{KEY_L, PORT_BTN_L}, {KEY_R, PORT_BTN_R}, {KEY_ZL, PORT_BTN_ZL}, {KEY_ZR, PORT_BTN_ZR},
		{KEY_SELECT, PORT_BTN_SELECT}, {KEY_START, PORT_BTN_START}, {KEY_TOUCH, PORT_BTN_TOUCH},
		{KEY_UP, PORT_BTN_UP}, {KEY_DOWN, PORT_BTN_DOWN}, {KEY_LEFT, PORT_BTN_LEFT}, {KEY_RIGHT, PORT_BTN_RIGHT},
		{KEY_CPAD_UP, PORT_BTN_CPAD_UP},
		{KEY_CPAD_DOWN, PORT_BTN_CPAD_DOWN},
		{KEY_CPAD_LEFT, PORT_BTN_CPAD_LEFT},
		{KEY_CPAD_RIGHT, PORT_BTN_CPAD_RIGHT},
		{KEY_DUP, PORT_BTN_DPAD_UP},
		{KEY_DDOWN, PORT_BTN_DPAD_DOWN},
		{KEY_DLEFT, PORT_BTN_DPAD_LEFT},
		{KEY_DRIGHT, PORT_BTN_DPAD_RIGHT},
		{KEY_CSTICK_UP, PORT_BTN_CSTICK_UP}, {KEY_CSTICK_DOWN, PORT_BTN_CSTICK_DOWN},
		{KEY_CSTICK_LEFT, PORT_BTN_CSTICK_LEFT}, {KEY_CSTICK_RIGHT, PORT_BTN_CSTICK_RIGHT}, /* (New 3DS: never held on an old one) */
	};
	uint32_t b = 0;
	for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
		if (held & map[i].key) {
			b |= map[i].button;
		}
	/* Do not add duplicate directions to recordings of games with combined bindings. */
	if (b & ~((1u << 19) - 1)) {
		uint32_t used = (1u << 19) - 1;
		for (int i = 0; i < FLASH_MAX_KEYS && Flash_keyMap[i].button; i++) {
			used |= Flash_keyMap[i].button;
		}
		b &= used;
	}
	return b;
}

/* a crash (data abort, prefetch abort, undefined instruction) is written to runtime.log with the
   program counter and the return address: arm-none-eabi-addr2line -f -e build/translated/3ds/<name>.elf
   <pc> <lr> names the function. The handler runs on its own stack (a stack overflow is one cause). */
#ifndef DEVLOOP
static AS3_PLAIN u8 crashStack[16 * 1024] __attribute__((aligned(8)));
#endif

/* crash.txt, opened at the start through the FS service itself: the handler writes there first. Its
   fprintf / fclose of runtime.log go through newlib, which may be what broke: Snailiad's crash
   handler itself faulted in _close_r (Azahar: unmapped read @ 0xC), and nothing at all was written
   (2026-11-22). */
static Handle crashFile;

static void crash_file_open(void)
{
	const char *root = PORT_DATA_ROOT;
	if (strncmp(root, "sdmc:", 5) == 0) {
		root += 5;
	}
	char path[256];
	snprintf(path, sizeof path, "%s/crash.txt", root);
	if (R_FAILED(FSUSER_OpenFileDirectly(&crashFile, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), fsMakePath(PATH_ASCII, path),
			FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) {
		crashFile = 0;
	} else {
		FSFILE_SetSize(crashFile, 0);
	}
}

/* the crash, then the words on the stack that look like return addresses into the program (the code
   is loaded at 0x00100000, the heap starts at 0x08000000): addr2line on them gives the calls that led
   there */
static void crash_file_write(ERRF_ExceptionInfo *e, CpuRegisters *r)
{
	if (crashFile == 0) {
		return;
	}
	static char buf[1024];
	int n = snprintf(buf, sizeof buf, "CRASH type %d at pc %08lx lr %08lx sp %08lx, address %08lx (fsr %08lx)\n",
		(int)e->type, (unsigned long)r->pc, (unsigned long)r->lr, (unsigned long)r->sp, (unsigned long)e->far,
		(unsigned long)e->fsr);
	u32 written = 0;
	/* this line first: reading the stack below may fault past its end */
	FSFILE_Write(crashFile, &written, 0, buf, (u32)n, FS_WRITE_FLUSH);
	u64 at = (u64)n;
	n = snprintf(buf, sizeof buf, "stack:");
	const u32 *sp = (const u32 *)(r->sp & ~3u);
	int found = 0;
	for (int i = 0; i < 1024 && found < 40 && n < (int)sizeof buf - 12; i++) {
		u32 v = sp[i];
		if (v >= 0x00100000u && v < 0x08000000u && (v & 1u) == 0) {
			n += snprintf(buf + n, sizeof buf - (size_t)n, " %08lx", (unsigned long)v);
			found++;
		}
	}
	if (n < (int)sizeof buf - 1) {
		buf[n++] = '\n';
	}
	FSFILE_Write(crashFile, &written, at, buf, (u32)n, FS_WRITE_FLUSH);
	FSFILE_Close(crashFile);
	crashFile = 0;
}

#ifdef DEVLOOP
static void devloop_save_log(void)
{
	if (devloop_dog.crashed) {
		crash_file_write(&devloop_dog.crash.data.excep, &devloop_dog.crash.data.regs);
	}
	PlayLog_flush();
	AsyncLog_crash();
	saves_crash();
}
#else
static void on_crash(ERRF_ExceptionInfo *e, CpuRegisters *r)
{
	crash_file_write(e, r);
	PlayLog_flush(); /* the recorded play up to the crash */
	if (rlog) {
		fprintf(rlog, "CRASH type %d at pc %08lx lr %08lx sp %08lx, address %08lx (fsr %08lx)\n", (int)e->type,
			(unsigned long)r->pc, (unsigned long)r->lr, (unsigned long)r->sp, (unsigned long)e->far, (unsigned long)e->fsr);
		fflush(rlog);
	}
	AsyncLog_crash();
	saves_crash();
	svcExitProcess();
}
#endif

static uint32_t dumpEvery, dumpFrom, dumpTo = 0xffffffffu;
static uint32_t gpuDumpAt; /* autotest "gpu_dump N": the recorded commands of game frame N into runtime.log */

static void read_dump_settings(void)
{
	FILE *f = fopen(PORT_DATA_ROOT "/autotest.txt", "r");
	if (f == NULL) {
		return;
	}
	char line[64];
	unsigned v;
	while (fgets(line, sizeof line, f)) {
		if (sscanf(line, "dump_every %u", &v) == 1) {
			dumpEvery = v;
		} else if (sscanf(line, "dump_from %u", &v) == 1) {
			dumpFrom = v;
		} else if (sscanf(line, "dump_to %u", &v) == 1) {
			dumpTo = v;
		} else if (sscanf(line, "gpu_dump %u", &v) == 1) {
			gpuDumpAt = v;
		}
	}
	fclose(f);
	if (dumpEvery) {
		lead.single = true;
		gfxSetDoubleBuffering(GFX_TOP, false);
		gfxSetDoubleBuffering(GFX_BOTTOM, false);
	}
}

/* End the GPU frame. It used to begin with C3D_FRAME_SYNCDRAW, which always waits for the NEXT screen
   picture: a frame of 18 ms (game + drawing) then took 33 ms, one of 34 ms took 50 (runtime.log
   2026-11-21: "wait" 6-15 ms in every game; CollisionsDemo 11 ms game + 6 ms drawing ran at 28 fps).
   Now a frame waits only when it is faster than the screen: when no screen picture began since
   C3D_FrameBegin. C3D_FrameBegin has waited for the last frame's GPU work, so its screen swap was
   already pending then, and the swap is done at the next picture (citro3d's VBlank handler, the one
   that counts C3D_FrameCounter): after that the transfer at this C3D_FrameEnd cannot write into the
   picture that is being shown, as with SYNCDRAW. At most 60 pictures a second as before; a slower
   frame is shown at the next picture instead of the one after it.
   BUT begunAt was taken after the game's update, so nearly every frame still waited for a picture after
   its drawing: a frame of 17-30 ms took 33 (Snailiad, Azahar, frame 1800: 16.2 ms of work + 12.7 ms of
   waiting = 29 fps, 2026-11-23). What must not happen is only this: citro3d asks for the screen swap
   when the GPU queue finishes (renderqueue.c onQueueFinish -> gfxScreenSwapBuffers), the GSP shows the
   new picture at the next screen picture; until then the transfer of a new frame would write into the
   picture on the screen. So a frame waits only while the last swap is still pending (gspIsPresentPending):
   at most 60 pictures a second, no tearing, and a slow frame is shown as soon as it is ready. At most
   two pictures are waited for (an emulator that never clears the flag must not stop the game). */
/* the Flixel state's class: where in the game it is. "new": not the one of the last line */
static const char *state_text(void)
{
	static char text[96];
	static const char *last;
	Any s = PortHooks_state();
	const char *name = s.tag == ANY_T_OBJ ? any_className(s) : NULL;
	snprintf(text, sizeof text, "%s%s", name == last ? "" : "new ", name != NULL ? name : "no state");
	last = name;
	return text;
}

/* Batching keeps per-frame logging and disk writes out of playback.
   Frame numbers refer to the newly submitted frame, starting at zero. */
static void pace_report(FILE *log, FramePace *p, uint32_t frames)
{
	if (log && p->count) {
		char text[FRAME_PACE_SAMPLES * 12 + 1];
		int at = 0;
		for (unsigned i = 0; i < p->count; i++) {
			at += snprintf(text + at, sizeof text - (size_t)at, " %lu", (unsigned long)p->ms[i]);
		}
		fprintf(log, "   flash intervals from %lu ms:%s\n", (unsigned long)(frames - p->count), text);
	}
	p->count = 0;
}

static u64 end_frame(u32 begunAt)
{
	(void)begunAt;
	FT_START(ftWait, FT_SCREEN_WAIT, 0, 0, 0, 0);
	u64 t = clock_ms();
	/* LOOKED AT every quarter of a ms, not with gspWaitForVBlank: on a real console the flag is still there when the
	   screen picture's event wakes the program (and the lower screen's picture comes at another time than the upper
	   one's), so a second picture was waited for in every frame: all 23 games ran at 30 fps on a New 3DS, the simplest
	   ones too (wait 31-33 ms a frame; in Azahar 60 fps, 2026-12-04) */
	u64 until = svcGetSystemTick() + (u64)(SYSCLOCK_ARM11 / 1000) * 34u;
	while ((gspIsPresentPending(GFX_TOP) || gspIsPresentPending(GFX_BOTTOM)) && svcGetSystemTick() < until)
		svcSleepThread(250000);
	t = clock_ms() - t;
	FT_STOP(ftWait, FT_OK, 0);
	FT_START(ftSubmit, FT_SUBMIT, 0, 0, 0, 0);
	C3D_FrameEnd(0);
	FT_STOP(ftSubmit, FT_OK, 0);
	return t; /* ms waited for the screen */
}

/* a screen's target in the bank of video memory where it does not take the room of a large canvas (gpu.c) */
static C3D_RenderTarget *screen_new(gfxScreen_t screen, gfx3dSide_t side)
{
	const size_t bytes = 240 * (screen == GFX_TOP ? 400 : 320) * 4;
	if (side == GFX_LEFT) { /* at the start, with all of video memory free */
		void *holds[2];
		Gpu3ds_vramAtEnd(bytes, holds);
		C3D_RenderTarget *last = Screen3ds_target(screen, side);
		for (int i = 0; i < 2; i++) {
			if (holds[i] != NULL) {
				vramFree(holds[i]);
			}
		}
		if (last != NULL) {
			return last;
		}
	}
	void *hold = Gpu3ds_vramSteer(bytes);
	C3D_RenderTarget *t = Screen3ds_target(screen, side);
	if (hold != NULL) {
		vramFree(hold);
	}
	return t;
}

#define STEREO_MAX_SHIFT 8 /* right-eye shift in stage pixels at the slider's top */

/* diagnosis (autotest "gpu_dump N"): every command of a recorded frame, with where it draws and what it reads */
static void gpu_dump(FILE *log, const GpuList *list, uint32_t frame)
{
	if (log == NULL) {
		return;
	}
	fprintf(log, "gpu_dump frame %lu: %d commands\n", (unsigned long)frame, list->count);
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		const BitmapData *t = c->target, *s = c->src;
		fprintf(log, "  %3d op %d blend %d into %s %dx%d (%p) view %p from %s %dx%d (%p%s%s) rect %.0f,%.0f %.0fx%.0f m %.2f %.2f %.2f %.2f %.0f,%.0f tint %.2f %.2f %.2f %.2f color %08lx fill %.0f,%.0f %.0fx%.0f dx %d pieces %d\n",
			i, c->op, c->blend, t ? "surface" : "screen", t ? (int)t->width : 0, t ? (int)t->height : 0, (const void *)t,
			(const void *)c->view, s ? (s->gpuSurface ? "surface" : s->gpuView ? "view" : "bitmap") : "-", s ? (int)s->width : 0,
			s ? (int)s->height : 0, (const void *)s, s && s->transparent ? " transparent" : "", s && s->solid ? " solid" : "",
			c->sx, c->sy, c->sw, c->sh, c->a, c->b, c->c, c->d, c->tx, c->ty, c->tint[0], c->tint[1], c->tint[2], c->tint[3],
			(unsigned long)c->color, c->fx, c->fy, c->fw, c->fh, (int)c->dx, (int)c->segN);
	}
	fflush(log);
}

/* The DSP. libctru's ndspInit loads the DSP firmware from sdmc:/3ds/dspfirm.cdc (dumped from a console) and fails without it:
   every game was silent until its player had dumped the file. Then OpenDSP takes its place (platform/3ds/opendsp.h), on a
   console and in Azahar. The dumped one comes first: that is what the games were made with. Azahar emulates the DSP without
   the program in it, but since 2026-11-29 it refuses a component that a console would refuse. The line of text that stood
   here for it is refused, and so is the file of zeros that `port.py deploy` wrote: OpenDSP is taken there too.
   *own: OpenDSP was tried */
static Result sound_start(bool *own)
{
	Result r = ndspInit();
	*own = false;
	if (R_FAILED(r)) {
		uint8_t *image = OpenDsp_unpack();
		if (image != NULL) {
			*own = true;
			ndspUseComponent(image, OPENDSP_BYTES, 0xFF, 0xFF);
			r = ndspInit();
			if (R_FAILED(r)) {
				ndspUseComponent(NULL, 0, 0, 0);
				free(image);
			}
		}
	}
	return r;
}

/* the 3DS software keyboard (NativeKeyboard.open in lib_native, for an editable TextField):
   the text typed, or NULL when it was cancelled. TextField applies maxChars/restrict as it
   takes each character, so the keyboard only gives the text. */
static const char *show_keyboard(const char *initial, int32_t maxChars, const char *restrictChars)
{
	(void)restrictChars;
	static SwkbdState kb;
	static char text[512];
	int len = maxChars > 0 && maxChars < (int)sizeof text ? maxChars : (int)sizeof text - 1;
	swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, len);
	swkbdSetInitialText(&kb, initial != NULL ? initial : "");
	swkbdSetHintText(&kb, "Enter text");
	if (swkbdInputText(&kb, text, sizeof text) != SWKBD_BUTTON_CONFIRM) {
		return NULL;
	}
	return as3_strdup(text);
}

/* No sound because the DSP firmware dump is not on the card and OpenDSP did not start either (sound_start): the player is told once, in the system's own message box
   (an applet, like the keyboard), and the game goes on without sound. Before, only runtime.log said so, which a player
   does not read. Super Mario 63 3DS (Rena-Studios/sm63_3ds) says it on its lower screen at every start. Once per card:
   a file in the game's folder remembers it (delete it to be told again). Not in a test run: nobody is there to press OK. */
#define DSP_FIRMWARE "sdmc:/3ds/dspfirm.cdc"
#define NO_SOUND_TOLD PORT_DATA_ROOT "/no_sound_told.txt"
static void tell_no_sound(Result ndspRes, bool autotest)
{
	struct stat st;
	if (R_SUCCEEDED(ndspRes) || autotest || stat(DSP_FIRMWARE, &st) == 0 || stat(NO_SOUND_TOLD, &st) == 0) {
		return;
	}
	errorConf err;
	errorInit(&err, ERROR_TEXT_WORD_WRAP, CFG_LANGUAGE_EN);
	errorText(&err, "No sound: SD:/3ds/dspfirm.cdc is not on the SD card.\n\n"
		"Dump it from this console once with the DSP1 homebrew, then start the game again. "
		"Until then the game plays without sound.");
	errorDisp(&err);
	FILE *f = fopen(NO_SOUND_TOLD, "w");
	if (f != NULL) {
		fputs("The player was told that SD:/3ds/dspfirm.cdc is missing (no sound). Delete this file to be told again.\n", f);
		fclose(f);
	}
}

#ifdef PORT_FRAME_TRACE
/* A scripted freeze can be the last observable point before the runner closes
   Azahar. Only stop the reader after playback or at the terminal freeze. */
static void trace_finish(bool isNew3ds)
{
	if (!Ft_main.clock) {
		return;
	}
	Ft_main.clock = NULL;
	Ft_main.active = 0;
	aheadExit();
	int ok = Ft_export(&Ft_main.ring, 0, PORT_DATA_ROOT "/frame_trace.bin", FT_3DS, Script_traceBuild,
		Script_traceInput, __ctru_heap_size, __ctru_linear_heap_size, isNew3ds ? 2 : 1);
	int worker = Ft_export(&Ft_worker, 1, PORT_DATA_ROOT "/frame_worker.bin", FT_3DS, Script_traceBuild,
		Script_traceInput, __ctru_heap_size, __ctru_linear_heap_size, isNew3ds ? 2 : 1);
	if (!ok || !worker) {
		note("frame trace export failed");
	}
}
#endif

int main(void)
{
	NativeKeyboard_openHook = show_keyboard;
	u64 startTick = svcGetSystemTick();
	volatile char stackBase = 0;
	as3_gc_set_stack_base((const void *)((uintptr_t)&stackBase + 256u));
	BitmapData_lazyPixels = true; /* flash.h: a translated game reaches pixels only through the engine */
	BitmapData_packing = true;    /* flash.h: idle pixel art kept with a palette */
	as3_gc_incremental = true;    /* as3.h: the collection spread over the frames (translated code has the barrier) */
	as3_gc_nursery = true;        /* as3.h: young blocks freed by minor collections between frames */
	{
		uintptr_t data = ((uintptr_t)__exidx_end + 0xfffu) & ~(uintptr_t)0xfffu;
		as3_gc_add_root((const void *)data, (size_t)((uintptr_t)__bss_end__ - data));
		as3_gc_skip_root(__start_as3plain, (size_t)(__stop_as3plain - __start_as3plain)); /* AS3_PLAIN (the linker may put it between them) */
	}
	as3_gc_now_ms = gc_clock_ms;
	as3_gc_now_us = clock_us;
	as3_gc_free_kb = free_memory_kb;
	as3_gc_oom_hook = heap_report;
	as3_gc_stackHook = stack_report;
	/* the image cache (flash.h Embed_cacheBytes, 6 MB): kept until memory runs out, a seventh of the heap of a 64 MB
	   console (~44 MB). A third of it there (2026-12-11) */
	if (__ctru_heap_size < (64u << 20)) {
		Embed_cacheBytes = (size_t)2u << 20;
	}
	as3_gc_spare_alloc = huge_alloc; /* as3.h: the place of the huge blocks */
	as3_gc_spare_free = spare_free;
	as3_gc_spare_has = spare_has;
	pages_begin();
	Flash_profClock = clock_us;
	Flash_partsClock = clock_us; /* runtime.log "game parts": four clock reads a frame */

	NeverFull_hold(linearMemAlign); /* before anything else takes some */
	NeverFull_hold(vram_a_align);
	gfxInitDefault();
	osSetSpeedupEnable(true); /* New 3DS: 804 MHz + L2 cache */
#ifdef DEVLOOP
	devloop_return();
#endif
	mkdir("sdmc:/3ds", 0777);
	mkdir(PORT_DATA_ROOT, 0777);
	if (R_FAILED(romfsInit())) {
		Screen3ds_fatal("This .3dsx has no embedded game data (romfs).\nBuild it with: python tools/port.py build");
		gfxExit();
		return 1;
	}
	pixel_begin();
	aheadInit(); /* the workers read the pictures a SWF's timeline tells ahead (flash/readahead.c) */
	/* Stage3D multi-pass / instanced scenes (e.g. PerelithKnightMD2, Sponza) can exceed the 256 KB
	 * default command buffer and stall ARM11 in mid-frame queue restarts; size proportionally to linear heap. */
	{
		size_t cmdBufSize = linearSpaceFree() > 16u * 1024u * 1024u
			? (C3D_DEFAULT_CMDBUF_SIZE * 4u)
			: (C3D_DEFAULT_CMDBUF_SIZE * 2u);
		C3D_Init(cmdBufSize);
	}
	C2D_Init(GPU3DS_MAX_OBJECTS);
	C2D_Prepare();
	C3D_RenderTarget *top = screen_new(GFX_TOP, GFX_LEFT);
	C3D_RenderTarget *bottom = screen_new(GFX_BOTTOM, GFX_LEFT);
	/* the right eye: shown only while the game has depth (Stereo_wanted) and the 3D slider is up. Made when a game first
	   has depth: 375 KB of the 6 MB of video memory that a game without it needs for its canvases (2026-12-03) */
	C3D_RenderTarget *topRight = NULL;
	if (top == NULL || bottom == NULL) { /* drawn into later without a check (audit F3DS-09) */
		Screen3ds_fatal("The screens could not be set up (no video memory).");
		gfxExit();
		return 1;
	}
	/* the GPU path (flash_port.h): the frame is recorded and played by the GPU (platform/3ds/gpu.c);
	   without video memory the stage is drawn on the CPU as before */
	Flash_gpu = Gpu3ds_init();
	Gpu3ds_smooth = Flash_game.smooth;
	bool ndspOwn = false;
	Result ndspRes = sound_start(&ndspOwn);
	if (R_SUCCEEDED(ndspRes)) {
		ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	}

	Embed_root = "romfs:";
	TextField_fontRoot = "romfs:/fonts";
	Foresee_open("romfs:/foresee.txt"); /* what the first scene asks for is read from now on */
	As3_dataRoot = PORT_DATA_ROOT;

	bool autotest = Script_load(PORT_DATA_ROOT "/autotest.txt") >= 0;
	SoundBackend_byGameClock = autotest;
	Screen3ds_shown = Lead_shown;
	Flash_lentHook = Lead_lent;
	if (autotest) {
		read_dump_settings();
	}
	tell_no_sound(ndspRes, autotest);
	uint32_t seed = autotest ? (Script_random >= 0 ? (uint32_t)Script_random : 1u) : (uint32_t)osGetTime();
	Math_random_seed(seed);
	statFrames = autotest ? 60 : 600;
	profEvery = autotest ? PROF_EVERY : 150;
	if (autotest) {
		As3_dateStart = Script_date;
		Script_stateFn = Flash_stateHash;
	}
	Plays_keepLogs(PORT_DATA_ROOT);
	if (!autotest || Script_record) { /* before Flash_init: the save files as the game will read them */
		As3_dateStart = (int64_t)(osGetTime() - 2208988800000ULL); /* (osGetTime counts from 1900) */
		recFile = Plays_begin(PORT_DATA_ROOT, seed, As3_dateStart, osGet3DSliderState());
	}

	PlayLog_line("# game built " __DATE__ " " __TIME__); /* (a replay on another build may go another way) */
	rlog = AsyncLog_open(PORT_DATA_ROOT "/runtime.log", 64 * 1024);
	AsyncLog_onStuck(6, stuck);
	saves_start();
	signal(SIGABRT, on_abort);
	as3_problemHook = problem;
	/* what the runtime writes on stderr (an uncaught AS3 error, a missing file) to stderr.txt */
	if (freopen(PORT_DATA_ROOT "/stderr.txt", "w", stderr) != NULL) {
		setvbuf(stderr, NULL, _IONBF, 0);
	}
	if (rlog != NULL) { /* the log's first piece now, not while the game runs (plays.h: a slow card) */
		fprintf(rlog, "%s\n", Flash_game.title);
		fflush(rlog);
		if (recFile != NULL) {
			fflush(recFile);
		}
		u64 t = clock_ms();
		AsyncLog_sync();
		uint32_t ms = (uint32_t)(clock_ms() - t);
		if (Plays_slowCard(ms)) {
			fprintf(rlog, "SLOW CARD: a new file took %lu ms (nearly full?): the play is not recorded\n", (unsigned long)ms);
			AsyncLog_lazy();
			setvbuf(stderr, NULL, _IOFBF, 4096);
		}
	}
	crash_file_open();
#ifdef DEVLOOP
	devloop_watchdog(Flash_game.title, DEVLOOP_WATCHDOG_SEC, devloop_save_log);
#else
	threadOnException(on_crash, crashStack + sizeof crashStack, WRITE_DATA_TO_HANDLER_STACK);
#endif
	as3_gc_report = note;
	Flash_noteHook = note;
	bool isNew3ds = false;
	APT_CheckNew3DS(&isNew3ds);
#ifdef PORT_FRAME_TRACE
	Ft_capture(Script_traceBuild ? clock_us : NULL, Script_traceFirst, Script_traceLast);
	Ft_main.recovery = Script_recovery;
	if (Script_peak) {
		Ft_peak();
	}
#endif
	if (rlog) {
		fprintf(rlog, "%s (FlashPorter); built " __DATE__ " " __TIME__ "; new3ds=%d; ndspInit 0x%08lX (0 = sound ok)%s; autotest=%d\n",
			Flash_game.title, isNew3ds, (unsigned long)ndspRes, ndspOwn ? " (dspfirm.cdc missing or refused: OpenDSP)" : "", autotest);
		fprintf(rlog, "document %s, stage %dx%d, %.0f fps, drawing on the %s\n", Flash_game.document, Flash_game.width,
			Flash_game.height, (double)Flash_game.frameRate, Flash_gpu ? "GPU" : "CPU");
		/* How the console started us and which memory layout it chose: the same .cia was given the 64 MB region at
		 * one start and 124 MB at the next (real New 3DS, 2026-12-11). app memtype is the kernel's own value
		 * (0..5: Old 3DS layouts, 64 MB = 0; 6: 124 MB; 7: 178 MB). */
		u64 programId = 0;
		APT_GetProgramID(&programId);
		fprintf(rlog, "launched as %s, program id %016llX, kernel app memtype %u\n",
			envIsHomebrew() ? "3dsx (Homebrew Launcher)" : "installed title (cia)", (unsigned long long)programId,
			(unsigned)OS_KernelConfig->app_memtype);
		fflush(rlog);
	}

	Script_doHook = Flash_command; /* autotest `do` lines (platform/common/script.h) */
	Script_clockHook = script_clock;
	As3_fixedClockMs = 0;
	BitmapData_boundsBegin((const void *)0x00100000, (size_t)((uintptr_t)__exidx_end - 0x00100000u)); /* (the program's code, from its start) */
	if (!Flash_init(Flash_game.document, Flash_game.width, Flash_game.height, Flash_game.color, Flash_game.frameRate)) {
		note("could not start the document class");
		Screen3ds_fatal("The game could not start (see runtime.log).");
		gfxExit();
		return 1;
	}
	static aptHookCookie aptCookie;
	aptHook(&aptCookie, apt_hook, NULL);
	if (rlog) {
		extern u32 __ctru_linear_heap_size;
		fprintf(rlog, "startup %lu ms, free memory %lu KB (heap %lu KB, linear heap %lu KB of which free %lu KB, application region %lu KB)\n",
			(unsigned long)((svcGetSystemTick() - startTick) / (SYSCLOCK_ARM11 / 1000)), (unsigned long)free_memory_kb(),
			(unsigned long)(__ctru_heap_size / 1024), (unsigned long)(__ctru_linear_heap_size / 1024),
			(unsigned long)(linearSpaceFree() / 1024), (unsigned long)(osGetMemRegionSize(MEMREGION_APPLICATION) / 1024));
		fflush(rlog);
	}

	static Screen3ds topScreen, bottomScreen;
	ScriptState scripted = {0};
	bool awayLogPending = false;
	u32 begunAt = 0; /* the screen's picture count when the GPU frame began (end_frame) */
	double period = 1000.0 / Flash_frameRate(); /* stage.frameRate, read again every frame */
	u64 lastGameMs = 0; /* the game's time in the last frame (Embed_readAhead below) */
	double due = 0, clockMs = 0, hold = 0; /* hold: ms that a loop of the program waited in the last frame (as3_waitedTake) */
	u64 last = clock_ms(), statStart = last;
	u64 gameSum = 0, renderSum = 0, gameMax = 0;
	uint32_t frames = 0, loops = 0, dumpPending = 0, frozenFrames = 0;
	bool dumpPendingSet = false;
	/* THE TIME OF THE PICTURES A TEST SAVES (dump_every) IS NOT THE GAME'S: it is taken out of the frame rate and the frame times.
	   Infectonator's 89 pictures took 380 s, and its play read as 68 % of the speed (Azahar, 2026-12-23) */
	u64 dumpMs = 0;
	uint32_t dumpedFrame = 0xffffffffu;
	FramePace pace = {0};
	bool paceInterrupted = false;
	/* THE FRAMES MADE AHEAD OF THE SCREEN (platform/3ds/framelead.h): from the frame after which the program does not listen to the player */
	const char *hears = "the start";
	u64 pressedAt = 0;         /* when the player last did something that a film would notice, and in which frame */
	uint32_t pressedFrame = 0, pressBegan = 0;
	bool pressAnswered = true;
	double leadWaited = 0; /* ms that a loop of the program waited in the frame before (as3_waitedTake) */
	u64 lastRun = 0;
	uint32_t paceFrames = 0;
	bool recorded = false; /* GPU path: a frame was recorded and not played yet */
	u64 playSum = 0;
	u64 lastPlayMs = 0; /* the GPU play of the last loop (slow frame lines) */
	RenderBudget budget = {0};
	u64 playPart[4] = {0}; /* gpu play: prepare, wait (C3D_FrameBegin), render (uploads + commands), present + end */
	u64 beginWait = 0, screenWait = 0; /* the two waits in "wait": for the GPU's last frame (C3D_FrameBegin), for the screen */
	double gpuDrawSum = 0, gpuDrawMax = 0; /* the GPU's own time per frame (citro3d C3D_GetDrawingTime: from the queue's start to its end) */
	unsigned gpuDrawN = 0;
	u64 playUpload = 0;    /* bytes of CPU pixels uploaded to textures */

	const char *leftBy = "the system: closed from the HOME menu or switched off"; /* (aptMainLoop said no) */
	while (aptMainLoop()) {
		aheadTick();
		if (appWasAway && !autotest) {
			appWasAway = false;
			paceInterrupted = true;
			Gpu_sceneForget();
			u64 wake = clock_ms();
			As3_dateStart = (int64_t)(osGetTime() - 2208988800000ULL) - As3_fixedClockMs; /* the time of day went on */
			u64 activate = svcGetSystemTick();
			Flash_active(false);
			Flash_active(true);
			activate = svcGetSystemTick() - activate;
			if (rlog != NULL) {
				double ms = 1.0 / CPU_TICKS_PER_MSEC;
				fprintf(rlog, "%s return frame %lu (ms): flush %.1f logs %.1f saves %.1f activate %.1f\n",
					awayTicks.sleep ? "sleep" : "suspend", (unsigned long)frames, awayTicks.flush * ms,
					awayTicks.logs * ms, awayTicks.saves * ms, activate * ms);
			}
			last = wake; /* the time away is not a game step */
			awayLogPending = true; /* logged with the next frame's clock */
		}
		AsyncLog_alive(frames);
#ifdef DEVLOOP
		devloop_alive();
#endif
		if (dumpPendingSet) {
			Lead_drain(); /* the picture of this very frame, as it comes out of the queue */
			u64 dumpStart = clock_ms();
			gspWaitForVBlank();
			char path[96];
			snprintf(path, sizeof path, PORT_DATA_ROOT "/seq_top_%05lu.bmp", (unsigned long)dumpPending);
			Screen3ds_dump(GFX_TOP, GFX_LEFT, path);
			snprintf(path, sizeof path, PORT_DATA_ROOT "/seq_bottom_%05lu.bmp", (unsigned long)dumpPending);
			Screen3ds_dump(GFX_BOTTOM, GFX_LEFT, path);
			dumpPendingSet = false;
			dumpMs = clock_ms() - dumpStart;
			paceInterrupted = true;
			statStart += dumpMs;
			dumpedFrame = frames; /* the frame made now: the card is still writing, and its first file or sound waits for it */
		}
		hidScanInput();
		{
			/* ADAPTATION: the 3D slider sets the right eye's largest shift (Flash has no stereo picture);
			   a game's depth comes from its port/ overrides (flash.h Stereo_enter) */
			float slider = osGet3DSliderState();
			/* the GPU player's CPU time by eye and kind ("gpu play CPU" in runtime.log): in a person's play too, in the
			   last 60 frames of each statistics line only (measuring costs ~1 ms a frame). Without it a log from a real
			   console said only "render 5.4 ms", not what of it (Kingdom 30 fps, 2026-12-10) */
			Gpu3ds_profiling = autotest ? Script_gpuProf : frames % STAT_FRAMES >= STAT_FRAMES - 60;
			if (autotest && Script_slider >= 0) {
				slider = Script_slider; /* autotest "slider V": the same run with the 3D picture at V (0 = off) */
			}
			if (Stereo_wanted && topRight == NULL && Flash_gpu) {
				static bool told;
				if (Gpu3ds_vramRoom(240 * 400 * 4)) {
					topRight = screen_new(GFX_TOP, GFX_RIGHT);
				}
				if (topRight == NULL && !told) {
					told = true;
					Port_note("no video memory for the right eye: no 3D (a game that sets Stereo_wanted at its start has it)");
				}
			}
			bool on = Stereo_wanted && topRight != NULL && slider > 0.01f;
			slider *= Port_stereoStrength; /* PortHooks_stereoStrength: the whole effect is reached earlier, never more than it */
			Stereo_maxShift = on ? (int32_t)((slider < 1 ? slider : 1) * STEREO_MAX_SHIFT + 0.5f) : 0;
			if (on != Port_stereo) {
				gfxSet3D(on);
			}
			Port_stereo = on;
		}
		touchPosition touch;
		hidTouchRead(&touch);
		uint32_t buttons = read_buttons();
		/* START + SELECT HELD for about a second quits. A press of both at once was enough before, and a
		   game that uses both buttons (Snailiad: SELECT the map, START the menu) closed in the middle of
		   play (Azahar, 2026-11-22) */
		static uint32_t quitHeld;
		if ((buttons & (PORT_BTN_START | PORT_BTN_SELECT)) == (PORT_BTN_START | PORT_BTN_SELECT)) {
			if (++quitHeld >= 60) {
				leftBy = "START + SELECT";
				break;
			}
		} else {
			quitHeld = 0;
		}
		bool touching = (buttons & PORT_BTN_TOUCH) != 0;
		int tx = touch.px, ty = touch.py;
		/* the Circle Pad's position (-1..1, y up): about 156 at the rim, a few units off centre at rest */
		circlePosition pad;
		hidCircleRead(&pad);
		float padX = pad.dx / 156.0f, padY = pad.dy / 156.0f;
		padX = padX > 1 ? 1 : (padX < -1 ? -1 : padX);
		padY = padY > 1 ? 1 : (padY < -1 ? -1 : padY);

		u64 now = clock_ms();
		uint32_t elapsed = (uint32_t)(now - last);
		last = now;
		if (elapsed > 100) {
			elapsed = 100;
		}
		loops++;
#ifdef PORT_FRAME_TRACE
		/* A display pass can repeat the preceding Flash frame. */
		Ft_frame(frames ? frames - 1 : 0, loops);
#endif

		period = 1000.0 / Flash_frameRate();
		bool frozen = autotest && Script_freeze != 0 && frames > Script_freeze;
#ifdef PORT_FRAME_TRACE
		if (frozen) {
			Ft_main.active = 0;
		}
#endif
		bool run;
		const int32_t waited = as3_waitedTake();
		hold = hold + waited > elapsed ? hold + waited - elapsed : 0; /* (the frame's own time is part of the wait) */
		if (Flash_game.frameClock || (autotest && !Script_realtime)) {
			clockMs += waited; /* (else it is the real clock, which goes on by itself) */
		}
		/* ADAPTATION: what the player presses in a film while its frames are made ahead is seen a moment later, or, when the
		   sounds of the scene end with it (it was another scene), at once, without the frames that waited. When they go on (a menu
		   with music), the film is shown at once while the player goes on pressing. */
		enum { FILM_ANSWERS = 10, FILM_QUIET_MS = 3000 };
		const bool pressing = !pressAnswered && clock_ms() - pressedAt < FILM_QUIET_MS;
		const bool ahead = hears == NULL || (Flash_game.film && (!pressing || (lead.on && frames - pressedFrame < FILM_ANSWERS)));
		const LeadStep step = Lead_step(Flash_gpu && !frozen && frames > 2 && ahead && (!autotest || Script_realtime), Port_stereo,
			hears == NULL ? FRAMEQUEUE_LENGTH : LEAD_PRESSED,
			(double)lastRun + period, free_memory_kb, top, topRight, bottom);
		SoundBackend_byGameClock = autotest || step != LEAD_OFF; /* a sound is where the frame that is made now has it */
		leadWaited += waited;
		if (step != LEAD_OFF) {
			run = step == LEAD_MAKE;
			due = hold = 0;
			if (run) { /* the program's time goes on by its frames, not by the clock */
				clockMs += period + (Flash_game.frameClock ? 0 : leadWaited);
			}
		} else if (autotest && !Script_realtime) {
			run = !frozen; /* one Flash frame per screen frame: the same frames as the PC runner */
		} else if (frozen) {
			run = false;
			due = 0;
		} else {
			clockMs += Flash_game.frameClock ? 0 : elapsed;
			due += elapsed;
			run = due >= period - 1 && hold < 1;
			if (run) {
				clockMs += Flash_game.frameClock ? period : 0;
				due = due - period > period ? period : (due - period < 0 ? 0 : due - period);
			}
		}
		/* the screen runs at 60 Hz, the game often at 30: a press made and let go between two game frames
		   was read on a screen tick that ran no frame and was lost (audit EKT-02, 2026-11-25). What was
		   held on any tick since the last game frame counts as held in this one (the next one sees it let
		   go); the stylus likewise, at its last place. The recording gets the same, so a replay matches. */
		/* A button the last game frame got as held and that was up on a tick since: it is let go in this
		   frame even when it is down again now. Held -> up -> down between two game frames was "held" all
		   along, and the second press was lost (audit DS-04, 2026-11-26); now the game sees the release
		   and, the frame after, the new press. */
		static uint32_t seenButtons, upSeen, lastGiven;
		static bool seenTouch;
		static int seenX, seenY;
		if (!autotest) {
			seenButtons |= buttons;
			upSeen |= ~buttons;
			if (touching) {
				seenTouch = true;
				seenX = tx;
				seenY = ty;
			}
			if (run) {
				buttons = seenButtons & ~(lastGiven & upSeen);
				lastGiven = buttons;
				upSeen = 0;
				if (seenTouch && !touching) {
					touching = true;
					tx = seenX;
					ty = seenY;
				}
				seenButtons = 0;
				seenTouch = false;
			}
		}
		if (run) {
#ifdef PORT_FRAME_TRACE
			Ft_frame(frames, loops);
#endif
			if (autotest) {
				Flash_commandFrame = frames;
				Script_apply(frames, &scripted);
				buttons = scripted.buttons;
				touching = scripted.touching;
				padX = scripted.circleX;
				padY = scripted.circleY;
				tx = scripted.touchX;
				ty = scripted.touchY;
				if (scripted.clockSet) {
					As3_fixedClockMs = scripted.clockMs; /* a recorded play: the clock the person had */
				} else if (Script_realtime) {
					As3_fixedClockMs = (int32_t)clockMs; /* the real clock (clockMs counts elapsed time) */
				} else {
					As3_fixedClockMs = (int32_t)clockMs; /* the frames so far, each 1000 / frameRate ms */
					clockMs += period;
				}
				if (scripted.away) { /* a recorded play: the HOME menu was open here */
					scripted.away = false;
					paceInterrupted = true;
					As3_dateStart = Script_date - As3_fixedClockMs;
					Flash_active(false);
					Flash_active(true);
				}
				static bool differs;
				if (Script_differs > 0 && !differs) {
					differs = true;
					char text[80];
					snprintf(text, sizeof text, "replay: DIFFERENT from frame %lu on", (unsigned long)Script_differsAt);
					note(text);
				}
			} else {
				As3_fixedClockMs = (int32_t)clockMs;
			}
			if (awayLogPending) {
				awayLogPending = false;
				PlayLog_away(frames, As3_dateStart + As3_fixedClockMs);
			}
			if (recFile != NULL) {
				if (frames % 60 == 0) {
					PlayLog_check(frames, Flash_stateHash());
				}
				PlayLog_frame(frames, buttons & ~(uint32_t)PORT_BTN_TOUCH, touching, tx, ty, As3_fixedClockMs);
				PlayLog_stick(frames, padX, padY);
				/* L + R + SELECT: the person saw something wrong (a picture, a sound) and marks the place */
				const uint32_t mark = PORT_BTN_L | PORT_BTN_R | PORT_BTN_SELECT;
				static bool marking;
				if ((buttons & mark) == mark && !marking) {
					problem("marked", "by the player (L + R + SELECT)");
				}
				marking = (buttons & mark) == mark;
			}
			gameFrame = frames;
#ifdef PORT_FAIL_AT /* PORT_CFLAGS="-DPORT_FAIL_AT=400 -DPORT_FAIL=1": a crash, 2 abort, 3 a game that stands still, 4 left (tests of plays.h) */
			if (frames == PORT_FAIL_AT) {
				if (PORT_FAIL == 4) { /* left as with START + SELECT */
					break;
				}
				if (PORT_FAIL == 1) {
					__asm__ volatile(".word 0xe7f000f0"); /* an undefined instruction (Azahar goes on after a bad address) */
				} else if (PORT_FAIL == 2) {
					abort();
				}
				for (;;)
					;
			}
#endif
			/* GPU path: the last list was played, nothing refers to its bitmaps any more: collect here */
			FT_START(ftSafe, FT_SAFE, 0, 0, 0, 0);
			uint32_t runsBefore = as3_gc_runs;
			u64 tSafe = clock_ms(); /* the safe point (collection steps, packing) until t0: slow frame lines */
			if (Flash_gpu) {
				/* GPU memory ran short: a collection (flash/gpu.h Gpu_wantCollect), at most every 2 s; when
				   it is asked for again right after one, the wait doubles up to a minute (a collection that
				   freed no surface: Level Up! spent 210 ms every 2 s on them, 2026-11-21) */
				static u64 lastForced;
				static u32 forcedGap = 2000;
				static uint32_t lastForcedRun;
				u64 now = clock_ms();
				if (Gpu_wantCollect && now - lastForced > forcedGap) {
					bool emptyRun = lastForcedRun != 0 && as3_gc_runs > lastForcedRun &&
						as3_gc_lastFreedKB < 64 && as3_gc_sinceLast < (256u << 10);
					if (lastForced != 0 && (emptyRun || now - lastForced < 2 * (u64)forcedGap)) {
						forcedGap = forcedGap * 2 < 60000 ? forcedGap * 2 : 60000;
					} else {
						forcedGap = 2000;
					}
					lastForced = now;
					if (!emptyRun) {
						as3_gc_request(); /* as3.h: in pieces when incremental (the whole at once: 132 ms pauses) */
						lastForcedRun = as3_gc_runs;
					}
					Gpu_wantCollect = false;
				}
#ifdef PORT_LINEAR_CHECK
				LinearCheck_all("between two frames", 0);
#endif
				FT_START(ftGc, FT_COLLECT, 0, 0, 0, 0);
				as3_gc_safe_point();
				FT_STOP(ftGc, FT_OK, 0);
				BitmapData_packIdle(); /* flash.h: the last list was played, its pixels are not needed now */
			}
			/* READ AHEAD (flash.h Embed_readAhead): the files the game will likely need (readahead.h: in which frames) */
			if (ReadAhead_now(aheadRunning(), (double)lastGameMs, period)) {
				FT_START(ftAhead, FT_READAHEAD, 0, 0, 0, 0);
				Embed_readAhead();
				FT_STOP(ftAhead, FT_OK, 0);
				if (Flash_gpu && ReadAhead_now(false, (double)lastGameMs, period) && clock_ms() - tSafe < 4) {
					FT_START(ftPrefetch, FT_PREPARE, 0, 0, 0, 1);
					Gpu3ds_prefetch();
					FT_STOP(ftPrefetch, FT_OK, 0);
				}
			}
			/* the drawing profile (flash.h FLASH_PROF) reads the system tick twice per drawing call, an SVC:
			   Kingdom makes ~1600 calls a frame. Every PROF_EVERY-th frame only, scaled up in the log. */
			FT_STOP(ftSafe, FT_OK, 0);
			Flash_profClock = frames % profEvery == 0 ? clock_us : NULL;
			u64 t0 = clock_ms();
			bool early = frames < 2; /* the first frames step by step in runtime.log: where a start-up crash stops */
			if (early && rlog) {
				fprintf(rlog, "frame %lu: input\n", (unsigned long)frames);
				fflush(rlog);
			}
			lastRun = t0;
			Media3ds_lead(step == LEAD_MAKE, frames);
			if (hears != NULL && (buttons != 0 || touching)) {
				if (frames - pressedFrame >= FILM_ANSWERS) {
					pressBegan = frames;
					pressAnswered = false;
				}
				pressedAt = t0;
				pressedFrame = frames;
			}
			Flash_circle(padX, padY);
			Flash_input(buttons, touching, tx, ty);
			if (early) {
				note("frame: enterFrame");
			}
#ifdef PORT_JOB_LOG
			joblog_write(false);
			JobLog_now = frames;
#endif
			FT_START(ftStage, FT_FRAME, 0, 0, 0, 0);
			JOB_BEGIN(jobFrame);
			Flash_frame();
			JOB_END(jobFrame, JOB_FRAME, free_memory_kb(), linearSpaceFree() / 1024, Lead_waiting(), 0);
			FT_STOP(ftStage, FT_OK, 0);
			{
				/* the least linear memory left so far (runtime.log): how much of it the game really needs */
				size_t lf = linearSpaceFree();
				if (lf < linearLowest) {
					linearLowest = lf;
				}
			}
			if (early) {
				note("frame: collect");
			}
			if (!Flash_gpu) {
				as3_gc_safe_point();
			}
			enum { HEARS_EVERY = 8 };
			if (frames % HEARS_EVERY == HEARS_EVERY - 1) {
				const char *now = Flash_hears();
				if (rlog != NULL && (now == NULL || hears == NULL ? now != hears : strcmp(now, hears) != 0)) {
					fprintf(rlog, "%s from frame %lu on%s%s\n", now == NULL ? "made ahead of the screen" : Flash_game.film ? "a film with buttons" : "shown at once", (unsigned long)frames + 1,
						now == NULL ? "" : ": the program listens to the player, ", now == NULL ? "" : now);
				}
				hears = now;
			}
			u64 t1 = clock_ms();
			lastGameMs = t1 - t0;
			/* the first 20 collections, then every one that paused the game for 30 ms or more (Snailiad's
			   ~420 ms collections every second in Mare Carelina were only in the "gc runs" count) */
			/* every incremental collection, one line: over how many frames it marked, and its time in all (the
			   frames under the write barrier: the barrier and the new-block lists cost more than the marking) */
			if (as3_gc_runs != runsBefore && as3_gc_incremental && rlog) {
				fprintf(rlog, "marking %lu ended at frame %lu: %lu frames, %lu ms in all, %lu K words%s%s\n", (unsigned long)as3_gc_runs,
					(unsigned long)frames, (unsigned long)as3_gc_lastMarkFrames, (unsigned long)as3_gc_lastMarkMs,
					(unsigned long)(as3_gc_lastMarkWords / 1024), as3_gc_cause[0] ? "; at once: " : "", as3_gc_cause);
			}
			if (as3_gc_runs != runsBefore && (as3_gc_runs <= 20 || as3_gc_lastMs >= 30) && rlog) {
				/* incremental (as3.h): the longest pause, and the pauses of its beginning, its longest step, its end */
				fprintf(rlog, as3_gc_incremental ?
					"collection %lu at frame %lu: longest pause %lu ms (begin %lu, step %lu, end %lu; %lu blocks), %lu KB live, %lu KB freed\n" :
					"collection %lu at frame %lu: %lu ms (sort %lu mark %lu sweep %lu, %lu blocks), %lu KB live, %lu KB freed\n",
					(unsigned long)as3_gc_runs, (unsigned long)frames, (unsigned long)as3_gc_lastMs, (unsigned long)as3_gc_lastPartMs[0],
					(unsigned long)as3_gc_lastPartMs[1], (unsigned long)as3_gc_lastPartMs[2], (unsigned long)as3_gc_lastBlocks,
					(unsigned long)as3_gc_lastLiveKB, (unsigned long)as3_gc_lastFreedKB);
				if (as3_gc_incremental) {
					fprintf(rlog, "   its end: roots %lu ms, the rest of the marking %lu ms (%lu K words), sweep %lu ms; that frame took %lu ms%s%s\n",
						(unsigned long)as3_gc_lastEndMs[0], (unsigned long)as3_gc_lastEndMs[1], (unsigned long)(as3_gc_lastEndWords / 1024),
						(unsigned long)as3_gc_lastEndMs[2], (unsigned long)(t1 - t0), as3_gc_cause[0] ? "; at once: " : "", as3_gc_cause);
				}
				fflush(rlog);
			}
			if (early) {
				note("frame: render");
			}
			if (Flash_gpu) {
				recorded = true;
				if (gpuDumpAt != 0 && frames == gpuDumpAt) {
					gpu_dump(rlog, &Gpu_list, frames);
					Gpu3ds_showSurfaces = true; /* from now on the lower screen shows the surfaces */
				}
			} else {
				BitmapData *picture = Flash_render();
				Screen3ds_upload(&topScreen, picture);
				BitmapData *lower = Flash_renderBottom();
				if (lower != NULL) {
					Screen3ds_upload(&bottomScreen, lower);
				}
			}
			if (early) {
				note("frame: done");
			}
			u64 t2 = clock_ms();
			{
				/* SLOW FRAMES: one line for a game frame that came 34 ms or more after the last one (under
				   30 fps Flixel's elapsed is cut at maxElapsed: the game slows down), with where the time went:
				   the safe point (collection steps, packing), the game itself, the GPU's play of the last one.
				   The 60-frame lines only show a window's longest game part (2026-11-26: Snailiad slowed down
				   while jumping and falling, and the window lines could not say which frames). After 20 lines in one
				   window keep only stalls of at least 100 ms. */
				/* (the line is written at the next frame, when the whole time of this one is known: its safe
				   point and game parts are kept, its GPU play is lastPlayMs then) */
				static u64 lastStart, lastSafe, lastGame;
				static unsigned long lastFrame, lastCommands, lastMade;
				static uint64_t madeSum;
				static int slowLines;
				static char lastDraw[160], lastParts[384];
				static uint64_t partsSeen[FLASH_PARTS];
				if (frames % STAT_FRAMES == 0) {
					slowLines = 0;
				}
				u64 took = lastStart != 0 && tSafe > lastStart ? tSafe - lastStart : 0; /* (the clock can go back) */
				if (dumpMs != 0) { /* the frame before the picture */
					took = took > dumpMs ? took - dumpMs : 0;
					dumpMs = 0;
				} else if (lastFrame == dumpedFrame && took > (u64)period) { /* the frame after it */
					statStart += took - (u64)period;
					took = 0;
				}
				if (took >= 34 && lastFrame > 2) {
					slowFrames++;
					if (took > slowLongest) {
						slowLongest = (uint32_t)took;
					}
				}
				if (FramePace_detail(took, slowLines) && rlog != NULL && lastFrame > 2) {
					slowLines++;
					fprintf(rlog, "   slow frame %lu: %llu ms; safe point %llu, game %llu, gpu play %llu ms; %lu commands; upload %lu KB; made %lu KB; %s%s%s\n",
						lastFrame, (unsigned long long)took, (unsigned long long)lastSafe, (unsigned long long)lastGame,
						(unsigned long long)lastPlayMs, lastCommands, (unsigned long)(Gpu3ds_uploadedBytes / 1024), lastMade, state_text(), lastParts,
						lastDraw);
				}
				/* this frame's drawing calls, when they were timed (PROF_EVERY) */
				static uint64_t drawn[FLASH_PROF_KINDS];
				lastDraw[0] = 0;
				if (Flash_profClock != NULL) {
					snprintf(lastDraw, sizeof lastDraw, "; drawing ms: fill %.1f copy %.1f draw %.1f colour %.1f filter %.1f noise %.1f shape %.1f",
						(Flash_prof[0] - drawn[0]) / 1000.0, (Flash_prof[1] - drawn[1]) / 1000.0, (Flash_prof[2] - drawn[2]) / 1000.0,
						(Flash_prof[3] - drawn[3]) / 1000.0, (Flash_prof[4] - drawn[4]) / 1000.0, (Flash_prof[5] - drawn[5]) / 1000.0,
						(Flash_prof[6] - drawn[6]) / 1000.0);
				}
				memcpy(drawn, Flash_prof, sizeof drawn);
				if ((frames + 1) % STAT_FRAMES == 0) { /* the window's line clears Flash_prof below */
					memset(drawn, 0, sizeof drawn);
				}
				/* this frame's game parts (a slow frame: was it the game's code or the drawing of the stage?) */
				uint64_t part[FLASH_PARTS];
				for (int i = 0; i < FLASH_PARTS; i++) {
					part[i] = Flash_parts[i] >= partsSeen[i] ? Flash_parts[i] - partsSeen[i] : Flash_parts[i];
				}
				/* and the files it read (pictures, fonts: flash.h Flash_fileUs), the saves it read and wrote itself (as3rt.h) */
				static uint64_t fileUsSeen, saveUsSeen;
				static uint32_t fileReadsSeen, saveOpsSeen;
				/* and the sounds: their files, their starts (media.c) */
				extern uint64_t Media3ds_frameUs;
				extern uint32_t Media3ds_frameCalls;
				static uint64_t soundUsSeen;
				static uint32_t soundCallsSeen;
				snprintf(lastParts, sizeof lastParts,
					"; parts ms: start %.0f avm1 %.0f enterFrame %.0f stage %.0f after %.0f; files %lu in %.0f ms; saves %lu in %.0f ms; sounds %lu in %.0f ms",
					part[FLASH_PART_BEGIN] / 1000.0, part[FLASH_PART_AVM1] / 1000.0, part[FLASH_PART_ENTER] / 1000.0,
					part[FLASH_PART_STAGE] / 1000.0, (part[FLASH_PART_WINDOW] + part[FLASH_PART_AFTER]) / 1000.0,
					(unsigned long)(Flash_fileReads - fileReadsSeen),
					(Flash_fileUs - fileUsSeen) / 1000.0, (unsigned long)(NativeFile_frameOps - saveOpsSeen),
					(NativeFile_frameUs - saveUsSeen) / 1000.0, (unsigned long)(Media3ds_frameCalls - soundCallsSeen),
					(Media3ds_frameUs - soundUsSeen) / 1000.0);
				if (Flash_slowFiles[0] != 0) {
					const size_t at = strlen(lastParts);
					snprintf(lastParts + at, sizeof lastParts - at, "; slow files:%s", Flash_slowFiles);
					Flash_slowFiles[0] = 0;
				}
				soundUsSeen = Media3ds_frameUs;
				soundCallsSeen = Media3ds_frameCalls;
				fileUsSeen = Flash_fileUs;
				fileReadsSeen = Flash_fileReads;
				saveUsSeen = NativeFile_frameUs;
				saveOpsSeen = NativeFile_frameOps;
				memcpy(partsSeen, Flash_parts, sizeof partsSeen);
				if ((frames + 1) % STAT_FRAMES == 0) { /* the window's line clears Flash_parts below */
					memset(partsSeen, 0, sizeof partsSeen);
				}
				uint64_t sum = 0;
				for (int i = 0; i < 6; i++)
					sum += as3_gc_madeBytes[i];
				lastMade = (unsigned long)((sum >= madeSum ? sum - madeSum : sum) / 1024); /* (the statistics begin it again) */
				madeSum = sum;
				lastStart = tSafe, lastSafe = t0 - tSafe, lastGame = t1 - t0;
				lastFrame = (unsigned long)frames, lastCommands = (unsigned long)Gpu_list.count;
			}
			if (frames != dumpedFrame) {
				gameSum += t1 - t0;
			}
			renderSum += t2 - t1;
			if ((t1 - t0 > gameMax || frames % STAT_FRAMES == 0) && frames != dumpedFrame) {
				gameMax = t1 - t0;
				budget.gameFrame = frames;
			}
			frames++;
			if (frames % STAT_FRAMES == 0 && rlog != NULL) {
				/* the GPU play is summed every loop (screen frame), so it is divided by the loops: by the game
				   frames it was twice as large at 30 fps, the screen's wait counted as GPU (audit PF-03) */
				u64 t = clock_ms();
				fprintf(rlog, "in %s\n", state_text());
#ifdef PORT_GC_TELL
				{
					static int maps;
					if (++maps % 5 == 4) {
						heap_report();
					}
				}
#endif
				fprintf(rlog, "frames %lu  flash fps %.1f (of %.0f)  screen fps %.1f  game avg %.1f ms max %llu  render+upload avg %.1f ms  gpu play avg %.1f ms  commands %d (pieces %d, lower kept %lu, scene kept %lu)  free %lu KB (linear %lu KB, lowest %lu KB)  gc runs %lu last %lu ms  minor %lu last %lu ms (kept %lu KB, freed %lu KB)\n",
					(unsigned long)frames, STAT_FRAMES * 1000.0 / (double)(t - statStart), (double)Flash_frameRate(),
					loops * 1000.0 / (double)(t - statStart), gameSum / (double)STAT_FRAMES, (unsigned long long)gameMax, renderSum / (double)STAT_FRAMES,
					playSum / (double)(loops ? loops : 1), Gpu_list.count, Gpu_list.segCount, (unsigned long)Gpu3ds_lowerKept, (unsigned long)Gpu3ds_sceneKept, (unsigned long)free_memory_kb(), (unsigned long)(linearSpaceFree() / 1024),
					(unsigned long)(linearLowest / 1024), (unsigned long)as3_gc_runs, (unsigned long)as3_gc_lastMs,
					(unsigned long)as3_gc_minors, (unsigned long)as3_gc_lastMinorMs, (unsigned long)as3_gc_lastMinorKeptKB,
					(unsigned long)as3_gc_lastMinorFreedKB);
				if (Flash_bottomView() != NULL) { /* the game's own lower screen (port_hooks.h), inside "game" */
					fprintf(rlog, "   lower screen: %.1f ms/frame\n", Flash_bottomUs / 1000.0 / PROF_FRAMES); /* (timed in those frames only) */
				}
				Flash_bottomUs = 0;
				Lead_report(rlog);
				if (Stereo_wanted) { /* the game has depth (its port/ overrides): the right eye's largest shift now */
					fprintf(rlog, "   3d: slider shift %ld px, right eye %s\n", (long)Stereo_maxShift, Port_stereo ? "on" : "off");
				}
				if (as3_gc_minorPartN > 0) {
					double n = (double)as3_gc_minorPartN;
					const uint64_t *p = as3_gc_minorPartUs;
					fprintf(rlog, "   minor parts ms (average of %lu): index %.2f globals %.2f stack %.2f fresh %.2f places %.2f young %.2f weak %.2f sweep %.2f rest %.2f; cards %lu KB in all; last: fresh blocks %lu, places %lu, old scanned %lu, young %lu\n",
						(unsigned long)as3_gc_minorPartN, p[0] / n / 1000, p[1] / n / 1000, p[2] / n / 1000, p[3] / n / 1000, p[4] / n / 1000,
						p[5] / n / 1000, p[6] / n / 1000, p[7] / n / 1000, p[8] / n / 1000, (unsigned long)as3_gc_minorCardKB,
						(unsigned long)as3_gc_lastMinorCounts[0], (unsigned long)as3_gc_lastMinorCounts[1], (unsigned long)as3_gc_lastMinorCounts[2],
						(unsigned long)as3_gc_lastMinorCounts[3]);
					fprintf(rlog, "   nursery chunks (last minor): %lu, %lu slots, %lu empty, %lu became ordinary, %lu untouched\n",
						(unsigned long)as3_gc_lastNurseryChunks[0], (unsigned long)as3_gc_lastNurseryChunks[1],
						(unsigned long)as3_gc_lastNurseryChunks[2], (unsigned long)as3_gc_lastNurseryChunks[3],
						(unsigned long)as3_gc_lastNurseryChunks[4]);
					{
						const uint64_t *m = as3_gc_madeBytes;
						fprintf(rlog, "   made KB/frame: pool young %.1f, old %.1f, old atomic %.1f; big young %.1f, old %.1f, old atomic %.1f\n",
							m[0] / 1024.0 / STAT_FRAMES, m[1] / 1024.0 / STAT_FRAMES, m[2] / 1024.0 / STAT_FRAMES,
							m[3] / 1024.0 / STAT_FRAMES, m[4] / 1024.0 / STAT_FRAMES, m[5] / 1024.0 / STAT_FRAMES);
						memset(as3_gc_madeBytes, 0, sizeof as3_gc_madeBytes);
					}
					memset(as3_gc_minorPartUs, 0, sizeof as3_gc_minorPartUs);
					as3_gc_minorPartN = 0;
				}
				fprintf(rlog, "   gpu play ms/screen frame: prepare %.1f wait %.1f render %.1f (of it waiting for the GPU in queue restarts %.1f) present %.1f  upload %.0f KB/frame  queue restarts %d  target switches %.1f/frame  canvases played early %lu\n",
					playPart[0] / (double)(loops ? loops : 1), playPart[1] / (double)(loops ? loops : 1), playPart[2] / (double)(loops ? loops : 1),
					Gpu3ds_restartWaitTicks / (double)CPU_TICKS_PER_MSEC / (loops ? loops : 1),
					playPart[3] / (double)(loops ? loops : 1), playUpload / 1024.0 / STAT_FRAMES, Gpu3ds_frameRestarts, Gpu3ds_targetSwitches / (double)STAT_FRAMES, (unsigned long)Gpu_playedNow);
				fprintf(rlog, "   gpu triangles/frame: recorded %.0f; refused (not recordable, platform, numbers, flat, beyond bitmap; other fill, bitmap but a target or bitmap that is not taken, bitmap of another point count) %.1f %.1f %.1f %.1f %.1f; %.1f %.1f %.1f; pictures without room for a texture %.1f\n",
					Gpu_trianglesMade / (double)STAT_FRAMES, Gpu_trianglesRefused[0] / (double)STAT_FRAMES, Gpu_trianglesRefused[1] / (double)STAT_FRAMES,
					Gpu_trianglesRefused[2] / (double)STAT_FRAMES, Gpu_trianglesRefused[3] / (double)STAT_FRAMES, Gpu_trianglesRefused[4] / (double)STAT_FRAMES,
					Gpu_trianglesRefused[5] / (double)STAT_FRAMES, Gpu_trianglesRefused[6] / (double)STAT_FRAMES, Gpu_trianglesRefused[7] / (double)STAT_FRAMES, Gpu_trianglesNoRoom / (double)STAT_FRAMES);
				if (Gpu_shapesLeft[0] + Gpu_shapesLeft[1] + Gpu_shapesLeft[2] + Gpu_shapesLeft[3] > 0) {
					fprintf(rlog, "   SHAPES PAINTED BY THE CPU/frame: a translucent line %.1f, too many corners or triangles %.1f, a picture the GPU cannot draw from %.1f, other %.1f\n",
						Gpu_shapesLeft[POLY_LINE] / (double)STAT_FRAMES, Gpu_shapesLeft[POLY_MANY] / (double)STAT_FRAMES,
						Gpu_shapesLeft[POLY_PICTURE] / (double)STAT_FRAMES, Gpu_shapesLeft[POLY_OTHER] / (double)STAT_FRAMES);
					memset(Gpu_shapesLeft, 0, sizeof Gpu_shapesLeft);
				}
				if (Gpu3ds_notDrawn > 0) {
					fprintf(rlog, "   pictures not drawn for want of memory: %lu in %lu frames; %s\n", (unsigned long)Gpu3ds_notDrawn, (unsigned long)STAT_FRAMES, Gpu3ds_fullText);
				}
				Gpu3ds_notDrawn = 0;
				Gpu3ds_fullText[0] = '\0';
				Gpu_trianglesMade = Gpu_trianglesNoRoom = 0;
				memset(Gpu_trianglesRefused, 0, sizeof Gpu_trianglesRefused);
				Gpu_playedNow = 0;
				{
					/* 60 fps wants all of a frame's CPU work under 16.7 ms, and the GPU's own drawing too (it runs while the
					   next frame is made): which of them is over (Kingdom: 30 fps on a New 3DS, 2026-12-05) */
					double n = loops ? loops : 1;
					fprintf(rlog, "   game parts ms/frame: start %.1f avm1 %.1f enterFrame %.1f stage %.1f after %.1f; waits ms/screen frame: the GPU's last frame %.1f, the screen %.1f; GPU drawing avg %.1f max %.1f ms\n",
						Flash_parts[FLASH_PART_BEGIN] / 1000.0 / STAT_FRAMES, Flash_parts[FLASH_PART_AVM1] / 1000.0 / STAT_FRAMES,
						Flash_parts[FLASH_PART_ENTER] / 1000.0 / STAT_FRAMES, Flash_parts[FLASH_PART_STAGE] / 1000.0 / STAT_FRAMES,
						Flash_parts[FLASH_PART_AFTER] / 1000.0 / STAT_FRAMES, beginWait / n, screenWait / n, gpuDrawN ? gpuDrawSum / gpuDrawN : 0.0, gpuDrawMax);
					memset(Flash_parts, 0, sizeof Flash_parts);
					beginWait = screenWait = 0;
					gpuDrawSum = gpuDrawMax = 0, gpuDrawN = 0;
				}
				if (Gpu3ds_profiling || !autotest) { /* the player's CPU time by eye and kind (platform/3ds/gpu.c) */
					char gp[700];
					Gpu3ds_profReport(gp, sizeof gp);
					fprintf(rlog, "   gpu play CPU ms/frame (slot ms/commands): %s\n", gp);
				}
				Gpu3ds_frameRestarts = 0;
				Gpu3ds_restartWaitTicks = 0;
				Gpu3ds_targetSwitches = 0;
				playSum = playUpload = 0;
				render_report(rlog, &budget);
				memset(playPart, 0, sizeof playPart);
				/* the drawing calls inside "game" (flash.h FLASH_PROF): fill copy draw colour filter noise shape */
				fprintf(rlog, "   drawing ms/frame: fill %.1f copy %.1f draw %.1f colour %.1f filter %.1f noise %.1f shape %.1f\n",
					Flash_prof[0] / 1000.0 / PROF_FRAMES, Flash_prof[1] / 1000.0 / PROF_FRAMES, Flash_prof[2] / 1000.0 / PROF_FRAMES,
					Flash_prof[3] / 1000.0 / PROF_FRAMES, Flash_prof[4] / 1000.0 / PROF_FRAMES, Flash_prof[5] / 1000.0 / PROF_FRAMES,
					Flash_prof[6] / 1000.0 / PROF_FRAMES);
				uint32_t reportEvery = (autotest || Gpu3ds_profiling) ? 600u : 3600u;
				if (frames % reportEvery == 0) { /* where the memory is (as3.h as3_gc_memory_text), every ~10 s in autotest/prof, ~60 s in normal play */
					char mem[400];
					as3_gc_memory_text(mem, sizeof mem);
					fprintf(rlog, "   %s\n", mem);
					{ /* the drawing time of the last ~10 s by site: which bitmaps cost the CPU time (flash.c) */
						char sites[1400];
						Flash_profSitesText(sites, sizeof sites, 600.0 / profEvery);
						fprintf(rlog, "   drawing by site (kind source -> target, where the target is):\n%s", sites);
						Gpu3ds_uploadReport(sites, sizeof sites, reportEvery);
						fprintf(rlog, "   uploads (the pictures sent to the GPU most):\n%s", sites);
					}
					if (Flash_gpu) { /* linear memory: the live textures by size (platform/3ds/gpu.c) */
						char tex[400];
						Gpu3ds_textureReport(tex, sizeof tex);
						/* the video memory's largest piece too: free memory cut into holes refuses a surface (memprobe.h) */
						size_t vramAny, vramA, vramB;
						Gpu3ds_vramLargest(&vramAny, &vramA, &vramB);
						fprintf(rlog, "   linear %lu KB free (given back for others: %lu textures, %lu sounds; put together %lu times; surfaces parked %lu, back %lu; textures moved to video memory %lu, given up there %lu, squares at half size %lu; VRAM %lu KB free, the largest piece %lu KB: A %lu, B %lu); %s\n", (unsigned long)(linearSpaceFree() / 1024),
							(unsigned long)Gpu3ds_gaveTextures, (unsigned long)Gpu3ds_gaveSounds, (unsigned long)Gpu3ds_compactions,
							(unsigned long)Gpu3ds_parks, (unsigned long)Gpu3ds_unparks, (unsigned long)Gpu3ds_sinks, (unsigned long)Gpu3ds_sinksFreed, (unsigned long)Gpu3ds_coarse,
							(unsigned long)(vramSpaceFree() / 1024),
							(unsigned long)(vramAny / 1024), (unsigned long)(vramA / 1024), (unsigned long)(vramB / 1024), tex);
						/* a canvas left on the CPU: was it refused a surface, and why (gpu.c surface_room) */
						char held[700];
						Gpu3ds_surfaceReport(held, sizeof held);
						fprintf(rlog, "   surfaces: %d slots open; refused since the last line: %lu for slots, %lu for video memory; in it now:%s\n",
							Gpu3ds_openSlots(), (unsigned long)Gpu3ds_refusedSlots, (unsigned long)Gpu3ds_refusedVram, held);
						Gpu3ds_refusedSlots = Gpu3ds_refusedVram = 0;
					}
					{ /* sound: plays, failures, and what the DSP plays now (platform/3ds/media.c) */
						void Media3ds_report(char *out, size_t size);
						char snd[400];
						Media3ds_report(snd, sizeof snd);
						fprintf(rlog, "   %s\n", snd);
					}
					{ /* files read ahead (flash/readahead.c): taken ready and not, and bytes waiting */
						int ah = 0, am = 0;
						size_t ab = 0;
						aheadStats(&ah, &am, &ab);
						if (Embed_delivered) {
							fprintf(rlog, "   worker files adopted: %lu\n", (unsigned long)Embed_delivered);
						}
						if (Gpu3ds_prepared || Gpu3ds_discarded) {
							fprintf(rlog, "   staged pages: %lu completed, %lu used, %lu discarded\n",
								(unsigned long)Gpu3ds_prepared, (unsigned long)Gpu3ds_taken, (unsigned long)Gpu3ds_discarded);
						}
						if (ah + am > 0) {
							fprintf(rlog, "   read ahead: %d taken ready, %d not ready, %lu KB held\n", ah, am, (unsigned long)(ab / 1024));
						}
					}
				}
				memset(Flash_prof, 0, sizeof Flash_prof);
				fflush(rlog);
				gameSum = renderSum = gameMax = 0;
				loops = 0;
				statStart = t;
			}
		}

		if (step == LEAD_WAIT) { /* enough frames wait for the screen */
			Media3ds_frame();
		} else if (Flash_gpu) {
			/* the recorded frame on the GPU: canvases, the stage picture, then both screens */
			u64 p0 = clock_ms();
			Gpu3ds_wantLower = Flash_bottomView() != NULL || Gpu3ds_showSurfaces;
			FT_START(ftPrepare, FT_PREPARE, 0, 0, 0, 2);
			Gpu3ds_prepare();
			FT_STOP(ftPrepare, FT_OK, 0);
			u64 p1 = clock_ms();
			FT_START(ftBegin, FT_QUEUE_WAIT, 0, 0, 0, 0);
			C3D_FrameBegin(0);
			FT_STOP(ftBegin, FT_OK, 0);
			begunAt = C3D_FrameCounter(0);
			u64 p2 = clock_ms();
			const uint32_t keptBefore = Gpu3ds_sceneKept;
			if (recorded) {
				/* Count only a newly recorded list. Repeating the previous screen
				   while waiting for a Flash tick must not lower the mean. */
				u64 startDraw = svcGetSystemTick();
				FT_START(ftDraw, FT_DRAW, 0, 0, 0, 0);
				Gpu3ds_render(&Gpu_list, true, Flash_bottomView()); /* the game's own lower screen, if any */
				JOB_NOTE(JOB_PLAY, (svcGetSystemTick() - startDraw) * 1000 / (SYSCLOCK_ARM11 / 1000), Gpu3ds_uploadedBytes / 1024, Gpu_list.count, 0);
				FT_STOP(ftDraw, FT_OK, Gpu3ds_uploadedBytes);
				u64 ticks = svcGetSystemTick() - startDraw;
				budget.count++;
				budget.over += ticks > (u64)SYSCLOCK_ARM11 * 8 / 1000;
				budget.total += ticks;
				if (ticks > budget.peak) {
					budget.peak = ticks;
					/* frames was advanced before rendering. Use the same zero-based
					   frame as the input script and the slow frame lines. */
					budget.drawFrame = frames - 1;
					budget.uploadKB = Gpu3ds_uploadedBytes / 1024;
					budget.commands = (uint32_t)Gpu_list.count;
				}
				playUpload += Gpu3ds_uploadedBytes;
			}
			recorded = false;
			u64 p3 = clock_ms();
			const bool mirror = Flash_bottomView() == NULL && !Gpu3ds_showSurfaces;
			/* (a window may have moved over the same scene) */
			const bool same = step == LEAD_MAKE && mirror && !Port_windowed && Gpu3ds_sceneKept != keptBefore;
			if (!same) {
				Gpu3ds_present(top, Port_stereo ? topRight : top, bottom, false, mirror);
			}
			Media3ds_frame();
			u64 vsync = 0;
			if (step == LEAD_MAKE) {
				Lead_submit(frames - 1, period + leadWaited, same, top, topRight, bottom);
			} else {
				vsync = end_frame(begunAt);
			}
			leadWaited = 0;
			if (run && !pressAnswered && frames - pressBegan <= 2 * FILM_ANSWERS && !Media3ds_goesOn(pressBegan)) {
				pressAnswered = true;
				if (lead.on) {
					const u32 left = Lead_skip();
					if (rlog != NULL) {
						fprintf(rlog, "the press in frame %lu led to another scene: %lu frames that waited are not shown\n", (unsigned long)pressBegan, (unsigned long)left);
					}
				}
			}
			u64 p4 = clock_ms();
			lastPlayMs = p4 - p0;
			playSum += p4 - p0;
			playPart[0] += p1 - p0;
			playPart[1] += p2 - p1;
			playPart[2] += p3 - p2;
			playPart[3] += p4 - p3 - vsync;
			playPart[1] += vsync; /* "wait": the GPU's last frame and the screen */
			beginWait += p2 - p1, screenWait += vsync;
			{
				double d = C3D_GetDrawingTime(); /* the last frame's, ended before C3D_FrameBegin returned */
				if (d > 0) {
					gpuDrawSum += d, gpuDrawN++;
					if (d > gpuDrawMax) {
						gpuDrawMax = d;
					}
				}
			}
		} else {
		C3D_FrameBegin(0);
		begunAt = C3D_FrameCounter(0);
		C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(top);
		if (topScreen.ready) {
			Screen3ds_draw(&topScreen, 0, 0, 1.0f, false);
		}
		C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));
		C2D_SceneBegin(bottom);
		if (bottomScreen.ready) {
			Screen3ds_draw(&bottomScreen, 0, 0, 1.0f, false);
		} else if (topScreen.ready) {
			/* fallback: the top picture again, its stage part moved and scaled onto Flash_fitBottom's place */
			Number s1, x1, y1, s2, x2, y2;
			Flash_fit(&s1, &x1, &y1);
			Flash_fitBottom(&s2, &x2, &y2);
			float k = (float)(s2 / s1);
			Screen3ds_draw(&topScreen, (float)(x2 - x1 * k), (float)(y2 - y1 * k), k, k != 1.0f);
		}
		end_frame(begunAt);
		}

		/* Measure when a new frame is submitted, not when its CPU work
		   starts. Ignore repeated presents while waiting for a Flash tick. */
		if (run && step == LEAD_OFF && rlog) {
			FramePace_add(&pace, clock_ms(), paceInterrupted);
			paceInterrupted = false;
			paceFrames = frames;
			if (pace.count == FRAME_PACE_SAMPLES) {
				pace_report(rlog, &pace, paceFrames);
			}
		}
		/* a frame made ahead counts when it is shown */
		for (u32 shownFrame, shownMs; rlog && Lead_next(&shownFrame, &shownMs);) {
			FramePace_add(&pace, shownMs, paceInterrupted);
			paceInterrupted = false;
			paceFrames = shownFrame + 1;
			if (pace.count == FRAME_PACE_SAMPLES) {
				pace_report(rlog, &pace, paceFrames);
			}
		}
		if (run && dumpEvery && frames >= 1 && frames - 1 >= dumpFrom && frames - 1 <= dumpTo &&
			(frames - 1 - dumpFrom) % dumpEvery == 0) {
			dumpPending = frames - 1;
			dumpPendingSet = true;
		}
		if (dumpEvery && frames > dumpTo) {
			note("DUMPS DONE");
			dumpEvery = 0;
		}
		if (frozen && step == LEAD_OFF && ++frozenFrames == 4) {
			AsyncLog_away(true); /* the screens and the report may take seconds: the game does not hang */
#ifdef DEVLOOP
			devloop_alive();
#endif
			Screen3ds_dump(GFX_TOP, GFX_LEFT, PORT_DATA_ROOT "/screen_top.bmp");
#ifdef DEVLOOP
			devloop_alive();
#endif
			if (Port_stereo) {
				Screen3ds_dump(GFX_TOP, GFX_RIGHT, PORT_DATA_ROOT "/screen_top_right.bmp");
#ifdef DEVLOOP
				devloop_alive();
#endif
			}
			Screen3ds_dump(GFX_BOTTOM, GFX_LEFT, PORT_DATA_ROOT "/screen_bottom.bmp");
#ifdef DEVLOOP
			devloop_alive();
#endif
#if !defined(DEVLOOP) || defined(DEVLOOP_CENSUS)
			{
				/* what the heap is made of at that frame (as3.h as3_gc_census), 32-bit sizes */
				FILE *cf = fopen(PORT_DATA_ROOT "/census.txt", "w");
				if (cf != NULL) {
					char mem[400];
					as3_gc_memory_text(mem, sizeof mem);
					fprintf(cf, "%s\nlinear (GPU) memory free %lu KB\n", mem, (unsigned long)(linearSpaceFree() / 1024));
					as3_gc_census(cf);
					fclose(cf);
				}
			}
#endif
#ifdef PORT_FRAME_TRACE
			trace_finish(isNew3ds);
#endif
			if (rlog) {
				if (Script_checks > 0) { /* (before the line the PC tools wait for) */
					fprintf(rlog, "replay: %lu of %lu checks different\n", (unsigned long)Script_differs, (unsigned long)Script_checks);
				}
				pace_report(rlog, &pace, paceFrames);
#if !defined(DEVLOOP) || defined(DEVLOOP_CENSUS)
				as3_gc_big_holders(UINT32_MAX); /* whose the large blocks are */
#endif
				fprintf(rlog, "FROZEN at frame %lu (screens written)\n", (unsigned long)frames);
#ifdef PORT_JOB_LOG
				joblog_write(true);
#endif
				fflush(rlog);
			}
			AsyncLog_away(false);
#ifdef DEVLOOP
			leftBy = "the end of the script";
			break;
#endif
		}
	}

	NativeFile_settle();
	Lead_exit();
	if (rlog != NULL) {
		pace_report(rlog, &pace, paceFrames);
		render_report(rlog, &budget);
		fprintf(rlog, "the game was left at frame %lu: %lu frames of 34 ms or more, the longest %lu ms\n", (unsigned long)frames,
			(unsigned long)slowFrames, (unsigned long)slowLongest);
		fprintf(rlog, "left by %s\n", leftBy);
	}
	PlayLog_end(frames);
	if (autotest && Script_checks > 0 && rlog != NULL) {
		fprintf(rlog, "replay: %lu of %lu checks different\n", (unsigned long)Script_differs, (unsigned long)Script_checks);
	}
	if (rlog != NULL) {
		as3_warn_report(rlog);
	}
	as3_warn_report(stderr);
	if (rlog != NULL) {
		int aheadHits = 0, aheadMisses = 0;
		size_t aheadHeld = 0;
		aheadStats(&aheadHits, &aheadMisses, &aheadHeld);
		if (aheadHits + aheadMisses > 0) {
			fprintf(rlog, "read ahead: %d taken ready, %d not ready, %lu KB held\n", aheadHits, aheadMisses, (unsigned long)(aheadHeld / 1024));
		}
	}
#ifdef PORT_FRAME_TRACE
	trace_finish(isNew3ds);
#endif
	if (rlog) {
		fclose(rlog);
	}
	pixel_end();
	aheadExit();
	Video_exit();
	Media3ds_settle();
	for (int v = 0; v < 64; v++) { /* (a number that is no voice does nothing) */
		FlashMediaBackend_stop(v);
	}
	if (R_SUCCEEDED(ndspRes)) {
		ndspExit();
	}
	C2D_Fini();
	C3D_Fini();
	/* no romfsExit: exit() closes the files still open after this, and one of them without its device is a read of
	   address 0xC (Anodyne left while its music played, 2026-12-04) */
	gfxExit();
	return 0;
}
