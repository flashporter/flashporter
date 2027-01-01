/* The real 3DS profiler, with a clock under the test's control. */
static uint64_t testTicks;
#define svcGetSystemTick() testTicks
#define CPU_TICKS_PER_MSEC 1000.0
#define u64 uint64_t
#include "platform/3ds/gpu_profile.h"
#undef u64
#undef CPU_TICKS_PER_MSEC
#undef svcGetSystemTick

/* @gpu_samples: only the final 60 frames of each normal window are timed. */
static int check_gpu_samples(int argc, char **argv)
{
	(void)argc, (void)argv;
	char line[700];
	for (int window = 0; window < 2; window++) {
		for (int i = 0; i < 600; i++) {
			Gpu3ds_profiling = window != 0 || i >= 540;
			prof_begin();
			prof_to(PROF_IMAGE);
			testTicks += 2000;
			profCmds[0][PROF_IMAGE] += 2;
			profQuads[0] += 3;
			prof_to(PROF_OTHER);
			profOn = false;
		}
		Gpu3ds_profReport(line, sizeof line);
		if (!strstr(line, "left eye 2.00 ms (3 quads): image 2.00/2")) {
			printf("wrong sample or counter divisor: %s\n", line);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @smooth_exact: a smoothed, scaled draw on the CPU gives the numbers of the plain bilinear formula (its short ways and its one
   division for three channels change nothing), and so does a masked copy */
static int check_smooth_exact(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t seed = 7;
	for (int round = 0; round < 60; round++) {
		BitmapData *s = BitmapData_new(13, 11, round % 5 != 0, 0), *d = BitmapData_new(24, 20, true, 0);
		for (int i = 0; i < 13 * 11; i++) {
			seed = seed * 1664525u + 1013904223u;
			uint32_t v = seed ^ seed >> 13, kind = v >> 5 & 3;
			if (round % 3 == 1) { /* pieces of one colour, five pixels wide: drawn as runs */
				v = (uint32_t)(i % 13 / 5 * 7919 + i / 13 / 4 * 104729 + round * 31) * 2654435761u, kind = v >> 5 & 3;
			}
			BitmapData_setPixel32(s, i % 13, i / 13, kind == 0 ? 0 : kind == 1 ? 0xFF336699u : kind == 2 ? 0x00336699u | v << 24 : v * 2654435761u);
		}
		Matrix m = Matrix_new();
		m.a = 0.4 + 0.05 * (round % 25), m.d = 0.5 + 0.07 * (round % 17), m.tx = 0.37 * (round % 7), m.ty = 0.21 * (round % 9);
		if (round % 4 == 2) {
			m.a = 1, m.d = round % 8 == 2 ? 1 : m.d; /* (steps of a whole pixel) */
		}
		BitmapData_draw(d, s, &m, NULL, NULL, NULL, true);
		for (int y = 0; y < 20; y++) {
			for (int x = 0; x < 24; x++) {
				Number fx = (x + 0.5 - m.tx) / m.a - 0.5, fy = (y + 0.5 - m.ty) / m.d - 0.5;
				uint32_t want = 0;
				if (fx + 0.5 >= 0 && fx + 0.5 < 13 && fy + 0.5 >= 0 && fy + 0.5 < 11) {
					int32_t ix = (int32_t)floor(fx * 65536.0), iy = (int32_t)floor(fy * 65536.0);
					ix = ix < 0 ? 0 : ix > 12 << 16 ? 12 << 16 : ix, iy = iy < 0 ? 0 : iy > 10 << 16 ? 10 << 16 : iy;
					uint32_t wx = (uint32_t)ix >> 8 & 255, wy = (uint32_t)iy >> 8 & 255, w[4] = {(256 - wx) * (256 - wy), wx * (256 - wy), (256 - wx) * wy, wx * wy};
					uint32_t p[4], aw = 0, sum[3] = {0}, all = 255;
					for (int k = 0; k < 4; k++) {
						int sx = (ix >> 16) + (k & 1), sy = (iy >> 16) + (k >> 1);
						p[k] = BitmapData_getPixel32(s, sx > 12 ? 12 : sx, sy > 10 ? 10 : sy);
						all &= p[k] >> 24, aw += (p[k] >> 24) * w[k];
					}
					aw >>= 8;
					for (int k = 0; k < 4; k++)
						for (int c = 0; c < 3; c++)
							sum[c] += (p[k] >> (8 * c) & 255) * (all == 255 ? w[k] : (p[k] >> 24) * w[k] >> 8);
					if (all == 255) {
						want = 0xFF000000u | (sum[2] >> 16) << 16 | (sum[1] >> 16) << 8 | sum[0] >> 16;
					} else if (aw >> 8 != 0) {
						want = aw >> 8 << 24 | sum[2] / aw << 16 | sum[1] / aw << 8 | sum[0] / aw;
					}
				}
				uint32_t got = BitmapData_getPixel32(d, x, y);
				if (got != want && got >> 24 != 0) {
					printf("round %d, %d %d: %08X, expected %08X\n", round, x, y, (unsigned)got, (unsigned)want);
					return 1;
				}
				if (got >> 24 != want >> 24) {
					printf("round %d, %d %d: alpha of %08X, expected %08X\n", round, x, y, (unsigned)got, (unsigned)want);
					return 1;
				}
			}
		}
		BitmapData *mask = BitmapData_new(13, 11, true, 0), *cut = BitmapData_new(13, 11, true, 0);
		for (int i = 0; i < 13 * 11; i++) {
			seed = seed * 1664525u + 1013904223u;
			BitmapData_setPixel32(mask, i % 13, i / 13, (seed >> 9 & 3) == 0 ? 0 : (seed >> 9 & 3) == 1 ? 0xFF000000u : seed);
		}
		BitmapData_copyPixelsMasked(cut, s, Rectangle_new(0, 0, 13, 11), Point_new(0, 0), mask, Point_new(0, 0), false);
		for (int i = 0; i < 13 * 11; i++) {
			uint32_t p = BitmapData_getPixel32(s, i % 13, i / 13), ma = BitmapData_getPixel32(mask, i % 13, i / 13) >> 24;
			uint32_t got = BitmapData_getPixel32(cut, i % 13, i / 13), a = ((p >> 24) * ma + 127) / 255;
			if (got >> 24 != a || (a != 0 && (got ^ p) << 8 != 0)) {
				printf("round %d, pixel %d: masked %08X, expected alpha %u of %08X\n", round, i, (unsigned)got, (unsigned)a, (unsigned)p);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @field_faces: the parts of a picture on the faces of a body cover it once, and each has its face's shift: the largest one */
static int check_field_faces(int argc, char **argv)
{
	(void)argc, (void)argv;
	GpuField g = {.scale = 2};
	g.f.planes = 3;
	const float planes[3][3] = {{4, 0, 0.1f}, {1, 0.2f, 0}, {9, -0.2f, 0}};
	memcpy(g.f.plane, planes, sizeof planes);
	for (int i = 0; i < 200; i++) {
		float x0 = (float)(i * 7 % 60), y0 = (float)(i * 11 % 50), x1 = x0 + 1 + (float)(i % 23), y1 = y0 + 1 + (float)(i % 17), area = 0;
		GpuFieldFace face[3];
		int n = Gpu_fieldFaces(&g, x0, y0, x1, y1, face);
		for (int f = 0; f < n; f++) {
			for (int k = 0; k < face[f].n; k++) {
				const float *a = face[f].at[k], *b = face[f].at[(k + 1) % face[f].n];
				area += (a[0] * b[1] - b[0] * a[1]) / 2;
				if (fabsf(a[2] - Gpu_fieldAt(&g, a[0], a[1])) > 0.01f) {
					printf("picture %d face %d: shift %g, expected %g\n", i, f, (double)a[2], (double)Gpu_fieldAt(&g, a[0], a[1]));
					return 1;
				}
			}
		}
		if (fabsf(area - (x1 - x0) * (y1 - y0)) > 0.05f) {
			printf("picture %d: %d faces cover %g of %g\n", i, n, (double)area, (double)((x1 - x0) * (y1 - y0)));
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @gpu_kept: a tinted picture (an alpha offset: drawn on the CPU) that is the same in the next frames is drawn once and kept;
   another tint or other pixels make it anew */
static int check_gpu_kept(int argc, char **argv)
{
	(void)argc, (void)argv;
	extern int Gpu_bakesKept;
	BitmapData *screen = BitmapData_new(32, 32, false, 0);
	BitmapData *s = BitmapData_new(4, 4, true, 0xFF204060u);
	BitmapData_setPixel32(s, 1, 1, 0xFF000000u);
	Matrix m = Matrix_new();
	m.a = m.d = 2, m.tx = 3, m.ty = 5;
	ColorTransform ct = {.redMultiplier = 0.5, .greenMultiplier = 0.5, .blueMultiplier = 0.5, .alphaMultiplier = 1, .redOffset = 128, .alphaOffset = 1};
	const struct { int kept; uint32_t pixel; } want[7] = {{0, 0xFF902030u}, {0, 0xFF902030u}, {1, 0xFF902030u}, {2, 0xFF902030u},
		{2, 0xFF502030u}, {3, 0xFF902030u}, {3, 0xFF80FF80u}};
	for (int f = 0; f < 7; f++) {
		ct.redOffset = f == 4 ? 64 : 128; /* frame 4: another tint */
		if (f == 6) {
			BitmapData_fillRect(s, Rectangle_new(0, 0, 4, 4), 0xFF00FF00u); /* frame 6: other pixels */
			ct.greenMultiplier = 1, ct.blueOffset = 128;
		}
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		Gpu_draw(screen, s, &m, &ct, NULL, NULL, false);
		Gpu_recording = false;
		if (Gpu_list.count < 1) {
			printf("frame %d: nothing recorded\n", f);
			return 1;
		}
		const GpuCmd *c = &Gpu_list.cmds[Gpu_list.count - 1];
		uint32_t p = BitmapData_getPixel32(c->src, 0, 0);
		if (Gpu_bakesKept != want[f].kept || p != want[f].pixel || c->sw != 8 || c->sh != 8 || c->tx != 3 || c->ty != 5) {
			printf("frame %d: kept %d (wanted %d), pixel %08X (wanted %08X), %g x %g at %g, %g\n", f, Gpu_bakesKept, want[f].kept, (unsigned)p,
				(unsigned)want[f].pixel, c->sw, c->sh, c->tx, c->ty);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @gfx_offset_draw: a picture drawn with colour offsets is recorded as itself, its offsets in the command, and played as the
   CPU draws it; an alpha offset (but a shadow's), a multiplier above 1 and overlay are still made on the CPU. Until 2026-12-22 all
   were: a tinted picture that moves was drawn and uploaded at every frame (Lume's first scene) */
static int check_gfx_offset_draw(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *s = BitmapData_new(9, 7, true, 0);
	for (int i = 0; i < 63; i++) {
		BitmapData_setPixel32(s, i % 9, i / 9, i % 5 == 0 ? 0 : (uint32_t)(i % 7 == 0 ? 0x80 : 0xFF) << 24 | (uint32_t)(i * 263167) % 0xFFFFFFu);
	}
	const struct { ColorTransform ct; const char *blend; bool gpu; } want[11] = {
		{ColorTransform_new(1, 1, 1, 1, 60, 60, 60, 0), NULL, true}, {ColorTransform_new(0.5, 0.6, 0.7, 0.5, 40, -30, 0, 0), NULL, true},
		{ColorTransform_new(1, 0.2, 1, 1, -90, -20, 0, 0), "add", true}, {ColorTransform_new(1, 1, 1, 1, 60, 0, 0, -40), NULL, false},
		{ColorTransform_new(1.5, 1, 1, 1, 60, 0, 0, 0), NULL, false}, {ColorTransform_new(1, 1, 1, 1, 60, 0, 0, 0), "overlay", false},
		{ColorTransform_new(0, 0, 0, 0.8, 1, 1, 1, -100), "multiply", true}, {ColorTransform_new(1, 1, 1, 1, 60, 0, 0, 0), "multiply", true},
		/* a blurred strip in one colour taken away: the green lines of Waterlollies' credits stayed blue (Azahar, 2026-12-31) */
		{ColorTransform_new(0, 0, 0, 1, 0, 0, 255, 0), "subtract", true}, {ColorTransform_new(0.5, 0.6, 0.7, 0.8, 40, 30, 0, 0), "lighten", true},
		{ColorTransform_new(1, 0.5, 1, 1, -40, 0, 20, 0), "difference", true}};
	for (int f = 0; f < 11; f++) {
		BitmapData *screen = BitmapData_new(32, 32, false, 0xFF335577u), *cpu = BitmapData_new(32, 32, false, 0xFF335577u);
		Matrix m = Matrix_new();
		m.a = 1.5, m.b = 0.25, m.c = -0.25, m.d = 1.5, m.tx = 5 + f, m.ty = 4;
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		Gpu_draw(screen, s, &m, &want[f].ct, want[f].blend, NULL, false);
		Gpu_recording = false;
		if (Gpu_list.count < 1 || (Gpu_list.cmds[Gpu_list.count - 1].src == s) != want[f].gpu) {
			printf("draw %d: %s\n", f, want[f].gpu ? "made on the CPU" : "recorded, but the console cannot draw it");
			return 1;
		}
		Gpu_playSoftware(&Gpu_list, screen, false);
		BitmapData_draw(cpu, s, &m, &want[f].ct, want[f].blend, NULL, false);
		for (int i = 0; i < 32 * 32 && want[f].gpu; i++) {
			uint32_t p = BitmapData_getPixel32(screen, i % 32, i / 32), q = BitmapData_getPixel32(cpu, i % 32, i / 32);
			int far = 0;
			for (int k = 0; k < 32; k += 8) {
				far = abs((int)(p >> k & 255) - (int)(q >> k & 255)) > far ? abs((int)(p >> k & 255) - (int)(q >> k & 255)) : far;
			}
			if (far > 1) { /* (the command holds floats) */
				printf("draw %d, %d %d: %08X, the CPU draws %08X\n", f, i % 32, i / 32, (unsigned)p, (unsigned)q);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @mask_layers: a masked picture put together from two GPU surfaces (Gpu_maskLayer) is the one the CPU makes; a surface is
   given out once in a frame; none for a target that is not recorded, for something too large, after there was no room, or
   when the platform has it off; unused ones go */
static int maskAsked;
static bool mask_no_room(int w, int h, bool opaque)
{
	(void)w, (void)h, (void)opaque;
	maskAsked++;
	return false;
}

static int check_mask_layers(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(64, 48, false, 0xFF204060u), *want = BitmapData_new(64, 48, false, 0xFF204060u), *cut = BitmapData_new(30, 20, true, 0);
	BitmapData *s = BitmapData_new(30, 20, true, 0), *mask = BitmapData_new(30, 20, true, 0), *plain = BitmapData_new(30, 20, true, 0);
	uint32_t seed = 5;
	for (int i = 0; i < 600; i++) {
		seed = seed * 1664525u + 1013904223u;
		BitmapData_setPixel32(s, i % 30, i / 30, 0xFF000000u | seed >> 8);
		BitmapData_setPixel32(mask, i % 30, i / 30, i % 30 > 4 && i / 30 < 15 && (seed >> 5 & 3) != 0 ? 0xFF000000u : 0);
	}
	BitmapData_copyPixelsMasked(cut, s, Rectangle_new(0, 0, 30, 20), Point_new(0, 0), mask, Point_new(0, 0), false);
	BitmapData_copyPixels(want, cut, Rectangle_new(0, 0, 30, 20), Point_new(7, 9), true);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	if (Gpu_maskLayer(screen, 31, 21) != NULL) {
		printf("a layer though it is off\n");
		return 1;
	}
	Gpu_maskLayers = true;
	for (int f = 0; f < 3; f++) { /* (the surfaces are used again: what was in them is gone) */
		Gpu_beginFrame(screen);
		BitmapData_fillRect(screen, Rectangle_new(0, 0, 64, 48), 0xFF204060u);
		if (f == 1) {
			BitmapData *big = Gpu_maskLayer(screen, 60, 40);
			BitmapData_fillRect(big, Rectangle_new(0, 0, 60, 40), 0xFFFFFFFFu);
		}
		BitmapData *below = Gpu_maskLayer(screen, 31, 21), *above = Gpu_maskLayer(screen, 31, 21);
		if (below == NULL || above == NULL || below == above || !below->gpuSurface || below->width < 31 || below->height < 21) {
			printf("frame %d: no two layers\n", f);
			return 1;
		}
		Matrix one = Matrix_new(), there = Matrix_new();
		there.tx = 7, there.ty = 9;
		Rectangle all = Rectangle_new(0, 0, 31, 21), to = Rectangle_new(7, 9, 30, 20);
		BitmapData_draw(below, s, &one, NULL, NULL, NULL, false);
		BitmapData_draw(above, mask, &one, NULL, NULL, NULL, false);
		BitmapData_draw(below, above, NULL, NULL, "alpha", &all, false);
		BitmapData_draw(screen, below, &there, NULL, NULL, &to, true);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		for (int i = 0; i < 64 * 48; i++) {
			uint32_t got = BitmapData_getPixel32(screen, i % 64, i / 64), w = BitmapData_getPixel32(want, i % 64, i / 64);
			if (got != w) {
				printf("frame %d, %d %d: %08X, the CPU makes %08X\n", f, i % 64, i / 64, (unsigned)got, (unsigned)w);
				return 1;
			}
		}
		Gpu_recording = true;
	}
	/* 24 masks in one frame, each shape's layer given back when it is used (2026-12-22: only 6 had room, Lume's title has more) */
	Gpu_beginFrame(screen);
	BitmapData_fillRect(screen, Rectangle_new(0, 0, 64, 48), 0xFF204060u);
	BitmapData_fillRect(want, Rectangle_new(0, 0, 64, 48), 0xFF204060u);
	for (int i = 0; i < 24; i++) {
		int x = i * 7 % 34, y = i * 5 % 28;
		BitmapData *below = Gpu_maskLayer(screen, 31, 21), *above = below != NULL ? Gpu_maskLayer(screen, 31, 21) : NULL;
		if (above == NULL) {
			printf("no layers for mask %d\n", i);
			return 1;
		}
		Matrix one = Matrix_new(), there = Matrix_new(), turned = Matrix_new();
		there.tx = x, there.ty = y;
		turned.d = i % 2 ? -1 : 1, turned.ty = i % 2 ? 20 : 0; /* (every second mask upside down: no two alike) */
		BitmapData *shape = BitmapData_new(30, 20, true, 0);
		for (int k = 0; k < 600; k++) {
			BitmapData_setPixel32(shape, k % 30, k / 30, BitmapData_getPixel32(mask, k % 30, i % 2 ? 19 - k / 30 : k / 30));
		}
		Rectangle all = Rectangle_new(0, 0, 31, 21), to = Rectangle_new(x, y, 30, 20);
		BitmapData_draw(below, s, &one, NULL, NULL, NULL, false);
		BitmapData_draw(above, mask, &turned, NULL, NULL, NULL, false);
		BitmapData_draw(below, above, NULL, NULL, "alpha", &all, false);
		Gpu_maskDone(above);
		BitmapData_draw(screen, below, &there, NULL, NULL, &to, true);
		BitmapData_copyPixelsMasked(cut, s, Rectangle_new(0, 0, 30, 20), Point_new(0, 0), shape, Point_new(0, 0), false);
		BitmapData_copyPixels(want, cut, Rectangle_new(0, 0, 30, 20), Point_new(x, y), true);
	}
	Gpu_recording = false;
	Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
	for (int i = 0; i < 64 * 48; i++) {
		uint32_t got = BitmapData_getPixel32(screen, i % 64, i / 64), w = BitmapData_getPixel32(want, i % 64, i / 64);
		if (got != w) {
			printf("24 masks, %d %d: %08X, the CPU makes %08X\n", i % 64, i / 64, (unsigned)got, (unsigned)w);
			return 1;
		}
	}
	Gpu_recording = true;
	if (Gpu_maskLayer(plain, 8, 8) != NULL || Gpu_maskLayer(screen, 513, 8) != NULL || Gpu_maskLayer(screen, 8, 0) != NULL) {
		printf("a layer where there is none\n");
		return 1;
	}
	Gpu_beginFrame(screen);
	BitmapData *first = Gpu_maskLayer(screen, 31, 21);
	int n = 1;
	while (n < 100 && Gpu_maskLayer(screen, 31, 21) != NULL) {
		n++;
	}
	Gpu_beginFrame(screen);
	if (n == 100 || Gpu_maskLayer(screen, 31, 21) != first) {
		printf("%d layers in a frame, or not the same one again\n", n);
		return 1;
	}
	for (int f = 0; f < 400; f++) {
		Gpu_beginFrame(screen);
	}
	Gpu_surfaceRoom = mask_no_room;
	if (Gpu_maskLayer(screen, 31, 21) != NULL) { /* (the old ones are gone: a new one would be needed) */
		printf("a layer though there is no room\n");
		return 1;
	}
	Gpu_surfaceRoom = NULL;
	Gpu_beginFrame(screen);
	/* the console makes room between two frames: 120 frames were waited, Prowlies' masks on the CPU, 100 ms each (Azahar, 2026-12-25) */
	BitmapData *small = Gpu_maskLayer(screen, 31, 21);
	if (small == NULL) {
		printf("not tried again in the next frame\n");
		return 1;
	}
	/* never any room: asked less and less often; what nobody uses gives its room back for it */
	Gpu_surfaceRoom = mask_no_room;
	maskAsked = 0;
	for (int f = 0; f < 600; f++) {
		Gpu_beginFrame(screen);
		if (Gpu_maskLayer(screen, 300, 200) != NULL) {
			printf("a large layer though there is no room\n");
			return 1;
		}
	}
	int asked = maskAsked;
	Gpu_surfaceRoom = NULL;
	for (int f = 0; f < 130; f++) {
		Gpu_beginFrame(screen);
	}
	if (asked < 5 || asked > 20 || Gpu_maskLayer(screen, 31, 21) == small) {
		printf("asked %d times for room in 600 frames, or an unused layer kept its own\n", asked);
		return 1;
	}
	Gpu_recording = false;
	if (Gpu_drawsInto(plain) || BitmapData_getPixel32(plain, 0, 0) != 0) {
		printf("a plain picture is no GPU target\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @ripple_stack: equal moves in consecutive rows share one quad. Never bridge a changed row. */
static int check_ripple_stack(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(8, 8, true, 0);
	BitmapData *map = BitmapData_new(8, 8, false, 0xFF808080u);
	BitmapData *s = BitmapData_new(8, 8, true, 0xFF00FF00u);
	BitmapData_fillRect(map, Rectangle_new(0, 3, 8, 1), 0xFF80A080u);
	s->gpuSurface = true;
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	Gpu_rippleStrip(s, 8, 1);
	Gpu_skipDisplacement(s, map, Point_new(0, 0), 1, 2, 8, 8);
	Gpu_copyPixels(screen, s, Rectangle_new(0, 0, 8, 8), Point_new(0, 0), true);
	Gpu_recording = false;
	if (Gpu_list.count < 1) {
		return 1;
	}
	const GpuCmd *c = &Gpu_list.cmds[Gpu_list.count - 1];
	if (c->segN != 3) {
		printf("wanted three runs, got %d\n", c->segN);
		return 1;
	}
	const GpuSeg *g = Gpu_list.segs + c->seg0;
	if (g[0].sh != 3 || g[1].sy != 4 || g[1].sh != 1 || g[1].ty != -1 || g[2].sy != 4 || g[2].sh != 4) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @ripple_budget: a coarse reflection, 36 mapped rows and a still tail. */
static int check_ripple_budget(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(32, 45, true, 0);
	BitmapData *map = BitmapData_new(32, 36, false, 0xFF808080u);
	BitmapData *s = BitmapData_new(32, 45, true, 0xFF00FF00u);
	s->gpuSurface = true;
	/* The first wide band starts at row 12. Its centre row 13 moves it by one. */
	BitmapData_fillRect(map, Rectangle_new(0, 13, 32, 1), 0xFF80A080u);
	for (int frame = 0; frame < 2; frame++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		Gpu_rippleStrip(s, 32, 3);
		Gpu_skipDisplacement(s, map, Point_new(0, 0), 1, 2, 8, 8);
		Gpu_copyPixels(screen, s, Rectangle_new(0, 0, 32, 45), Point_new(0, 0), true);
		Gpu_recording = false;
		if (Gpu_list.count < 1) {
			return 1;
		}
		const GpuCmd *c = &Gpu_list.cmds[Gpu_list.count - 1];
		int row = 0;
		for (int i = 0; i < c->segN; i++) {
			const GpuSeg *g = &Gpu_list.segs[c->seg0 + i];
			if (g->sy != row + (row == 12) || g->sy + g->ty != row || (row < 12 && g->sh > 2) || (row == 36 && g->sh != 9)) {
				printf("row %d height %.0f\n", row, g->sh);
				return 1;
			}
			row += (int)g->sh;
		}
		if (row != 45 || c->segN > 13) {
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @gpu_replace: a light mask copied after every light. Only the last copy is read. */
static int check_gpu_replace(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(16, 16, true, 0);
	BitmapData *mask = BitmapData_new(16, 16, true, 0);
	BitmapData *copy = BitmapData_new(16, 16, true, 0);
	mask->gpuSurface = copy->gpuSurface = true;
	for (int mode = 0; mode < 6; mode++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		Rectangle full = Rectangle_new(0, 0, 16, 16);
		Point zero = Point_new(0, 0);
		Gpu_fillRect(mask, full, 0xFF114422u);
		Gpu_copyPixels(copy, mask, full, zero, false);
		if (mode == 1) {
			Gpu_copyPixels(screen, copy, full, zero, false);
		}
		Gpu_fillRect(mask, full, 0xFF223344u);
		Gpu_copyPixels(copy, mask, mode == 2 ? Rectangle_new(0, 0, 15, 16) : full, zero, mode == 3);
		GpuCmd *last = &Gpu_list.cmds[Gpu_list.count - 1];
		if (mode == 4) {
			last->dx = 1;
		}
		if (mode == 5) {
			last->clipped = 1;
		}
		Gpu_recording = false;
		int before = Gpu_list.count;
		Gpu_pruneCopies();
		if (Gpu_list.count != before - (mode == 0)) {
			printf("mode %d removed %d copies\n", mode, before - Gpu_list.count);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @gpu_fills: the stage's ground and a canvas's own are hidden by the picture drawn next over all of it: they are not
   played, and the picture is the same. Modes 1 to 9 need the fill. */
static int check_gpu_fills(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const int removed[] = {2, 1, 1, 1, 1, 1, 1, 0, 1, 1};
	for (int mode = 0; mode < 10; mode++) {
		BitmapData *screen = BitmapData_new(32, 32, false, 0);
		BitmapData *canvas = BitmapData_new(16, 16, true, 0), *other = BitmapData_new(16, 16, true, 0);
		BitmapData *back = BitmapData_new(16, 16, mode == 7, mode == 7 ? 0x80336699u : 0xFF336699u);
		canvas->gpuSurface = other->gpuSurface = true;
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		Rectangle full = Rectangle_new(0, 0, 16, 16);
		Point zero = Point_new(0, 0);
		Gpu_fillRect(screen, Rectangle_new(0, 0, 32, 32), 0xFF101010u);
		int ground = Gpu_list.count - 1;
		Gpu_fillRect(canvas, full, mode == 7 ? 0x80FF0000u : 0xFFFF0000u);
		if (mode == 8) { /* the canvas is read before it is covered */
			Gpu_copyPixels(other, canvas, full, zero, false);
		}
		Gpu_copyPixels(canvas, back, full, zero, true);
		Matrix m = {2, 0, 0, 2, 0, 0};
		Gpu_draw(screen, canvas, &m, NULL, NULL, NULL, false);
		GpuCmd *last = &Gpu_list.cmds[Gpu_list.count - 1];
		if (last->target != NULL || last->src != canvas || Gpu_list.cmds[ground].op != GPUCMD_FILL) {
			printf("mode %d: not the commands this check is about\n", mode);
			return 1;
		}
		if (mode == 1) {
			last->dx = 1;
		} else if (mode == 2) {
			last->tint[3] = 0.5f;
		} else if (mode == 3) {
			last->clipped = 1, last->clipW = last->clipH = 8;
		} else if (mode == 4) {
			last->tx = 1;
		} else if (mode == 5) {
			last->blend = GPUBLEND_ADD;
		} else if (mode == 6) {
			last->smooth = 1;
		} else if (mode == 9) {
			last->sw = 15;
		}
		Gpu_recording = false;
		BitmapData *before = BitmapData_new(32, 32, false, 0xFF00FF00u), *after = BitmapData_new(32, 32, false, 0xFF00FF00u);
		Gpu_playSoftware(&Gpu_list, before, false);
		int count = Gpu_list.count;
		Gpu_pruneFills();
		if (count - Gpu_list.count != removed[mode]) {
			printf("mode %d removed %d fills\n", mode, count - Gpu_list.count);
			return 1;
		}
		if (!Gpu_coversAll(&Gpu_list, NULL)) { /* the ground or the picture */
			printf("mode %d covers\n", mode);
			return 1;
		}
		Gpu_playSoftware(&Gpu_list, after, false);
		for (int y = 0; y < 32; y++) {
			for (int x = 0; x < 32; x++) {
				if (BitmapData_getPixel32(before, x, y) != BitmapData_getPixel32(after, x, y)) {
					printf("mode %d: pixel %d %d\n", mode, x, y);
					return 1;
				}
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* c after the colour matrix m, as the console's combiner makes it from the plan: 8 bits after every stage */
static int plan_channel(const GpuMatrixPlan *p, const int *c, int r)
{
	double S = p->scale, dot = 0;
	for (int k = 0; k < 3; k++) {
		dot += c[k] / 255.0 * p->weight[k];
	}
	#define STAGE(v) (floor(fmin(fmax(v, 0), 1) * 255 + 0.5) / 255)
	double grey = STAGE(STAGE(dot) * STAGE(fabs(p->grey[r]) / S)), own = c[r] / 255.0 * STAGE(p->own[r] / S);
	double v = STAGE(p->greyMinus ? STAGE(own) - grey : own + grey);
	v = STAGE(v + (p->bias[r] < 0 ? -1 : 1) * STAGE(fabs(p->bias[r]) / S));
	#undef STAGE
	return (int)floor(fmin(v * S, 1) * 255 + 0.5);
}

/* @matrix_plan: brightness, contrast, saturation and colorize are one pass on the console, and give Flash's colours; a
   matrix that mixes the channels any other way is refused (it goes on in three passes). */
static int check_matrix_plan(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const double lum[3] = {0.3086, 0.6094, 0.0820};
	static const struct { double sat, amount, r, g, b, contrast, offset; } cases[] = {
		{1, 0, 1, 1, 1, 1, 0}, {1, 0, 1, 1, 1, 1.3, -20}, {0, 0, 1, 1, 1, 1, 0}, {0.4, 0, 1, 1, 1, 1, 12},
		{1, 0.5, 0.2, 0.3, 0.9, 1, 0}, {0.7, 0.35, 0.9, 0.5, 0.2, 1.2, -15}, {1.4, 0, 1, 1, 1, 1, 0}, {1.5, 0.1, 0.4, 0.4, 0.5, 1.1, -9},
	};
	for (int i = 0; i < (int)(sizeof cases / sizeof cases[0]); i++) {
		Number m[20] = {0};
		const double tint[3] = {cases[i].r, cases[i].g, cases[i].b};
		double mid = tint[0] * lum[0] + tint[1] * lum[1] + tint[2] * lum[2];
		for (int r = 0; r < 3; r++) {
			double own = cases[i].sat * (1 - cases[i].amount);
			double grey = cases[i].sat * cases[i].amount * tint[r] + (1 - cases[i].sat) * (1 - cases[i].amount + cases[i].amount * mid);
			for (int k = 0; k < 3; k++) {
				m[r * 5 + k] = cases[i].contrast * ((r == k ? own : 0) + grey * lum[k]);
			}
			m[r * 5 + 4] = cases[i].offset;
		}
		m[18] = 1;
		GpuMatrixPlan p;
		if (!Gpu_matrixPlan(m, &p)) {
			printf("case %d: no plan\n", i);
			return 1;
		}
		for (int c = 0; c < 4096; c++) {
			const int in[3] = {(c & 15) * 17, (c >> 4 & 15) * 17, (c >> 8) * 17};
			for (int r = 0; r < 3; r++) {
				double exact = fmin(fmax(m[r * 5] * in[0] + m[r * 5 + 1] * in[1] + m[r * 5 + 2] * in[2] + m[r * 5 + 4], 0), 255);
				int got = plan_channel(&p, in, r);
				if (fabs(got - exact) > 1 + 2 * p.scale) {
					printf("case %d (scale %d): %d %d %d channel %d is %d, not %.1f\n", i, p.scale, in[0], in[1], in[2], r, got, exact);
					return 1;
				}
			}
		}
	}
	/* the red and the blue changed places; a hue turned; a channel taken from another */
	static const Number others[3][20] = {
		{0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0},
		{0.6, 0.6, -0.2, 0, 0, 0.1, 0.9, 0.05, 0, 0, -0.3, 0.5, 0.8, 0, 0, 0, 0, 0, 1, 0},
		{1, 0.5, 0, 0, 0, 0, 1, 0.5, 0, 0, 0.5, 0, 1, 0, 0, 0, 0, 0, 1, 0},
	};
	for (int i = 0; i < 3; i++) {
		GpuMatrixPlan p;
		if (Gpu_matrixPlan(others[i], &p)) {
			printf("other %d has a plan\n", i);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @matrix_scale: the product the console multiplies a premultiplied picture with is Flash's colorTransform with multipliers of
   0..1, the alpha's too (it was left out: Anodyne's darkness at alpha 0.8 and 0 stayed black in Azahar) */
static int check_matrix_scale(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const struct { Number r, g, b, a, offset; bool transparent, any, whole; } cases[] = {
		{1, 1, 1, 0.8, 0, true, true, true}, {1, 1, 1, 0, 0, true, true, true}, {0.5, 0.25, 1, 0.5, 0, true, true, true},
		{1, 1, 1, 0.8, 0, false, false, true}, {0.5, 1, 1, 0.8, 0, false, true, true}, {1, 1, 1, 1, 0, true, false, true},
		{1, 1, 1, 0.5, 20, true, true, false}, {1.5, 1, 1, 0.5, 0, true, true, false}, {1.5, 1, 1, 1, 0, true, false, false},
	};
	for (int i = 0; i < (int)(sizeof cases / sizeof cases[0]); i++) {
		const Number m[20] = {cases[i].r, 0, 0, 0, cases[i].offset, 0, cases[i].g, 0, 0, 0, 0, 0, cases[i].b, 0, 0, 0, 0, 0, cases[i].a, 0};
		float k[4];
		bool whole, any = Gpu_matrixScale(m, cases[i].transparent, k, &whole);
		if (any != cases[i].any || whole != cases[i].whole) {
			printf("case %d: any %d whole %d\n", i, any, whole);
			return 1;
		}
		Number alpha = cases[i].transparent ? cases[i].a : 1;
		const Number want[4] = {whole ? cases[i].r * alpha : alpha, whole ? cases[i].g * alpha : alpha, whole ? cases[i].b * alpha : alpha, alpha};
		for (int c = 0; c < 4; c++) {
			if (fabs(k[c] - want[c]) > 1e-6) {
				printf("case %d channel %d: %f, not %f\n", i, c, k[c], want[c]);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @noise_sparse: sparse columns must be the dense map at those exact coordinates. */
static int check_noise_sparse(int argc, char **argv)
{
	(void)argc, (void)argv;
	Point offset = Point_new(-1.5, 2.4);
	BitmapData *a = BitmapData_new(41, 17, false, 0), *b = BitmapData_new(41, 17, false, 0);
	b->gpuSparse = 0;
	BitmapData_perlinNoise(a, 12, 3, 1, 987, false, false, 3, true, &offset, 1);
	Gpu_beginFrame(a);
	Gpu_recording = true;
	BitmapData_perlinNoise(b, 12, 3, 1, 987, false, false, 3, true, &offset, 1);
	Gpu_recording = false;
	for (int y = 0; y < 17; y++) {
		for (int x = 0; x < 41; x += Gpu_waterSeg / 2) {
			if (BitmapData_getPixel32(a, x, y) != BitmapData_getPixel32(b, x, y)) {
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @source_box: the part of a picture that a clip shows (a large one gets textures only there: platform/3ds/gpu.c): every pixel of
   the target whose centre is in the picture is found in the box, and a picture beside the clip has none */
static int check_source_box(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const struct { float a, b, c, d, tx, ty, dx, ox, oy, scale; bool shown; } cases[] = {
		{1, 0, 0, 1, 0, 0, 0, 0, 0, 1, true}, {1, 0, 0, 1, -900, -700, 3, 0, 0, 1, true}, {0.5f, 0, 0, 0.5f, -300, -200, 0, 30, 0, 0.47f, true},
		{-1, 0, 0, 1, 500, -20, 0, 0, 0, 1, true}, {0.8f, 0.6f, -0.6f, 0.8f, -100, -900, 0, 5, 7, 1, true}, {2, 0.3f, 0.1f, 1.5f, -2000, -1800, 0, 0, 0, 1, true},
		{1, 0, 0, 1, 420, 0, 0, 0, 0, 1, false}, {1, 0, 0, 1, 0, -2200, 0, 0, 0, 1, false}, {-1, 0, 0, 1, -5, 0, 0, 0, 0, 1, false},
	};
	const float w = 2204, h = 2119, cx0 = 10, cy0 = 20, cx1 = 400, cy1 = 240;
	for (int i = 0; i < (int)(sizeof cases / sizeof cases[0]); i++) {
		GpuCmd c = {0};
		c.sw = w, c.sh = h;
		c.a = cases[i].a, c.b = cases[i].b, c.c = cases[i].c, c.d = cases[i].d, c.tx = cases[i].tx, c.ty = cases[i].ty;
		const float dx = cases[i].dx, ox = cases[i].ox, oy = cases[i].oy, k = cases[i].scale;
		float box[4];
		bool shown = Gpu_sourceBox(&c, dx, ox, oy, k, cx0, cy0, cx1, cy1, box);
		if (shown != cases[i].shown) {
			printf("case %d: shown %d\n", i, shown);
			return 1;
		}
		double det = (double)c.a * c.d - (double)c.b * c.c;
		for (float y = cy0 + 0.5f; y < cy1 && shown; y += 3) {
			for (float x = cx0 + 0.5f; x < cx1; x += 3) {
				double px = (x - ox) / k - c.tx - dx, py = (y - oy) / k - c.ty;
				double u = (c.d * px - c.c * py) / det, v = (c.a * py - c.b * px) / det;
				if (u >= 0 && v >= 0 && u < w && v < h && (u < box[0] || v < box[1] || u > box[2] || v > box[3])) {
					printf("case %d: pixel %g,%g of the picture is not in the box\n", i, u, v);
					return 1;
				}
			}
		}
		if (shown && i != 2 && (box[2] - box[0]) * (box[3] - box[1]) > w * h / 2) {
			printf("case %d: the box holds most of the picture\n", i);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}
