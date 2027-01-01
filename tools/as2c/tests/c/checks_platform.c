/* @ checks: platform/common and platform/3ds pieces that run on the PC. Each is `run_tests.py @name`; its return value is the program's exit code. */

#include "platform/common/framepace.h"

/* End-to-end gaps between new Flash frames, including the last stall of
   a busy window and the first frame after a window has been flushed. */
static int check_frame_pace(int argc, char **argv)
{
	(void)argc, (void)argv;
	/* Ordinary 34-50 ms frames can use up the log quota before a cut. */
	if (FramePace_detail(33, 0) || !FramePace_detail(34, 19) ||
		FramePace_detail(50, 20) || !FramePace_detail(100, 20) ||
		!FramePace_detail(253, 59)) {
		return 3;
	}
	FramePace p = {0};
	uint64_t now = 1000;
	for (unsigned i = 0; i < 60; i++) {
		now += i == 59 ? 345 : 40;
		FramePace_add(&p, now, false);
	}
	if (p.count != 60 || p.ms[0] != 0 || p.ms[20] != 40 || p.ms[59] != 345) {
		return 1;
	}
	p.count = 0;
	FramePace_add(&p, now + 170, false);
	FramePace_add(&p, now + 2170, true);
	FramePace_add(&p, now + 2210, false);
	FramePace_add(&p, 4, false);
	FramePace_add(&p, 45, false);
	if (p.count != 5 || p.ms[0] != 170 || p.ms[1] != 0 || p.ms[2] != 40 || p.ms[3] != 0 || p.ms[4] != 41) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @pen */
static int check_pen(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const struct { const char *name, *touch; bool release; const char *want; } t[] = {
		{"a touch", "-1123--", false, ".0o1D1D2D3.3.3"},
		{"one frame long", "-4---", false, ".0o4D4.4.4"},
		{"two touches", "1-22-", false, "o1D1.1o2D2"},
		{"on release", "-1123--", true, ".0o1o1o2o3D3.3"},
		{"on release, one frame", "5---", true, "o5D5.5.5"},
		{"on release, again at once", "1-22--", true, "o1D1.1o2D2.2"}};
	int bad = 0;
	for (int k = 0; k < (int)(sizeof t / sizeof t[0]); k++) {
		Pen pen = {0}; char got[64]; int n = 0;
		for (const char *c = t[k].touch; *c; c++) {
			bool down = Pen_step(&pen, *c != '-', *c - '0', 7, pen.phase == PEN_UP && t[k].release);
			got[n++] = down ? 'D' : pen.phase == PEN_OVER ? 'o' : '.';
			got[n++] = (char)('0' + (int)pen.x);
		}
		got[n] = 0;
		if (strcmp(got, t[k].want) != 0) { printf("%s: %s instead of %s\n", t[k].name, got, t[k].want); bad++; }
	}
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @mem_largest: platform/common/memprobe.h against a first-fit allocator of fixed holes (free memory in pieces) */
static size_t memHoles[4];
static int memHoleCount, memTries;
static char memBlock;
static void *mem_take(size_t bytes)
{
	memTries++;
	for (int i = 0; i < memHoleCount; i++) {
		if (memHoles[i] >= bytes) {
			return &memBlock;
		}
	}
	return NULL;
}
static void mem_give(void *block)
{
	(void)block;
}
static int check_mem_largest(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const struct { const char *name; size_t holes[4]; int count; size_t upTo, grain, low, high; } t[] = {
		{"holes, exact", {300, 1000, 50}, 3, 1350, 1, 1000, 1000},
		{"holes, 16 apart", {300, 1000, 50}, 3, 1350, 16, 985, 1000},
		{"one block, all of it", {4096}, 1, 4096, 1, 4096, 4096},
		{"nothing free", {0}, 0, 0, 1, 0, 0},
		{"none fits the total", {64, 64, 64}, 3, 192, 1, 64, 64}};
	int bad = 0;
	for (int k = 0; k < (int)(sizeof t / sizeof t[0]); k++) {
		memHoleCount = t[k].count;
		for (int i = 0; i < t[k].count; i++) {
			memHoles[i] = t[k].holes[i];
		}
		memTries = 0;
		size_t got = Mem_largest(mem_take, mem_give, t[k].upTo, t[k].grain);
		if (got < t[k].low || got > t[k].high || memTries > 16) {
			printf("%s: %lu (%d tries) instead of %lu..%lu\n", t[k].name, (unsigned long)got, memTries, (unsigned long)t[k].low,
				(unsigned long)t[k].high);
			bad++;
		}
	}
	if (bad) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @map_view */
static int check_map_view(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const double zooms[3] = {1, 2, 4};
	MapView v = {2}; int l = 0, t = 0, bad = 0;
#define AT(what, wantL, wantT) if (l != (wantL) || t != (wantT)) { printf("%s: %d, %d instead of %d, %d\n", what, l, t, wantL, wantT); bad++; }
#define STEP(hx, hy, on, px, py) MapView_step(&v, 80, 40, 100, 50, hx, hy, on, px, py, &l, &t)
	STEP(50, 25, false, 0, 0); AT("at the player", -60, -30)
	for (int i = 0; i < 60; i++) { STEP(2, 2, false, 0, 0); } AT("at the edge", 0, 0)
	for (int i = 0; i < 60; i++) { STEP(99, 49, false, 0, 0); } AT("at the other edge", -120, -60)
	STEP(99, 49, true, 10, 10); AT("touched", -120, -60)
	STEP(99, 49, true, 30, 15); AT("pulled", -100, -55)
	for (int i = 0; i < 60; i++) { STEP(99, 49, false, 0, 0); } AT("stays", -100, -55)
	STEP(99, 49, true, 70, 30); AT("touched elsewhere", -100, -55)
	for (int i = 0; i < 60; i++) { STEP(50, 25, false, 0, 0); } AT("back to the player", -60, -30)
	if (MapView_zoom(&v, zooms, 3, 1) != true || v.zoom != 4 || MapView_zoom(&v, zooms, 3, 1) || v.zoom != 4) { printf("larger: %g\n", v.zoom); bad++; }
	STEP(50, 25, false, 0, 0); AT("larger", -160, -80)
	MapView_zoom(&v, zooms, 3, -1); MapView_zoom(&v, zooms, 3, -1);
	if (v.zoom != 1 || MapView_zoom(&v, zooms, 3, -1)) { printf("smaller: %g\n", v.zoom); bad++; }
	MapView_step(&v, 200, 100, 100, 50, 3, 3, false, 0, 0, &l, &t); AT("smaller than the window", 50, 25)
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @play_log */
static int check_play_log(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { N = 5000 };
	static struct { uint32_t b; bool t, away; int x, y; int32_t clock; } in[N];
	uint32_t seed = 5; int32_t clock = 0; uint32_t b = 0; bool t = false; int x = 0, y = 0;
	FILE *f = fopen("play_log_test.txt", "w");
	PlayLog_begin(f, 12345, 1796270000123LL, 0.5f);
	for (int k = 0; k < N; k++) {
		seed = seed * 1103515245u + 12345u;
		uint32_t r = seed >> 8;
		if (r % 7 == 0) { b ^= 1u << (r >> 4) % 4; }
		if (r % 31 == 0) { t = !t; }
		if (t && r % 3 == 0) { x = (int)(r >> 5) % 320, y = (int)(r >> 14) % 240; }
		clock += k == 2000 ? -500 : k == 3000 ? 250000 : r % 2 ? 16 : 17;
		in[k].b = b, in[k].t = t, in[k].x = x, in[k].y = y, in[k].clock = clock, in[k].away = k == 1234;
		if (k == 1234) { PlayLog_away((uint32_t)k, 1796270999000LL); }
		if (k % 60 == 0) { PlayLog_check((uint32_t)k, (uint32_t)k * 2654435761u); }
		PlayLog_frame((uint32_t)k, b, t, x, y, clock);
		if (k == 2500) { PlayLog_flush(); }
	}
	PlayLog_end(N);
	int events = Script_load("play_log_test.txt"), wrong = 0;
	ScriptState s = {0};
	Script_stateFn = play_log_state;
	for (int k = 0; k < N; k++) {
		playLogState = (uint32_t)k * 2654435761u;
		if (k == 4500) { playLogState++; } /* another state there: told */
		Script_apply((uint32_t)k, &s);
		wrong += s.buttons != in[k].b || s.touching != in[k].t || (s.touching && (s.touchX != in[k].x || s.touchY != in[k].y)) ||
			s.clockMs != in[k].clock || !s.clockSet || s.away != in[k].away;
		s.away = false;
	}
	f = fopen("play_log_test.txt", "rb"); fseek(f, 0, SEEK_END); long size = ftell(f); fclose(f); remove("play_log_test.txt");
	printf("%d events, %d frames not as they were, seed %d, date %d, checks %u, different %u at %u, %ld bytes\n", events, wrong,
		Script_random == 12345, Script_date == 1796270999000LL, (unsigned)Script_checks, (unsigned)Script_differs, (unsigned)Script_differsAt, size);
	if (wrong || Script_random != 12345 || Script_checks != 84 || Script_differs != 1 || Script_differsAt != 4500) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @pica_branches: platform/3ds/pica.h: if/els/eif twice; els pushed a second entry, the if stayed open and the next eif moved its jump */
static int check_pica_branches(int argc, char **argv)
{
	(void)argc, (void)argv;
	if (Pica_selfCheck() != 0) { printf("the encoder self-check failed\n"); return 1; }
	PicaOp mov;
	memset(&mov, 0, sizeof mov);
	mov.dst = PICA_DST_TEMP(0); mov.dstMask = 0xF; mov.src1 = PICA_SRC_TEMP(1); mov.src1Swz = 0x1B;
	PicaProgram p;
	Pica_programInit(&p);
	bool built = Pica_programIf(&p, 0, PICA_SRC_TEMP(0), PICA_SRC_TEMP(1), 0x1B, 0x1B) && Pica_programAdd(&p, &mov) &&
		Pica_programEls(&p) && Pica_programAdd(&p, &mov) && Pica_programEif(&p);
	uint32_t before = (p.code[1] >> 10) & 0xFFF;
	built = built && Pica_programIf(&p, 0, PICA_SRC_TEMP(0), PICA_SRC_TEMP(1), 0x1B, 0x1B) && Pica_programAdd(&p, &mov) && Pica_programEif(&p);
	uint32_t after = (p.code[1] >> 10) & 0xFFF;
	printf("built %d, branches left %d, first if's target %u -> %u\n", built, p.branchCount, (unsigned)before, (unsigned)after);
	if (!built || p.branchCount != 0 || before != after) { printf("the branches did not close\n"); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @mouse_left: the player kept the object the mouse was over last, after it had left the stage: a touch on Growcube's cube
   and "again" kept the whole old game, 7 MB, until the next touch, and the console with 64 MB ran out (2026-12-22) */
static int check_mouse_left(int argc, char **argv)
{
	(void)argc, (void)argv;
	Sprite *stage = Sprite_new(), *screen = Sprite_new(), *button = Sprite_new();
	DisplayObjectContainer_addChild((DisplayObjectContainer *)stage, (DisplayObject *)screen);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)screen, (DisplayObject *)button);
	Any on = any_obj(stage), over = any_obj(button);
	OverTarget_keep(&over, on);
	if (over.tag != ANY_T_OBJ || over.u.p != button) { printf("what is on the stage was dropped\n"); return 1; }
	DisplayObjectContainer_removeChild((DisplayObjectContainer *)stage, (DisplayObject *)screen);
	OverTarget_keep(&over, on);
	if (over.tag == ANY_T_OBJ) { printf("the object is kept though its screen left the stage\n"); return 1; }
	OverTarget_keep(&over, on); /* (nothing under the mouse) */
	printf("ok\n");
	return 0;
}

/* @embed_again: flash.h Embed_letGo: a palette picture and a picture of many colours go and come back the same; one that was drawn
   into and one whose pixels a C function holds stay (Lume at 64 MB: 13 MB free, no hole of 337 KB; Azahar, 2026-12-22) */
static BitmapData *againBitmaps[4];
static const char *const againNames[4] = {"/again0.png", "/again1.png", "/again2.png", "/again3.png"};
static uint32_t again_colour(int i, uint32_t k) { return i == 0 ? 0xFF000000u | (k % 7) * 0x102030u : 0xFF000000u | (k * 2654435761u >> 8); }
static bool again_file(int i)
{
	enum { W = 160, H = 120 };
	char path[512];
	own_files();
	as3_embed_path(path, sizeof path, againNames[i], ".argb");
	FILE *f = fopen(path, "wb");
	if (f == NULL) { return false; }
	uint32_t header[3] = {i == 0 ? W | 0x40000000u : W, H, 7};
	fwrite(header, sizeof(uint32_t), i == 0 ? 3 : 2, f);
	for (uint32_t k = 0; i == 0 && k < 7; k++) { uint32_t c = again_colour(0, k); fwrite(&c, sizeof c, 1, f); }
	for (uint32_t k = 0; k < W * H; k++) {
		if (i == 0) { fputc((int)(k % 7), f); } else { uint32_t c = again_colour(i, k); fwrite(&c, sizeof c, 1, f); }
	}
	return fclose(f) == 0;
}
static TEST_NOINLINE uint32_t again_let_go(const uint32_t *volatile held) { uint32_t n = Embed_letGo(); return held[0] != 0 ? n : 99; }
static TEST_NOINLINE int again_part(void)
{
	uint32_t gens[4];
	for (int i = 0; i < 4; i++) {
		againBitmaps[i] = Embed_bitmapData(againNames[i]);
		if (againBitmaps[i]->width != 160) { printf("picture %d was not read\n", i); return 1; }
	}
	if (againBitmaps[0]->packed == NULL || againBitmaps[1]->pixels == NULL) { printf("the pictures are not of the two kinds\n"); return 1; }
	BitmapData_setPixel32(againBitmaps[2], 0, 0, 0xFF123456u);
	for (int i = 0; i < 4; i++) { gens[i] = againBitmaps[i]->gen; }
	scrub_stack();
	uint32_t n = again_let_go(againBitmaps[3]->pixels);
	if (n != 2 || againBitmaps[0]->packed != NULL || againBitmaps[1]->pixels != NULL || againBitmaps[2]->pixels == NULL || againBitmaps[3]->pixels == NULL) {
		printf("%u pictures went\n", n); return 1;
	}
	/* not at once: nobody was at work on them. Bite Jacker's 94 pictures were read again after every block that found no room, twenty
	   times in a frame of 12 s (Azahar, 64 MB, 2026-12-24) */
	for (int i = 0; i < 2; i++) {
		if (againBitmaps[i]->packed != NULL || againBitmaps[i]->pixels != NULL || !againBitmaps[i]->away) { printf("picture %d was read though nobody asked\n", i); return 1; }
	}
	for (int i = 0; i < 4; i++) {
		if (againBitmaps[i]->gen != gens[i]) { printf("picture %d is another one now\n", i); return 1; }
		for (uint32_t k = 0; k < 160 * 120; k++) {
			uint32_t want = i == 2 && k == 0 ? 0xFF123456u : again_colour(i, k), got = BitmapData_getPixel32(againBitmaps[i], (int32_t)(k % 160), (int32_t)(k / 160));
			if (got != want) { printf("picture %d, pixel %u: %08x, not %08x\n", i, k, got, want); return 1; }
		}
	}
	return 0;
}
static int check_embed_again(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(againBitmaps, sizeof againBitmaps);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	for (int i = 0; i < 4; i++) { if (!again_file(i)) { printf("no file to write\n"); return 1; } }
	int bad = again_part();
	/* malloc has no room for the block a picture is unpacked in: it is not left empty (Lume at 64 MB, 2026-12-22) */
	BitmapData_packing = false;
	if (bad == 0) {
		char path[512];
		as3_embed_path(path, sizeof path, "/again4.png", ".argb");
		FILE *f = fopen(path, "wb");
		uint32_t small[4] = {16 | 0x80000000u, 12, 0x80000000u | (16 * 12), 0xFF336699u}; /* run-length codes */
		if (f == NULL) { printf("no file to write\n"); return 1; }
		fwrite(small, sizeof small, 1, f);
		fclose(f);
		Embed_noScratch = true;
		uint32_t got = BitmapData_getPixel32(Embed_bitmapData("/again4.png"), 5, 5);
		Embed_noScratch = false;
		remove(path);
		if (got != 0xFF336699u) { printf("without room for the block: %08x\n", got); bad = 1; }
	}
	for (int i = 0; i < 4; i++) { char path[512]; as3_embed_path(path, sizeof path, againNames[i], ".argb"); remove(path); }
	if (bad == 0) { printf("ok\n"); }
	return bad;
}

/* @embed_in_work: a block finds no room while a function works on an embedded picture: the others go, that one stays. It went too and was
   read again at once, and while it was read there was no way left to make room: Battle Panic's OUT OF MEMORY for 1560 bytes (Azahar,
   2026-12-24) */
static uint32_t inWorkGone;
static bool in_work_room(int step)
{
	if (step == 1) {
		inWorkGone = Embed_letGo();
	}
	as3_gc_failBig = step != 4;
	return step == 1 || step == 4;
}
static TEST_NOINLINE const uint32_t *in_work_draws(BitmapData *volatile bd)
{
	as3_gc_failBig = true;
	uint32_t *p = as3_alloc_atomic(300000);
	as3_gc_failBig = false;
	p[0] = 1;
	return bd->pixels;
}
static TEST_NOINLINE void in_work_read(void)
{
	for (int i = 1; i < 4; i++) { againBitmaps[i] = Embed_bitmapData(againNames[i]); (void)BitmapData_getPixel32(againBitmaps[i], 3, 3); }
}
static int check_embed_in_work(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(againBitmaps, sizeof againBitmaps);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	for (int i = 1; i < 4; i++) { if (!again_file(i)) { printf("no file to write\n"); return 1; } }
	in_work_read();
	scrub_stack();
	bool (*lastBefore)(int) = as3_gc_last_hook;
	as3_gc_last_hook = in_work_room;
	const bool stayed = in_work_draws(againBitmaps[1]) != NULL;
	as3_gc_last_hook = lastBefore;
	for (int i = 1; i < 4; i++) { char path[512]; as3_embed_path(path, sizeof path, againNames[i], ".argb"); remove(path); }
	if (!stayed || inWorkGone == 0) {
		printf("the picture in work %s, %u others went\n", stayed ? "stayed" : "went", inWorkGone);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @let_go_pieces: the pictures of files go because a block finds no room, and the list of them was itself one block: 160 to 300 KB for
   Battle Panic's ten thousand pictures. OUT OF MEMORY for the list, with 20 MB of pictures to give (64 MB, 2026-12-24) */
static uint32_t piecesGone;
static bool pieces_room_made(int step)
{
	if (step != 1) {
		return false;
	}
	piecesGone = Embed_letGo();
	as3_gc_failOver = 0;
	return true;
}
static int check_let_go_pieces(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(againBitmaps, sizeof againBitmaps);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	enum { MADE = 900 };
	BitmapData **all = as3_alloc(MADE * sizeof *all);
	as3_store_ptr((void **)&againBitmaps[3], all);
	for (int i = 0; i < MADE; i++) {
		as3_store_ptr((void **)&all[i], BitmapData_new(48, 48, true, 0));
		BitmapData_setPixel32(all[i], i % 16, 3, 0xFF000000u + (uint32_t)i);
	}
	for (int i = 0; i < 3; i++) { if (!again_file(i)) { printf("no file to write\n"); return 1; } }
	for (int i = 0; i < 3; i++) { againBitmaps[i] = Embed_bitmapData(againNames[i]); (void)BitmapData_getPixel32(againBitmaps[i], 3, 3); }
	scrub_stack();
	bool (*lastBefore)(int) = as3_gc_last_hook;
	as3_gc_last_hook = pieces_room_made;
	as3_gc_failOver = 8000;
	uint32_t *asked = as3_alloc_atomic(300000);
	asked[0] = 1;
	as3_gc_last_hook = lastBefore;
	int bad = 0;
	for (int i = 0; i < 3; i++) {
		const uint32_t got = BitmapData_getPixel32(againBitmaps[i], 5, 0), want = again_colour(i, 5);
		if (got != want) { printf("picture %d came back as %08x, not %08x\n", i, got, want); bad = 1; }
	}
	for (int i = 0; i < 3; i++) { char path[512]; as3_embed_path(path, sizeof path, againNames[i], ".argb"); remove(path); }
	if (piecesGone == 0) { printf("no picture went\n"); bad = 1; }
	if (bad == 0) { printf("ok\n"); }
	return bad;
}

/* @embed_second: a program makes a second bitmap of an embedded picture, which takes the packed block of the first. While it is made
   there is no room, and the first one's block goes back to its file (SwfCharacter.urgent, Embed_rest). The second one took what was left
   there, nothing: archers without their hair in Battle Panic, one run in ten (Azahar, 64 MB, 2026-12-24) */
static BitmapData *volatile secondFirst;
static uint32_t secondRested, secondAsked;
static bool second_room(int step)
{
	if (step != 1) {
		return false;
	}
	secondAsked++;
	BitmapData *of = secondFirst;
	void *before = of->gpu;
	of->gpu = &secondRested; /* (it goes only when the GPU has its texture) */
	secondRested += Embed_rest(of);
	of->gpu = before;
	as3_gc_failBig = as3_gc_failPool = false;
	return true;
}
/* its pixels are asked for, and the room for them is made with its own packed block: they came out empty */
static TEST_NOINLINE uint32_t second_pixel(void)
{
	as3_gc_failBig = as3_gc_failPool = true;
	const uint32_t got = BitmapData_pixelsNow(secondFirst)[3];
	as3_gc_failBig = as3_gc_failPool = false;
	return got;
}
static int check_embed_second(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(againBitmaps, sizeof againBitmaps);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	if (!again_file(0)) { printf("no file to write\n"); return 1; }
	secondFirst = againBitmaps[0] = Embed_bitmapData(againNames[0]);
	bool (*lastBefore)(int) = as3_gc_last_hook;
	as3_gc_last_hook = second_room;
	uint32_t wrong = 0, made = 0;
	/* (the pool's chunk is used up somewhere among them: that one asks for room) */
	enum { MOST = 20000 };
	BitmapData **all = as3_alloc(MOST * sizeof *all); /* (none is freed) */
	as3_store_ptr((void **)&againBitmaps[3], all);
	for (uint32_t i = 0; i < MOST && secondAsked == 0; i++, made++) {
		as3_gc_failBig = as3_gc_failPool = true;
		const BitmapData *bd = Embed_bitmapData(againNames[0]);
		as3_gc_failBig = as3_gc_failPool = false;
		wrong += bd->packed == NULL && bd->pixels == NULL && !bd->away;
		as3_store_ptr((void **)&all[i], (void *)bd);
	}
	const uint32_t rested = secondRested;
	if (secondFirst->away) {
		Embed_back(secondFirst);
	}
	const uint32_t unpacked = second_pixel();
	as3_gc_last_hook = lastBefore;
	char path[512];
	as3_embed_path(path, sizeof path, againNames[0], ".argb");
	const uint32_t got = BitmapData_getPixel32(all[made - 1], 3, 0), want = again_colour(0, 3);
	remove(path);
	if (secondAsked == 0 || wrong != 0 || got != want) {
		printf("%u made, %u times the first one went, %u empty: %08x, not %08x\n", made, secondRested, wrong, got, want);
		return 1;
	}
	if (unpacked != want || secondRested != rested) {
		printf("the picture in work %s: %08x, not %08x\n", secondRested != rested ? "went" : "stayed", unpacked, want);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @embed_reading: memory runs out while a picture is read: the kept pictures go (as3_gc_squeeze_hook), not the one being read into:
   its block was freed, the reading went on into it. Hack Slash Crawl's pictures came out three pixels short, their codes written over
   (Azahar, 64 MB, 2026-12-23). The sanitizer build sees it */
static bool reading_room(int step)
{
	(void)step;
	as3_gc_failBig = as3_gc_failPool = false;
	return true;
}
static int check_embed_reading(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = false;
	const char *names[2] = {"/reading0.png", "/reading1.png"};
	for (int i = 0; i < 2; i++) {
		char path[512];
		as3_embed_path(path, sizeof path, names[i], ".argb");
		FILE *f = fopen(path, "wb");
		uint32_t codes[7] = {40 | 0x80000000u, 30, 0x80000000u | 600, 0xFF336699u, 2, 0xFF010203u, 0xFF040506u}, last[2] = {0x80000000u | 598, 0xFF778899u};
		if (f == NULL) { printf("no file to write\n"); return 1; }
		fwrite(codes, sizeof codes, 1, f);
		fwrite(last, sizeof last, 1, f);
		fclose(f);
	}
	void (*before)(void) = as3_gc_squeeze_hook;
	bool (*lastBefore)(int) = as3_gc_last_hook;
	as3_gc_last_hook = reading_room;
	int bad = 0;
	for (int i = 0; i < 2 && bad == 0; i++) {
		BitmapData_getPixel32(Embed_bitmapData(names[i]), 5, 5); /* the first time: its size; the next one is kept */
		if (i == 1) {
			Embed_soon(names[i], true); /* read ahead of its show */
		}
		Embed_noScratch = as3_gc_failBig = as3_gc_failPool = true;
		if (i == 1) {
			for (int k = 0; k < 10; k++) {
				Embed_readAhead();
			}
		}
		BitmapData *b = Embed_bitmapData(names[i]);
		Embed_noScratch = as3_gc_failBig = as3_gc_failPool = false;
		uint32_t got[4] = {BitmapData_getPixel32(b, 39, 14), BitmapData_getPixel32(b, 0, 15), BitmapData_getPixel32(b, 1, 15), BitmapData_getPixel32(b, 39, 29)};
		if (got[0] != 0xFF336699u || got[1] != 0xFF010203u || got[2] != 0xFF040506u || got[3] != 0xFF778899u) {
			printf("picture %d: %08x %08x %08x %08x\n", i, got[0], got[1], got[2], got[3]);
			bad = 1;
		}
	}
	as3_gc_squeeze_hook = before, as3_gc_last_hook = lastBefore;
	for (int i = 0; i < 2; i++) { char path[512]; as3_embed_path(path, sizeof path, names[i], ".argb"); remove(path); }
	if (bad == 0) { printf("ok\n"); }
	return bad;
}

/* @embed_forget: a language chosen starts the game again and forgets its kept pictures; the table that finds them by name still
   named the freed records: LevelUp crashed after its language button (2026-12-22, a play of 3000 frames) */
static int check_embed_forget(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	for (int round = 0; round < 3; round++) {
		char name[40];
		for (int i = 0; i < 600; i++) {
			snprintf(name, sizeof name, "/no/such/picture%d.png", i);
			Embed_soon(name, false);
		}
		if (Embed_kept() != 600) { printf("round %d: %u records of pictures, not 600\n", round, Embed_kept()); return 1; }
		Embed_forget();
		if (Embed_kept() != 0) { printf("round %d: %u records found after they were freed\n", round, Embed_kept()); return 1; }
	}
	printf("ok\n");
	return 0;
}

/* @vram_shift (2026-12-24): platform/common/vramroom.h: room for a canvas while small targets cut one of the two banks in two. Two banks
   of 24 cells of 128 KB, first fit; a letter is a target that can move, # is what cannot */
#include "platform/common/vramroom.h"
typedef struct ShiftPlay { char bank[2][25]; int want, moves; } ShiftPlay;
static int shift_hole(const char *bank, int cells)
{
	for (int at = 0, run = 0; at < 24; at++) {
		run = bank[at] == '.' ? run + 1 : 0;
		if (run == cells) { return at + 1 - cells; }
	}
	return -1;
}
static bool shift_play_fits(void *with)
{
	ShiftPlay *p = with;
	return shift_hole(p->bank[0], p->want) >= 0 || shift_hole(p->bank[1], p->want) >= 0;
}
static bool shift_play_move(void *with, int i, int to)
{
	ShiftPlay *p = with;
	if (to == 2) { to = strchr(p->bank[1], 'a' + i) != NULL; } /* towards the start of its own bank */
	else if (strchr(p->bank[to], 'a' + i) != NULL) { return false; }
	char *into = p->bank[to], *first = strchr(into, 'a' + i);
	const bool own = first != NULL;
	if (!own) { first = strchr(p->bank[!to], 'a' + i); }
	if (first == NULL) { return false; }
	int cells = (int)strspn(first, (char[]){(char)('a' + i), 0}), hole = shift_hole(into, cells);
	if (hole < 0 || (own && into + hole > first)) { return false; }
	memset(into + hole, 'a' + i, (size_t)cells), memset(first, '.', (size_t)cells);
	p->moves++;
	return true;
}
static int check_vram_shift(int argc, char **argv)
{
	(void)argc, (void)argv;
	ShiftPlay play[] = {
		{"##########..............", "........aaaa.b......c...", 16, 0},  /* Relic of War: only bank B can become free */
		{"......aaaa..............", "####....................", 21, 0},  /* Death vs Monstars: bank A */
		{"############............", "aaaa########....b.......", 16, 0},  /* no way */
		/* Waterlollies: 2.4 MB free, the canvas of 1.7 MB got none, for a whole scene; bank B takes two of the three layers in the way,
		   and the third stood in the middle of bank A (2026-12-25) */
		{"####........aabbcc......", "###################.....", 14, 0},
	};
	const bool want[] = {true, true, false, true};
	for (int k = 0; k < 4; k++) {
		const VramShift s = {3, shift_play_move, shift_play_fits, &play[k]};
		if (VramShift_run(&s) != want[k] || shift_play_fits(&play[k]) != want[k]) {
			printf("play %d: %s | %s after %d moves\n", k, play[k].bank[0], play[k].bank[1], play[k].moves);
			return 1;
		}
	}
	/* textures stay there while 1 MB is left in all: Hack Slash Crawl's banks had 930 KB and 654 KB in one piece, 2549 KB in all */
	if (!VramSink_may(2293 << 10, 1024 << 10) || VramSink_may(1000 << 10, 1024 << 10)) {
		printf("a texture's room in video memory\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

#include "platform/common/smoothscene.h"

/* @smooth_scene: the scene at twice its size (port.json "smooth"): when, where the views land in it, and that the picture on the screen
   keeps its place and size whatever the scene's size is. Player_03's Run draws its tunnel as shapes on a stage of 550x400, 330x240 on
   the screen: without it every edge is a stair */
static int check_smooth_scene(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const struct { bool wanted, other; int w, h, times; } when[] = {
		{true, false, 330, 240, 2}, {true, false, 400, 240, 2}, {true, false, 512, 512, 2},
		{false, false, 330, 240, 1}, {true, true, 330, 240, 1}, {true, false, 513, 240, 1}, {true, false, 320, 513, 1}, {true, false, 0, 0, 1}};
	for (int i = 0; i < (int)(sizeof when / sizeof when[0]); i++) {
		const int times = SmoothScene_times(when[i].wanted, when[i].other, when[i].w, when[i].h);
		if (times != when[i].times) {
			printf("case %d: %d times\n", i, times);
			return 1;
		}
	}
	static const struct { float w, h, shown; } fit[] = {{330, 240, 1}, {400, 240, 1}, {320, 200, 1}, {200, 120, 2}, {160, 144, 1}, {500, 240, 0.8f}, {320, 480, 0.5f}};
	const PortView v = {NULL, 3, 5, 0.6f, 330, 240, {1, 0.5f, 1, 1}};
	const float stageX = 275, stageY = 100;
	for (int i = 0; i < (int)(sizeof fit / sizeof fit[0]); i++) {
		const float s = SmoothScene_fit(fit[i].w, fit[i].h);
		if (s != fit[i].shown) {
			printf("%.0fx%.0f: shown at %.3f\n", fit[i].w, fit[i].h, s);
			return 1;
		}
		for (int times = 1; times <= 2; times++) { /* stage -> scene -> screen */
			const PortView t = SmoothScene_view(v, times);
			const float x = (t.x + stageX * t.scale) * (s / times), y = (t.y + stageY * t.scale) * (s / times);
			if (fabsf(x - (v.x + stageX * v.scale) * s) > 1e-3f || fabsf(y - (v.y + stageY * v.scale) * s) > 1e-3f ||
				t.w != v.w * times || t.h != v.h * times || t.tint[1] != v.tint[1]) {
				printf("%d times: a point of the stage is at %.2f, %.2f\n", times, x, y);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}
