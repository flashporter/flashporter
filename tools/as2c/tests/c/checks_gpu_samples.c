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
