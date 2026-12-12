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

/* @ripple_stack: equal moves in consecutive rows share one quad. Never bridge a changed row. */
static int check_ripple_stack(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(8, 8, true, 0);
	BitmapData *map = BitmapData_new(8, 8, false, 0xFF808080u);
	BitmapData *s = BitmapData_new(8, 8, true, 0xFF00FF00u);
	BitmapData_setPixel32(map, 4, 3, 0xFF80A080u);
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
	/* The first wide band starts at row 12. Its centre sample at 13 moves it by one. */
	BitmapData_setPixel32(map, 16, 13, 0xFF80A080u);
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
