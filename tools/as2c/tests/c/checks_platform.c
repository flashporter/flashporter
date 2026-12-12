/* @ checks: platform/common and platform/3ds pieces that run on the PC. Each is `run_tests.py @name`; its return value is the program's exit code. */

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
