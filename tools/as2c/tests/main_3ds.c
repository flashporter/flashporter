/* as2c tests on the 3DS (run_tests.py --3ds): runs every test class and writes each one's
 * trace() output to sdmc:/3ds/as2c_tests/<Test>.out, ending with a line "#END". A test that
 * crashes leaves a file without "#END"; run_tests.py then starts the program again with the next
 * test ("start N" in autotest.txt, written by tools/azahar/azahar_shot.ps1).
 * Without autotest.txt (a person started it, on a console): the same, and each output is compared here with the
 * expected one (romfs:/expected); what failed is on the screen and in results.txt. A test that crashes is written
 * down the next time the program starts, which goes on with the test after it (progress.txt).
 * The list of tests (TESTS) comes from run_tests.py through tests_3ds.h. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "game/game.h"
#include "tests_3ds.h"

#define DIR "sdmc:/3ds/as2c_tests"

void As3_gameTablesInit(void);

/* media.c asks gpu.c for its sound memory (which frees textures when there is none): no GPU code here */
void *Gpu3ds_linearAlloc(size_t bytes)
{
	return linearAlloc(bytes);
}

/* FlashMediaBackend_musicEnabled / masterVolume: flash/sound_backend.c */

/* the program's global variables for the collector (as platform/flash/main_3ds.c) */
extern char __exidx_end[], __bss_end__[];
extern u32 __ctru_heap_size;
#include <malloc.h>
static uint32_t free_memory_kb(void)
{
	struct mallinfo mi = mallinfo();
	size_t used = (size_t)mi.uordblks;
	return used < __ctru_heap_size ? (uint32_t)((__ctru_heap_size - used) / 1024) : 0;
}

/* the next character of a text file, without the \r of a Windows checkout */
static int next_char(FILE *f)
{
	int c;
	do {
		c = fgetc(f);
	} while (c == '\r');
	return c;
}

/* a test's output against romfs:/expected/<name>.txt: 0 = the same, else the first line that differs (-1: a file is missing).
   The output ends with "#END"; a line break at the end of the expected text counts as none */
static int first_difference(const char *name, const char *outPath)
{
	char path[128];
	snprintf(path, sizeof path, "romfs:/expected/%s.txt", name);
	FILE *want = fopen(path, "rb"), *got = fopen(outPath, "rb");
	int line = 1, bad = want == NULL || got == NULL ? -1 : 0, before = '\n';
	while (bad == 0) {
		int w = next_char(want), g = next_char(got);
		if (w == EOF) {
			if (before != '\n' && g == '\n') {
				g = next_char(got);
			}
			const char *end = "#END\n";
			while (*end != 0 && g == *end) {
				g = next_char(got);
				end++;
			}
			if (*end != 0) {
				bad = line;
			}
			break;
		}
		if (w != g) {
			bad = line;
		}
		if (w == '\n') {
			line++;
		}
		before = w;
	}
	if (want != NULL) {
		fclose(want);
	}
	if (got != NULL) {
		fclose(got);
	}
	return bad;
}

/* a line for results.txt, on the card at once: the next test may stop the console */
static void result(const char *fmt, const char *name, int n)
{
	FILE *f = fopen(DIR "/results.txt", "a");
	if (f != NULL) {
		fprintf(f, fmt, name, n);
		fclose(f);
	}
}

/* the folders the tests need (run_tests.py data_dir makes the same ones on the emulator's card) */
static void make_folders(void)
{
	mkdir("sdmc:/3ds", 0777);
	mkdir(DIR, 0777);
	mkdir(DIR "/data", 0777);
	mkdir(DIR "/data/as2c_005fflushfail.sol.new", 0777);
	mkdir(DIR "/data/as2c_ds01.sol", 0777);
	FILE *f = fopen(DIR "/data/as2c_ds01.sol.old", "w");
	if (f != NULL) {
		fputs("kept", f);
		fclose(f);
	}
}

u32 __stacksize__ = 1024 * 1024; /* as a game has (platform/flash/main_3ds.c); the default is 32 KB: T_ScanBytes and others overflowed it */

int main(void)
{
	/* the memory collector on, as in a game, and every 1000 allocations: the collector and its
	   small-block pool are tested on the 32-bit console too (only the PC ran them before; without it
	   the tests never freed anything and a memory-hungry test ran out after others) */
	volatile char stackBase = 0;
	as3_gc_set_stack_base((const char *)&stackBase + 256);
	{
		uintptr_t data = ((uintptr_t)__exidx_end + 0xfffu) & ~(uintptr_t)0xfffu;
		as3_gc_add_root((const void *)data, (size_t)((uintptr_t)__bss_end__ - data));
	}
	as3_gc_free_kb = free_memory_kb;
	as3_gc_enabled = true;
	as3_gc_stress = 1000;
	/* as a translated game runs (platform/flash): incremental collections (a marking step every 1000
	   allocations here), each checked against a full marking (as3.h AS3_GC_VERIFY) */
	as3_gc_incremental = true;
	as3_gc_verify = true;
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);
	osSetSpeedupEnable(true); /* a New 3DS: its full speed, as a game has it */
	aptSetSleepAllowed(false);
	make_folders();
	printf("as2c tests on the 3DS\n");
	int start = 0, only = 0; /* autotest.txt: "start N" (first test), "count N" (how many; 0 = all) */
	bool alone = true;       /* started by a person (no "start"; tools/azahar/azahar_shot.ps1 always writes an autotest.txt) */
	FILE *a = fopen(DIR "/autotest.txt", "r");
	if (a != NULL) {
		char line[64] = {0};
		while (fgets(line, sizeof line, a))
			if (strncmp(line, "start ", 6) == 0) {
				start = atoi(line + 6);
				alone = false;
			} else if (strncmp(line, "count ", 6) == 0) {
				only = atoi(line + 6);
			}
		fclose(a);
	}
	const int count = (int)(sizeof TESTS / sizeof TESTS[0]);
	int failed = 0;
	if (alone) {
		FILE *p = fopen(DIR "/progress.txt", "r"); /* "<test> <failed so far>": the last run stopped in this test */
		int at = 0, n = 0, all = 0;
		if (p != NULL && fscanf(p, "%d %d %d", &at, &n, &all) == 3 && all == count && at >= 0 && at < count) {
			printf("\x1b[31m%s: STOPPED the last time\x1b[0m\n", TESTS[at].name);
			result("%s: crashed or hung%.0d\n", TESTS[at].name, 0);
			start = at + 1;
			failed = n + 1;
		} else {
			remove(DIR "/results.txt");
		}
		if (p != NULL) {
			fclose(p);
		}
		printf("%d tests. This takes a few minutes.\n", count);
	}
	As3_traceOn = true;
	BitmapData_lazyPixels = true; /* as in a translated game (platform/flash): pixels made when first used */
	{ /* SharedObject files: a folder with an as2c_flushfail.sol FOLDER in it (run_tests.py data_dir) */
		extern const char *As3_dataRoot;
		As3_dataRoot = DIR "/data";
	}
	/* the embedded files (cases/pics) are inside the .3dsx (romfs), so copying the .3dsx alone
	   is enough on a real 3DS: with the pictures only on the emulator's SD card, a test on a real
	   one found no tiles, FlxTilemap.findPath gave null and T_Path crashed (Luma crash dump) */
	if (R_FAILED(romfsInit())) {
		printf("romfs missing: the test pictures are not there\n");
		Embed_root = DIR;
	} else {
		Embed_root = "romfs:";
	}
	{
		extern const char *TextField_fontRoot;
		static char fontRoot[256];
		snprintf(fontRoot, sizeof fontRoot, "%s/fonts", Embed_root);
		TextField_fontRoot = fontRoot;
	}
	As3_gameTablesInit();
	FlxTestSetUp_static_init();
	FlxTestSetUp_setUp(); /* FlxG.init without a FlxGame (cases/FlxTestSetUp.as) */
	int last = count;
	/* runtime.log: a line per test, so tools/azahar/azahar_shot.ps1 can stop as soon as all are done
	   (-DoneText) or when nothing moves any more (-StallSeconds: a test hung or crashed) */
	FILE *log = fopen(DIR "/runtime.log", "w");
	if (only > 0 && start + only < count) {
		last = start + only;
	}
	for (int i = start; i < last; i++) {
		if (alone) {
			FILE *p = fopen(DIR "/progress.txt", "w");
			if (p != NULL) {
				fprintf(p, "%d %d %d\n", i, failed, count);
				fclose(p);
			}
			printf("\x1b[s%3d/%d %-30s\x1b[u", i + 1, count, TESTS[i].name);
			gfxFlushBuffers();
		}
		if (log != NULL) {
			fprintf(log, "start %s\n", TESTS[i].name);
			fflush(log);
		}
		char path[128];
		int n = snprintf(path, sizeof path, "AS2C TEST %s;", TESTS[i].name); /* in Azahar's log: whose a bad memory access there is */
		svcOutputDebugString(path, n);
		snprintf(path, sizeof path, DIR "/%s.out", TESTS[i].name);
		FILE *f = fopen(path, "w");
		if (!alone) {
			printf("%-14s ", TESTS[i].name);
		}
		As3_traceFile = f;
		TESTS[i].run();
		As3_traceFile = NULL;
		if (f != NULL) {
			fprintf(f, "#END\n");
			fclose(f);
		}
		if (!alone) {
			printf("done\n");
			continue;
		}
		int bad = first_difference(TESTS[i].name, path);
		if (bad != 0) {
			failed++;
			printf("\x1b[31mFAIL %s line %d\x1b[0m%12s\n", TESTS[i].name, bad, "");
			result("%s: FAIL, line %d is not the expected one\n", TESTS[i].name, bad);
		}
	}
	if (alone) {
		printf("\n\n%s%d of %d tests passed\x1b[0m\n", failed == 0 ? "\x1b[32m" : "\x1b[31m", count - failed, count);
		char sum[64];
		snprintf(sum, sizeof sum, "%d of %d tests passed", count - failed, count);
		result("%s%.0d\n", sum, 0);
		remove(DIR "/progress.txt");
		printf("sdmc:/3ds/as2c_tests/results.txt\n");
	}
	FILE *d = fopen(DIR "/all_done.txt", "w");
	if (d != NULL) {
		fclose(d);
	}
	if (log != NULL) {
		fprintf(log, "TESTS FINISHED\n");
		fclose(log);
	}
	printf("\nall done. START: exit\n");
	while (aptMainLoop()) {
		gspWaitForVBlank();
		hidScanInput();
		if (hidKeysDown() & KEY_START) {
			break;
		}
	}
	romfsExit();
	gfxExit();
	return 0;
}
