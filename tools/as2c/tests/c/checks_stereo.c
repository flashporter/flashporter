/* @ checks: the 3D picture: stereo layers and relief (flash/gpu.c, platform/common/relief.c). Each is `run_tests.py @name`; its return value is the program's exit code. */

/* @stereo_canvas */
static int check_stereo_canvas(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[7]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 8;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u);
	BitmapData *far = b[3] = BitmapData_new(W, H, true, 0xFF0000C0u), *near = b[4] = BitmapData_new(W, 20, true, 0xFF00C000u), *still = b[5] = BitmapData_new(W, H, true, 0xFF101010u), *dot = b[6] = BitmapData_new(4, 4, true, 0xFFFFFFFFu);
	BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(dot); BitmapData_setPixel32(dot, 0, 0, 0xFFEEEEEEu); Gpu_stageBitmap(c);
	BitmapData_pixelsNow(far); BitmapData_pixelsNow(near); for (int y = 0; y < H; y++) BitmapData_setPixel32(far, 80, y, 0xFF0000FFu); BitmapData_setPixel32(near, 80, 3, 0xFF00FF00u);
	for (int f = 1; f <= 12; f++) {
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0;
		if (f < 6) { BitmapData_fillRect(still, Rectangle_new(0, 0, W, H), 0xFF202020u + (uint32_t)f), BitmapData_copyPixels(still, dot, Rectangle_new(0, 0, 4, 4), Point_new(10, 100), true); }
		BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF800000u + (uint32_t)f);
		int32_t was = Stereo_enter(1); BitmapData_copyPixels(c, far, Rectangle_new(0, 0, W, 60), Point_new(0, 0), true); Stereo_leave(was);
		was = Stereo_enter(-1); BitmapData_copyPixels(c, near, Rectangle_new(0, 0, W, 20), Point_new(0, 60), true); Stereo_leave(was);
		BitmapData_copyPixels(c, still, Rectangle_new(0, 100, 20, 10), Point_new(0, 100), true);
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 8) { continue; } /* (the canvases are surfaces now) */
		uint32_t got[6] = {BitmapData_getPixel32(right, 0, 10), BitmapData_getPixel32(right, 7, 10), BitmapData_getPixel32(right, 88, 10), BitmapData_getPixel32(right, W - 1, 65), BitmapData_getPixel32(right, 30, 90), BitmapData_getPixel32(right, 11, 101)};
		uint32_t want[6] = {0xFF0000C0u, 0xFF0000C0u, 0xFF0000FFu, 0xFF00C000u, 0xFF800000u + (uint32_t)f, 0xFFFFFFFFu};
		for (int k = 0; k < 6; k++) if (got[k] != want[k] && bad++ < 8) { printf("frame %d, place %d: %08x, not %08x\n", f, k, (unsigned)got[k], (unsigned)want[k]); }
		if (BitmapData_getPixel32(screen, 0, 10) != 0xFF0000C0u || BitmapData_getPixel32(screen, 80, 10) != 0xFF0000FFu) { bad++, printf("the left eye changed\n"); }
	}
	printf("a surface %d, %d wrong\n", c->gpuSurface, bad);
	if (bad || !c->gpuSurface) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @stereo_tiles */
static int check_stereo_tiles(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[5]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 5;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u);
	BitmapData *sheet = b[3] = BitmapData_new(48, 16, true, 0xFFFFFF00u), *man = b[4] = BitmapData_new(64, 10, true, 0xFFFF00FFu); BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(sheet); BitmapData_pixelsNow(man); Gpu_stageBitmap(c);
	BitmapData_fillRect(sheet, Rectangle_new(16, 0, 16, 16), 0xFF0000FFu); BitmapData_fillRect(man, Rectangle_new(20, 0, 20, 10), 0xFF00FF00u);
	for (int way = 0; way < 4; way++) for (int f = 1; f <= 10; f++) { /* rows or columns first, behind or before the screen */
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0; BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF800000u);
		int32_t was = Stereo_enter(way & 2 ? -1 : 1); int nx = 11, ny = 4;
		for (int i = 0; i < nx * ny; i++) { int x = way & 1 ? i / ny : i % nx, y = way & 1 ? i % ny : i / nx; BitmapData_copyPixels(c, sheet, Rectangle_new(16, 0, 16, 16), Point_new(x * 16 - 3, y * 16), true); }
		BitmapData_copyPixels(c, man, Rectangle_new(20, 0, 20, 10), Point_new(way & 2 ? W - 12 : -4, 90), true); Stereo_leave(was);
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 6) { continue; }
		for (int y = 0; y < 64; y++) for (int x = 0; x < W; x++) if (BitmapData_getPixel32(right, x, y) != 0xFF0000FFu && bad++ < 5) { printf("way %d, %d %d: %08x\n", way, x, y, (unsigned)BitmapData_getPixel32(right, x, y)); }
		for (int x = 0; x < W; x++) { uint32_t m = BitmapData_getPixel32(right, x, 92), want = (way & 2 ? x >= W - 17 : x < 21) ? 0xFF00FF00u : 0xFF800000u; if (way & 2 ? x >= W - 17 + 20 : x < 1) { want = 0xFF800000u; } if (m != want && bad++ < 9) { printf("way %d, the man at %d: %08x, not %08x\n", way, x, (unsigned)m, (unsigned)want); } }
	}
	printf("a surface %d, %d wrong\n", c->gpuSurface, bad);
	if (bad || !c->gpuSurface) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @stereo_helper */
static int check_stereo_helper(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[5]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0, into = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 5;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u);
	BitmapData *buf = b[3] = BitmapData_new(W + 16, H + 16, true, 0), *tile = b[4] = BitmapData_new(16, 16, true, 0xFF0000FFu); BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(tile); Gpu_stageBitmap(c);
	BitmapData_setPixel32(tile, 3, 3, 0xFF0000EEu);
	for (int f = 1; f <= 24; f++) {
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0; BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF800000u);
		int32_t was = Stereo_enter(1);
		if (f < 12 || f % 4 == 0) { BitmapData_fillRect(buf, Rectangle_new(0, 0, W + 16, H + 16), 0); BitmapData_copyPixels(buf, tile, Rectangle_new(0, 0, 16, 16), Point_new(64, 32), true); BitmapData_copyPixels(buf, tile, Rectangle_new(0, 0, 16, 16), Point_new(64, 48), true); }
		BitmapData_copyPixels(c, buf, Rectangle_new(0, 0, W + 16, H + 16), Point_new(-4, 0), true); Stereo_leave(was);
		for (int i = 0; i < Gpu_list.count; i++) if (Gpu_list.cmds[i].target == buf) { into++, bad += Gpu_list.cmds[i].dx != 0; }
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 8 || (f >= 12 && f % 4 != 0)) { continue; } /* (on the PC the right eye is made of the frame's own commands) */
		for (int x = 0; x < W; x++) { uint32_t l = BitmapData_getPixel32(screen, x, 40), r = BitmapData_getPixel32(right, x, 40);
			uint32_t lw = x >= 60 && x < 76 ? 0xFF0000FFu : 0xFF800000u, rw = x >= 65 && x < 81 ? 0xFF0000FFu : 0xFF800000u;
			if ((l != lw || r != rw) && bad++ < 6) { printf("frame %d at %d: left %08x right %08x, not %08x %08x\n", f, x, (unsigned)l, (unsigned)r, (unsigned)lw, (unsigned)rw); } }
	}
	printf("%d draws into the buffer (a surface %d), %d wrong\n", into, buf->gpuSurface, bad);
	if (bad || into == 0) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @stereo_chain: a game that draws into a small canvas, draws that twice as large into a second one and copies it into the one on
   the stage (Naya's Quest): the depth given to the draws of the first must reach the right eye's picture, also when the game
   clears the first canvas at the end of every frame */
static int check_stereo_chain(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[6]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}, twice = {2, 0, 0, 2, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 5;
	BitmapData *screen = b[0] = BitmapData_new(W * 2, H * 2, false, 0xFF000000u), *right = b[1] = BitmapData_new(W * 2, H * 2, false, 0xFF000000u);
	BitmapData *stage = b[2] = BitmapData_new(W * 2, H * 2, false, 0), *middle = b[3] = BitmapData_new(W * 2, H * 2, false, 0), *small = b[4] = BitmapData_new(W, H, false, 0);
	BitmapData *tile = b[5] = BitmapData_new(16, 16, true, 0xFF0000FFu); BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(tile);
	BitmapData_setPixel32(tile, 3, 3, 0xFF0000EEu); Gpu_stageBitmap(stage); Gpu_stageBitmap(small);
	for (int f = 1; f <= 24; f++) {
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0; BitmapData_fillRect(small, Rectangle_new(0, 0, W, H), 0xFF800000u);
		int32_t was = Stereo_enter(1); BitmapData_copyPixels(small, tile, Rectangle_new(0, 0, 16, 16), Point_new(60, 32), true); Stereo_leave(was);
		BitmapData_draw(middle, small, &twice, NULL, NULL, NULL, false);
		BitmapData_copyPixels(stage, middle, Rectangle_new(0, 0, W * 2, H * 2), Point_new(0, 0), false);
		BitmapData_fillRect(small, Rectangle_new(0, 0, W, H), 0);
		BitmapData_draw(screen, stage, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W * 2, H * 2), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 12) { continue; }
		for (int x = 0; x < W * 2; x++) { uint32_t l = BitmapData_getPixel32(screen, x, 80), r = BitmapData_getPixel32(right, x, 80);
			uint32_t lw = x >= 120 && x < 152 ? 0xFF0000FFu : 0xFF800000u, rw = x >= 130 && x < 162 ? 0xFF0000FFu : 0xFF800000u;
			if ((l != lw || r != rw) && bad++ < 6) { printf("frame %d at %d: left %08x right %08x, not %08x %08x\n", f, x, (unsigned)l, (unsigned)r, (unsigned)lw, (unsigned)rw); } }
	}
	printf("surfaces %d %d %d, %d wrong\n", small->gpuSurface, middle->gpuSurface, stage->gpuSurface, bad);
	if (bad || !small->gpuSurface || !middle->gpuSurface) { return 1; }
	printf("ok\n");
	return 0;
}

/* @scene_again: flash/gpu.h Gpu_sceneAgain: a frame that draws nothing new keeps both eyes' pictures; any change draws */
static int check_scene_again(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[4];
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(b, sizeof b);
	as3_gc_enabled = true;
	Matrix one = {1, 0, 0, 1, 0, 0};
	Gpu_autoSurfaces = true, Stereo_maxShift = 5;
	BitmapData *screen = b[0] = BitmapData_new(160, 120, false, 0xFF000000u), *stage = b[1] = BitmapData_new(160, 120, false, 0);
	BitmapData *tile = b[2] = BitmapData_new(16, 16, true, 0xFF0000FFu), *cpu = b[3] = BitmapData_new(16, 16, true, 0xFF00FF00u);
	BitmapData_pixelsNow(screen), BitmapData_pixelsNow(tile), BitmapData_pixelsNow(cpu);
	BitmapData_setPixel32(tile, 3, 3, 0xFF0000EEu), BitmapData_setPixel32(cpu, 3, 3, 0xFF00EE00u);
	Gpu_stageBitmap(stage);
	/* per frame: does the game paint its canvas; what else changes (1 a picture's pixels, 2 a place, 3 the slider) */
	static const struct { int paint, change, again; } frames[] = {
		{1, 0, 0}, {0, 0, 0}, {0, 0, 1}, {0, 0, 1}, {1, 0, 0}, {0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 0, 1}, {0, 2, 0}, {0, 0, 1}, {0, 3, 0}, {0, 0, 1}
	};
	Number at = 40;
	for (int f = -12; f < (int)(sizeof frames / sizeof frames[0]); f++) {
		int paint = f < 0 || frames[f].paint, change = f < 0 ? 0 : frames[f].change;
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		if (paint) {
			BitmapData_fillRect(stage, Rectangle_new(0, 0, 160, 120), 0xFF800000u);
			int32_t was = Stereo_enter(1);
			BitmapData_copyPixels(stage, tile, Rectangle_new(0, 0, 16, 16), Point_new(60, 32), true);
			Stereo_leave(was);
		}
		if (change == 1) {
			BitmapData_setPixel32(cpu, 5, 5, 0xFF00DD00u);
		} else if (change == 2) {
			at += 1;
		} else if (change == 3) {
			Stereo_maxShift = 3;
		}
		BitmapData_draw(screen, stage, &one, NULL, NULL, NULL, false);
		BitmapData_copyPixels(screen, cpu, Rectangle_new(0, 0, 16, 16), Point_new(at, 4), true);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); /* (paints the surfaces: first, as host_main.c) */
		bool again = Gpu_sceneAgain(&Gpu_list, NULL);
		if (f < 0) {
			continue;
		}
		/* the first frame without paint after a painted one: the scene's pictures are of the painted one */
		bool want = frames[f].again || (f > 0 && !paint && frames[f - 1].paint);
		if (!stage->gpuSurface || again != (change == 0 && want)) {
			printf("frame %d: again %d, surface %d\n", f, again, stage->gpuSurface);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @stereo_sheet: a tile cut out of a sheet (a view, flash.h) and drawn with a shape: the right eye's picture is smoothed
   between pixels, and must not take in the neighbour on the sheet: an empty tile beside a red one drew red specks (Naya's
   Quest). And a line at the edge of the picture stays a line while Gpu_noExtend is on */
static int check_stereo_sheet(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[6]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 8; BitmapData_lazyPixels = true;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u);
	BitmapData *sheet = b[3] = BitmapData_new(48, 16, true, 0), *empty = NULL, *full = NULL;
	BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(sheet); BitmapData_fillRect(sheet, Rectangle_new(16, 0, 16, 16), 0xFFFF0000u);
	Gpu_stageBitmap(c);
	for (int f = 1; f <= 12; f++) {
		if (f == 1 || f == 5) { /* (cut out again when the canvas is a surface: drawn into a CPU bitmap, a view gets pixels) */
			empty = b[4] = BitmapData_new(16, 16, true, 0), full = b[5] = BitmapData_new(16, 16, true, 0);
			BitmapData_copyPixels(empty, sheet, Rectangle_new(0, 0, 16, 16), Point_new(0, 0), false); BitmapData_copyPixels(full, sheet, Rectangle_new(16, 0, 16, 16), Point_new(0, 0), false); }
		StereoField flat; memset(&flat, 0, sizeof flat); flat.at = 2.75f;
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0; BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF000080u);
		Stereo_field(&flat); BitmapData_copyPixels(c, empty, Rectangle_new(0, 0, 16, 16), Point_new(40, 20), false); Stereo_field(NULL);
		BitmapData_copyPixels(c, empty, Rectangle_new(0, 0, 16, 16), Point_new(40, 20), true);
		Stereo_field(&flat); BitmapData_copyPixels(c, full, Rectangle_new(0, 0, 16, 16), Point_new(40, 60), true); Stereo_field(NULL);
		int32_t was = Stereo_enter(1); Gpu_noExtend = true; BitmapData_fillRect(c, Rectangle_new(0, 90, 1, 20), 0xFF00FF00u); Gpu_noExtend = false; Stereo_leave(was);
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 6) { continue; }
		for (int x = 0; x < W; x++) {
			uint32_t l = BitmapData_getPixel32(screen, x, 70), r = BitmapData_getPixel32(right, x, 70), e = BitmapData_getPixel32(right, x, 30), g = BitmapData_getPixel32(right, x, 100);
			bool red = (r & 0xFF0000u) != 0, inside = x >= 43 && x < 58, beside = x < 42 || x >= 59;
			if ((e & 0xFF0000u) != 0 || (inside && !red) || (beside && red) || (l == 0xFFFF0000u) != (x >= 40 && x < 56) || (g == 0xFF00FF00u) != (x == 8)) {
				if (bad++ < 6) { printf("frame %d at %d: left %08x right %08x, the empty one %08x, the line %08x\n", f, x, (unsigned)l, (unsigned)r, (unsigned)e, (unsigned)g); } } }
	}
	printf("%d wrong\n", bad);
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
}

/* @stereo_crisp: a shape of pixel art (StereoField.crisp): two tiles that touch let nothing through, and a line one pixel wide
   stays one, whole and in its own colour. Smoothed, the wall had a dark line and the trunk was two dim ones (Naya's Quest) */
static int check_stereo_crisp(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[5];
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(b, sizeof b);
	as3_gc_enabled = true;
	enum { W = 160, H = 120 };
	Matrix one = {1, 0, 0, 1, 0, 0};
	Gpu_autoSurfaces = true, Stereo_maxShift = 8;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u);
	BitmapData *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u), *tile = b[3] = BitmapData_new(16, 16, true, 0xFFFF0000u);
	BitmapData *trunk = b[4] = BitmapData_new(9, 40, true, 0);
	BitmapData_pixelsNow(screen), BitmapData_pixelsNow(right), BitmapData_pixelsNow(tile), BitmapData_pixelsNow(trunk);
	BitmapData_setPixel32(tile, 3, 3, 0xFFFE0000u);
	BitmapData_fillRect(trunk, Rectangle_new(4, 0, 1, 40), 0xFF00FF00u);
	Gpu_stageBitmap(c);
	int bad = 0;
	for (int f = 1; f <= 8; f++) {
		StereoField wall, tree;
		memset(&wall, 0, sizeof wall), memset(&tree, 0, sizeof tree);
		wall.at = 2.3f, wall.perY = 0.031f, wall.crisp = true;
		tree.at = -1.6f, tree.crisp = true;
		Gpu_beginFrame(screen);
		Gpu_recording = true, Stereo_dx = 0;
		BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF000080u);
		Stereo_field(&wall);
		BitmapData_copyPixels(c, tile, Rectangle_new(0, 0, 16, 16), Point_new(40, 20), true);
		BitmapData_copyPixels(c, tile, Rectangle_new(0, 0, 16, 16), Point_new(56, 20), true);
		Stereo_field(&tree);
		BitmapData_copyPixels(c, trunk, Rectangle_new(0, 0, 9, 40), Point_new(100, 60), true);
		Stereo_field(NULL);
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u);
		Gpu_playSoftware(&Gpu_list, right, true);
		for (int y = 0; y < H && f >= 5; y++) {
			int red = 0, other = 0, green = 0;
			for (int x = 0; x < W; x++) {
				uint32_t p = BitmapData_getPixel32(right, x, y);
				red += (p | 0x10000u) == 0xFFFF0000u, green += p == 0xFF00FF00u && x == 102, other += (p | 0x10000u) != 0xFFFF0000u && p != 0xFF00FF00u && p != 0xFF000080u;
			}
			if (red != (y >= 20 && y < 36 ? 32 : 0) || other != 0 || green != (y >= 60 && y < 100)) {
				if (bad++ < 5) {
					printf("frame %d row %d: %d red, %d of the trunk, %d mixed\n", f, y, red, green, other);
				}
			}
		}
	}
	if (bad) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @stereo_stand */
static int check_stereo_stand(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[4]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 8;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u), *man = b[3] = BitmapData_new(8, 40, true, 0xFF00FF00u);
	BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(man); BitmapData_setPixel32(man, 0, 0, 0xFF00FE00u); Gpu_stageBitmap(c);
	for (int f = 1; f <= 16; f++) {
		int jump = f >= 12 ? 20 : 0, top = 60 - jump; /* the ground is at 100 */
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0; BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF800000u);
		int32_t was = Stereo_enter(0.5f); Stereo_stand(100, 3.0 / 16, -0.25f); BitmapData_copyPixels(c, man, Rectangle_new(0, 0, 8, 40), Point_new(50, top), true); Stereo_lie(); Stereo_leave(was);
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 6) { continue; }
		for (int y = 0; y < H; y++) for (int eye = 0; eye < 2; eye++) { int x = 0; while (x < W && BitmapData_getPixel32(eye ? right : screen, x, y) == 0xFF800000u) x++;
			int dx = 4 - (int)floor((100 - (y + 0.5)) * 3 / 16 + 0.5); dx = dx < -2 ? -2 : dx; int want = y < top || y >= top + 40 ? W : eye ? 50 + dx : 50;
			if (x != want && bad++ < 6) { printf("frame %d, eye %d, row %d: at %d, not %d\n", f, eye, y, x, want); } }
	}
	printf("%d wrong\n", bad);
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @stereo_field */
/* pictures that lie on one shape (Stereo_field): every place of the right eye's picture is the one the shape says, two
   pictures that touch stay together, the left eye is the same as without it, and the pieces of a picture fill it */
/* Gpu_surfaceShifted answers for all surfaces of a list at once, as reading the list for each one does (the plain way, here) */
static bool plain_shifted(const GpuList *list, const BitmapData *surface, int depth)
{
	bool covered = false, shifted = false;
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (c->target == surface) {
			covered = covered || (c->op == GPUCMD_FILL && c->fx <= 0 && c->fy <= 0 && c->fx + c->fw >= surface->width && c->fy + c->fh >= surface->height && c->dx == 0);
			shifted = shifted || c->dx != 0 || (depth > 0 && c->src != NULL && c->src->gpuSurface && c->src != surface && plain_shifted(list, c->src, depth - 1));
		}
	}
	return covered && shifted;
}
static int check_shifted_all(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { SURFACES = 60, COMMANDS = 400 };
	static BitmapData *b[SURFACES + 1];
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(b, sizeof b);
	as3_gc_enabled = true;
	for (int i = 0; i <= SURFACES; i++) {
		b[i] = BitmapData_new(16, 16, true, 0);
		b[i]->gpuSurface = i < SURFACES;
	}
	static GpuCmd cmds[COMMANDS];
	uint32_t seed = 7;
	int bad = 0, yes = 0;
	for (int round = 0; round < 200; round++) {
		memset(cmds, 0, sizeof cmds);
		for (int i = 0; i < COMMANDS; i++) {
			seed = seed * 1103515245u + 12345u;
			uint32_t r = seed >> 8;
			GpuCmd *c = &cmds[i];
			c->target = b[r % SURFACES];
			c->dx = (float)((r >> 8) % 40 == 0 ? 2 : 0);
			if ((r >> 14) % 3 == 0) {
				c->op = GPUCMD_FILL, c->fw = c->fh = (r >> 16) % 2 ? 16 : 8;
			} else {
				c->op = GPUCMD_IMAGE, c->src = b[(r >> 16) % 4 == 0 ? (r >> 3) % SURFACES : SURFACES], c->blend = GPUBLEND_NORMAL, c->sw = c->sh = 4, c->a = c->d = 1, c->tint[3] = 1;
			}
		}
		GpuList list = {.cmds = cmds, .count = COMMANDS - round};
		Gpu_frameNo++;
		for (int i = 0; i <= SURFACES; i++) {
			bool want = plain_shifted(&list, b[i], 3), got = Gpu_surfaceShifted(&list, b[i]);
			yes += got;
			if (want != got && bad++ < 5) {
				printf("round %d surface %d: %d, not %d\n", round, i, got, want);
			}
		}
	}
	printf("%d shifted, %d wrong\n", yes, bad);
	if (bad || yes < 100) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* Gpu_surfaceReplayed: a filter's surface painted for one object, shown, then painted for the next */
static int check_surface_reused(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	BitmapData *b[5]; /* 0 a filter's surface; 1 a canvas painted once; 2 one written on after it was read, never cleared; 3 one cleared
		in between; 4 a picture */
	for (int i = 0; i < 5; i++) {
		b[i] = BitmapData_new(16, 16, true, 0);
		b[i]->gpuSurface = i < 4;
	}
	b[0]->gpuScratch = true;
	const struct { int to, from; float w; } does[] = {{0, 4, 4}, {-1, 0, 16}, {0, 4, 4}, {1, 0, 16}, {-1, 1, 16}, {2, 4, 4}, {-1, 2, 16}, {2, 4, 4},
		{3, -1, 16}, {-1, 3, 16}, {3, -1, 16}, {-1, 3, 16}};
	GpuCmd cmds[12];
	memset(cmds, 0, sizeof cmds);
	for (int i = 0; i < 12; i++) {
		GpuCmd *c = &cmds[i];
		c->target = does[i].to >= 0 ? b[does[i].to] : NULL, c->src = does[i].from >= 0 ? b[does[i].from] : NULL;
		c->op = c->src != NULL ? GPUCMD_IMAGE : GPUCMD_FILL;
		c->fw = c->fh = c->sw = c->sh = does[i].w, c->a = c->d = 1, c->tint[3] = 1;
	}
	GpuList list = {.cmds = cmds, .count = 12}, once = {.cmds = cmds, .count = 2};
	Gpu_frameNo++;
	bool got[4], good = Gpu_anyReused(&list);
	for (int i = 0; i < 4; i++) {
		got[i] = Gpu_surfaceReplayed(&list, b[i], false);
	}
	good = good && got[0] && !got[1] && !got[2] && got[3] && !Gpu_anyReused(&once) && !Gpu_surfaceReplayed(&once, b[0], true);
	cmds[0].dx = 2; /* shifted: again for the right eye */
	Gpu_frameNo++;
	good = good && Gpu_surfaceReplayed(&once, b[0], true) && !Gpu_surfaceReplayed(&once, b[0], false);
	printf("%d %d %d %d\n%s\n", got[0], got[1], got[2], got[3], good ? "ok" : "FAILED");
	return !good;
}

/* a whole frame's shifts at once are those asked for one by one, with other files read in between */
static int check_relief_shifts(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 160, H = 20 };
	static AS3_PLAIN float all[W * H];
	int bad = 0;
	for (int again = 0; again < 3; again++) {
		all[0] = 77;
		if (Relief_shifts("slope", 0, 4, -2, all, W * H - 1) || Relief_shifts("slope", 1, 4, -2, all, W * H) || Relief_shifts("no such file", 0, 4, -2, all, W * H) || all[0] != 77) {
			printf("an answer for a map that is not there\n"), bad++;
		}
		if (!Relief_shifts("slope", 0, 4, -2, all, W * H)) {
			printf("no answer\n"), bad++;
		}
		Relief_shiftAt("wide", 0, 0, 0, 4, 0, 0), Relief_shiftAt("small", 0, 0, 0, 4, 0, 0);
		for (int i = 0; i < W * H; i++) {
			if (all[i] != Relief_shiftAt("slope", 0, i % W, i / W, 4, -2, 9) && bad++ < 8) {
				printf("at %d %d: %f\n", i % W, i / W, all[i]);
			}
		}
	}
	if (fabsf(all[0] - 4) > 0.03f || fabsf(all[W - 1] + 2) > 0.03f) {
		printf("its ends: %f %f\n", all[0], all[W - 1]), bad++;
	}
	printf(bad == 0 ? "relief_shifts ok\n" : "relief_shifts FAILED\n");
	return bad != 0;
}

/* the pieces of a sheet (Gpu_fieldCells) leave no gap and never overlap: where one ends, the next begins with the same shift,
   at every height. A piece longer than its neighbour had a straight edge beside a bent one: single dots of what lies
   behind it showed in the right eye (Lume, 2026-12-22) */
static int check_field_seams(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { COLS = 37, ROWS = 25 };
	static AS3_PLAIN float grid[ROWS * COLS];
	static GpuFieldCell cell[GPU_FIELD_CELLS];
	int bad = 0, least = GPU_FIELD_CELLS;
	for (int way = 0; way < 4; way++) {
		for (int r = 0; r < ROWS; r++) {
			for (int c = 0; c < COLS; c++) { /* a wavy sheet, one that is flat in parts, a slope, a flat one */
				float wave = 3 * sinf((float)c * 0.31f + (float)r * 0.17f) + 2 * cosf((float)r * 0.23f);
				grid[r * COLS + c] = way == 0 ? wave : way == 1 ? fmaxf(wave, 1) : way == 2 ? 0.1f * (float)c - 0.07f * (float)r : 2;
			}
		}
		GpuField g = {{grid, COLS, ROWS, 20, 0, 10, 10, 0, 0, 0, 0}, 1};
		int n = Gpu_fieldCells(&g, 20, 0, 380, 240, cell, GPU_FIELD_CELLS);
		least = n < least ? n : least;
		if (n < 1 || (way < 2 && n < 20)) {
			printf("way %d: %d pieces\n", way, n), bad++;
		}
		for (float y = 0.5f; y < 240; y += 1) {
			float x = 20, shift = NAN;
			while (x < 380) {
				const GpuFieldCell *q = NULL;
				for (int i = 0; i < n && q == NULL; i++) {
					if (cell[i].x0 == x && cell[i].y0 < y && cell[i].y1 > y) {
						q = &cell[i];
					}
				}
				if (q == NULL) {
					printf("way %d: no piece at %.1f %.1f\n", way, x, y), bad++;
					break;
				}
				float k = (y - q->y0) / (q->y1 - q->y0), left = q->shift[0] + (q->shift[2] - q->shift[0]) * k;
				if (!isnan(shift) && fabsf(left - shift) > 1e-4f && bad++ < 8) {
					printf("way %d at %.1f %.1f: a gap of %f\n", way, x, y, left - shift);
				}
				if (fabsf(left - Gpu_fieldAt(&g, x, y)) > 0.3f && bad++ < 8) {
					printf("way %d at %.1f %.1f: %f, not %f\n", way, x, y, left, Gpu_fieldAt(&g, x, y));
				}
				x = q->x1, shift = q->shift[1] + (q->shift[3] - q->shift[1]) * k;
			}
		}
	}
	if (least != 1) {
		printf("a flat sheet is %d pieces\n", least), bad++;
	}
	printf(bad == 0 ? "field_seams ok\n" : "field_seams FAILED\n");
	return bad != 0;
}

static int check_stereo_field(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[5];
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(b, sizeof b);
	as3_gc_enabled = true;
	enum { W = 160, H = 120, COLS = 11, ROWS = 7 };
	int bad = 0;
	Matrix one = {1, 0, 0, 1, 0, 0};
	Gpu_autoSurfaces = true;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u);
	BitmapData *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u), *half = b[3] = BitmapData_new(50, 80, true, 0xFF000000u), *rest = b[4] = BitmapData_new(50, 80, true, 0xFF000000u);
	BitmapData_pixelsNow(screen), BitmapData_pixelsNow(right), BitmapData_pixelsNow(half), BitmapData_pixelsNow(rest);
	Gpu_stageBitmap(c);
	for (int i = 0; i < 50 * 80; i++) { /* blue is the column, green the row, of both together */
		BitmapData_setPixel32(half, i % 50, i / 50, 0xFF000000u + (uint32_t)(i / 50) * 512 + (uint32_t)(i % 50) * 2);
		BitmapData_setPixel32(rest, i % 50, i / 50, 0xFF000000u + (uint32_t)(i / 50) * 512 + (uint32_t)(i % 50 + 50) * 2);
	}
	static AS3_PLAIN float grid[ROWS * COLS];
	for (int i = 0; i < ROWS * COLS; i++) { /* a ridge that leans, nearer in its middle */
		grid[i] = 5 - 1.5f * (float)(5 - abs(i % COLS - 5)) + 0.5f * (float)(i / COLS);
	}
	for (int f = 1; f <= 32; f++) {
		int way = f / 8; /* 0 the shape, 1 a plane, 2 the slider half way, 3 a box: its top and two sides */
		Stereo_maxShift = way == 2 ? 4 : 8;
		StereoField shape = {grid, COLS, ROWS, 20, 15, 12.3f, 14, 0, 0, 0, (uint32_t)(f & 1)}, flat = {NULL, 0, 0, 0, 0, 0, 0, 3, 0.02f, -0.05f, 0};
		StereoField box = {.planes = 3, .plane = {{-11.8f, 0, 0.16f}, {4.4f, -0.08f, 0}, {-8.4f, 0.08f, 0}}};
		const StereoField *on = way == 1 ? &flat : way >= 3 ? &box : &shape;
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		Stereo_dx = 0;
		BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFFFF0000u);
		Stereo_field(on);
		BitmapData_copyPixels(c, half, Rectangle_new(0, 0, 50, 80), Point_new(30, 20), true);
		BitmapData_copyPixels(c, rest, Rectangle_new(0, 0, 50, 80), Point_new(80, 20), true);
		Stereo_field(NULL);
		BitmapData_copyPixels(c, half, Rectangle_new(0, 0, 50, 10), Point_new(30, 105), true); /* after it: as ever */
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u);
		Gpu_playSoftware(&Gpu_list, right, true);
		if (f % 8 < 6) {
			continue; /* (the canvas is a surface then) */
		}
		GpuField g = {*on, (float)Stereo_maxShift / 8};
		for (int y = 20; y < 100; y++) {
			for (int x = 0; x < W; x++) {
				uint32_t l = BitmapData_getPixel32(screen, x, y), r = BitmapData_getPixel32(right, x, y);
				uint32_t want = x >= 30 && x < 130 ? 0xFF000000u + (uint32_t)(y - 20) * 512 + (uint32_t)(x - 30) * 2 : 0xFFFF0000u;
				float from = (float)x + 0.5f;
				for (int k = 0; k < 60; k++) { /* the place that the shape moves here */
					from = (float)x + 0.5f - Gpu_fieldAt(&g, from, (float)y + 0.5f);
				}
				bool in = from > 31.5f && from < 128.5f, out = from < 28.5f || from > 131.5f;
				bool good = in ? (r >> 16 & 255) == 0 && fabsf((float)(r & 255) - (from - 30.5f) * 2) < 2.5f && abs((int)(r >> 8 & 255) - (y - 20) * 2) <= 2 : !out || r == 0xFFFF0000u;
				if ((l != want || !good) && bad++ < 8) {
					printf("frame %d at %d %d: left %08x, not %08x; right %08x, from %.2f\n", f, x, y, (unsigned)l, (unsigned)want, (unsigned)r, from);
				}
			}
		}
		for (int x = 0; x < W; x++) {
			uint32_t r = BitmapData_getPixel32(right, x, 107), want = x >= 30 && x < 80 ? 0xFF000000u + 2 * 512 + (uint32_t)(x - 30) * 2 : 0xFFFF0000u;
			if (r != want && bad++ < 8) {
				printf("frame %d, after the shape, at %d: %08x, not %08x\n", f, x, (unsigned)r, (unsigned)want);
			}
		}
		if (way >= 3) { /* its faces: they fill the picture, and have the box's shift at each corner */
			GpuFieldFace face[3];
			int n = Gpu_fieldFaces(&g, 30, 20, 130, 100, face);
			float area = 0;
			for (int i = 0; i < n; i++) {
				for (int k = 0; k < face[i].n; k++) {
					const float *p = face[i].at[k], *q = face[i].at[(k + 1) % face[i].n];
					area += (p[0] * q[1] - q[0] * p[1]) / 2;
					if (fabsf(p[2] - Gpu_fieldAt(&g, p[0], p[1])) > 0.01f && bad++ < 8) {
						printf("face %d, corner %d: %.3f, not %.3f\n", i, k, p[2], Gpu_fieldAt(&g, p[0], p[1]));
					}
				}
			}
			if (n != 3 || fabsf(area - 100 * 80) > 1) {
				bad++, printf("%d faces fill %.1f\n", n, area);
			}
			continue;
		}
		/* the pieces: they fill the picture, and say the same shift as the shape */
		static GpuFieldCell cell[GPU_FIELD_CELLS];
		int n = Gpu_fieldCells(&g, 3.5f, 7, 150, 111, cell, GPU_FIELD_CELLS);
		float area = 0;
		for (int i = 0; i < n; i++) {
			const GpuFieldCell *q = &cell[i];
			area += (q->x1 - q->x0) * (q->y1 - q->y0);
			float mid = (q->shift[0] + q->shift[1] + q->shift[2] + q->shift[3]) / 4, is = Gpu_fieldAt(&g, (q->x0 + q->x1) / 2, (q->y0 + q->y1) / 2);
			if (fabsf(mid - is) > 0.3f && bad++ < 8) {
				printf("piece %d of %d has %.3f in its middle, not %.3f\n", i, n, mid, is);
			}
		}
		if (fabsf(area - 146.5f * 104) > 1 || (way == 1 && n != 1)) {
			bad++, printf("%d pieces fill %.1f\n", n, area);
		}
	}
	printf("%d wrong\n", bad);
	if (bad) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @stereo_picture */
static int check_stereo_picture(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[7]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u), *small = b[3] = BitmapData_new(60, 20, true, 0xFF0000FFu), *wide = b[4] = BitmapData_new(W, 20, true, 0xFF0000FFu);
	BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(small); BitmapData_pixelsNow(wide); Gpu_stageBitmap(c);
	BitmapData_fillRect(small, Rectangle_new(24, 0, 12, 20), 0xFF00FF00u); BitmapData_fillRect(wide, Rectangle_new(80, 0, 12, 20), 0xFF00FF00u);
	/* the depth maps: depth_files(). Near the side of the canvas something stands before the ground (2026-12-04): the ground goes on beyond the side, not the thing */
	BitmapData *side = b[5] = BitmapData_new(W, 6, true, 0xFF0000FFu); BitmapData_pixelsNow(side); BitmapData_fillRect(side, Rectangle_new(5, 0, 8, 6), 0xFF00FF00u);
	BitmapData *slope = b[6] = BitmapData_new(W, 20, true, 0xFF000000u); BitmapData_pixelsNow(slope); for (int i = 0; i < W * 20; i++) BitmapData_setPixel32(slope, i % W, i / W, 0xFF000000u + (uint32_t)(i % W)); /* (its blue is the place) */
	Stereo_maxShift = 8; if (Relief_picture("no", 0, 60, 20, 4, 0) || Relief_picture("small", 2, 60, 20, 4, 0) || Relief_picture("small", 0, 61, 20, 4, 0) || Stereo_hasPicture()) { return 1; }
	for (int f = 1; f <= 48; f++) {
		int way = f / 12; /* 0 plain, 1 fading, 2 the slider half way, 3 the second frame */ int far = way == 2 ? 2 : 4; Stereo_maxShift = way == 2 ? 4 : 8;
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0; BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF800000u);
		ColorTransform fade = ColorTransform_new(1, 1, 1, way == 1 ? 0.25 + f % 12 * 0.05 : 1, 0, 0, 0, 0); Matrix to = {1, 0, 0, 1, 20, 30};
		Relief_picture("small", way == 3, 60, 20, 4, 0); BitmapData_draw(c, small, &to, way == 1 ? &fade : NULL, NULL, NULL, false); Stereo_lie();
		Relief_picture("wide", way == 3, W, 20, 4, 0); BitmapData_copyPixels(c, wide, Rectangle_new(0, 0, W, 20), Point_new(0, 60), true); Stereo_lie();
		Relief_picture("side", 0, W, 6, 4, 0); BitmapData_copyPixels(c, side, Rectangle_new(0, 0, W, 6), Point_new(0, 112), true); Stereo_lie();
		Relief_picture("slope", 0, W, 20, 4, 0); BitmapData_copyPixels(c, slope, Rectangle_new(0, 0, W, 20), Point_new(0, 0), true); Stereo_lie();
		BitmapData_copyPixels(c, small, Rectangle_new(0, 0, 60, 20), Point_new(20, 90), true); /* (after Stereo_lie: flat) */
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 6) { continue; }
		uint32_t blue = BitmapData_getPixel32(screen, 21, 35), green = BitmapData_getPixel32(screen, 45, 35); if (way != 1 && (blue != 0xFF0000FFu || green != 0xFF00FF00u)) { bad++; } if (way == 1 && (blue == 0xFF0000FFu || blue == 0xFF800000u)) { bad++; }
		for (int i = 0; i < W * H; i++) for (int eye = 0; eye < 2; eye++) { int x = i % W, y = i / W, dx = eye ? far : 0; uint32_t want = 0xFF800000u, is = BitmapData_getPixel32(eye ? right : screen, x, y);
			if (y < 20) { double from = eye ? (x - far) / (1 - far / 159.0) : x; want = eye && from < 0 ? is : fabs((double)(is & 255) - from) <= (eye ? 1.1 : 0) ? is : 0xFF000000u + (uint32_t)(from + 0.5); }
			if (y >= 30 && y < 50) { want = x >= 44 && x < 56 ? green : x >= 20 + dx && x < 80 + (way == 3 ? 0 : dx) ? blue : want; } /* (the green block has the shift 0) */
			if (y >= 60 && y < 80) { want = x >= 80 && x < 92 ? 0xFF00FF00u : 0xFF0000FFu; } /* from side to side */
			if (y >= 90 && y < 110) { want = x >= 44 && x < 56 ? 0xFF00FF00u : x >= 20 && x < 80 ? 0xFF0000FFu : want; }
			if (y >= 112 && y < 118) { want = x >= 5 && x < 13 ? 0xFF00FF00u : 0xFF0000FFu; }
			if (is != want && bad++ < 8) { printf("frame %d, eye %d, %d %d: %08x, not %08x\n", f, eye, x, y, (unsigned)is, (unsigned)want); } }
	}
	printf("%d wrong\n", bad);
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @stereo_many */
static int check_stereo_many(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[4]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 320, H = 240; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 8;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u), *tile = b[3] = BitmapData_new(16, 16, true, 0xFF00FF00u);
	BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(tile); BitmapData_setPixel32(tile, 8, 8, 0xFF0000FFu); Gpu_stageBitmap(c);
	for (int f = 1; f <= 30; f++) {
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0; BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF800000u);
		for (int i = 0; i < 88; i++) {
			Stereo_picture(&(StereoDepth){.key = i == 87 ? 1001 : (uint32_t)(i + f / 4 * 7), .values = depth_mid, .w = 16, .h = 16, .farthest = 6, .nearest = -3, .level = 3});
			BitmapData_copyPixels(c, tile, Rectangle_new(0, 0, 16, 16), Point_new(10 + i % 11 * 28, 10 + i / 11 * 28), true); Stereo_lie(); }
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 6) { continue; }
		for (int i = 0; i < 88; i++) for (int eye = 0; eye < 2; eye++) { int x = 10 + i % 11 * 28 + (eye ? 3 : 0), y = 10 + i / 11 * 28; BitmapData *at = eye ? right : screen;
			if ((BitmapData_getPixel32(at, x, y) != 0xFF00FF00u || BitmapData_getPixel32(at, x + 15, y) != 0xFF00FF00u || BitmapData_getPixel32(at, x - 1, y) != 0xFF800000u || BitmapData_getPixel32(at, x + 16, y) != 0xFF800000u || BitmapData_getPixel32(at, x + 8, y + 8) != 0xFF0000FFu) && bad++ < 6) { printf("frame %d, eye %d, picture %d\n", f, eye, i); } }
	}
	printf("%d wrong\n", bad);
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @relief */
static int check_relief(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[5]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 8;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u), *sheet = b[3] = BitmapData_new(24, 16, true, 0), *plain = b[4] = BitmapData_new(W, H, false, 0xFF800000u);
	BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(sheet); BitmapData_pixelsNow(plain); Gpu_stageBitmap(c);
	for (int i = 0; i < 64; i++) BitmapData_setPixel32(sheet, 8 + i % 8, i / 8, 0xFF0000F0u + (uint32_t)(i % 8)), BitmapData_setPixel32(sheet, 16 + i % 8, i / 8, 0xFF00FF00u); /* tile 1 the ground, tile 2 a block */
	for (int i = 0; i < RELIEF_MAP * RELIEF_MAP; i++) relief_map[i] = i % 7 == 3 && i / RELIEF_MAP % 3 == 1 ? 2 : 1; /* (relief_block) */
	Relief r = {.map = relief_map, .sheet = sheet, .tileW = 8, .tileH = 8, .cols = RELIEF_MAP, .rows = RELIEF_MAP, .tile = relief_tile, .depth = "rooms", .first = 0, .across = 9, .farthest = 3, .nearest = 0, .floor = 3};
	if (Relief_at(&r, 4, 4) != 3 || Relief_at(&r, 3 * 8 + 4, 7 * 8 + 4) != (relief_map[7 * RELIEF_MAP + 3] == 2 ? 0 : 3) || Relief_at(&r, 170, 170) != 3 || Relief_at(&r, -5, 4) != 3) { return 1; }
	for (int f = 1; f <= 40; f++) {
		int x = f < 14 ? 0 : f < 34 ? -(f * 11) % (RELIEF_MAP * 8 - W) : W - RELIEF_MAP * 8, y = -(f * 5) % (RELIEF_MAP * 8 - H); if (f == 20) { for (int i = 0; i < RELIEF_MAP * RELIEF_MAP; i++) if (i % 5 == 0) { relief_map[i] = 1; } } /* some blocks are gone, the depth map stays */
		Gpu_recording = false; for (int i = 0; i < RELIEF_MAP * RELIEF_MAP; i++) BitmapData_copyPixels(plain, sheet, Rectangle_new(relief_map[i] * 8, 0, 8, 8), Point_new(x + i % RELIEF_MAP * 8, y + i / RELIEF_MAP * 8), true);
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0; BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF800000u); Relief_draw(c, &r, x, y);
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (f < 6) { continue; }
		for (int i = 0; i < W * H; i++) { uint32_t p = BitmapData_getPixel32(plain, i % W, i / W), l = BitmapData_getPixel32(screen, i % W, i / W), e = BitmapData_getPixel32(right, i % W, i / W);
			bool block = p == 0xFF00FF00u; /* (a block's shift is 0, the ground's 3) */ int mx = i % W - x, my = i / W - y; if (mx >= 160 && mx < 200 && my >= 160 && my < 200) { if (l != p || (e & 0xFFFFFFF0u) != ((e & 0xFF00u) != 0 ? 0xFF00FF00u & 0xFFFFFFF0u : 0xFF0000F0u)) { bad++; } continue; } /* (the room without: all of it moves) */
			if ((l != p || (block ? e != p : (e & 0xFFFFFFF0u) != 0xFF0000F0u)) && bad++ < 6) { printf("frame %d, %d %d: plain %08x, left %08x, right %08x\n", f, i % W, i / W, (unsigned)p, (unsigned)l, (unsigned)e); } }
	}
	printf("%d wrong\n", bad);
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @stereo_cleared */
static int check_stereo_cleared(int argc, char **argv)
{
	(void)argc, (void)argv;
	static BitmapData *b[6]; as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	const int W = 160, H = 120; int bad = 0; Matrix one = {1, 0, 0, 1, 0, 0}; Gpu_autoSurfaces = true; Stereo_maxShift = 8;
	BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *right = b[1] = BitmapData_new(W, H, false, 0xFF000000u), *c = b[2] = BitmapData_new(W, H, true, 0xFF000000u);
	BitmapData *helper = b[3] = BitmapData_new(W, H, true, 0), *man = b[4] = BitmapData_new(8, 8, true, 0xFF00FF00u), *back = b[5] = BitmapData_new(W, H, true, 0xFF404040u);
	BitmapData_pixelsNow(screen); BitmapData_pixelsNow(right); BitmapData_pixelsNow(helper); BitmapData_pixelsNow(man); BitmapData_setPixel32(man, 1, 1, 0xFF00FFFFu); BitmapData_pixelsNow(back); BitmapData_setPixel32(back, 0, 0, 0xFF414141u); Gpu_stageBitmap(c);
	for (int f = 1; f <= 20; f++) {
		Gpu_beginFrame(screen); Gpu_recording = true; Stereo_dx = 0;
		if (f <= 12) {
			BitmapData_fillRect(helper, Rectangle_new(0, 0, W, H), 0xFF000000u); BitmapData_copyPixels(c, helper, Rectangle_new(0, 0, W, H), Point_new(0, 0), true);
			BitmapData_fillRect(helper, Rectangle_new(0, 0, W, H), 0xFFACACA6u); BitmapData_copyPixels(c, helper, Rectangle_new(0, 0, W, H), Point_new(0, 0), false);
		} else { BitmapData_copyPixels(c, back, Rectangle_new(0, 0, W, H), Point_new(0, 0), false); }
		int32_t was = Stereo_enter(1); BitmapData_copyPixels(c, man, Rectangle_new(0, 0, 8, 8), Point_new(50, 40), true); Stereo_leave(was);
		bool flash = f >= 5 && f < 10; uint32_t white = 0x00FFFFFFu | (uint32_t)(f * 20) << 24; /* a flash or fade: the helper is translucent */
		if (flash) { BitmapData_fillRect(helper, Rectangle_new(0, 0, W, H), white), BitmapData_copyPixels(c, helper, Rectangle_new(0, 0, W, H), Point_new(0, 0), true); }
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); BitmapData_fillRect(right, Rectangle_new(0, 0, W, H), 0xFF000000u); Gpu_playSoftware(&Gpu_list, right, true);
		if (helper->gpuSurface) { bad++; }
		if (f < 4) { continue; }
		if (flash) {
			uint32_t man1 = BitmapData_blendOver(white, 0xFF00FFFFu, false), back1 = BitmapData_blendOver(white, 0xFFACACA6u, false);
			uint32_t g[5] = {BitmapData_getPixel32(screen, 51, 41), BitmapData_getPixel32(right, 59, 41), BitmapData_getPixel32(right, 51, 41), BitmapData_getPixel32(screen, 0, 0), BitmapData_getPixel32(screen, W - 1, H - 1)};
			if ((g[0] != man1 || g[1] != man1 || g[2] != back1 || g[3] != back1 || g[4] != back1) && bad++ < 5) { printf("flash, frame %d: %08x %08x %08x %08x %08x, wanted %08x and %08x\n", f, (unsigned)g[0], (unsigned)g[1], (unsigned)g[2], (unsigned)g[3], (unsigned)g[4], (unsigned)man1, (unsigned)back1); }
			continue;
		}
		uint32_t behind = f <= 12 ? 0xFFACACA6u : 0xFF404040u, l = BitmapData_getPixel32(screen, 51, 41), r = BitmapData_getPixel32(right, 59, 41), e = BitmapData_getPixel32(right, 51, 41);
		if ((l != 0xFF00FFFFu || r != 0xFF00FFFFu || e != behind) && bad++ < 5) { printf("frame %d: left %08x, right %08x, behind it %08x\n", f, (unsigned)l, (unsigned)r, (unsigned)e); }
	}
	printf("the canvas is a surface %d, the helper %d, %d wrong\n", c->gpuSurface, helper->gpuSurface, bad);
	if (bad || !c->gpuSurface) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @stereo_ripple */
static int check_stereo_ripple(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int W = 64, H = 24; int bad = 0; Stereo_maxShift = 8;
	BitmapData *surf = BitmapData_new(W, H, true, 0), *screen = BitmapData_new(W, H, false, 0xFF000000u), *map = BitmapData_new(W, H, true, 0xFF808080u);
	BitmapData_pixelsNow(surf); BitmapData_pixelsNow(screen); BitmapData_pixelsNow(map); Rectangle all = Rectangle_new(0, 0, W, H);
	NativeDisplacementMapFilter f = {map, {0, 0}, 1, 2, 32, 32, "color", 0, 0}; /* (a map that moves nothing) */
	for (int side = 0; side < 2; side++) {
		Gpu_beginFrame(screen); Gpu_recording = true; surf->gpuSurface = true; Stereo_dx = 0;
		BitmapData_fillRect(screen, all, 0xFF000000u);
		for (int x = 0; x < W; x++) BitmapData_fillRect(surf, Rectangle_new(x, 0, 1, H), 0xFF0000FFu | (uint32_t)(x * 4) << 16);
		BitmapData_applyDisplacementFilter(surf, surf, all, Point_new(0, 0), &f);
		int32_t was = Stereo_enter(side ? 1.0f : -1.0f);
		BitmapData_copyPixels(screen, surf, Rectangle_new(16, 0, 8, H), Point_new(side ? -8 : W, 0), true);
		Stereo_leave(was); Gpu_recording = false;
		for (int eye = 0; eye < 2; eye++) {
			Gpu_playSoftware(&Gpu_list, screen, eye == 1);
			for (int x = 0; x < W; x++) {
				int at = side ? x : x - (W - 8); uint32_t want = eye == 1 && at >= 0 && at < 8 ? 0xFF0000FFu | (uint32_t)((16 + at) * 4) << 16 : 0xFF000000u, got = BitmapData_getPixel32(screen, x, 5);
				if (got != want && bad++ < 5) { printf("side %d, eye %d, column %d: %08x, not %08x\n", side, eye, x, (unsigned)got, (unsigned)want); }
			}
		}
	}
	printf("%d wrong\n", bad);
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}
