/* PC runner of a game translated with its own Flixel (platform/flash): runs the frames with scripted
 * input (platform/common/script.h) and writes the top-screen picture (and the stage at its own size).
 *
 *   game_flash.exe --assets romfs --frames 600 --png-every 60 --out out --script tests/play.txt
 *                  [--document Preloader --stage 864x480 --color 000000 --fps 30]  (default: Flash_game)
 *
 * --screen-hz 60: getTimer() as on the 3DS, whose screen runs at most 60 game frames a second: a game that asks for more
 *   (Canabalt 90, Snailiad 120) gets 1000 / 60 ms a frame there, not 1000 / its rate. Default 0: 1000 / its rate.
 *
 * --songs <list>: no test run; makes the songs of the game's module player (port.py assets, tools/as2c/players.py).
 *
 * Output: frame_00060_top.png (400 x 240, what the console shows), frame_00060_stage.png, trace.csv
 */
#include "../host/movieplay.h"
#include "flash_port.h"
#include "port_hooks.h" /* PortHooks_movieVar: FLASH_WATCH */
#include "../../as3/as3rt.h" /* as3_warn_report */
#include "../common/script.h"
#include "../common/frame_capture.h"
#include <sys/stat.h>
#include <time.h> /* clock: FLASH_GC_BENCH */
#ifdef _WIN32
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

#include "../host/png.inc"
#include "../../flash/gpu.h" /* Gpu_list: the commands of a frame (last line) */
#include "../../flash/foresee.h"
#include "../../flash/sound_backend.h" /* SoundBackend_skipSong */
#include "../host/media.h" /* HostMedia_made, HostMedia_plays */

void host_gc_roots(void); /* platform/host/gcroots.c */
void host_profile_start(void); /* platform/host/sampler.c */
void host_profile_report(FILE *out);
void host_crash_handler(void);
uint64_t host_now_us(void);

/* trace.csv: the frame, getTimer() and, for a game with a state hook, the current state's class and
   its score hook, so two runs of a game can be compared frame by frame */
static void trace_row(FILE *trace, uint32_t frame)
{
	Any s = PortHooks_state();
	const char *state = s.tag == ANY_T_OBJ ? any_className(s) : "";
	fprintf(trace, "%u,%d,%s,%g\n", frame, as3_getTimer(), state ? state : "", PortHooks_score());
}

/* diagnosis: FLASH_HEARS=1 -> from which frame on the program would notice the player, and by what (Flash_hears; the 3DS makes
   the frames between ahead of the screen: platform/3ds/framelead.h) */
static void print_hears(uint32_t frame)
{
	static int on = -1;
	static const char *before = "";
	if (on < 0) {
		on = getenv("FLASH_HEARS") != NULL;
	}
	const char *now = on ? Flash_hears() : before;
	now = now == NULL ? "nothing" : now;
	if (strcmp(now, before) != 0) {
		fprintf(stderr, "hears from frame %u on: %s\n", frame, now);
		before = now;
	}
}

/* diagnosis: FLASH_DUMP_BITMAPS=960x960 -> the live bitmaps of that size at the end, as pictures in the out folder */
static const char *dumpFolder;
static int dumpW, dumpH;
static void dump_bitmap(void *object, void *arg)
{
	(void)arg;
	const BitmapData *bd = object;
	if (bd->width == dumpW && bd->height == dumpH) {
		char path[600];
		snprintf(path, sizeof path, "%s/bitmap_%u.png", dumpFolder, bd->serial);
		write_png(path, bd);
	}
}

/* FLASH_BITMAPS=1: the live bitmaps at the end, largest first */
static struct { int w, h; uint32_t serial, gen; bool lazy; } bitmapSizes[65536];
static int pickW, pickH;
static size_t pixelBytes, packedBytes, packedAsPixels, viewBytes;
static uint32_t packedCount, viewCount, unpackedShown;
void host_print_stack(FILE *out, int depth);
static void host_script_clock(int32_t ms)
{
	As3_fixedClockMs = ms;
}

static void print_stack(void)
{
	host_print_stack(stderr, 16);
}
static void view_made(const BitmapData *bd)
{
	static int shown;
	if (shown++ < 12) {
		fprintf(stderr, "PIXELS MADE: %dx%d (a view: %d, tint pending %d)\n", bd->width, bd->height, bd->viewPixels != NULL,
			bd->ctPending);
		host_print_stack(stderr, 14);
	}
}
static bool pick_bitmap(const void *object)
{
	const BitmapData *bd = object;
	return bd->width == pickW && bd->height == pickH && bd->pixels != NULL; /* one with pixels made */
}
/* FLASH_VRAM_KB=<n>: the 3DS's video memory modelled on the PC (diagnosis): a bitmap becomes an automatic GPU surface only
   while the surfaces of the bitmaps not freed yet take less than n KB, each as the 3DS's target_bytes (platform/3ds/gpu.c:
   a width of a power of two, 64 at least). A refusal asks for a collection, which the frame loop forces as main_3ds.c does
   (at most every 2 s, the wait doubling up to a minute when asked again right after one). What the console does when its
   video memory is full: Kingdom after a game over, 2026-12-10. The PC still draws every surface: only the choice is the
   console's. */
/* As on the 3DS, a surface holds its memory until the bitmap gives it back (Gpu_releaseTexture: its finalizer, a dispose,
   a return to the CPU): a dead bitmap not swept yet still holds it. The owners are kept hidden (AS3_HIDE), so that this
   table keeps none alive. */
static uint64_t vramBudget, vramUsed;
static uint32_t vramRefused;
#define VRAM_OWNERS 256
static struct { uintptr_t owner; uint64_t bytes; } vramOwners[VRAM_OWNERS];
static uint64_t vram_bytes(int w, int h)
{
	uint64_t tw = 64;
	while (tw < (uint64_t)w) {
		tw <<= 1;
	}
	return tw * (uint64_t)h * 4;
}
static void count_surface(void *object, void *arg)
{
	(void)arg;
	const BitmapData *bd = object;
	if (!bd->gpuSurface) {
		return;
	}
	int open = -1;
	for (int i = 0; i < VRAM_OWNERS; i++) {
		if (vramOwners[i].owner == AS3_HIDE(bd)) {
			return;
		}
		if (vramOwners[i].owner == 0 && open < 0) {
			open = i;
		}
	}
	if (open >= 0) {
		vramOwners[open].owner = AS3_HIDE(bd);
		vramOwners[open].bytes = vram_bytes(bd->width, bd->height);
	}
}
static void vram_count(void)
{
	as3_gc_each(&BitmapData_class, count_surface, NULL); /* the surfaces made since the last count */
	vramUsed = 0;
	for (int i = 0; i < VRAM_OWNERS; i++) {
		vramUsed += vramOwners[i].owner != 0 ? vramOwners[i].bytes : 0;
	}
}
static void host_release_texture(BitmapData *bd)
{
	for (int i = 0; i < VRAM_OWNERS; i++) {
		if (vramOwners[i].owner == AS3_HIDE(bd)) {
			vramOwners[i].owner = 0;
		}
	}
}
static uint32_t vramFullFrom, vramFullTo; /* FLASH_VRAM_FULL=<from>-<to>: no room in those frames (a collection that came late) */
static bool host_surface_room(int w, int h, bool opaque)
{
	(void)opaque; /* (counted with four bytes a pixel: a little less room than the console has) */
	vram_count();
	bool full = Flash_commandFrame >= vramFullFrom && Flash_commandFrame <= vramFullTo && vramFullTo != 0;
	if (full || vramUsed + vram_bytes(w, h) > vramBudget) {
		vramRefused++;
		Gpu_wantCollect = true;
		return false;
	}
	return true;
}

static uint32_t bitmapCount;
static void note_bitmap(void *object, void *arg)
{
	(void)arg;
	const BitmapData *bd = object;
	if (bitmapCount < 65536) {
		bitmapSizes[bitmapCount].w = bd->width, bitmapSizes[bitmapCount].h = bd->height;
		bitmapSizes[bitmapCount].serial = bd->serial;
		bitmapSizes[bitmapCount].gen = bd->gen;
		bitmapSizes[bitmapCount].lazy = bd->pixels == NULL;
		bitmapCount++;
	}
	size_t px = (size_t)bd->width * (size_t)bd->height;
	if (bd->pixels != NULL) {
		pixelBytes += px * 4;
		if (px >= 16384 && unpackedShown < 25) { /* the large ones with pixels: why they are not packed */
			unpackedShown++;
			fprintf(stderr, "  with pixels: %4d x %4d  %s%s%s%s%s%s idle %u gen %u\n", bd->width, bd->height,
				bd->pixelsShared ? "views-of-it " : "", bd->pack.never ? "over-256-colours " : "", bd->gpuSurface ? "gpu-surface " : "",
				bd->gpuView ? "camera " : "", bd->pack.slot == 0 ? "not-listed " : "", bd->pack.again ? "unpacked-again " : "",
				(unsigned)bd->pack.idle, (unsigned)bd->gen);
		}
	} else if (bd->packed != NULL) {
		packedCount++, packedAsPixels += px * 4, packedBytes += Packed_bytes(bd->packed, bd->width, bd->height);
	} else if (bd->viewPixels != NULL) {
		viewCount++, viewBytes += px * 4;
	}
}
static int by_pixels(const void *a, const void *b)
{
	const int64_t x = (int64_t)((const int *)a)[0] * ((const int *)a)[1], y = (int64_t)((const int *)b)[0] * ((const int *)b)[1];
	return x < y ? 1 : x > y ? -1 : 0;
}

static void save_wake(void)
{
}

/* --songs <list>: each line "class method module output.wav". The game's own player computes the module and what it
   then plays is written as a WAV. The game runs meanwhile (its timers drive the player), but another module than the
   one of the line counts as ready: the first sound made is this one's */
static Any songPlayer;
static bool songWanted, songMade;
static const char *songOut;

static bool skip_song(uint32_t crc)
{
	(void)crc;
	if (songWanted) { /* asked by the call below, before anything else can */
		songWanted = false;
		return false;
	}
	return true;
}

static void put32(FILE *f, uint32_t v)
{
	fputc((int)(v & 255), f), fputc((int)(v >> 8 & 255), f), fputc((int)(v >> 16 & 255), f), fputc((int)(v >> 24), f);
}

static void song_made(void (*read)(void *from, uint32_t first, int16_t *out, uint32_t samples), void *from, uint32_t samples, int channels,
	uint32_t rate)
{
	FILE *f = songOut != NULL && !songMade ? fopen(songOut, "wb") : NULL;
	if (f == NULL) {
		return;
	}
	const uint32_t step = (uint32_t)channels * 2, bytes = samples * step;
	fwrite("RIFF", 1, 4, f), put32(f, 36 + bytes), fwrite("WAVEfmt ", 1, 8, f), put32(f, 16);
	put32(f, 1u | (uint32_t)channels << 16), put32(f, rate), put32(f, rate * step), put32(f, step | 16u << 16);
	fwrite("data", 1, 4, f), put32(f, bytes);
	static int16_t part[2 * 2048];
	for (uint32_t i = 0, n; i < samples; i += n) {
		n = samples - i < 2048 ? samples - i : 2048;
		read(from, i, part, n);
		fwrite(part, step, n, f);
	}
	songMade = fclose(f) == 0;
}

static int make_songs(const char *list)
{
	enum { LONGEST = 20000 }; /* frames */
	FILE *f = fopen(list, "r");
	if (f == NULL) {
		fprintf(stderr, "cannot open %s\n", list);
		return 2;
	}
	SoundBackend_skipSong = skip_song;
	HostMedia_made = song_made;
	int failed = 0;
	double clockMs = 0;
	char line[2048], *part[4];
	while (fgets(line, sizeof line, f) != NULL) {
		int parts = 0;
		for (char *p = strtok(line, "\t\r\n"); p != NULL && parts < 4; p = strtok(NULL, "\t\r\n"))
			part[parts++] = p;
		if (parts < 4) {
			continue;
		}
		const As3Class *player = as3_class_named(part[0]);
		FILE *in = fopen(part[2], "rb");
		songMade = false, songOut = part[3];
		if (player != NULL && in != NULL) {
			As3Bytes *b = As3Bytes_new();
			for (int c; (c = fgetc(in)) != EOF;)
				As3Bytes_writeByte(b, c);
			b->position = 0;
			songPlayer = any_obj(b); /* both kept alive: a static is a root */
			Any made = as3_newv(player, 0, NULL);
			songWanted = true;
			Any bytes = songPlayer;
			songPlayer = made;
			dyn_callv(made, part[1], 1, &bytes);
			songWanted = false;
			for (int frame = 0; frame < LONGEST && !songMade; frame++) {
				As3_fixedClockMs = (int32_t)clockMs;
				clockMs += 1000.0 / Flash_frameRate();
				Flash_input(0, false, 0, 0);
				Flash_frame();
				as3_gc_safe_point();
			}
		}
		if (in != NULL) {
			fclose(in);
		}
		if (!songMade) {
			failed++;
			fprintf(stderr, "no song from %s\n", part[2]);
		}
	}
	fclose(f);
	return failed > 0 ? 1 : 0;
}

static void say_picture(const char *line)
{
	fprintf(stderr, "%s\n", line);
}

/* diagnosis: FLASH_WATCH=Course.Char.Water,Course.Char._y -> a line with the values of an AS2 movie's variables whenever the first
   one changes, and at every 60th frame */
static void watch_row(const char *names, uint32_t frame)
{
	static char last[64];
	char list[256], row[512] = "";
	snprintf(list, sizeof list, "%s", names);
	bool say = frame % 60 == 0, first = true;
	for (char *name = list, *next; name != NULL && *name != 0; name = next) {
		next = strchr(name, ',');
		if (next != NULL) {
			*next++ = 0;
		}
		Any v = ANY_UNDEF;
		bool there = true, root = true;
		for (char *part = name, *dot; there && part != NULL; part = dot) {
			dot = strchr(part, '.');
			if (dot != NULL) {
				*dot++ = 0;
			}
			there = root ? PortHooks_movieVar(part, &v) : PortHooks_movieMember(v, part, &v);
			root = false;
		}
		const char *text = !there ? "-" : any_to_str(v);
		if (first && strcmp(text, last) != 0) {
			say = true;
			snprintf(last, sizeof last, "%s", text);
		}
		first = false;
		size_t used = strlen(row);
		snprintf(row + used, sizeof row - used, " %s", text);
	}
	if (say) {
		fprintf(stderr, "watch %lu:%s\n", (unsigned long)frame, row);
	}
}

int main(int argc, char **argv)
{
	volatile char stackBase = 0;
	as3_gc_set_stack_base((const char *)&stackBase + 256);
	as3_gc_now_us = host_now_us;
	/* flash.h: a translated game reaches pixels only through the engine. FLASH_NO_LAZY=1: every bitmap gets
	   its pixels at once (to compare pictures) */
	As3_traceOn = getenv("AS3_TRACE") != NULL; /* AS3_TRACE=1: the program's trace() lines */
	Gpu_maskLayers = getenv("FLASH_MASKS") != NULL; /* what is masked is put together on the GPU, as on the 3DS (flash/gpu.h) */
	Gpu_surfaceFilters = getenv("FLASH_FILTER_GPU") != NULL; /* GPU filter prototype in the reference player (flash/gpu.h) */
	BitmapData_lazyPixels = getenv("FLASH_NO_LAZY") == NULL;
	BitmapData_packing = BitmapData_lazyPixels && getenv("FLASH_NO_PACK") == NULL; /* flash.h: packed pixels */
	BitmapData_sheets = getenv("FLASH_SHEETS") != NULL; /* flash/bitmap_sheet.h: as when memory has run out, from the start */
	/* as3.h: the collection spread over the frames (every store goes through the write barrier in translated
	   code). FLASH_GC_FULL=1: in one piece. AS3_GC_VERIFY=1: each one checked against a full marking (a missing
	   barrier stops the program, named). AS3_GC_STRESS=N: a marking step at every N-th allocation as well */
	as3_gc_incremental = getenv("FLASH_GC_FULL") == NULL;
	as3_gc_verify = getenv("AS3_GC_VERIFY") != NULL;
	if (getenv("AS3_GC_STRESS")) {
		as3_gc_stress = (uint32_t)atoi(getenv("AS3_GC_STRESS"));
	}
	/* the nursery (as3gc.c): young blocks freed by minor collections between frames. FLASH_NO_NURSERY=1: off;
	   AS3_GC_NURSERY_KB=<n>: a minor collection after n KB of young blocks; AS3_GC_VERIFY=1 checks each one */
	as3_gc_nursery = getenv("FLASH_NO_NURSERY") == NULL;
	if (getenv("AS3_GC_NURSERY_KB")) {
		as3_gc_nurseryBytes = (size_t)atoi(getenv("AS3_GC_NURSERY_KB")) << 10;
	}
	host_gc_roots();
	host_crash_handler();
	if (getenv("FLASH_VRAM_KB")) { /* diagnosis: the 3DS's video memory limit for surfaces (host_surface_room) */
		vramBudget = (uint64_t)atol(getenv("FLASH_VRAM_KB")) << 10;
		Gpu_surfaceRoom = host_surface_room;
		Gpu_releaseTexture = host_release_texture;
		if (getenv("FLASH_VRAM_FULL")) {
			unsigned from = 0, to = 0;
			if (sscanf(getenv("FLASH_VRAM_FULL"), "%u-%u", &from, &to) == 2) {
				vramFullFrom = from, vramFullTo = to;
			}
		}
	}
	/* the program's own settings (translated/game/flash_game.c); the options below override them */
	uint32_t frames = 600, pngEvery = 0, color = Flash_game.color;
	int w = Flash_game.width, h = Flash_game.height;
	Number fps = Flash_game.frameRate;
	const char *script = NULL, *songs = NULL, *out = "out", *doc = Flash_game.document;
	int treeAt = -1;
	bool profile = false, cpu = false;
	int profileFrom = -1;
	int slowMs = 0; /* --slow-ms N: print each frame that took N ms or more on this PC (a hitch: then --profile-from) */
	Number screenHz = 0; /* --screen-hz: the most game frames a second, as a console's screen (0: no limit) */
	for (int i = 1; i + 1 < argc; i += 2) {
		if (!strcmp(argv[i], "--frames")) { frames = (uint32_t)atoi(argv[i + 1]); }
		else if (!strcmp(argv[i], "--script")) { script = argv[i + 1]; }
		else if (!strcmp(argv[i], "--png-every")) { pngEvery = (uint32_t)atoi(argv[i + 1]); }
		else if (!strcmp(argv[i], "--songs")) { songs = argv[i + 1]; }
		else if (!strcmp(argv[i], "--out")) { out = argv[i + 1]; }
		else if (!strcmp(argv[i], "--assets")) { Embed_root = argv[i + 1]; }
		else if (!strcmp(argv[i], "--document")) { doc = argv[i + 1]; }
		else if (!strcmp(argv[i], "--stage")) { sscanf(argv[i + 1], "%dx%d", &w, &h); }
		else if (!strcmp(argv[i], "--color")) { color = (uint32_t)strtoul(argv[i + 1], NULL, 16); }
		else if (!strcmp(argv[i], "--fps")) { fps = atof(argv[i + 1]); }
		else if (!strcmp(argv[i], "--screen-hz")) { screenHz = atof(argv[i + 1]); }
		else if (!strcmp(argv[i], "--tree")) { treeAt = atoi(argv[i + 1]); } /* print the display list at that frame */
		else if (!strcmp(argv[i], "--cpu")) { cpu = atoi(argv[i + 1]) != 0; } /* 1: the old CPU drawing, not the GPU path */
		else if (!strcmp(argv[i], "--profile")) { profile = atoi(argv[i + 1]) != 0; } /* where the time goes (platform/host/sampler.c) */
		else if (!strcmp(argv[i], "--slow-ms")) { slowMs = atoi(argv[i + 1]); }
		else if (!strcmp(argv[i], "--profile-from")) { profileFrom = atoi(argv[i + 1]); } /* the profile of frame N on only (a hitch: --frames N+1) */
		else if (!strcmp(argv[i], "--stereo")) { /* the right eye too (frame_N_right.png), this largest shift */
			Stereo_maxShift = atoi(argv[i + 1]);
			Port_stereo = Stereo_maxShift > 0;
		}
		else if (!strcmp(argv[i], "--gc-stress")) { as3_gc_stress = (uint32_t)atoi(argv[i + 1]); } /* collect every N allocations */
		else { fprintf(stderr, "unknown option %s\n", argv[i]); }
	}
	if (doc == NULL) {
		fprintf(stderr, "--document <class> is needed\n");
		return 2;
	}
	mkdir(out, 0755);
	As3_dataRoot = out; /* SharedObject files */
	if (script != NULL && Script_load(script) < 0) {
		/* a test without its input passed on the pictures of an idle game (audit DER-04, 2026-11-25) */
		fprintf(stderr, "cannot open script %s\n", script);
		return 2;
	}
	static char fontRoot[512];
	snprintf(fontRoot, sizeof fontRoot, "%s/fonts", Embed_root);
	TextField_fontRoot = fontRoot;
	Foresee_record(getenv("FLASH_FILES_LOG")); /* tools/port.py check: assets/foresee.txt is made of it */
	Script_doHook = Flash_command; /* the script's `do` lines (tests that drive the game by AS3 names) */
	Script_clockHook = host_script_clock;
	As3_fixedClockMs = 0;
	/* the GPU path, as on the 3DS, with the recorded commands played on the CPU: the pictures show
	   what the console draws (--cpu 1: the stage drawn pixel by pixel, the path before the GPU one) */
	Flash_gpu = Flash_gpuReference = !cpu;
	/* FLASH_NO_REFERENCE=1: no reference picture of the GPU's frame (no pictures either). Its player makes a
	   bitmap for every image it draws: -DAS3_ALLOC_STATS then shows what the game itself allocates, as on
	   the 3DS (Snailiad: 2.4 MB a frame with it, 73 KB without) */
	as3_gc_stackHook = print_stack; /* AS3_BIG_ALLOC=<bytes>: where the large allocations come from */
	if (getenv("FLASH_VIEW_TRACE")) {
		BitmapData_viewHook = view_made; /* diagnosis: where views get pixels (flash.h) */
	}
	if (getenv("FLASH_NO_REFERENCE")) {
		Flash_gpuReference = false;
	}
	/* the same random numbers as the 3DS program under a test script (main_3ds.c): PC and Azahar
	   pictures of one script can be compared (tools/pictures/compare_pictures.py azahar) */
	Math_random_seed(Script_random >= 0 ? (uint32_t)Script_random : 1u); /* a recorded play: its own seed (script.h) */
	/* FLASH_MEMORY=<bytes>: what System.totalMemory says. A collector run more often leaves another number, and Away3D's demos write
	   it on the screen: port.py check took it for a fault (2026-12-25) */
	const char *memory = getenv("FLASH_MEMORY");
	if (memory != NULL && memory[0] != 0) {
		As3_memoryShown = atof(memory);
	}
	/* FLASH_CLOCK=<seconds since 1970>: the wall clock at the start, so two runs show the same time of day (port.py check: a
	   demo with an alarm clock differed when a minute ended between its two runs, 2026-12-22) */
	const char *wall = getenv("FLASH_CLOCK");
	if (Script_date < 0 && wall != NULL && wall[0] != 0) {
		Script_date = (int64_t)atoll(wall) * 1000;
	}
	As3_dateStart = Script_date;
	Script_stateFn = Flash_stateHash;
	if (getenv("FLASH_AVM1_PROF")) {
		Flash_avm1Prof(true);
	}
	if (!Flash_init(doc, w, h, color, fps)) {
		fprintf(stderr, "could not start %s\n", doc);
		return 1;
	}
	if (songs != NULL) {
		return make_songs(songs);
	}
	char path[600];
	snprintf(path, sizeof path, "%s/trace.csv", out);
	FILE *trace = fopen(path, "w");
	if (trace) {
		fprintf(trace, "frame,ms,state,score\n");
	}
	ScriptState input = {0};
	if (profile) {
		host_profile_start();
	}
	As3_fixedClockMs = 0; /* getTimer(): one frame (1000 / fps ms) per frame, as on a console that keeps up */
	double clockMs = 0;
	uint64_t cmdSum = 0;
	int cmdMax = 0;
	NativeFile_wake = save_wake;
#ifdef PORT_FRAME_TRACE
	Ft_capture(Script_traceBuild ? host_now_us : NULL, Script_traceFirst, Script_traceLast);
	Ft_main.recovery = Script_recovery;
	if (Script_peak) {
		Ft_peak();
	}
#endif
	for (uint32_t frame = 0; frame < frames; frame++) {
#ifdef PORT_FRAME_TRACE
		Ft_frame(frame, frame);
#endif
		if (!profile && profileFrom >= 0 && frame == (uint32_t)profileFrom) {
			host_profile_start();
			profile = true;
		}
		NativeFile_settle(); /* what the last frame saved (the 3DS: a thread) */
		As3_fixedClockMs = (int32_t)clockMs; /* each frame 1000 / stage.frameRate ms (it may change) */
		Number rate = Flash_frameRate();
		if (screenHz > 0 && rate > screenHz) {
			rate = screenHz; /* the 3DS: one game frame a screen frame at most (main_3ds.c) */
		}
		clockMs += 1000.0 / rate;
		(void)as3_waitedTake();
		Flash_commandFrame = frame;
		Script_apply(frame, &input);
		if (!Host_moviePlay(frame, &input, out)) { /* FLASH_PLAY: a play written with the names of an AS1/2 movie's clips */
			break;
		}
		if (input.clockSet) {
			As3_fixedClockMs = input.clockMs; /* a recorded play: the clock the person had (script.h) */
		}
		if (input.away) {
			input.away = false;
			As3_dateStart = Script_date - As3_fixedClockMs;
			Flash_keepSaves(); /* (main_3ds.c apt_hook) */
			Flash_active(false);
			Flash_active(true);
		}
		Flash_circle(input.circleX, input.circleY);
		print_hears(frame);
		Flash_input(input.buttons, input.touching, input.touchX, input.touchY);
		uint64_t frameUs = host_now_us();
		FT_START(ftStage, FT_FRAME, 0, 0, 0, 0);
		Flash_frame();
		FT_STOP(ftStage, FT_OK, 0);
		clockMs += as3_waitedTake(); /* (a loop of the program waited: main_3ds.c) */
		frameUs = host_now_us() - frameUs;
		if (slowMs > 0 && frameUs >= (uint64_t)slowMs * 1000u) {
			printf("slow frame %u: %.1f ms\n", frame, frameUs / 1000.0);
			fflush(stdout); /* in order with what the engine writes to stderr */
		}
		cmdSum += (uint64_t)Gpu_list.count;
		if (Gpu_list.count > cmdMax) {
			cmdMax = Gpu_list.count;
		}
		if ((int)frame == treeAt) {
			Flash_dumpTree();
		}
		{
			/* FLASH_GPU_DUMP=<frame>: that frame's GPU commands on stderr (diagnosis: what was drawn, where) */
			static int dumpAt = -2;
			if (dumpAt == -2) {
				dumpAt = getenv("FLASH_GPU_DUMP") ? atoi(getenv("FLASH_GPU_DUMP")) : -1;
			}
			if ((int)frame == dumpAt) {
				for (int i = 0; i < Gpu_list.count; i++) {
					const GpuCmd *c = &Gpu_list.cmds[i];
					fprintf(stderr, "GPU %d: op %d blend %d target %p view %p src %p %dx%d src (%.1f %.1f %.1f %.1f) m (%.2f %.2f %.2f %.2f %.1f %.1f) fill %08x (%.1f %.1f %.1f %.1f) smooth %d tint %.2f,%.2f,%.2f,%.2f dx %d\n",
						i, c->op, c->blend, (void *)c->target, (void *)c->view, (void *)c->src, c->src ? c->src->width : 0,
						c->src ? c->src->height : 0, c->sx, c->sy, c->sw, c->sh, c->a, c->b, c->c, c->d, c->tx, c->ty,
						(unsigned)c->color, c->fx, c->fy, c->fw, c->fh, c->smooth, c->tint[0], c->tint[1], c->tint[2], c->tint[3], c->dx);
				}
			}
		}
		if (vramBudget != 0) { /* FLASH_VRAM_KB: the collection the 3DS forces when surfaces found no room (main_3ds.c) */
			static uint32_t lastForced, forcedGap = 120;
			if (Gpu_wantCollect && frame - lastForced > forcedGap) {
				if (lastForced != 0 && frame - lastForced < 2 * forcedGap) {
					forcedGap = forcedGap * 2 < 3600 ? forcedGap * 2 : 3600;
				} else {
					forcedGap = 120;
				}
				lastForced = frame;
				as3_gc_request();
				Gpu_wantCollect = false;
			}
			if (frame % 60 == 59) {
				vram_count();
				fprintf(stderr, "vram frame %u: surfaces %u KB of %u, refused %u times, collections %u\n", (unsigned)frame,
					(unsigned)(vramUsed >> 10), (unsigned)(vramBudget >> 10), (unsigned)vramRefused, (unsigned)as3_gc_runs);
				vramRefused = 0;
			}
		}
		FT_START(ftSafe, FT_SAFE, 0, 0, 0, 0);
		FT_START(ftGc, FT_COLLECT, 0, 0, 0, 0);
		as3_gc_safe_point();
		FT_STOP(ftGc, FT_OK, 0);
		BitmapData_packIdle(); /* flash.h: idle pixel art kept with a palette */
		FT_STOP(ftSafe, FT_OK, 0);
		FT_START(ftAhead, FT_READAHEAD, 0, 0, 0, 0);
		Embed_readAhead(); /* flash.h: a file the game will likely need (the 3DS: in a frame with time to spare) */
		FT_STOP(ftAhead, FT_OK, 0);
		{
			/* FLASH_GC_LOG=1: a line per collection (live memory over the run, as the 3DS runtime.log has) */
			static int gcLog = -1;
			static uint32_t lastRuns;
			if (gcLog < 0) {
				gcLog = getenv("FLASH_GC_LOG") != NULL;
				as3_gc_tell = gcLog;
			}
			if (gcLog && as3_gc_runs != lastRuns) {
				lastRuns = as3_gc_runs;
				char mem[400];
				as3_gc_memory_text(mem, sizeof mem);
				fprintf(stderr, "collection %lu at frame %lu: %lu KB live%s%s\n   begun after %lu KB, marked over %lu frames, %lu KB made meanwhile\n   %s\n", (unsigned long)as3_gc_runs, (unsigned long)frame,
					(unsigned long)as3_gc_lastLiveKB, as3_gc_cause[0] ? "; at once: " : "", as3_gc_cause, (unsigned long)as3_gc_lastBeginKB,
					(unsigned long)as3_gc_lastMarkFrames, (unsigned long)as3_gc_lastFloatKB, mem);
			}
		}
		if (getenv("FLASH_WATCH") != NULL) {
			watch_row(getenv("FLASH_WATCH"), frame);
		}
		if (trace) {
			trace_row(trace, frame);
		}
		bool shot = (pngEvery && frame % pngEvery == 0) || frame + 1 == frames;
		static BitmapData *rightEye; /* kept while the scene stays the same, as on the 3DS (Gpu_sceneAgain) */
		if (Port_stereo && Stereo_wanted && (!Gpu_sceneAgain(&Gpu_list, Flash_bottomView()) || rightEye == NULL)) {
			rightEye = Flash_renderRight();
		}
		if (shot) {
			snprintf(path, sizeof path, "%s/frame_%05u_top.png", out, frame);
			write_png(path, Flash_render());
			snprintf(path, sizeof path, "%s/frame_%05u_stage.png", out, frame);
			write_png(path, Flash_stagePicture());
			BitmapData *right = Port_stereo && Stereo_wanted ? rightEye : NULL;
			if (right != NULL) {
				snprintf(path, sizeof path, "%s/frame_%05u_right.png", out, frame);
				write_png(path, right);
			}
			if (Flash_bottom() != NULL) { /* the game's own lower screen (port_hooks.h) */
				snprintf(path, sizeof path, "%s/frame_%05u_bottom.png", out, frame);
				write_png(path, Flash_bottom());
			}
		}
	}
	if (trace) {
		fclose(trace);
	}
	if (getenv("FLASH_GC_BENCH")) {
		/* FLASH_GC_BENCH=N: N collections of the memory the game has at the end, timed, and where their time
		   goes (the profile starts here; without --profile, so that the run before is not in it) */
		int n = atoi(getenv("FLASH_GC_BENCH"));
		if (!profile) {
			host_profile_start();
		}
		clock_t c0 = clock();
		for (int i = 0; i < n; i++)
			as3_gc_collect();
		double ms = (double)(clock() - c0) * 1000.0 / CLOCKS_PER_SEC / (n > 0 ? n : 1);
		printf("collection: %.1f ms each, %u blocks, %u KB live\n", ms, as3_gc_lastBlocks, as3_gc_lastLiveKB);
		profile = true;
	}
	if (profile) {
		host_profile_report(stdout);
	}
	if (getenv("FLASH_AVM1_PROF")) {
		Flash_avm1ProfReport(stderr);
	}
	if (getenv("FLASH_REFERRERS")) { /* diagnosis: FLASH_REFERRERS=FlxSprite -> what keeps them alive */
		const As3Class *k = as3_class_named(getenv("FLASH_REFERRERS"));
		if (k != NULL) {
			as3_gc_root_path(k, stderr);
			as3_gc_referrers(k, stderr);
		}
	}
	if (getenv("FLASH_BITMAP_PATH")) { /* diagnosis: FLASH_BITMAP_PATH=393x12 -> what keeps a bitmap that size alive */
		if (sscanf(getenv("FLASH_BITMAP_PATH"), "%dx%d", &pickW, &pickH) == 2) {
			as3_gc_rootPathPick = pick_bitmap;
			as3_gc_root_path(&BitmapData_class, stderr);
			as3_gc_rootPathPick = NULL;
		}
	}
	if (getenv("FLASH_CENSUS")) { /* diagnosis: what the live heap is made of */
		as3_gc_collect(); /* the live blocks only: without it the garbage since the last collection was counted
		                     too, and two runs differed by when their last collection happened to be */
		as3_gc_census(stderr);
		Bitmap_report(say_picture);
	}
	if (getenv("FLASH_ROOT_OF_DATA")) { /* diagnosis: FLASH_ROOT_OF_DATA=4096 -> what keeps a string that big alive */
		as3_gc_rootPathSize = (size_t)atol(getenv("FLASH_ROOT_OF_DATA"));
		as3_gc_root_path(NULL, stderr);
	}
	if (getenv("FLASH_ROOT_OF_ITEMS")) { /* diagnosis: FLASH_ROOT_OF_ITEMS=1024 -> what keeps an Array's items that big alive */
		as3_gc_rootPathSize = (size_t)atol(getenv("FLASH_ROOT_OF_ITEMS"));
		as3_gc_rootPathItems = true;
		as3_gc_root_path(NULL, stderr);
		as3_gc_rootPathItems = false;
	}
	dumpFolder = out;
	if (getenv("FLASH_DUMP_BITMAPS") && sscanf(getenv("FLASH_DUMP_BITMAPS"), "%dx%d", &dumpW, &dumpH) == 2) {
		as3_gc_each(&BitmapData_class, dump_bitmap, NULL);
	}
	if (getenv("FLASH_BITMAPS")) { /* diagnosis: the live bitmaps by size (what fills the memory) */
		as3_gc_collect(); /* only the live ones: without it the garbage since the last collection was counted too */
		bitmapCount = 0;
		as3_gc_each(&BitmapData_class, note_bitmap, NULL);
		qsort(bitmapSizes, bitmapCount, sizeof *bitmapSizes, by_pixels);
		uint64_t total = 0, lazy = 0;
		for (uint32_t i = 0; i < bitmapCount; i++) {
			total += (uint64_t)bitmapSizes[i].w * bitmapSizes[i].h * 4;
			if (bitmapSizes[i].lazy) { /* never used: no pixels made (flash.h BITMAP_PIXELS) */
				lazy += (uint64_t)bitmapSizes[i].w * bitmapSizes[i].h * 4;
			}
		}
		fprintf(stderr, "never used, so no pixels made: %llu KB\n", (unsigned long long)(lazy / 1024));
		fprintf(stderr, "pixels: %lu KB made; %u packed bitmaps, %lu KB as pixels, %lu KB packed; %u views (%lu KB not made)\n",
			(unsigned long)(pixelBytes / 1024), packedCount, (unsigned long)(packedAsPixels / 1024), (unsigned long)(packedBytes / 1024),
			viewCount, (unsigned long)(viewBytes / 1024));
		fprintf(stderr, "live bitmaps: %u, %llu KB of pixels (the unused ones counted); the largest:\n", bitmapCount, (unsigned long long)(total / 1024));
		for (uint32_t i = 0; i < bitmapCount && i < 60; i++)
			fprintf(stderr, "  %4d x %4d  %6lu KB  serial %u  writes %u%s\n", bitmapSizes[i].w, bitmapSizes[i].h,
				(unsigned long)((uint64_t)bitmapSizes[i].w * bitmapSizes[i].h * 4 / 1024), bitmapSizes[i].serial, bitmapSizes[i].gen,
				bitmapSizes[i].lazy ? "  (unused)" : "");
		/* the same size many times over (one bitmap per object): the sizes that hold 256 KB or more together */
		fprintf(stderr, "live bitmaps by size, 256 KB or more together:\n");
		for (uint32_t i = 0, j; i < bitmapCount; i = j) {
			for (j = i; j < bitmapCount && bitmapSizes[j].w == bitmapSizes[i].w && bitmapSizes[j].h == bitmapSizes[i].h; j++)
				;
			uint64_t sum = (uint64_t)(j - i) * bitmapSizes[i].w * bitmapSizes[i].h * 4;
			if (j - i > 1 && sum >= 256 * 1024) {
				fprintf(stderr, "  %5u x %4d x %4d  %6lu KB  first serial %u\n", j - i, bitmapSizes[i].w, bitmapSizes[i].h,
					(unsigned long)(sum / 1024), bitmapSizes[i].serial);
			}
		}
	}
	as3_alloc_report(NULL); /* -DAS3_ALLOC_STATS builds: the source lines that allocated most (stderr) */
	printf("ran %u frames; collector: %u runs, last %u ms, %u KB live, %u KB freed\n", frames, as3_gc_runs, as3_gc_lastMs,
		as3_gc_lastLiveKB, as3_gc_lastFreedKB);
	printf("nursery: %u minor collections, the last kept %u KB, freed %u KB\n", as3_gc_minors, as3_gc_lastMinorKeptKB,
		as3_gc_lastMinorFreedKB);
	Flash_keepSaves();
	NativeFile_settle();
	/* the GPU commands a frame (what the 3DS records and plays; 0 with --cpu 1) */
	printf("gpu commands a frame: avg %.0f, max %d\n", frames ? (double)cmdSum / frames : 0.0, cmdMax);
	printf("gpu triangles: recorded %u; refused %u %u %u %u %u %u %u %u (not recordable, platform, numbers, flat, beyond bitmap, other fill, bitmap not taken, bitmap other count)\n",
		Gpu_trianglesMade, Gpu_trianglesRefused[0], Gpu_trianglesRefused[1], Gpu_trianglesRefused[2], Gpu_trianglesRefused[3],
		Gpu_trianglesRefused[4], Gpu_trianglesRefused[5], Gpu_trianglesRefused[6], Gpu_trianglesRefused[7]);
	if (Gpu_shapesLeft[0] + Gpu_shapesLeft[1] + Gpu_shapesLeft[2] + Gpu_shapesLeft[3] > 0) {
		printf("SHAPES PAINTED BY THE CPU: a translucent line %u, too many corners or triangles %u, a picture the GPU cannot draw from %u, other %u\n",
			Gpu_shapesLeft[POLY_LINE], Gpu_shapesLeft[POLY_MANY], Gpu_shapesLeft[POLY_PICTURE], Gpu_shapesLeft[POLY_OTHER]);
	}
	if (Script_checks > 0) { /* tools/plays.py reads this */
		if (Script_differs > 0) {
			printf("replay: DIFFERENT from frame %u on (%u of %u checks)\n", Script_differsAt, Script_differs, Script_checks);
		} else {
			printf("replay: the same (%u checks)\n", Script_checks);
		}
	}
	{
		/* platform/host/media.c: how many sounds were started (none: are its sounds packed?) */
		printf("sounds played: %d\n", HostMedia_plays(""));
	}
#ifdef PORT_FRAME_TRACE
	if (Script_traceBuild) {
		char capture[1024];
		int n = snprintf(capture, sizeof capture, "%s/frame_trace.bin", out);
		if (n < 0 || n >= (int)sizeof capture || !Ft_export(&Ft_main.ring, 0, capture, FT_HOST, Script_traceBuild, Script_traceInput, 0, 0, 0)) {
			fprintf(stderr, "frame trace export failed\n");
			return 1;
		}
	}
#endif
	as3_warn_report(stderr); /* the missing APIs and untranslated places met, most seen first */
	return 0;
}
