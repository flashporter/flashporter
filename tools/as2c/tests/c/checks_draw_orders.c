/* Drawings in a random order, twice: as a translated game does them (recorded for the GPU, with the kept tints, the views, the
   copies of surfaces and the canvases) and plainly on the CPU. The picture has to be the same after every frame. What is
   applied twice, dropped or done in the wrong order shows here, before a game shows it: Anodyne's darkness was 0.8 * 0.8
   because a kept tint outlived the copy that replaced its picture (2026-12-25). A failure prints the shortest order. */
enum { ORDER_W = 128, ORDER_H = 136, ORDER_MAPS = 4, ORDER_FRAMES = 5, ORDER_STEPS = 40, ORDER_NEAR = 12 };
enum { DO_FILL, DO_FILL_PART, DO_COPY, DO_COPY_OVER, DO_COPY_PART, DO_TINT, DO_OFFSET, DO_DRAW, DO_PIXEL, DO_SHOW, DO_CLONE, DO_SCROLL, DO_MATRIX, DO_KINDS };
static const char *const orderNames[DO_KINDS] = {"fill", "fill a part", "copy", "copy over", "copy a part", "tint", "offsets", "draw", "a pixel", "show", "clone", "scroll", "matrix"};
static const char *const orderBlends[4] = {NULL, "multiply", "screen", "add"};

typedef struct { uint8_t frame, kind, to, from, blend, x, y, tinted; uint32_t color; float mul[4]; } OrderStep;

static uint32_t orderSeed, orderWant, orderGot;
/* whole copies of a surface may be kept as aliases of it; one was read after its surface had changed: that shows the newer
   picture, once, and is known (@alias_late), so the order says nothing */
static bool orderAliases, orderLate;
static uint32_t order_random(uint32_t n)
{
	orderSeed = orderSeed * 1103515245u + 12345u;
	return (orderSeed >> 16) % n;
}

static void order_do(BitmapData **maps, BitmapData *screen, const OrderStep *s)
{
	const Rectangle all = Rectangle_new(0, 0, ORDER_W, ORDER_H), part = Rectangle_new(s->x, s->y, 40, 30);
	const Matrix at = {1, 0, 0, 1, s->x - 20.0, s->y - 20.0};
	const ColorTransform tint = {s->mul[1], s->mul[2], s->mul[3], s->mul[0], 0, 0, 0, 0};
	const ColorTransform offsets = {s->mul[1], s->mul[2], s->mul[3], 1, (Number)(s->color & 63), 0, (Number)(s->color >> 8 & 63), 0};
	BitmapData *to = maps[s->to], *from = maps[s->from];
	switch (s->kind) {
	case DO_FILL: BitmapData_fillRect(to, all, s->color); break;
	case DO_FILL_PART: BitmapData_fillRect(to, part, s->color); break;
	case DO_COPY: BitmapData_copyPixels(to, from, all, Point_new(0, 0), false); break;
	case DO_COPY_OVER: BitmapData_copyPixels(to, from, all, Point_new(0, 0), true); break;
	case DO_COPY_PART: BitmapData_copyPixels(to, from, part, Point_new(s->y, s->x), false); break;
	case DO_TINT: BitmapData_colorTransform(to, all, &tint); break;
	case DO_OFFSET: BitmapData_colorTransform(to, all, &offsets); break;
	case DO_DRAW: BitmapData_draw(to, from, &at, s->tinted ? &tint : NULL, orderBlends[s->blend], NULL, false); break;
	case DO_PIXEL: BitmapData_setPixel32(to, s->x, s->y, s->color); break;
	case DO_CLONE: maps[s->to] = BitmapData_clone(from); maps[s->to]->aliasNever = true; break;
	case DO_SCROLL: BitmapData_scroll(to, s->x - 30, s->y - 30); break;
	case DO_MATRIX: {
		const Number m[20] = {s->mul[1], 0.25, 0, 0, 0, 0, s->mul[2], 0.25, 0, 0, 0.25, 0, s->mul[3], 0, 0, 0, 0, 0, s->mul[0], 0};
		BitmapData_applyColorMatrixFilter(to, to, all, Point_new(0, 0), m);
		break;
	}
	default: BitmapData_draw(screen, from, &at, s->tinted ? &tint : NULL, orderBlends[s->blend], NULL, false); break;
	}
}

/* plays the steps that are left; out: the screen after each frame */
static void order_play(const OrderStep *steps, const bool *left, bool recorded, uint32_t *out)
{
	bool never[ORDER_MAPS];
	orderLate = false;
	BitmapData *maps[ORDER_MAPS], *screen = BitmapData_new(ORDER_W, ORDER_H, false, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	for (int i = 0; i < ORDER_MAPS; i++) {
		maps[i] = BitmapData_new(ORDER_W, ORDER_H, i != 3, 0); /* one is opaque */
		maps[i]->aliasNever = never[i] = !orderAliases;
		if (i > 0) { /* some start with pixels */
			BitmapData_fillRect(maps[i], Rectangle_new(10 * i, 12, 60, 70), 0xFF3060A0u * (uint32_t)i | 0xFF000000u);
		}
	}
	Gpu_autoSurfaces = recorded;
	for (int f = 0; f < ORDER_FRAMES; f++) {
		if (recorded) {
			Gpu_beginFrame(screen);
			Gpu_recording = true;
		}
		BitmapData_fillRect(screen, Rectangle_new(0, 0, ORDER_W, ORDER_H), 0xFFB0C0D0u);
		for (int i = 0; i < ORDER_STEPS; i++) {
			if (left[i] && steps[i].frame == f) {
				order_do(maps, screen, &steps[i]);
				if (steps[i].kind == DO_CLONE) {
					never[steps[i].to] = true;
				}
				for (int k = 0; k < ORDER_MAPS; k++)
					orderLate = orderLate || (maps[k]->aliasNever && !never[k]);
			}
		}
		if (recorded) {
			Gpu_recording = false;
			Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		}
		BitmapData_pixelsNow(screen); /* (a fill alone leaves it without) */
		memcpy(out + (size_t)f * ORDER_W * ORDER_H, screen->pixels, (size_t)ORDER_W * ORDER_H * 4);
	}
	Gpu_autoSurfaces = false;
}

/* the first pixel that is not the same, -1: none */
static int order_differs(const OrderStep *steps, const bool *left)
{
	static AS3_PLAIN uint32_t want[ORDER_FRAMES * ORDER_W * ORDER_H], got[ORDER_FRAMES * ORDER_W * ORDER_H];
	order_play(steps, left, false, want);
	const uint32_t lost = Gpu_readsLost;
	order_play(steps, left, true, got);
	orderLate = orderLate || Gpu_readsLost != lost; /* (known too: gpu.h) */
	if (orderLate) {
		return -1;
	}
	for (int i = 0; i < ORDER_FRAMES * ORDER_W * ORDER_H; i++) {
		for (int c = 0; c < 24; c += 8) {
			if (abs((int)(want[i] >> c & 255) - (int)(got[i] >> c & 255)) > ORDER_NEAR) {
				orderWant = want[i], orderGot = got[i];
				return i;
			}
		}
	}
	return -1;
}

/* @draw_orders [first seed] [how many] */
static int check_draw_orders(int argc, char **argv)
{
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = BitmapData_lazyPixels = true;
	const int first = argc > 2 ? atoi(argv[2]) : 1, count = argc > 3 ? atoi(argv[3]) : 400;
	int bad = 0, silent = 0;
	for (int seed = first; seed < first + count && bad < 5; seed++) {
		OrderStep steps[ORDER_STEPS];
		bool left[ORDER_STEPS];
		orderSeed = (uint32_t)seed * 7919u;
		orderAliases = seed % 2 == 0;
		for (int i = 0; i < ORDER_STEPS; i++) {
			OrderStep *s = &steps[i];
			left[i] = true;
			s->frame = (uint8_t)(i * ORDER_FRAMES / ORDER_STEPS);
			uint32_t k = order_random(22);
			s->kind = (uint8_t)(i % (ORDER_STEPS / ORDER_FRAMES) == ORDER_STEPS / ORDER_FRAMES - 1 ? DO_SHOW : k < 2 ? DO_FILL : k < 3 ? DO_FILL_PART : k < 7 ? DO_COPY :
				k < 8 ? DO_COPY_OVER : k < 9 ? DO_COPY_PART : k < 13 ? DO_TINT : k < 14 ? DO_OFFSET : k < 17 ? DO_DRAW : k < 18 ? DO_PIXEL : k < 20 ? DO_SHOW : k < 21 ? DO_CLONE : DO_MATRIX);
			s->to = (uint8_t)order_random(ORDER_MAPS);
			s->from = (uint8_t)((s->to + 1 + order_random(ORDER_MAPS - 1)) % ORDER_MAPS);
			s->blend = (uint8_t)(order_random(2) ? 0 : order_random(4));
			s->x = (uint8_t)order_random(60), s->y = (uint8_t)order_random(60);
			s->tinted = order_random(4) == 0;
			s->color = (order_random(3) == 0 ? 0u : order_random(2) ? 0xFFu : 0x80u) << 24 | order_random(65536) << 8 | order_random(256);
			for (int c = 0; c < 4; c++) {
				s->mul[c] = order_random(2) ? 1.0f : (float)order_random(5) / 4;
			}
		}
		if (order_differs(steps, left) < 0) {
			silent += orderLate;
			continue;
		}
		bad++;
		for (bool less = true; less;) { /* every step that is not needed goes */
			less = false;
			for (int i = 0; i < ORDER_STEPS; i++) {
				if (left[i]) {
					left[i] = false;
					if (order_differs(steps, left) >= 0) {
						less = true;
					} else {
						left[i] = true;
					}
				}
			}
		}
		int at = order_differs(steps, left);
		printf("seed %d: another picture in frame %d at %d,%d: %06x, not %06x\n", seed, at / (ORDER_W * ORDER_H), at % ORDER_W, at / ORDER_W % ORDER_H, (unsigned)orderGot & 0xFFFFFFu, (unsigned)orderWant & 0xFFFFFFu);
		for (int i = 0; i < ORDER_STEPS; i++) {
			const OrderStep *s = &steps[i];
			if (left[i]) {
				printf("  frame %d: %s to %d from %d blend %s at %d,%d color %08x tinted %d argb %.2f %.2f %.2f %.2f\n", s->frame, orderNames[s->kind], s->to, s->from,
					orderBlends[s->blend] ? orderBlends[s->blend] : "normal", s->x, s->y, (unsigned)s->color, s->tinted, s->mul[0], s->mul[1], s->mul[2], s->mul[3]);
			}
		}
	}
	printf("%d of %d orders say nothing\n", silent, count);
	if (silent * 4 > count) { /* (what is left out hides faults: it hid those of the aliases) */
		bad++;
	}
	if (bad == 0) {
		printf("ok\n");
	}
	return bad != 0;
}

/* @alias_late: a canvas is copied whole, then painted on, then the copy is shown: the copy holds the picture from before. Once,
   the first time, it may be the newer one (gpu.c alias_of) */
static int check_alias_late(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = BitmapData_lazyPixels = true;
	Gpu_autoSurfaces = true;
	const Rectangle all = Rectangle_new(0, 0, ORDER_W, ORDER_H);
	BitmapData *screen = BitmapData_new(ORDER_W, ORDER_H, false, 0xFF000000u), *canvas = BitmapData_new(ORDER_W, ORDER_H, true, 0), *copy = BitmapData_new(ORDER_W, ORDER_H, true, 0);
	BitmapData_pixelsNow(screen);
	const Matrix one = {1, 0, 0, 1, 0, 0};
	int late = 0, surfaces = 0;
	for (int f = 0; f < 20; f++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_fillRect(canvas, all, 0xFF0000FFu);
		BitmapData_fillRect(canvas, Rectangle_new(0, 0, 20, 20), 0xFF00FF00u);
		BitmapData_draw(screen, canvas, &one, NULL, NULL, NULL, false);
		BitmapData_copyPixels(copy, canvas, all, Point_new(0, 0), false);
		BitmapData_fillRect(canvas, Rectangle_new(0, 0, 30, 30), 0xFFFF0000u);
		BitmapData_draw(screen, copy, &one, NULL, NULL, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		surfaces += canvas->gpuSurface;
		if (BitmapData_getPixel32(screen, 5, 5) != 0xFF00FF00u) {
			late++;
		}
	}
	printf("%d of 20 frames showed the later picture (%d with a surface)\n", late, surfaces);
	if (late > 1 || surfaces == 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
