/* @ checks: the recorded GPU pictures (flash/gpu.c) against the CPU's. Each is `run_tests.py @name`; its return value is the program's exit code. */

/* @gfx02: flash/gpu.c Gpu_sourceWritten */
static int check_gfx02(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(3, 1, true, 0);
	BitmapData *source = BitmapData_new(1, 1, true, 0xFFFF0000u);
	BitmapData_setPixel32(source, 0, 0, 0xFFFF0000u);
	Rectangle one = Rectangle_new(0, 0, 1, 1);
	Gpu_beginFrame(screen);
	Gpu_autoSurfaces = true;
	Gpu_recording = true;
	BitmapData_copyPixels(screen, source, one, Point_new(0, 0), false);
	BitmapData_setPixel32(source, 0, 0, 0xFF00FF00u);
	BitmapData_copyPixels(screen, source, one, Point_new(1, 0), false);
	Gpu_recording = false;
	int commands = Gpu_list.count;
	Gpu_playSoftware(&Gpu_list, screen, false);
	uint32_t a = BitmapData_getPixel32(screen, 0, 0), b = BitmapData_getPixel32(screen, 1, 0);
	printf("%d commands: %08x %08x\n", commands, (unsigned)a, (unsigned)b);
	if (commands != 2 || a != 0xFFFF0000u || b != 0xFF00FF00u) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_tint_settle: flash.c BitmapData_settleNow during a recorded frame (code scan KS-52) */
static int check_gfx_tint_settle(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(4, 4, true, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	BitmapData *src = BitmapData_new(2, 2, true, 0xFFFFFFFFu);
	BitmapData_pixelsNow(src);
	BitmapData_setPixel32(src, 0, 0, 0xFFFFFFFEu); /* not one colour (a fill) */
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	ColorTransform half = ColorTransform_new(0.5, 0.5, 0.5, 1, 0, 0, 0, 0);
	BitmapData_colorTransform(src, Rectangle_new(0, 0, 2, 2), &half); /* kept as a tint (ctPending) */
	bool pending = src->ctPending;
	BitmapData_copyPixels(screen, src, Rectangle_new(0, 0, 2, 2), Point_new(0, 0), false); /* recorded, tinted */
	int recorded = Gpu_list.count;
	BitmapData_setPixel32(src, 1, 1, 0xFF00FF00u); /* a CPU write: the tint goes into the pixels */
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, screen, false);
	uint32_t got = BitmapData_getPixel32(screen, 1, 0), later = BitmapData_getPixel32(screen, 1, 1);
	printf("pending %d, %d commands; drawn %08x and %08x (about ff7f7f7f wanted: the draw before the write)\n",
		(int)pending, recorded, (unsigned)got, (unsigned)later);
	if (!pending || recorded < 1) { printf("the scene was not made: the test proves nothing\n"); return 1; }
	unsigned r = (got >> 16) & 255, r2 = (later >> 16) & 255, g2 = (later >> 8) & 255;
	if (r < 0x7E || r > 0x81 || r2 < 0x7E || r2 > 0x81 || g2 < 0x7E || g2 > 0x81) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @half_place: flash/gpu.c off_the_edge: no pixel of a recorded upright picture lies exactly between two texels, where the 3DS
   takes either (2026-12-31), and the PC's picture is the one that the draw without recording gives */
static int check_half_place(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const Number scales[] = {1, 0.5, 2, 0.25, 1.5, 0.75, 3, 0.625, 1.25}, places[] = {10, 10.5, 10.25, 9.75, -3.5, 10.125, 7.875};
	BitmapData *src = BitmapData_new(16, 16, true, 0);
	for (int i = 0; i < 256; i++) {
		BitmapData_setPixel32(src, i % 16, i / 16, 0xFF000000u | (uint32_t)(i * 900001));
	}
	int bad = 0;
	for (int s = 0; s < 9; s++) {
		for (int k = 0; k < 7 * 7; k++) {
			for (int clipped = 0; clipped < 2; clipped++) {
				const Matrix m = {scales[s], 0, 0, scales[s], places[k % 7], places[k / 7]};
				const Rectangle clip = Rectangle_new(0, 0, 60, 60);
				BitmapData *now = BitmapData_new(64, 64, true, 0xFF203040u), *screen = BitmapData_new(64, 64, true, 0xFF203040u);
				BitmapData_draw(now, src, &m, NULL, NULL, clipped ? &clip : NULL, false);
				Gpu_beginFrame(screen);
				Gpu_recording = true;
				BitmapData_draw(screen, src, &m, NULL, NULL, clipped ? &clip : NULL, false);
				Gpu_recording = false;
				Gpu_playSoftware(&Gpu_list, screen, false);
				int differ = 0, between = 0;
				for (int i = 0; i < 64 * 64; i++) {
					differ += BitmapData_getPixel32(now, i % 64, i / 64) != BitmapData_getPixel32(screen, i % 64, i / 64);
				}
				const GpuCmd *c = &Gpu_list.cmds[0];
				for (int i = 0; i < 64 && Gpu_list.count == 1; i++) {
					const double u = (i + 0.5 - c->tx) / c->a, v = (i + 0.5 - c->ty) / c->d;
					between += (u > -0.001 && u < 16.001 && fabs(u - floor(u + 0.5)) < 0.001) + (v > -0.001 && v < 16.001 && fabs(v - floor(v + 0.5)) < 0.001);
				}
				if (Gpu_list.count != 1 || differ > 0 || between > 0) {
					if (bad++ < 8) {
						printf("scale %g at %g, %g%s: %d commands, %d pixels differ, %d pixels between two texels\n", (double)scales[s], (double)m.tx, (double)m.ty,
							clipped ? ", clipped" : "", Gpu_list.count, differ, between);
					}
				}
			}
		}
	}
	if (bad > 0) {
		printf("%d of 882 draws\n", bad);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @bake_idle: flash/gpu.c bakePool: a layer unused for 60 frames goes (code scan KS-59) */
static int check_bake_idle(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	uintptr_t layer = bake_one_hidden();
	if (layer == 0) { printf("no layer was made: the test proves nothing\n"); return 1; }
	bool liveSoon = as3_gc_is_live((void *)(layer ^ STALE_MASK));
	BitmapData *screen = BitmapData_new(8, 8, true, 0xFF000000u);
	for (int i = 0; i < 70; i++) Gpu_beginFrame(screen);
	scrub_stack();
	as3_gc_collect();
	as3_gc_collect();
	bool liveLater = as3_gc_is_live((void *)(layer ^ STALE_MASK));
	printf("the layer: alive after its frame %d, after 70 frames without one %d (0 wanted)\n", (int)liveSoon, (int)liveLater);
	if (!liveSoon || liveLater) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @ripple_five: flash/gpu.c ripple_of: places of surfaces no longer rippled (code scan KS-58) */
static int check_ripple_five(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(8, 8, true, 0xFF000000u);
	BitmapData *map = BitmapData_new(8, 8, false, 0xFF808080u);
	BitmapData *s[5];
	for (int i = 0; i < 5; i++) { s[i] = BitmapData_new(8, 8, true, 0); s[i]->gpuSurface = true; }
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	int first = 0;
	for (int i = 0; i < 4; i++) first += Gpu_skipDisplacement(s[i], map, Point_new(0, 0), 1, 1, 8, 8);
	Gpu_recording = false;
	Gpu_beginFrame(screen); /* a frame without them */
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	bool fifth = Gpu_skipDisplacement(s[4], map, Point_new(0, 0), 1, 1, 8, 8);
	Gpu_recording = false;
	printf("%d of 4 surfaces rippled, then a fifth one: %d (1 wanted)\n", first, (int)fifth);
	if (first != 4 || !fifth) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @ripple_bands: flash/gpu.c ripple_strips: the strip cache, several parts a frame */
static int check_ripple_bands(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(32, 16, true, 0xFF000000u);
	BitmapData *map = BitmapData_new(32, 16, false, 0xFF808080u);
	BitmapData *s = BitmapData_new(32, 16, true, 0xFF00FF00u);
	s->gpuSurface = true;
	uint32_t made[4];
	int16_t lastDx = 0;
	for (int f = 0; f < 4; f++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		Gpu_skipDisplacement(s, map, Point_new(0, 0), 1, 2, 8, 8);
		uint32_t before = Gpu_stripsMade;
		for (int b = 0; b < 4; b++) {
			int32_t was = Stereo_dx;
			Stereo_dx = (f == 3 && b == 2) ? -5 : -b; /* frame 3: one band's shift changes */
			Gpu_copyPixels(screen, s, Rectangle_new(0, b * 4, 32, 4), Point_new(0, b * 4), true);
			Stereo_dx = was;
		}
		Gpu_recording = false;
		made[f] = Gpu_stripsMade - before;
		const GpuCmd *c = &Gpu_list.cmds[Gpu_list.count - 2];
		lastDx = c->segN > 0 ? Gpu_list.segs[c->seg0].dx : 99;
	}
	printf("strips made: %u %u %u %u (frame 1, 2: none; frame 3: one band's); band 2's shift %d (-5 wanted)\n",
		(unsigned)made[0], (unsigned)made[1], (unsigned)made[2], (unsigned)made[3], (int)lastDx);
	if (made[0] == 0 || made[1] != 0 || made[2] != 0 || made[3] == 0 || made[3] >= made[0] || lastDx != -5) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_copymask: flash.c copyPixels with an alpha bitmap while a GPU frame is recorded (code scan KS-57) */
static int check_gfx_copymask(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(4, 4, true, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	BitmapData *src = BitmapData_new(2, 2, true, 0xFFFF0000u);
	BitmapData_pixelsNow(src);
	BitmapData *mask = BitmapData_new(2, 2, true, 0xFF000000u);
	BitmapData_pixelsNow(mask);
	BitmapData_setPixel32(mask, 1, 0, 0x00000000u); /* this pixel is not copied */
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	BitmapData_copyPixelsMasked(screen, src, Rectangle_new(0, 0, 2, 2), Point_new(0, 0), mask, Point_new(0, 0), true);
	int recorded = Gpu_list.count;
	uint32_t cpuNow = BitmapData_getPixel32(screen, 0, 0); /* the screen's CPU pixels before the frame is played */
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, screen, false);
	uint32_t on = BitmapData_getPixel32(screen, 0, 0), off = BitmapData_getPixel32(screen, 1, 0);
	printf("%d commands, CPU pixel before playing %08x; drawn %08x (ffff0000 wanted), masked %08x (ff000000 wanted)\n",
		recorded, (unsigned)cpuNow, (unsigned)on, (unsigned)off);
	if (recorded < 1 || on != 0xFFFF0000u || off != 0xFF000000u) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_frame_view: flash.c copyPixels of a view while a GPU frame is recorded */
static int check_gfx_frame_view(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true; /* views need the collector (copy_as_view) */
	BitmapData_lazyPixels = true;
	BitmapData *sheet = BitmapData_new(48, 16, true, 0);
	BitmapData_fillRect(sheet, Rectangle_new(0, 0, 16, 16), 0xFFFF0000u);
	BitmapData_fillRect(sheet, Rectangle_new(16, 0, 16, 16), 0xFF0000FFu);
	BitmapData_fillRect(sheet, Rectangle_new(32, 0, 16, 16), 0xFF00FF00u);
	BitmapData_pixelsNow(sheet);
	BitmapData *frame = BitmapData_new(16, 16, true, 0);
	BitmapData *screen = BitmapData_new(32, 32, true, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	const uint32_t want[3] = {0xFFFF0000u, 0xFF0000FFu, 0xFF00FF00u};
	for (int k = 0; k < 6; k++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_copyPixels(frame, sheet, Rectangle_new(16 * (k % 3), 0, 16, 16), Point_new(0, 0), false);
		BitmapData_copyPixels(screen, frame, Rectangle_new(0, 0, 16, 16), Point_new(8, 8), true);
		Gpu_recording = false;
		const BitmapData *src = Gpu_list.count > 0 ? Gpu_list.cmds[Gpu_list.count - 1].src : NULL;
		Gpu_playSoftware(&Gpu_list, screen, false);
		uint32_t seen = BitmapData_getPixel32(screen, 10, 10);
		if (seen != want[k % 3]) { printf("frame %d drew %08x, not %08x\n", k, (unsigned)seen, (unsigned)want[k % 3]); return 1; }
		if (frame->pixels != NULL || src != sheet) {
			printf("frame %d: the frame has pixels of its own (%d) or was drawn from %s, not from the sheet\n", k,
				frame->pixels != NULL, src == frame ? "itself" : "elsewhere");
			return 1;
		}
	}
	/* the sheet written after the view was made: the view keeps the old pixels, and is drawn as itself */
	BitmapData_copyPixels(frame, sheet, Rectangle_new(0, 0, 16, 16), Point_new(0, 0), false);
	BitmapData_fillRect(sheet, Rectangle_new(0, 0, 16, 16), 0xFFFFFF00u);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	BitmapData_copyPixels(screen, frame, Rectangle_new(0, 0, 16, 16), Point_new(8, 8), true);
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, screen, false);
	uint32_t old = BitmapData_getPixel32(screen, 10, 10);
	if (old != 0xFFFF0000u) { printf("after the sheet changed the frame drew %08x, not its own ffff0000\n", (unsigned)old); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_glyph_tint: flash.c a letter stamped through a small bitmap and painted one colour with ct.color
   (multipliers 0, offsets the colour) while a GPU frame is recorded: drawn from one white copy of the font with
   the colour as tint, no pixels made. Naya's Quest did this for ~60 letters a frame: each was coloured on the
   CPU and uploaded as a texture of its own (11 fps and a full linear memory on the 3DS, 2026-12-11). */
static int check_gfx_glyph_tint(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true; /* views need the collector (copy_as_view) */
	BitmapData_lazyPixels = true;
	BitmapData *font = BitmapData_new(8, 4, true, 0);
	BitmapData_setPixel32(font, 0, 0, 0xFFFFFFFFu); /* the first letter: its left pixel */
	BitmapData_setPixel32(font, 5, 0, 0xFF000000u); /* the second: its right pixel, black in the font */
	BitmapData *letter = BitmapData_new(4, 4, true, 0);
	BitmapData *screen = BitmapData_new(16, 4, false, 0x000000);
	BitmapData_pixelsNow(screen);
	Rectangle all = Rectangle_new(0, 0, 4, 4);
	ColorTransform red = ColorTransform_new(0, 0, 0, 1, 255, 0, 0, 1), green = ColorTransform_new(0, 0, 0, 1, 0, 128, 0, 1);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	const BitmapData *src[2];
	for (int k = 0; k < 2; k++) {
		BitmapData_fillRect(letter, all, 0);
		BitmapData_copyPixels(letter, font, Rectangle_new(4 * k, 0, 4, 4), Point_new(0, 0), false);
		BitmapData_colorTransform(letter, all, k == 0 ? &red : &green);
		BitmapData_copyPixels(screen, letter, all, Point_new(4 * k, 0), false);
		src[k] = Gpu_list.count > 0 ? Gpu_list.cmds[Gpu_list.count - 1].src : NULL;
	}
	bool pixels = letter->pixels != NULL;
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, screen, false);
	uint32_t a = BitmapData_getPixel32(screen, 0, 0), clear = BitmapData_getPixel32(screen, 1, 0), b = BitmapData_getPixel32(screen, 5, 0);
	uint32_t read = BitmapData_getPixel32(letter, 1, 0), readClear = BitmapData_getPixel32(letter, 0, 0);
	printf("drawn %08x %08x %08x; read back %08x %08x; the letter has pixels %d, drawn from itself %d, one source %d\n",
		(unsigned)a, (unsigned)clear, (unsigned)b, (unsigned)read, (unsigned)readClear, (int)pixels,
		(int)(src[0] == letter || src[1] == letter), (int)(src[0] == src[1]));
	if (a != 0xFFFF0000u || (clear >> 16) > 0xFF01u || b != 0xFF008000u) { return 1; }
	if (read != 0xFF008000u || (readClear >> 24) > 1) { return 1; }
	if (pixels || src[0] == letter || src[1] == letter) { return 1; }

	/* the way the game does it: the letter (2x2) is smaller than the bitmap it is stamped into (4x4), and only
	   its own rectangle is painted and copied on. The same letter again, another colour: the same source */
	BitmapData *wide = BitmapData_new(4, 4, true, 0), *out = BitmapData_new(16, 4, false, 0x000000);
	BitmapData_pixelsNow(out);
	BitmapData_pixelsNow(wide); /* the game's has been drawn into before: it has pixels of its own */
	BitmapData_setPixel32(wide, 3, 3, 0xFFFFFFFFu);
	Rectangle small = Rectangle_new(0, 0, 2, 2);
	Gpu_beginFrame(out);
	Gpu_recording = true;
	const BitmapData *from[3];
	for (int k = 0; k < 3; k++) {
		BitmapData_fillRect(wide, all, 0);
		BitmapData_copyPixels(wide, font, Rectangle_new(0, 0, 2, 2), Point_new(0, 0), false);
		BitmapData_colorTransform(wide, small, k == 1 ? &green : &red);
		BitmapData_copyPixels(out, wide, small, Point_new(4 * k, 0), false);
		from[k] = Gpu_list.count > 0 ? Gpu_list.cmds[Gpu_list.count - 1].src : NULL;
	}
	pixels = wide->pixels != NULL;
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, out, false);
	uint32_t p0 = BitmapData_getPixel32(out, 0, 0), p1 = BitmapData_getPixel32(out, 4, 0), p2 = BitmapData_getPixel32(out, 8, 0);
	uint32_t in = BitmapData_getPixel32(wide, 0, 0), outside = BitmapData_getPixel32(wide, 3, 3);
	printf("small letter: drawn %08x %08x %08x; read back %08x %08x; pixels %d, same source %d\n", (unsigned)p0, (unsigned)p1,
		(unsigned)p2, (unsigned)in, (unsigned)outside, (int)pixels, (int)(from[0] == from[1] && from[1] == from[2]));
	if (p0 != 0xFFFF0000u || p1 != 0xFF008000u || p2 != 0xFFFF0000u) { return 1; }
	if (in != 0xFFFF0000u || (outside >> 24) > 1) { return 1; }
	if (pixels || from[0] == wide || from[0] != from[1] || from[1] != from[2]) { return 1; }

	/* a big font: its white copy is large enough to be packed away while it is not written (BitmapData_packIdle).
	   Painted again after that, the letter was drawn from a bitmap without pixels: nothing (the title's
	   apostrophe vanished) */
	BitmapData_packing = true;
	BitmapData *big = BitmapData_new(96, 96, true, 0), *glyph = BitmapData_new(8, 8, true, 0);
	BitmapData_setPixel32(big, 0, 0, 0xFFFFFFFFu);
	BitmapData *shown = BitmapData_new(8, 8, false, 0x000000);
	BitmapData_pixelsNow(shown);
	Rectangle eight = Rectangle_new(0, 0, 8, 8);
	/* a letter taken from it once before: the first small part of a much larger picture is a copy, the next ones
	   views (flash.c copy_as_view, @view_temp); a game's font gives many letters */
	BitmapData *before = BitmapData_new(8, 8, true, 0);
	BitmapData_copyPixels(before, big, Rectangle_new(8, 0, 8, 8), Point_new(0, 0), false);
	bool packed = false;
	uint32_t got[2];
	for (int k = 0; k < 2; k++) {
		Gpu_beginFrame(shown);
		Gpu_recording = true;
		BitmapData_fillRect(glyph, eight, 0);
		BitmapData_copyPixels(glyph, big, eight, Point_new(0, 0), false);
		BitmapData_colorTransform(glyph, eight, &red);
		BitmapData_copyPixels(shown, glyph, eight, Point_new(0, 0), false);
		Gpu_recording = false;
		Gpu_playSoftware(&Gpu_list, shown, false);
		got[k] = BitmapData_getPixel32(shown, 0, 0);
		BitmapData_fillRect(shown, eight, 0xFF000000u);
		BitmapData_fillRect(glyph, eight, 0); /* the letter lets go of the white copy */
		for (int i = 0; k == 0 && i < 5000 && (big->whiteMask == NULL || big->whiteMask->packed == NULL); i++) {
			BitmapData_packIdle();
		}
		packed = packed || (big->whiteMask != NULL && big->whiteMask->packed != NULL);
	}
	printf("big font: drawn %08x, then %08x with its white copy packed %d\n", (unsigned)got[0], (unsigned)got[1], (int)packed);
	if (got[0] != 0xFFFF0000u || got[1] != 0xFFFF0000u) { return 1; }
	if (!packed) { printf("nothing was packed: the test proves nothing\n"); return 1; }

	/* draw() with ct.color and a turned matrix (the game's key hint): the white copy with the colour as the
	   command's tint. The colour offsets sent the picture through a layer made on the CPU each frame */
	BitmapData *hint = BitmapData_new(2, 2, true, 0xFFFFFFFFu);
	BitmapData_pixelsNow(hint);
	Matrix quarter = Matrix_new();
	quarter.a = 0, quarter.b = 1, quarter.c = -1, quarter.d = 0, quarter.tx = 2;
	Gpu_beginFrame(shown);
	Gpu_recording = true;
	const BitmapData *drawn[2];
	for (int k = 0; k < 2; k++) {
		Matrix at = quarter;
		at.tx += 4 * k;
		BitmapData_draw(shown, hint, &at, k == 1 ? &green : &red, NULL, NULL, false);
		drawn[k] = Gpu_list.count > 0 ? Gpu_list.cmds[Gpu_list.count - 1].src : NULL;
	}
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, shown, false);
	uint32_t d0 = BitmapData_getPixel32(shown, 0, 0), d1 = BitmapData_getPixel32(shown, 4, 0);
	bool white = hint->whiteMask != NULL && drawn[0] == hint->whiteMask && drawn[1] == hint->whiteMask;
	printf("turned hint: drawn %08x %08x, from the white copy %d\n", (unsigned)d0, (unsigned)d1, (int)white);
	if (d0 != 0xFFFF0000u || d1 != 0xFF008000u || !white) { return 1; }
	printf("ok\n");
	return 0;
}

/* @gfx_stroke_tiles: flash/raster.c GraphicsRaster_strokeLine, an opaque 1 px diagonal line in a recorded
   frame: one white copy of its repeating piece, drawn in the line's colour. As fillRects a slanted line was a
   command every 2 px: Naya's Quest's background grid was 1632 of them a frame */
static void stroke_reference(BitmapData *to, int x0, int y0, int x1, int y1, uint32_t c)
{
	int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
	while (1) {
		BitmapData_fillRect(to, Rectangle_new(x0, y0, 1, 1), c);
		if (x0 == x1 && y0 == y1) {
			break;
		}
		int e2 = 2 * err;
		if (e2 >= dy) {
			err += dy;
			x0 += sx;
		}
		if (e2 <= dx) {
			err += dx;
			y0 += sy;
		}
	}
}

extern uint32_t GraphicsRaster_runsWorked;
static int check_gfx_stroke_tiles(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t worked = GraphicsRaster_runsWorked;
	/* A shallow, translucent polygon should record a few blended runs.
	   Compare it to the unrecorded scanline rasterizer, including clipping. */
	{
		Number coords[] = {-4, 5, 8, 3, 16, 6, 22, 4, 34, 6, 34, 30, -4, 30, -4, 5};
		Number matrix[] = {1, 0, 0, 1, 0, 0}, tint[] = {1, 1, 1, 1, 0, 0, 0, 0};
		As3List *points = num_list(coords, 16), *m = num_list(matrix, 6), *ct = num_list(tint, 8);
		As3List *fill = List_new();
		List_push(fill, any_str("solid"));
		List_push(fill, any_num(0x4080C0));
		List_push(fill, any_num(0.5));
		BitmapData *cpu = BitmapData_new(32, 24, false, 0);
		BitmapData *gpu = BitmapData_new(32, 24, false, 0);
		BitmapData_pixelsNow(cpu);
		BitmapData_pixelsNow(gpu);
		GraphicsRaster_fillPolygon(cpu, points, fill, m, ct);
		Gpu_beginFrame(gpu);
		Gpu_recording = true;
		bool ok = GraphicsRaster_recordable(gpu, points, fill, m, ct);
		if (ok) {
			GraphicsRaster_fillPolygon(gpu, points, fill, m, ct);
		}
		Gpu_recording = false;
		if (!ok || Gpu_list.count < 1 || Gpu_list.count > 10) {
			printf("translucent spans were not combined\n");
			return 1;
		}
		Gpu_playSoftware(&Gpu_list, gpu, false);
		for (int y = 0; y < 24; y++) {
			for (int x = 0; x < 32; x++) {
				if (BitmapData_getPixel32(cpu, x, y) != BitmapData_getPixel32(gpu, x, y)) {
					printf("translucent span mismatch %d %d\n", x, y);
					return 1;
				}
			}
		}
	}
	/* asked and then drawn: its rows are worked out once; at the same place again: not at all; one point moved: again */
	for (int turn = 0; turn < 2; turn++) {
		Number coords[] = {-4, 5, 8, 3, 16, 6, 22, 4, 34, 6, 34, 30, -4, 30, -4, 5};
		Number matrix[] = {1, 0, 0, 1, 0, 0}, tint[] = {1, 1, 1, 1, 0, 0, 0, 0};
		coords[2] += turn * 3;
		As3List *points = num_list(coords, 16), *m = num_list(matrix, 6), *ct = num_list(tint, 8), *fill = List_new();
		List_push(fill, any_str("solid"));
		List_push(fill, any_num(0x4080C0));
		List_push(fill, any_num(0.5));
		BitmapData *gpu = BitmapData_new(32, 24, false, 0);
		BitmapData_pixelsNow(gpu);
		Gpu_beginFrame(gpu);
		Gpu_recording = true;
		bool ok = GraphicsRaster_recordable(gpu, points, fill, m, ct);
		GraphicsRaster_fillPolygon(gpu, points, fill, m, ct);
		Gpu_recording = false;
		if (!ok || GraphicsRaster_runsWorked != worked + 1 + (uint32_t)turn) {
			printf("turn %d: the rows were worked out %lu times\n", turn, (unsigned long)(GraphicsRaster_runsWorked - worked));
			return 1;
		}
	}
	/* long ones (several pieces and a rest), every direction, steep and flat, partly outside */
	static const int lines[][4] = {{0, 100, 300, 0}, {319, 100, 19, 0}, {10, 0, 49, 117}, {300, 110, 100, 10},
		{5, 5, 125, 65}, {-40, 90, 160, -10}, {0, 118, 319, 11}, {200, 0, 200, 119}};
	BitmapData *drawn = BitmapData_new(320, 120, false, 0x000000), *expected = BitmapData_new(320, 120, false, 0x000000);
	BitmapData_pixelsNow(drawn);
	BitmapData_pixelsNow(expected);
	int worst = 0, wrong = 0;
	for (int i = 0; i < 8; i++) {
		const int *p = lines[i];
		uint32_t c = 0xFF000000u | (uint32_t)(40 + 25 * i) << 16 | (uint32_t)(255 - 30 * i) << 8 | (uint32_t)(i * 33);
		stroke_reference(expected, p[0], p[1], p[2], p[3], c);
		Gpu_beginFrame(drawn);
		Gpu_recording = true;
		bool taken = GraphicsRaster_strokeLine(drawn, p[0], p[1], p[2], p[3], c);
		int commands = Gpu_list.count;
		Gpu_recording = false;
		bool straight = p[0] == p[2] || p[1] == p[3];
		if (taken) {
			Gpu_playSoftware(&Gpu_list, drawn, false);
			worst = commands > worst ? commands : worst;
		} else {
			if (!straight && i != 6) {
				printf("line %d was not taken\n", i);
				return 1;
			}
			stroke_reference(drawn, p[0], p[1], p[2], p[3], c); /* as the library: its fillRects */
		}
		for (int y = 0; y < 120; y++) {
			for (int x = 0; x < 320; x++) {
				wrong += BitmapData_getPixel32(drawn, x, y) != BitmapData_getPixel32(expected, x, y);
			}
		}
	}
	/* every channel value comes out exact through the tint */
	int offColour = 0;
	for (int v = 0; v < 256; v++) {
		uint32_t c = 0xFF000000u | (uint32_t)v << 16 | (uint32_t)(255 - v) << 8 | (uint32_t)(v ^ 0x55);
		Gpu_beginFrame(drawn);
		Gpu_recording = true;
		bool taken = GraphicsRaster_strokeLine(drawn, 0, 0, 40, 20, c);
		Gpu_recording = false;
		if (!taken) {
			printf("a colour line was not taken\n");
			return 1;
		}
		Gpu_playSoftware(&Gpu_list, drawn, false);
		offColour += BitmapData_getPixel32(drawn, 20, 10) != c;
	}
	printf("wrong pixels %d, most commands for a line %d, colours off %d\n", wrong, worst, offColour);
	if (wrong != 0 || worst > 6 || offColour != 0) { return 1; }
	printf("ok\n");
	return 0;
}

/* @gfx_canvas_handed: a game paints one canvas and copies all of it into a second one, which the stage shows (Naya's Quest). The
   second needs no surface of its own; with video memory for one only, the painted one gets it. The pictures are those of the
   CPU at every frame: also when the copy is drawn into after all, shown again with nothing new, read, or written pixel by pixel */
static BitmapData *handedA, *handedB;
static int handedRoom;
static bool handed_room(int w, int h, bool opaque) { (void)w, (void)h, (void)opaque; return (int)handedA->gpuSurface + (int)handedB->gpuSurface < handedRoom; }
static int check_gfx_canvas_handed(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 160, H = 120, FRAMES = 150 };
	static AS3_PLAIN uint32_t want[FRAMES][W * H / 16]; static BitmapData *b[4]; static uint32_t readBack[2][FRAMES];
	as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	Matrix one = {1, 0, 0, 1, 0, 0}; int bad = 0, shape = 0;
	for (int run = 0; run < 3; run++) { /* 0: on the CPU, 1: room for one surface, 2: for both */
		Gpu_autoSurfaces = run > 0;
		BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u), *a = handedA = b[1] = BitmapData_new(W, H, false, 0), *c = handedB = b[2] = BitmapData_new(W, H, false, 0);
		BitmapData_pixelsNow(screen); handedRoom = run; Gpu_surfaceRoom = run > 0 ? handed_room : NULL;
		for (int f = 0; f < FRAMES; f++) {
			Gpu_beginFrame(screen); Gpu_recording = run > 0;
			if (f % 50 != 45) { /* (else: a frame in which the game draws nothing) */
				BitmapData_fillRect(a, Rectangle_new(0, 0, W, H), 0xFF102030u); BitmapData_fillRect(a, Rectangle_new(f % 100, 20, 40, 40), 0xFFFF0000u + (uint32_t)f);
				BitmapData_copyPixels(c, a, Rectangle_new(0, 0, W, H), Point_new(0, 0), false);
			}
			if (f == 55) { BitmapData_fillRect(c, Rectangle_new(8, 8, 20, 90), 0xFF00FF00u); }
			if (f == 105) { BitmapData_setPixel32(c, 4, 4, 0xFFFFFFFFu); }
			if (f == 108) { readBack[run > 0][f] = BitmapData_getPixel32(c, 20, 30); }
			if (f == 110) { BitmapData_fillRect(a, Rectangle_new(0, 0, W, 60), 0xFF0000FFu); } /* after the copy: not in the picture */
			BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false); Gpu_recording = false;
			if (run > 0) { Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); }
			for (int i = 0; i < W * H / 16; i++) {
				uint32_t p = BitmapData_getPixel32(screen, i % (W / 4) * 4, i / (W / 4) * 4);
				if (run == 0) { want[f][i] = p; }
				else if (p != want[f][i] && bad++ < 6) { printf("run %d frame %d at %d,%d: %08x, %08x wanted\n", run, f, i % (W / 4) * 4, i / (W / 4) * 4, (unsigned)p, (unsigned)want[f][i]); }
			}
			if (run > 0 && (f == 44 || f == 46 || f == 54) && (!a->gpuSurface || c->gpuSurface)) {
				shape++; printf("run %d frame %d: the painted canvas a surface %d, its copy %d\n", run, f, a->gpuSurface, c->gpuSurface); }
		}
	}
	Gpu_surfaceRoom = NULL;
	printf("%d wrong, %d times the wrong surface, read %08x %08x\n", bad, shape, (unsigned)readBack[0][108], (unsigned)readBack[1][108]);
	if (bad || shape || readBack[0][108] != readBack[1][108]) { return 1; }
	printf("ok\n");
	return 0;
}

static int seriesMoved, seriesGiven;
static bool series_move(BitmapData *from, BitmapData *to) { (void)from, (void)to; seriesMoved++; return true; }
static void series_give(BitmapData *bd) { seriesGiven += bd->gpuSurface; }
/* a figure as beginBitmapFill and drawRect put it there, every other one mirrored */
static void series_figure(BitmapData *to, BitmapData *sheet, int x, int y, bool mirrored)
{
	const double m[6] = {mirrored ? -1 : 1, 0, 0, 1, x, y}, ident[6] = {1, 0, 0, 1, 0, 0}, ct[8] = {1, 1, 1, 1, 0, 0, 0, 0};
	const double pts[10] = {x, y, x + 64, y, x + 64, y + 64, x, y + 64, x, y};
	As3List *fill = List_new();
	List_push(fill, any_str("bitmap"));
	List_push(fill, any_obj(sheet));
	List_push(fill, any_obj(num_list(m, 6)));
	List_push(fill, any_bool(true));
	List_push(fill, any_bool(false));
	GraphicsRaster_fillPolygon(to, num_list(pts, 10), fill, num_list(ident, 6), num_list(ct, 8));
}
/* @gfx_canvas_series: a game that makes new BitmapData each frame, paints them and shows them (Death vs Monstars). From the fourth
   frame on they are surfaces at their first draw, never more of them than two frames need; the pictures are the CPU's at every
   frame, also when the game stops doing it, when it shows an old one again, and when it writes one pixel by pixel. In the last run
   it disposes of the old one before it makes the next: the next one still gets its surface, and none is given back */
static int series_run(const int W, const int H, const bool fills)
{
	enum { FRAMES = 60, EACH = 2, MOST = 640 * 480 / 16 };
	static AS3_PLAIN uint32_t want[FRAMES][MOST]; static BitmapData *b[8];
	as3_gc_set_stack_base((const char *)testStackBase + 256); host_gc_roots(); as3_gc_add_root(b, sizeof b); as3_gc_enabled = true;
	Matrix one = {1, 0, 0, 1, 0, 0}; int bad = 0, late = 0;
	BitmapData *sheet = b[1] = BitmapData_new(64, 64, true, 0);
	for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) { BitmapData_setPixel32(sheet, x, y, x < 8 ? 0 : 0xFF000000u | (uint32_t)(x * 4 << 16 | y * 4 << 8 | (x ^ y))); }
	for (int run = 0; run < 3; run++) {
		Gpu_autoSurfaces = run > 0;
		if (run == 2) { Gpu_moveSurface = series_move, Gpu_releaseTexture = series_give; }
		BitmapData *screen = b[0] = BitmapData_new(W, H, false, 0xFF000000u);
		BitmapData_pixelsNow(screen);
		for (int f = 0; f < FRAMES; f++) {
			Gpu_beginFrame(screen); Gpu_recording = run > 0;
			BitmapData_fillRect(screen, Rectangle_new(0, 0, W, H), 0xFF203040u);
			for (int e = 0; e < EACH; e++) {
				if (f < 40 || f > 45) { /* (else: the last ones stay) */
					if (run == 2 && f > 0) { BitmapData_dispose(b[2 + e]); }
					BitmapData *c = b[2 + e] = BitmapData_new(W, H, true, 0);
					for (int k = 0; k < 5; k++) {
						if (fills) {
							series_figure(c, sheet, k * 25 + f % 20, 10 + 40 * e + k, k % 2 != 0);
							continue;
						}
						BitmapData_copyPixels(c, sheet, Rectangle_new(k * 3, 5, 40, 40), Point_new(k * 25 + f % 20, 10 + 40 * e + k), true);
					}
					if (f == 50 && e == 1) { BitmapData_setPixel32(c, 8, 8, 0xFFFFFFFFu); }
					late += run > 0 && f >= 4 && f < 40 && !c->gpuSurface;
				}
			}
			for (int e = 0; e < EACH; e++) { BitmapData_draw(screen, b[2 + e], &one, NULL, NULL, NULL, false); }
			Gpu_recording = false;
			if (run > 0) { Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true); }
			for (int i = 0; i < W * H / 16; i++) {
				uint32_t p = BitmapData_getPixel32(screen, i % (W / 4) * 4, i / (W / 4) * 4);
				if (run == 0) { want[f][i] = p; }
				else if (p != want[f][i] && bad++ < 6) { printf("frame %d at %d,%d: %08x, %08x wanted\n", f, i % (W / 4) * 4, i / (W / 4) * 4, (unsigned)p, (unsigned)want[f][i]); }
			}
			if (f % 7 == 0) { as3_gc_collect(); }
			if (run == 2 && f == 4) { seriesMoved = seriesGiven = 0; } /* (the run before left some) */
			if (run == 2 && f == 39 && (seriesMoved < 34 * EACH || seriesGiven > 0)) {
				printf("disposed of: %d surfaces handed on, %d given back\n", seriesMoved, seriesGiven);
				return 1;
			}
		}
	}
	Gpu_moveSurface = NULL, Gpu_releaseTexture = NULL;
	printf("%dx%d: %d wrong pixels, %d pictures drawn on the CPU\n", W, H, bad, late);
	return bad || late;
}
/* ... and large ones: one of 256 K pixels that nobody saw yet is drawn in parts (bitmap_sheet.h), which was decided first, so no canvas
   of Death vs Monstars became a surface any more: 83 -> 29 % of its speed (Azahar, 64 MB, 2026-12-24) */
static int check_gfx_canvas_series(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	/* (true: painted with bitmap fills. How to Raise a Dragon's whole picture stayed on the CPU for four of them a frame: each was counted as
	   a write that the GPU cannot do, because its target was not on the GPU, 2027-01-01) */
	if (series_run(160, 120, false) != 0 || series_run(640, 480, false) != 0 || series_run(160, 120, true) != 0) { return 1; }
	printf("ok\n");
	return 0;
}

/* @canvas_read (2026-12-24): what reads the pixels of a bitmap composed on the GPU gets what was drawn into it in this frame, for each
   call that reads a source, into a CPU bitmap and into another such canvas. A copy through a mask read the pixels of the
   frame before: the pages of How to Raise a Dragon had no text and half a picture where a mask is made on the CPU. The same after
   the stage was drawn on in this frame, which made every such read fail; what the stage shows must stay right too. Such a canvas is read once and is then the CPU's: played early
   and read back in every frame, Hack Slash Crawl's work was 51 ms and not 34 (Azahar, 64 MB) */
static const char *const canvasReaders[] = {"copyPixels", "draw", "masked: source", "masked: mask", "copyChannel", "merge", "threshold", "paletteMap", "blur", "shadow",
	"displacement: source", "displacement: map", "scroll", "colour matrix", "clone"};
static void canvas_reader(int kind, BitmapData *to, BitmapData *canvas, BitmapData *plain)
{
	const Rectangle all = Rectangle_new(0, 0, 64, 64);
	const Point at = Point_new(0, 0);
	Matrix half = {0.5, 0, 0, 0.5, 3, 5};
	static uint32_t table[256];
	for (int i = 0; i < 256; i++) {
		table[i] = (uint32_t)(255 - i) << 16;
	}
	switch (kind) {
	case 0: BitmapData_copyPixels(to, canvas, all, at, true); break;
	case 1: BitmapData_draw(to, canvas, &half, NULL, NULL, NULL, false); break;
	case 2: BitmapData_copyPixelsMasked(to, canvas, all, at, plain, at, true); break;
	case 3: BitmapData_copyPixelsMasked(to, plain, all, at, canvas, at, true); break;
	case 4: BitmapData_copyChannel(to, canvas, all, at, 1, 4); break;
	case 5: BitmapData_merge(to, canvas, all, at, 128, 64, 200, 256); break;
	case 6: BitmapData_threshold(to, canvas, all, at, "==", 0xFFFF0000u, 0xFF00FF00u, 0xFFFFFFFFu, true); break;
	case 7: BitmapData_paletteMap(to, canvas, all, at, table, 256, NULL, 0, NULL, 0, NULL, 0); break;
	case 8: FilterNative_blur(to, canvas, all, at, 4, 4, 1); break;
	case 9: FilterNative_shadow(to, canvas, all, at, 0x204060, 1, 4, 4, 2, 1, 3, 3, false, false, false); break;
	case 10: FilterNative_displacement(to, canvas, all, at, plain, at, 1, 2, 8, 8, "clamp", 0, 0); break;
	case 11: FilterNative_displacement(to, plain, all, at, canvas, at, 1, 2, 8, 8, "clamp", 0, 0); break;
	case 12: BitmapData_scroll(canvas, 5, 7); BitmapData_copyPixels(to, canvas, all, at, true); break;
	case 13: {
		static const Number swap[20] = {0, 0, 1, 0, 9, 0, 0.5, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0};
		BitmapData_applyColorMatrixFilter(to, canvas, all, at, swap);
		break;
	}
	default: BitmapData_copyPixels(to, BitmapData_clone(canvas), all, at, true); break;
	}
}

static int check_canvas_read(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	Gpu_autoSurfaces = true;
	int bad = 0;
	for (int kind = 0; kind < (int)(sizeof canvasReaders / sizeof canvasReaders[0]); kind++) {
		for (int way = 0; way < 4; way++) {
			const int into = way & 1, stage = way >> 1;
			BitmapData *made[2] = {NULL, NULL}, *shown[2] = {NULL, NULL}, *canvas = NULL;
			for (int gpu = 0; gpu < 2; gpu++) {
				BitmapData *screen = shown[gpu] = BitmapData_new(64, 64, false, 0xFF000000u), *to = made[gpu] = BitmapData_new(64, 64, true, 0xFF101010u);
				canvas = BitmapData_new(64, 64, true, 0);
				BitmapData *plain = BitmapData_new(64, 64, true, 0);
				BitmapData *other = BitmapData_new(64, 64, true, 0);
				BitmapData_pixelsNow(other), BitmapData_pixelsNow(screen), BitmapData_pixelsNow(to), BitmapData_pixelsNow(canvas), BitmapData_pixelsNow(plain);
				BitmapData_fillRect(plain, Rectangle_new(8, 8, 40, 40), 0xFF80C020u);
				if (gpu != 0) {
					canvas->gpuSurface = canvas->gpuSeed = canvas->gpuAuto = true;
					to->gpuSurface = to->gpuSeed = to->gpuAuto = into != 0;
					other->gpuSurface = other->gpuSeed = other->gpuAuto = true;
				}
				for (int f = stage != 0 ? 2 : 0; f < 3; f++) { /* (another picture in each frame; after the stage a canvas of this frame: one refused before is the CPU's for good) */
					Gpu_beginFrame(screen);
					Gpu_recording = gpu != 0;
					if (stage != 0) {
						BitmapData_fillRect(screen, Rectangle_new(0, 0, 64, 64), 0xFF303030u);
						BitmapData_fillRect(other, Rectangle_new(0, 0, 64, 64), 0xFF00A000u + (uint32_t)f);
						BitmapData_copyPixels(screen, other, Rectangle_new(0, 0, 20, 64), Point_new(3, 0), false);
					}
					BitmapData_fillRect(to, Rectangle_new(0, 0, 64, 64), 0xFF101010u);
					BitmapData_fillRect(canvas, Rectangle_new(0, 0, 64, 64), 0);
					BitmapData_fillRect(canvas, Rectangle_new(4 + f * 9, 6, 30, 44), 0xFFFF0000u);
					BitmapData_fillRect(canvas, Rectangle_new(12, 20 + f * 5, 40, 12), 0xFF2040C0u);
					canvas_reader(kind, to, canvas, plain);
					if (stage != 0) {
						BitmapData_copyPixels(screen, to, Rectangle_new(0, 0, 30, 64), Point_new(30, 0), false);
					}
					if (f == 2 && stage == 0) {
						(void)BitmapData_getPixel32(to, 0, 0); /* (brought back) */
					}
					Gpu_recording = false;
					Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
				}
			}
			if (stage != 0 && into == 0 && kind >= 2 && canvas->gpuSurface) { /* (a canvas written into was played for already) */
				printf("%s: read back in every frame\n", canvasReaders[kind]);
				bad++;
			}
			int differ = 0;
			for (int y = 0; y < 64; y++) {
				for (int x = 0; x < 64; x++) {
					differ += stage == 0 ? BitmapData_getPixel32(made[0], x, y) != BitmapData_getPixel32(made[1], x, y) :
						BitmapData_getPixel32(shown[0], x, y) != BitmapData_getPixel32(shown[1], x, y);
				}
			}
			if (differ != 0) {
				printf("%s into %s%s: %d pixels are not the CPU's\n", canvasReaders[kind], into != 0 ? "a canvas" : "a CPU bitmap",
					stage != 0 ? " after the stage" : "", differ);
				bad++;
			}
		}
	}
	Gpu_autoSurfaces = false;
	printf("%s\n", bad != 0 ? "wrong" : "ok");
	return bad != 0;
}

/* @gfx_surface_alias: flash.c a whole copy of a GPU surface */
static int check_gfx_surface_alias(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(16, 16, true, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	Gpu_autoSurfaces = true; /* as in a translated game (platform/flash) */
	BitmapData *canvas = BitmapData_new(64, 64, true, 0);
	canvas->gpuSurface = true;
	BitmapData *copy = BitmapData_new(64, 64, true, 0);
	BitmapData *small = BitmapData_new(16, 16, true, 0);
	small->gpuSurface = true;
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	BitmapData_fillRect(canvas, Rectangle_new(0, 0, 64, 64), 0xFFFF0000u);
	BitmapData_copyPixels(copy, canvas, Rectangle_new(0, 0, 64, 64), Point_new(0, 0), false);
	Matrix quarter = {0.25, 0, 0, 0.25, 0, 0};
	BitmapData_draw(small, copy, &quarter, NULL, NULL, NULL, true);
	BitmapData_copyPixels(screen, small, Rectangle_new(0, 0, 16, 16), Point_new(0, 0), false);
	Gpu_recording = false;
	bool fromCanvas = false;
	for (int i = 0; i < Gpu_list.count; i++)
		if (Gpu_list.cmds[i].target == small && Gpu_list.cmds[i].src == canvas) { fromCanvas = true; }
	Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
	uint32_t seen = BitmapData_getPixel32(screen, 8, 8);
	printf("copy a GPU surface: %d, drawn from the canvas: %d, picture %08x (ffff0000 wanted)\n",
		copy->gpuSurface, fromCanvas, (unsigned)seen);
	if (copy->gpuSurface || !fromCanvas || seen != 0xFFFF0000u) {
		for (int i = 0; i < Gpu_list.count; i++)
			printf("  command %d: op %d target %s src %s color %08x\n", i, Gpu_list.cmds[i].op,
				Gpu_list.cmds[i].target == canvas ? "canvas" : Gpu_list.cmds[i].target == small ? "small" : Gpu_list.cmds[i].target == NULL ? "screen" : "?",
				Gpu_list.cmds[i].src == canvas ? "canvas" : Gpu_list.cmds[i].src == small ? "small" : Gpu_list.cmds[i].src == NULL ? "none" : "?", (unsigned)Gpu_list.cmds[i].color);
		return 1;
	}
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_gradient: flash/raster.c gradient_rect + Gpu_gradientStrip */
static int check_gfx_gradient(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int w = 24, h = 40;
	BitmapData *cpu = BitmapData_new(w, h, true, 0xFF00FF00u), *gpu = BitmapData_new(w, h, true, 0xFF00FF00u);
	BitmapData_pixelsNow(cpu);
	BitmapData_pixelsNow(gpu);
	gradient_into(cpu, w, h); /* not recorded: the scan lines */
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	gradient_into(gpu, w, h);
	Gpu_recording = false;
	int commands = Gpu_list.count;
	bool strip = commands == 1 && Gpu_list.cmds[0].op == GPUCMD_IMAGE && Gpu_list.cmds[0].src != NULL && Gpu_list.cmds[0].src->height == h;
	Gpu_playSoftware(&Gpu_list, gpu, false);
	int worst = 0;
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
		uint32_t a = BitmapData_getPixel32(cpu, x, y), b = BitmapData_getPixel32(gpu, x, y);
		for (int k = 0; k < 32; k += 8) { int d = abs((int)((a >> k) & 255) - (int)((b >> k) & 255)); if (d > worst) { worst = d; } }
	}
	printf("%d commands (one strip: %d), largest channel difference %d; top %08x bottom %08x\n", commands, (int)strip, worst,
		(unsigned)BitmapData_getPixel32(cpu, 3, 0), (unsigned)BitmapData_getPixel32(cpu, 3, h - 1));
	if (!strip || worst > 3) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_strip_shared: flash/gpu.c Gpu_gradientStrip: a shared strip */
static int check_gfx_strip_shared(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	const int h = 16;
	uint32_t red[16], blue[16];
	for (int i = 0; i < h; i++) red[i] = 0xFFFF0000u, blue[i] = 0xFF0000FFu;
	BitmapData *screen = BitmapData_new(4, h, true, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	bool rec1 = Gpu_gradientStrip(screen, 0, 0, 4, h, red, true);
	Gpu_recording = false;
	BitmapData *strip = Gpu_list.count == 1 ? Gpu_list.cmds[0].src : NULL;
	Gpu_playSoftware(&Gpu_list, screen, false);
	if (!rec1 || strip == NULL) { printf("no strip recorded\n"); return 1; }
	/* a view of the strip, as the PC player's copy of it makes one */
	BitmapData *view = BitmapData_new(1, h, true, 0);
	BitmapData_copyPixels(view, strip, Rectangle_new(0, 0, 1, h), Point_new(0, 0), false);
	bool shared = strip->pixelsShared;
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	bool rec2 = Gpu_gradientStrip(screen, 0, 0, 4, h, blue, true);
	Gpu_recording = false;
	bool same = Gpu_list.count == 1 && Gpu_list.cmds[0].src == strip;
	Gpu_playSoftware(&Gpu_list, screen, false);
	uint32_t got = BitmapData_getPixel32(screen, 2, h / 2), old = BitmapData_getPixel32(view, 0, h / 2);
	printf("strip shared by a view: %d, the same strip again: %d; drawn %08x (blue wanted), the view %08x (red wanted)\n",
		(int)shared, (int)same, (unsigned)got, (unsigned)old);
	if (!rec2 || got != 0xFF0000FFu || old != 0xFFFF0000u) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_canvas_early: flash/gpu.c canvas_early */
static int check_gfx_canvas_early(int argc, char **argv)
{
	Gpu_pixelsRecorded = 0; /* each pixel is one of a game that paints with them */
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	const int W = 160, H = 120;
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u), *man = BitmapData_new(8, 8, true, 0xFF00FF00u), *c[5];
	BitmapData_pixelsNow(screen); BitmapData_setPixel32(man, 1, 1, 0xFF0000FFu);
	Gpu_autoSurfaces = true; Gpu_playNow = test_no_play;
	int first[5] = {0, 0, 0, 0, 0}, wrong = 0;
	for (int k = 0; k < 5; k++) {
		c[k] = BitmapData_new(W, H, true, 0xFF000000u);
		if (k != 2) { Gpu_stageBitmap(c[k]); }
		if (k == 3) { BitmapData_setPixel32(c[k], 5, 5, 0xFFFFFFFFu); }
		for (int f = 1; f <= 4; f++) {
			Gpu_beginFrame(screen);
			Gpu_recording = true;
			if (k != 3 || f > 1) { BitmapData_fillRect(c[k], Rectangle_new(0, 0, W, H), 0xFF800000u + (uint32_t)f); }
			BitmapData_copyPixels(c[k], man, Rectangle_new(0, 0, 8, 8), Point_new(10 * f, 20), true);
			if (c[k]->gpuSurface && first[k] == 0) { first[k] = f; }
			Matrix one = {1, 0, 0, 1, 0, 0};
			BitmapData_draw(screen, c[k], &one, NULL, NULL, NULL, false);
			Gpu_recording = false;
			Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
			uint32_t a = BitmapData_getPixel32(screen, 10 * f, 20), b = BitmapData_getPixel32(screen, 10 * f + 1, 21), d = BitmapData_getPixel32(screen, 100, 100);
			wrong += a != 0xFF00FF00u || b != 0xFF0000FFu || (d != 0xFF800000u + (uint32_t)f && !(k == 3 && f == 1));
		}
		if (k == 3) { /* the canvas written pixel by pixel while recording: back to the CPU, its size not early any more */
			Gpu_beginFrame(screen); Gpu_recording = true;
			BitmapData_copyPixels(c[k], man, Rectangle_new(0, 0, 8, 8), Point_new(9, 9), true); /* (something the platform had to play first) */
			BitmapData_setPixel32(c[k], 3, 3, 0xFFFFFFFFu);
			Gpu_recording = false;
		}
	}
	printf("a surface from frame: the first canvas %d, the next one %d, not shown by a Bitmap %d, with a pixel of its own %d, after a canvas written by pixel %d; wrong pictures %d\n",
		first[0], first[1], first[2], first[3], first[4], wrong);
	if (first[0] < 2 || first[1] != 1 || first[2] == 1 || first[3] == 1 || first[4] == 1 || wrong) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_copy_outside */
static int check_gfx_copy_outside(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *screen = BitmapData_new(200, 100, false, 0xFF000000u), *tile = BitmapData_new(48, 16, true, 0);
	BitmapData_pixelsNow(screen); BitmapData_setPixel32(tile, 1, 1, 0xFF0000FFu);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	uint32_t seed = 7; int dropped = 0, wrong = 0, recorded = 0;
	for (int k = 0; k < 40000; k++) {
		double v[6];
		for (int i = 0; i < 6; i++) seed = seed * 1103515245u + 12345u, v[i] = (seed >> 8) % 10000 / 10000.0;
		Rectangle r = Rectangle_new(v[0] * 60 - 10, v[1] * 24 - 6, v[2] * 50, v[3] * 20);
		Point p = Point_new(v[4] * 500 - 200, v[5] * 200 - 60);
		if (k % 3 == 0) { r.x = floor(r.x), r.y = floor(r.y), r.width = floor(r.width), r.height = floor(r.height), p.x = floor(p.x) - 0.0000001, p.y = floor(p.y) - 0.0000001; }
		bool out = Gpu_copyOutside(screen, &r, &p);
		int before = Gpu_list.count;
		Gpu_copyPixels(screen, tile, r, p, true); /* the long way */
		dropped += out; recorded += Gpu_list.count > before;
		wrong += out && Gpu_list.count > before;
	}
	Rectangle r = Rectangle_new(0, 0, 48, 16); Point p = Point_new(NAN, NAN);
	wrong += Gpu_copyOutside(screen, &r, &p) || Gpu_copyOutside(tile, &r, &(Point){900, 900});
	printf("of 40000 copies %d dropped at once, %d recorded, %d dropped that would be recorded\n", dropped, recorded, wrong);
	if (wrong || dropped < 10000 || recorded < 5000) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_draw_outside: BitmapData.draw of a picture wholly outside its target records no command (2026-12-18; copies
   had this, Gpu_copyOutside, draws not: a Bitmap scrolled off the stage was still a quad on the 3DS). Every draw it
   drops must change no pixel of the same draw on the CPU; turned, mirrored, scaled and smoothed draws */
static int check_gfx_draw_outside(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 200, H = 100, N = 3000 };
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u), *cpu = BitmapData_new(W, H, false, 0xFF000000u);
	BitmapData *src = BitmapData_new(12, 10, true, 0xFF0000FFu);
	BitmapData_pixelsNow(screen); BitmapData_pixelsNow(cpu); BitmapData_pixelsNow(src);
	static Matrix ms[N];
	static bool recorded[N];
	uint32_t seed = 11;
	for (int k = 0; k < N; k++) {
		double v[5];
		for (int i = 0; i < 5; i++) seed = seed * 1103515245u + 12345u, v[i] = (seed >> 8) % 10000 / 10000.0;
		double s = 0.3 + v[0] * 2.7, t = k % 3 == 0 ? v[1] * 6.2832 : 0;
		Matrix m = {s * cos(t), s * sin(t), -s * sin(t), s * cos(t), v[2] * 600 - 250, v[3] * 300 - 120};
		if (k % 5 == 1) { m.a = -m.a, m.b = -m.b; } /* mirrored */
		if (k % 7 == 2) { m.c = -m.c, m.d = -m.d; }
		ms[k] = m;
	}
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	for (int k = 0; k < N; k++) {
		int before = Gpu_list.count;
		Gpu_draw(screen, src, &ms[k], NULL, NULL, NULL, k % 2 == 0);
		recorded[k] = Gpu_list.count > before;
	}
	/* never dropped: a NaN place (the long way decides), and a picture inside the sideways margin (the right eye's shift) */
	Matrix odd[2] = {{1, 0, 0, 1, NAN, 10}, {1, 0, 0, 1, W + 20, 10}};
	int kept = 0;
	for (int k = 0; k < 2; k++) {
		int before = Gpu_list.count;
		Gpu_draw(screen, src, &odd[k], NULL, NULL, NULL, false);
		kept += Gpu_list.count > before;
	}
	Gpu_recording = false;
	int dropped = 0, wrong = 0;
	for (int k = 0; k < N; k++) {
		if (recorded[k]) { continue; }
		dropped++;
		BitmapData_draw(cpu, src, &ms[k], NULL, NULL, NULL, k % 2 == 0); /* the CPU: Flash's picture */
		const uint32_t *p = BitmapData_pixelsNow(cpu);
		int changed = 0;
		for (int i = 0; i < W * H; i++) changed += p[i] != 0xFF000000u;
		if (changed) {
			if (wrong++ < 4) { printf("draw %d dropped, but the CPU changes %d pixels\n", k, changed); }
			BitmapData_fillRect(cpu, Rectangle_new(0, 0, W, H), 0xFF000000u);
		}
	}
	printf("of %d draws %d dropped, %d of them change pixels on the CPU; kept %d of 2 that must stay\n", N, dropped, wrong, kept);
	if (wrong || kept != 2 || dropped < N / 3 || dropped > N - N / 10) { return 1; }
	printf("ok\n");
	return 0;
}

/* @gfx_turned */
static int check_gfx_turned(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *src = BitmapData_new(10, 10, true, 0xFFFF0000u), *a = BitmapData_new(40, 40, true, 0xFF000000u), *b = BitmapData_new(40, 40, true, 0xFF000000u);
	BitmapData_pixelsNow(src); BitmapData_pixelsNow(a); BitmapData_pixelsNow(b);
	int bad = 0;
	for (int k = 0; k < 24; k++) for (int smooth = 0; smooth < 2; smooth++) {
		Number t = k * 0.2618 + 0.05;
		Matrix m = {1.5 * cos(t), 1.5 * sin(t), -1.5 * sin(t), 1.5 * cos(t), 20, 20};
		BitmapData_fillRect(a, Rectangle_new(0, 0, 40, 40), 0xFF000000u);
		BitmapData_draw(a, src, &m, NULL, NULL, NULL, smooth != 0);
		Gpu_beginFrame(b); Gpu_recording = true;
		BitmapData_fillRect(b, Rectangle_new(0, 0, 40, 40), 0xFF000000u);
		BitmapData_draw(b, src, &m, NULL, NULL, NULL, smooth != 0);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, b, NULL, false, true);
		int lost = 0;
		for (int y = 0; y < 40; y++) for (int x = 0; x < 40; x++) lost += BitmapData_getPixel32(a, x, y) >> 16 != BitmapData_getPixel32(b, x, y) >> 16;
		if (lost > 8) { if (bad++ < 4) { printf("%d degrees, smooth %d: %d pixels differ\n", k * 15, smooth, lost); } }
	}
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_clip */
static int check_gfx_clip(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *src = BitmapData_new(24, 20, true, 0), *a = BitmapData_new(64, 48, true, 0xFF000000u), *b = BitmapData_new(64, 48, true, 0xFF000000u);
	for (int y = 0; y < 20; y++) for (int x = 0; x < 24; x++) BitmapData_setPixel32(src, x, y, (x + y) % 5 == 0 ? 0 : 0xFF000000u | (uint32_t)(x * 10) << 16 | (uint32_t)(y * 12) << 8 | 0x40);
	BitmapData_pixelsNow(a); BitmapData_pixelsNow(b);
	static const double scales[] = {1, 2, 3, 1.5, 0.5, 0.375}; /* (exact as float: 0.3 is not, a pixel between two texels may take the other one) */
	static const int clips[][4] = {{8, 6, 30, 20}, {0, 0, 64, 48}, {-5, -5, 20, 20}, {50, 40, 40, 40}, {20, 10, 1, 1}, {9, 7, 13, 11}};
	int bad = 0;
	for (int k = 0; k < 6; k++) for (int c = 0; c < 6; c++) for (int at = -30; at <= 12; at += 7) for (int turned = 0; turned < 2; turned++) {
		Matrix m = {scales[k], turned ? 0.4 : 0, turned ? -0.4 : 0, scales[k], at, at / 2};
		Rectangle clip = Rectangle_new(clips[c][0], clips[c][1], clips[c][2], clips[c][3]);
		ColorTransform ct = ColorTransform_new(1, 0.5, 1, 1, 0, 0, 0, 0);
		BitmapData_fillRect(a, Rectangle_new(0, 0, 64, 48), 0xFF102030u);
		BitmapData_draw(a, src, &m, c & 1 ? &ct : NULL, NULL, &clip, false);
		Gpu_beginFrame(b); Gpu_recording = true;
		BitmapData_fillRect(b, Rectangle_new(0, 0, 64, 48), 0xFF102030u);
		int before = Gpu_list.count;
		BitmapData_draw(b, src, &m, c & 1 ? &ct : NULL, NULL, &clip, false);
		Gpu_recording = false;
		if (!turned && Gpu_list.count > before && Gpu_list.cmds[before].src != src) { if (bad++ < 4) { printf("scale %g clip %d at %d: not drawn from its source\n", scales[k], c, at); } }
		Gpu_playSoftwareView(&Gpu_list, b, NULL, false, true);
		int outside = 0, inside = 0;
		for (int y = 0; y < 48; y++) for (int x = 0; x < 64; x++) if (BitmapData_getPixel32(a, x, y) != BitmapData_getPixel32(b, x, y)) {
			if (x >= clip.x && y >= clip.y && x < clip.x + clip.width && y < clip.y + clip.height) { inside++; } else { outside++; }
		}
		if (outside || inside) { if (bad++ < 12) { printf("scale %g clip %d at %d turned %d: %d pixels differ in the clip, %d outside\n", scales[k], c, at, turned, inside, outside); } }
	}
	if (bad) { printf("%d bad\n", bad); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_turned_clip: a GPU picture turned with a clip: the command's clip, honoured by the players */
static int check_gfx_turned_clip(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *src = BitmapData_new(24, 20, true, 0), *a = BitmapData_new(64, 48, true, 0xFF000000u), *b = BitmapData_new(64, 48, true, 0xFF000000u);
	for (int y = 0; y < 20; y++) for (int x = 0; x < 24; x++) BitmapData_setPixel32(src, x, y, (x + y) % 5 == 0 ? 0 : 0xFF000000u | (uint32_t)(x * 10) << 16 | (uint32_t)(y * 12) << 8 | 0x40);
	BitmapData_pixelsNow(a); BitmapData_pixelsNow(b);
	src->gpuSurface = true; /* as a surface: draw_record takes the GPU path (its pixels are here for the software player) */
	int bad = 0;
	static const int clips[][4] = {{8, 6, 30, 20}, {10, 9, 13, 11}, {20, 10, 1, 1}};
	for (int k = 0; k < 3; k++) for (int c = 0; c < 3; c++) {
		Matrix m = {1.5 * cos(k), 1.5 * sin(k), -1.5 * sin(k), 1.5 * cos(k), 20 + 3 * k, 12 + 2 * c};
		Rectangle clip = Rectangle_new(clips[c][0], clips[c][1], clips[c][2], clips[c][3]);
		src->gpuSurface = false;
		BitmapData_fillRect(a, Rectangle_new(0, 0, 64, 48), 0xFF102030u);
		BitmapData_draw(a, src, &m, NULL, NULL, &clip, false);
		src->gpuSurface = true;
		Gpu_beginFrame(b); Gpu_recording = true;
		BitmapData_fillRect(b, Rectangle_new(0, 0, 64, 48), 0xFF102030u);
		BitmapData_draw(b, src, &m, NULL, NULL, &clip, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, b, NULL, false, true);
		int outside = 0, inside = 0;
		for (int y = 0; y < 48; y++) for (int x = 0; x < 64; x++) if (BitmapData_getPixel32(a, x, y) != BitmapData_getPixel32(b, x, y)) {
			if (x >= clip.x && y >= clip.y && x < clip.x + clip.width && y < clip.y + clip.height) { inside++; } else { outside++; }
		}
		if (outside || inside) { if (bad++ < 12) { printf("clip %d at %d turned: %d pixels differ in the clip, %d outside\n", c, k, inside, outside); } }
	}
	if (bad) { printf("%d bad\n", bad); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_pieces */
static int check_gfx_pieces(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *sheet[3], *screen = BitmapData_new(96, 64, false, 0xFF000000u), *eye[2][2];
	uint32_t rnd = 12345;
	#define R(n) ((int)((rnd = rnd * 1103515245u + 12345u) >> 16 & 0x7FFF) % (n))
	for (int i = 0; i < 3; i++) {
		sheet[i] = BitmapData_new(i == 2 ? 100 : 64, i == 2 ? 70 : 16, i != 1, 0);
		for (int y = 0; y < sheet[i]->height; y++) for (int x = 0; x < sheet[i]->width; x++) BitmapData_setPixel32(sheet[i], x, y, R(4) == 0 ? 0 : (R(3) == 0 ? 0x80000000u : 0xFF000000u) | (uint32_t)(R(256) << 16 | R(256) << 8 | R(256)));
	}
	for (int k = 0; k < 4; k++) eye[k / 2][k % 2] = BitmapData_new(96, 64, false, 0xFF000000u);
	int bad = 0, joined = 0, most = 0, least = 0;
	for (int round = 0; round < 300; round++) {
		uint32_t seed = rnd;
		BitmapData *before = BitmapData_new(64, 16, true, 0);
		BitmapData_copyPixels(before, sheet[0], Rectangle_new(0, 0, 64, 16), Point_new(0, 0), false);
		for (int way = 0; way < 2; way++) {
			rnd = seed; Gpu_noPieces = way == 0;
			BitmapData_copyPixels(sheet[0], before, Rectangle_new(0, 0, 64, 16), Point_new(0, 0), false);
			BitmapData *canvas = BitmapData_new(96, 64, true, 0), *taken = BitmapData_new(96, 64, true, 0);
			canvas->gpuSurface = true; canvas->gpuAuto = true; canvas->stageCanvas = true;
			Gpu_autoSurfaces = true;
			Gpu_beginFrame(screen); Gpu_recording = true;
			BitmapData_fillRect(canvas, Rectangle_new(0, 0, 96, 64), 0xFF204060u);
			int n = 20 + R(60), from = R(3); bool merge = R(2) != 0;
			for (int i = 0; i < n; i++) {
				int what = R(40);
				if (what == 0) { BitmapData_fillRect(sheet[0], Rectangle_new(R(50), R(10), 5, 5), 0xFF00FF00u); }
				if (what == 1) { BitmapData_copyPixels(taken, canvas, Rectangle_new(0, 0, 96, 64), Point_new(0, 0), false); }
				if (what == 2) { BitmapData_copyPixels(canvas, taken, Rectangle_new(0, 0, 40, 30), Point_new(R(60), R(40)), true); }
				if (what == 3 || what == 4) { Stereo_dx = R(9) - 4; }
				if (what == 5) { merge = !merge; }
				if (what >= 6 && what <= 9) { from = R(3); }
				if (what == 10) { BitmapData_copyPixels(canvas, sheet[2], Rectangle_new(0, 0, 100, 70), Point_new(0, 0), false); }
				BitmapData_copyPixels(canvas, sheet[from], Rectangle_new(R(9) * 8 - 4 + R(2) * 0.5, R(3) * 8 - 4, 8 + R(9), 8), Point_new(R(120) - 16 + R(2) * 0.25, R(80) - 10), merge);
			}
			Stereo_dx = 0;
			BitmapData_draw(screen, canvas, NULL, NULL, NULL, NULL, false);
			Gpu_recording = false;
			if (way) { least += Gpu_list.count, joined += Gpu_list.segCount; } else { most += Gpu_list.count; }
			for (int e = 0; e < 2; e++) { BitmapData_fillRect(eye[way][e], Rectangle_new(0, 0, 96, 64), 0xFF000000u); Gpu_playSoftware(&Gpu_list, eye[way][e], e != 0); }
		}
		for (int e = 0; e < 2; e++) {
			int differ = 0;
			for (int y = 0; y < 64; y++) for (int x = 0; x < 96; x++) differ += BitmapData_getPixel32(eye[0][e], x, y) != BitmapData_getPixel32(eye[1][e], x, y);
			if (differ && bad++ < 6) { printf("round %d, %s eye: %d pixels differ\n", round, e ? "right" : "left", differ); }
		}
	}
	Gpu_noPieces = false;
	if (bad || least * 2 > most || joined < 3000) { printf("%d bad; %d commands instead of %d, %d pieces\n", bad, least, most, joined); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_pixel_fills (2026-12-23): flash/gpu.c Gpu_setPixel: a canvas painted anew every frame with bars of single pixels in it (Hack
   Slash Crawl's monsters) becomes a surface and stays one, its picture is that of the CPU, and the pixels are few commands. Before:
   on the CPU for 60 frames after each bar, 300 ms a frame on the console */
static void bar_scene(BitmapData *c, const BitmapData *man, int f)
{
	BitmapData_fillRect(c, Rectangle_new(0, 0, c->width, c->height), 0xFF101010u + (uint32_t)f);
	for (int i = 0; i < 12; i++) {
		BitmapData_copyPixels(c, man, Rectangle_new(0, 0, 8, 8), Point_new(12 * i + f % 5, 20 + i * 5), true);
		if (i % 3 == 0) {
			for (int k = 0; k < 40; k++) { /* column by column, with gaps, over the canvas's right edge */
				uint32_t colour = k < 25 ? 0xFF00FF00u : 0xFF440000u;
				if (k % 7 != 6) {
					BitmapData_setPixel32(c, 12 * i + k, 14 + i * 5, colour);
					BitmapData_setPixel32(c, 12 * i + k, 15 + i * 5, colour);
					BitmapData_setPixel(c, 12 * i + k, 16 + i * 5, colour - 0x3300u);
				}
			}
			BitmapData_setPixel32(c, 12 * i + 5, 15 + i * 5, 0xFFFFFFFFu); /* over a run, and one beside it again */
			BitmapData_setPixel32(c, 12 * i + 6, 15 + i * 5, 0xFF00FF00u);
			BitmapData_setPixel32(c, 12 * i + 5, 15 + i * 5, 0xFF00FF00u);
		}
	}
}
static int check_gfx_pixel_fills(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	const int W = 160, H = 120;
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u), *man = BitmapData_new(8, 8, true, 0xFF0000FFu);
	BitmapData *c = BitmapData_new(W, H, false, 0), *cpu = BitmapData_new(W, H, false, 0);
	BitmapData_pixelsNow(screen);
	BitmapData_pixelsNow(c);
	Gpu_autoSurfaces = true;
	Gpu_stageBitmap(c);
	int wrong = 0, frames = 0, most = 0;
	for (int f = 1; f <= 30; f++) {
		bar_scene(cpu, man, f); /* (nothing is recorded now) */
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		bar_scene(c, man, f);
		most = Gpu_list.count > most ? Gpu_list.count : most;
		Matrix one = {1, 0, 0, 1, 0, 0};
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		frames += c->gpuSurface;
		for (int i = 0; i < W * H; i++) {
			wrong += BitmapData_getPixel32(screen, i % W, i / W) != BitmapData_getPixel32(cpu, i % W, i / W);
		}
	}
	printf("a surface in %d of 30 frames, %d pixels wrong, at most %d commands\n", frames, wrong, most);
	if (frames < 26 || wrong != 0 || most > 140) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_canvas_ops: EVERY call that writes into a BitmapData, done once a frame to the canvas a game shows, between two draws of the
   game's own. None may turn the canvas into a CPU bitmap: then all the game draws into it is the CPU's work (Hack Slash Crawl's health
   bars, setPixel32: 460 ms a frame, Azahar 2026-12-23; found by a player, though the list of calls is short and known). And the picture
   must be the CPU's. `now`: the call cannot be recorded, so the GPU plays what it has and the canvas is read back, once a frame at most.
   tools/speed_scan.py reads this table: a call that becomes recordable loses its `now` here and its warning there */
typedef struct {
	const char *name;
	bool now;
	bool loose; /* the GPU's picture is near, not the same: a displacement in strips of Gpu_waterSeg pixels (gpu.c) */
} CanvasOp;
static const CanvasOp canvasOps[] = {
	{"fillRect", false}, {"copyPixels", false}, {"copyPixels alpha", false}, {"draw", false}, {"draw colour", false}, {"draw turned", false},
	{"draw add", false}, {"draw multiply", false}, {"draw erase", false}, {"draw invert", false}, {"draw overlay", false}, {"draw clip", false},
	{"colorTransform", false}, {"setPixel", false}, {"setPixel32", false},
	{"scroll", true}, {"copyPixelsMasked", true}, {"threshold", true}, {"merge", true}, {"copyChannel", true}, {"paletteMap", true},
	{"noise", true}, {"perlinNoise", true}, {"colour matrix", true}, {"displacement", true, true}, {"blur", true}, {"copied over itself", true},
	{"getPixel", true}, {"setPixel many", true},
};
#define CANVAS_OPS ((int)(sizeof canvasOps / sizeof *canvasOps))

static void canvas_op(BitmapData *c, BitmapData *pic, BitmapData *mask, int op, int f)
{
	const Rectangle all = Rectangle_new(0, 0, c->width, c->height), part = Rectangle_new(0, 0, 32, 32);
	const Point at = Point_new(40 + f % 9, 30);
	Matrix m = {1, 0, 0, 1, 50, 40}, turned = {0.8, 0.6, -0.6, 0.8, 60, 40};
	ColorTransform half = {1, 0.5, 0.25, 1, 0, 0, 0, 0};
	uint32_t table[256];
	switch (op) {
	case 0: BitmapData_fillRect(c, Rectangle_new(20, 20, 30, 9), 0xFF20C040u); break;
	case 1: BitmapData_copyPixels(c, pic, part, at, false); break;
	case 2: BitmapData_copyPixels(c, pic, part, at, true); break;
	case 3: BitmapData_draw(c, pic, &m, NULL, NULL, NULL, false); break;
	case 4: BitmapData_draw(c, pic, &m, &half, NULL, NULL, false); break;
	case 5: BitmapData_draw(c, pic, &turned, NULL, NULL, NULL, false); break;
	case 6: BitmapData_draw(c, pic, &m, NULL, "add", NULL, false); break;
	case 7: BitmapData_draw(c, pic, &m, NULL, "multiply", NULL, false); break;
	case 8: BitmapData_draw(c, pic, &m, NULL, "erase", NULL, false); break;
	case 9: BitmapData_draw(c, pic, &m, NULL, "invert", NULL, false); break;
	case 10: BitmapData_draw(c, pic, &m, NULL, "overlay", NULL, false); break;
	case 11: { Rectangle clip = Rectangle_new(55, 45, 12, 12); BitmapData_draw(c, pic, &m, NULL, NULL, &clip, false); break; }
	case 12: BitmapData_colorTransform(c, all, &half); break;
	case 13: for (int i = 0; i < 40; i++) { BitmapData_setPixel(c, 30 + i, 25, 0x00FF00u); } break;
	case 14: for (int i = 0; i < 40; i++) { BitmapData_setPixel32(c, 30 + i, 25, 0xFFFFFF00u); } break;
	case 15: BitmapData_scroll(c, 3, -2); break;
	case 16: BitmapData_copyPixelsMasked(c, pic, part, at, mask, Point_new(0, 0), true); break;
	case 17: BitmapData_threshold(c, c, all, Point_new(0, 0), "<", 0x40, 0xFF102030u, 0xFF, false); break;
	case 18: BitmapData_merge(c, pic, part, at, 128, 64, 128, 0); break;
	case 19: BitmapData_copyChannel(c, pic, part, at, 1, 4); break;
	case 20:
		for (int i = 0; i < 256; i++) { table[i] = (uint32_t)(255 - i) << 16; }
		BitmapData_paletteMap(c, c, all, Point_new(0, 0), table, 256, NULL, 0, NULL, 0, NULL, 0);
		break;
	case 21: BitmapData_noise(c, f, 0, 255, 7, false); break;
	case 22: BitmapData_perlinNoise(c, 30, 30, 2, 5, false, true, 7, false, NULL, 0); break;
	case 23: {
		const Number grey[20] = {0.3, 0.6, 0.1, 0, 0, 0.3, 0.6, 0.1, 0, 0, 0.3, 0.6, 0.1, 0, 0, 0, 0, 0, 1, 0};
		BitmapData_applyColorMatrixFilter(c, c, all, Point_new(0, 0), grey);
		break;
	}
	case 24: {
		NativeDisplacementMapFilter w = {mask, {0, 0}, 1, 2, 20, 20, "clamp", 0, 0};
		BitmapData_applyDisplacementFilter(c, c, all, Point_new(0, 0), &w);
		break;
	}
	case 25: { Point o = Point_new(0, 0); Rectangle r = all; BlurFilter_applyTo(BlurFilter_new(4, 4, 1), c, c, &r, &o); break; }
	case 26: BitmapData_copyPixels(c, c, Rectangle_new(0, 0, 60, 60), Point_new(9, 7), false); break;
	case 27: BitmapData_setPixel32(mask, f % 32, 40, BitmapData_getPixel32(c, 5 + f % 9, 5) | 0xFF000000u); break;
	case 28: for (int i = 0; i < 4000; i++) { BitmapData_setPixel32(c, i % 120, i / 120, 0xFF000000u + (uint32_t)(i * 977)); } break;
	default: break;
	}
}

static void ops_scene(BitmapData *c, BitmapData *pic, BitmapData *mask, int op, int f)
{
	BitmapData_fillRect(c, Rectangle_new(0, 0, c->width, c->height), 0xFF305070u);
	BitmapData_copyPixels(c, pic, Rectangle_new(0, 0, 32, 32), Point_new(f % 60, 50), true);
	canvas_op(c, pic, mask, op, f);
	BitmapData_copyPixels(c, pic, Rectangle_new(0, 0, 32, 32), Point_new(90 - f % 60, 10), true);
}

static int check_gfx_canvas_ops(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	enum { W = 160, H = 120, FRAMES = 24 };
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u), *pic = BitmapData_new(32, 32, true, 0);
	BitmapData *mask[2] = {BitmapData_new(W, H, true, 0xFF808080u), BitmapData_new(W, H, true, 0xFF808080u)};
	BitmapData_pixelsNow(screen);
	for (int i = 0; i < 32 * 32; i++) {
		int x = i % 32, y = i / 32;
		if ((x - 16) * (x - 16) + (y - 16) * (y - 16) < 200) {
			BitmapData_setPixel32(pic, x, y, 0xFF000000u | (uint32_t)(x * 7) << 16 | (uint32_t)(y * 7) << 8 | 0x60u);
		}
		BitmapData_setPixel32(mask[0], x, y, (uint32_t)(x * 8) << 24 | 0x00907060u);
		BitmapData_setPixel32(mask[1], x, y, (uint32_t)(x * 8) << 24 | 0x00907060u);
	}
	Gpu_autoSurfaces = true;
	int bad = 0;
	for (int op = 0; op < CANVAS_OPS; op++) {
		BitmapData *c = BitmapData_new(W, H, false, 0), *cpu = BitmapData_new(W, H, false, 0);
		BitmapData_pixelsNow(c);
		Gpu_stageBitmap(c);
		int surface = 0, wrong = 0, far = 0, most = 0;
		for (int f = 1; f <= FRAMES; f++) {
			ops_scene(cpu, pic, mask[1], op, f); /* (nothing is recorded now) */
			Gpu_beginFrame(screen);
			Gpu_recording = true;
			const uint32_t played = Gpu_playedNow;
			ops_scene(c, pic, mask[0], op, f);
			const int now = (int)(Gpu_playedNow - played);
			Matrix one = {1, 0, 0, 1, 0, 0};
			BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
			Gpu_recording = false;
			Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
			surface += c->gpuSurface;
			most = f > 4 && now > most ? now : most;
			for (int i = 0; i < W * H; i++) {
				const uint32_t a = BitmapData_getPixel32(screen, i % W, i / W), b = BitmapData_getPixel32(cpu, i % W, i / W);
				int d = 0;
				for (int sh = 0; sh < 24; sh += 8) {
					const int e = abs((int)(a >> sh & 255) - (int)(b >> sh & 255));
					d = e > d ? e : d;
				}
				wrong += d > 2, far = d > far ? d : far;
			}
		}
		const bool ok = surface >= FRAMES - 4 && (wrong == 0 || canvasOps[op].loose) && most <= (canvasOps[op].now ? 1 : 0);
		printf("%-20s a surface in %2d of %d frames, played early %d a frame, %d pixels wrong (by %d)%s\n", canvasOps[op].name, surface, FRAMES,
			most, wrong, far, ok ? "" : "  <-- BAD");
		bad += !ok;
		BitmapData_dispose(c);
		BitmapData_dispose(cpu);
	}
	if (bad != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_canvas_faults: the same calls on a canvas as THE CONSOLE has it: the picture is in video memory, the CPU's copy is old. On the
   PC the reference player writes both, so a read of the old copy looked right here and wrong there. And what the console refuses is
   refused: a surface that cannot be read back, a frame that cannot be played early, no room for a surface. The picture must be right in
   every frame but the one in which the canvas falls back, and the canvas must be on the GPU again soon after */
static BitmapData *consoleCanvas, *consoleGpu; /* the canvas; the picture video memory has of it */
static int consoleFault, consoleReads;
enum { FAULT_NONE, FAULT_READ, FAULT_PLAY, FAULT_ROOM, FAULT_READ_THIRD, FAULTS };
static const char *const faultNames[FAULTS] = {"nothing refused", "never read back", "never played early", "no room at first", "each third read"};
static int consoleFrame;

static void console_play(BitmapData *screen, bool surfaces)
{
	BitmapData *c = consoleCanvas;
	if (!c->gpuSurface) {
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, surfaces);
		return;
	}
	uint32_t *cpu = BitmapData_pixelsNow(c), *gpu = BitmapData_pixelsNow(consoleGpu);
	if (c->gpuSeed) { /* a new surface begins with the CPU's picture */
		memcpy(gpu, cpu, (size_t)c->width * (size_t)c->height * 4);
		c->gpuSeed = false;
	}
	as3_store_ptr(&c->pixels, gpu);
	Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, surfaces);
	as3_store_ptr(&c->pixels, cpu);
}
static bool console_play_now(void)
{
	if (consoleFault == FAULT_PLAY) {
		return false;
	}
	console_play(NULL, true);
	return true;
}
static bool console_read(BitmapData *bd)
{
	consoleReads++;
	if (bd != consoleCanvas || bd->gpuSeed || consoleFault == FAULT_READ || (consoleFault == FAULT_READ_THIRD && consoleReads % 3 == 0)) {
		return false;
	}
	memcpy(BitmapData_pixelsNow(bd), BitmapData_pixelsNow(consoleGpu), (size_t)bd->width * (size_t)bd->height * 4);
	return true;
}
static bool console_room(int w, int h, bool opaque)
{
	(void)w, (void)h, (void)opaque;
	return consoleFault != FAULT_ROOM || consoleFrame > 12;
}

static int check_gfx_canvas_faults(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	enum { W = 160, H = 120, FRAMES = 90 };
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u), *pic = BitmapData_new(32, 32, true, 0);
	BitmapData *mask[2] = {BitmapData_new(W, H, true, 0xFF808080u), BitmapData_new(W, H, true, 0xFF808080u)};
	BitmapData_pixelsNow(screen);
	for (int i = 0; i < 32 * 32; i++) {
		BitmapData_setPixel32(pic, i % 32, i / 32, 0xFF000000u | (uint32_t)(i % 32 * 7) << 16 | (uint32_t)(i / 32 * 7) << 8 | 0x60u);
	}
	Gpu_autoSurfaces = true;
	Gpu_playNow = console_play_now;
	Gpu_readSurface = console_read;
	Gpu_surfaceRoom = console_room;
	int bad = 0;
	for (consoleFault = 0; consoleFault < FAULTS; consoleFault++) {
		int least = FRAMES, leastOp = 0, wrongFrames = 0, wrongOp = 0;
		for (int op = 0; op < CANVAS_OPS; op++) {
			if (canvasOps[op].loose) {
				continue;
			}
			BitmapData *c = BitmapData_new(W, H, false, 0), *cpu = BitmapData_new(W, H, false, 0);
			BitmapData_pixelsNow(c);
			consoleGpu = BitmapData_new(W, H, false, 0);
			BitmapData_pixelsNow(consoleGpu);
			consoleCanvas = c;
			consoleReads = 0;
			consoleFrame = 1;
			Gpu_stageBitmap(c);
			int surface = 0, wrong = 0;
			for (int f = 1; f <= FRAMES; f++) {
				consoleFrame = f;
				ops_scene(cpu, pic, mask[1], op, f);
				Gpu_beginFrame(screen);
				Gpu_recording = true;
				ops_scene(c, pic, mask[0], op, f);
				Matrix one = {1, 0, 0, 1, 0, 0};
				BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
				Gpu_recording = false;
				console_play(screen, true);
				surface += c->gpuSurface;
				int off = 0;
				for (int i = 0; i < W * H; i++) {
					const uint32_t a = BitmapData_getPixel32(screen, i % W, i / W), b = BitmapData_getPixel32(cpu, i % W, i / W);
					for (int sh = 0; sh < 24; sh += 8) {
						off += abs((int)(a >> sh & 255) - (int)(b >> sh & 255)) > 2;
					}
				}
				wrong += off != 0;
			}
			if (surface < least) {
				least = surface, leastOp = op;
			}
			if (surface < FRAMES / 2) {
				printf("  %s, %s: %d frames on the GPU\n", faultNames[consoleFault], canvasOps[op].name, surface);
			}
			if (wrong > wrongFrames) {
				wrongFrames = wrong, wrongOp = op;
			}
			if (wrong > (consoleFault == FAULT_NONE || consoleFault == FAULT_ROOM ? 0 : 3)) {
				printf("  %s, %s: %d of %d frames wrong\n", faultNames[consoleFault], canvasOps[op].name, wrong, FRAMES);
				bad++;
			}
			BitmapData_dispose(c);
			BitmapData_dispose(cpu);
		}
		printf("%-20s least on the GPU: %2d of %d frames (%s); most frames wrong: %d (%s)\n", faultNames[consoleFault], least, FRAMES,
			canvasOps[leastOp].name, wrongFrames, canvasOps[wrongOp].name);
		bad += (consoleFault == FAULT_NONE && least < FRAMES - 4) || (consoleFault == FAULT_ROOM && least < FRAMES - 30);
	}
	if (bad != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_canvas_room_late: flash/gpu.c canvas_early refused for room at the canvas's first draw (the last state's surfaces
   not given back yet: no video memory on the 3DS) tries again at its later draws. It was one colour only at that first
   draw, and every frame changes it once in a way the GPU cannot record: neither path took it any more, and the game's
   canvas was drawn on the CPU for good (Kingdom after a game over: 60 -> 5 fps, 2026-12-10) */
static bool roomOpen;
static bool test_room(int w, int h, bool opaque)
{
	(void)w, (void)h, (void)opaque;
	return roomOpen;
}
/* @gfx_clone_canvas: a large opaque back buffer cloned before the front is put on stage.
   Taking it after two repaints sends its first pictures through CPU strips and then a full upload. */
static int check_gfx_clone_canvas(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_lazyPixels = BitmapData_packing = true;
	Gpu_autoSurfaces = true;
	Gpu_surfaceRoom = test_room;
	BitmapData *screen = BitmapData_new(400, 240, false, 0);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	for (int i = 0; i < 6; i++) {
		int w = i == 4 ? 96 : 640;
		BitmapData *front = BitmapData_new(w, 512, i == 3, 0xff112233);
		BitmapData *back = BitmapData_clone(front);
		if (i != 2) {
			Gpu_stageBitmap(front);
		}
		if (i == 5) {
			back = BitmapData_new(w, 512, false, 0xff112233);
		}
		roomOpen = i != 1;
		bool parts = BitmapData_inParts(back);
		if (back->gpuSurface != (i == 0) || (i == 0 && parts) || front->gpuSurface) {
			printf("clone %d: surface %d, in parts %d\n", i, back->gpuSurface, parts);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

static int check_gfx_canvas_room_late(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	const int W = 160, H = 120;
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u), *man = BitmapData_new(8, 8, true, 0xFF00FF00u);
	BitmapData_pixelsNow(screen);
	Gpu_autoSurfaces = true;
	Gpu_playNow = test_no_play;
	Gpu_surfaceRoom = test_room;
	roomOpen = true;
	/* the first state's canvas: a surface, its size known */
	BitmapData *old = BitmapData_new(W, H, true, 0xFF000000u);
	Gpu_stageBitmap(old);
	for (int f = 1; f <= 4; f++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_fillRect(old, Rectangle_new(0, 0, W, H), 0xFF101010u + (uint32_t)f);
		Matrix one = {1, 0, 0, 1, 0, 0};
		BitmapData_draw(screen, old, &one, NULL, NULL, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
	}
	if (!old->gpuSurface) {
		printf("the first canvas did not become a surface\n");
		return 1;
	}
	/* the new state's canvas: no room at its first draw, room from the next frame on */
	BitmapData *c = BitmapData_new(W, H, true, 0xFF000000u), *water = old; /* a surface (Kingdom: its water) */
	Gpu_stageBitmap(c);
	BitmapData_pixelsNow(c); /* pixels made (a new one is lazy: its fills take no GPU hook) */
	int first = 0, wrong = 0;
	for (int f = 1; f <= 6; f++) {
		roomOpen = f > 1;
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		if (f == 1) {
			BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF400000u); /* one colour: only here (Flixel fills a new */
			BitmapData_fillRect(c, Rectangle_new(0, 0, W, H), 0xFF800000u); /* camera buffer, then fills it again)      */
			BitmapData_setPixel32(c, 2, 2, 0xFFFFFFFFu); /* CPU pixels the surface must start with */
		}
		BitmapData_copyPixels(c, man, Rectangle_new(0, 0, 8, 8), Point_new(10 * f, 20), true);
		c->gen++; /* each frame a change the GPU cannot record (gen without recGen: Kingdom's camera buffer, one a frame) */
		if (c->gpuSurface && first == 0) {
			first = f;
		}
		Matrix one = {1, 0, 0, 1, 0, 0};
		BitmapData_draw(water, c, &one, NULL, NULL, NULL, false); /* first into another bitmap (Kingdom's water), then shown */
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		/* the picture: the first frame's colour, the white pixel, the man of this frame */
		wrong += BitmapData_getPixel32(screen, 100, 100) != 0xFF800000u || BitmapData_getPixel32(screen, 2, 2) != 0xFFFFFFFFu ||
			BitmapData_getPixel32(screen, 10 * f, 20) != 0xFF00FF00u;
	}
	printf("the canvas refused at its first draw: a surface from frame %d; wrong pictures %d\n", first, wrong);
	if (first == 0 || first > 2 || wrong) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_canvas_pair: two canvases painted from each other in every frame, and video memory for one only (Waterlollies' plant: two of
   720x576). The one without room became a surface at every copy out of the other and was lost at every play, and was uploaded each
   time, 1.9 MB a frame, long after the plant had left the stage. After three such times both are the CPU's, and they try again
   later, each time twice as late */
static int check_gfx_canvas_pair(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	enum { W = 160, H = 120, FRAMES = 300 };
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u), *man = BitmapData_new(8, 8, true, 0xFF00FF00u);
	BitmapData *a = BitmapData_new(W, H, false, 0xFF000000u), *b = BitmapData_new(W, H, false, 0xFF000000u);
	BitmapData *ca = BitmapData_new(W, H, false, 0xFF000000u), *cb = BitmapData_new(W, H, false, 0xFF000000u);
	BitmapData_pixelsNow(screen), BitmapData_pixelsNow(a), BitmapData_pixelsNow(b);
	BitmapData_setPixel32(man, 1, 1, 0xFF0000FFu);
	Gpu_autoSurfaces = true;
	Gpu_playNow = test_no_play;
	const Matrix one = {1, 0, 0, 1, 0, 0};
	const Rectangle all = Rectangle_new(0, 0, W, H);
	int lostTimes = 0, late = 0, wrong = 0;
	for (int f = 1; f <= FRAMES; f++) {
		const Point at = Point_new(f * 7 % 150, f * 3 % 110);
		BitmapData_copyPixels(cb, ca, all, Point_new(0, 0), false); /* (nothing is recorded now: the CPU's pictures) */
		BitmapData_copyPixels(cb, man, Rectangle_new(0, 0, 8, 8), at, true);
		BitmapData_copyPixels(ca, cb, all, Point_new(0, 1), false);
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_copyPixels(b, a, all, Point_new(0, 0), false);
		BitmapData_copyPixels(b, man, Rectangle_new(0, 0, 8, 8), at, true);
		BitmapData_copyPixels(a, b, all, Point_new(0, 1), false);
		if (f < 60) { /* then it is off the stage, and goes on */
			BitmapData_draw(screen, a, &one, NULL, NULL, NULL, false);
		}
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		if (a->gpuSurface && b->gpuSurface) { /* the platform had no room for the second */
			b->gpuLost = true;
			lostTimes++;
			late += f > FRAMES / 2;
		}
		for (int i = 0; i < W * H; i++) {
			wrong += BitmapData_getPixel32(a, i % W, i / W) != BitmapData_getPixel32(ca, i % W, i / W);
		}
	}
	printf("no room for the second of a pair: %d times in %d frames, %d of them in the later half; %d pixels wrong\n", lostTimes, FRAMES, late, wrong);
	if (lostTimes > 12 || late > 3 || wrong != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_canvas_again */
static int check_gfx_canvas_again(int argc, char **argv)
{
	Gpu_pixelsRecorded = 0; /* each pixel is one of a game that paints with them */
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData *screen = BitmapData_new(160, 120, false, 0xFF000000u), *man = BitmapData_new(8, 8, true, 0xFF00FF00u);
	BitmapData_pixelsNow(screen); BitmapData_setPixel32(man, 1, 1, 0xFF0000FFu);
	Gpu_autoSurfaces = true; Gpu_playNow = test_no_play;
	Matrix one = {1, 0, 0, 1, 0, 0};
	bool was[6] = {0}; int again = 0;
	for (int k = 0; k < 2; k++) {
		BitmapData *c = BitmapData_new(160, 120, true, 0xFF000000u);
		Gpu_stageBitmap(c);
		for (int f = 1; f <= 12; f++) {
			Gpu_beginFrame(screen);
			Gpu_recording = true;
			BitmapData_fillRect(c, Rectangle_new(0, 0, 160, 120), 0xFF800000u + (uint32_t)f);
			BitmapData_copyPixels(c, man, Rectangle_new(0, 0, 8, 8), Point_new(10 * f, 20), true);
			if (k == 1 && f == 1) { was[0] = c->gpuSurface; }
			if (k == 1 && (f == 1 || f == 8)) { BitmapData_setPixel32(c, 3, 3, 0xFFFFFFFFu); was[f == 1 ? 1 : 4] = c->gpuSurface; }
			BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
			if (k == 1 && f == 7) { was[2] = c->gpuSurface; }
			if (k == 1 && f == 12) { was[5] = c->gpuSurface; }
			Gpu_recording = false;
			Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		}
	}
	again = was[0] && !was[1] && was[2] && !was[4] && !was[5];
	int at[3] = {0, 0, 0};
	for (int k = 0; k < 3; k++) {
		BitmapData *room = BitmapData_new(500, 400, false, 0), *map = k == 1 ? BitmapData_new(160, 120, true, 0) : BitmapData_new(416, 256, true, 0);
		int every = k == 2 ? 300 : 7;
		BitmapData *cam = BitmapData_new(500, 400, false, 0);
		cam->gpuSurface = true; /* the camera buffer the map is drawn into */
		for (int f = 0; f < every * 3 + 2; f++) {
			Gpu_beginFrame(room);
			Gpu_recording = true;
			if (f % every == 0) {
				BitmapData_fillRect(map, Rectangle_new(0, 0, map->width, map->height), 0);
				BitmapData_copyPixels(map, man, Rectangle_new(0, 0, 8, 8), Point_new(f % 90, 20), true);
			}
			BitmapData_copyPixels(cam, map, Rectangle_new(0, 0, map->width, map->height), Point_new(0, 0), true);
			if (map->gpuSurface && at[k] == 0) { at[k] = f + 1; }
			Gpu_recording = false;
		}
	}
	printf("early %d, written %d, a surface again %d, written again %d, then %d; repainted every 7th frame: big at %d, small at %d; every 300th: at %d\n",
		was[0], was[1], was[2], was[4], was[5], at[0], at[1], at[2]);
	if (!again || at[0] == 0 || at[0] > 15 || at[1] != 0 || at[2] != 0) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_canvas_pixels */
static int check_gfx_canvas_pixels(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData *man = BitmapData_new(8, 8, true, 0xFF00FF00u); BitmapData_pixelsNow(man); BitmapData_setPixel32(man, 1, 1, 0x800000FFu);
	static BitmapData *cv[2], *ot[2], *sc[2], *keep[1]; as3_gc_add_root(cv, sizeof cv); as3_gc_add_root(ot, sizeof ot); as3_gc_add_root(sc, sizeof sc); as3_gc_add_root(keep, sizeof keep); keep[0] = man; Matrix one = {1, 0, 0, 1, 0, 0}, beside = {1, 0, 0, 1, 80, 0};
	int bad = 0, backs = 0, was = 0; static uint32_t seen[2];
	for (int k = 0; k < 2; k++) cv[k] = BitmapData_new(160, 120, true, 0xFF000000u), ot[k] = BitmapData_new(160, 120, true, 0xFF000000u), sc[k] = BitmapData_new(160, 120, false, 0xFF000000u), BitmapData_pixelsNow(sc[k]);
	for (int f = 1; f <= 120; f++) {
		for (int k = 0; k < 2; k++) { /* 0: CPU bitmaps, 1: surfaces */
			BitmapData *c = cv[k], *o = ot[k], *s = sc[k]; seen[k] = 0; Gpu_autoSurfaces = k == 1;
			if (k) { Gpu_beginFrame(s); } Gpu_recording = k == 1;
			BitmapData_fillRect(c, Rectangle_new(0, 0, 160, 120), 0xFF000000u + (uint32_t)(f * 70001));
			BitmapData_copyPixels(c, man, Rectangle_new(0, 0, 8, 8), Point_new(f % 90, 20), true);
			int kind = f < 10 ? 9 : f % 5;
			if (kind == 0 || kind == 1) {
				for (int y = 0; y < 120; y += 4) for (int x = 0; x < 160; x += 4) { uint32_t p = BitmapData_getPixel32(c, x + 1, y + 1); seen[k] = seen[k] * 31 + p;
					for (int i = 0; i < 8; i++) BitmapData_setPixel32(c, x + i % 4, y + i / 4, p); }
				if (kind == 1) { BitmapData_copyPixels(c, man, Rectangle_new(0, 0, 8, 8), Point_new(40, f % 100), true), seen[k] = seen[k] * 31 + BitmapData_getPixel32(c, 42, f % 100 + 2), BitmapData_setPixel32(c, 50, 50, 0xFFFFFFFFu); }
			}
			if (kind == 3) { BitmapData_copyPixels(o, c, Rectangle_new(0, 0, 160, 120), Point_new(0, 0), false), BitmapData_copyPixels(o, man, Rectangle_new(0, 0, 8, 8), Point_new(9, 9), true), BitmapData_setPixel32(o, 3, 3, 0xFFABCDEFu), seen[k] = BitmapData_getPixel32(o, f % 90 + 2, 22); }
			if (kind == 4) { seen[k] = BitmapData_getPixel32(c, f % 90 + 1, 21); }
			if (kind == 2) { BitmapData_setPixel32(c, 7, 7, 0xFF112233u), BitmapData_copyPixels(o, c, Rectangle_new(0, 0, 80, 120), Point_new(0, 0), false), BitmapData_setPixel32(c, 7, 7, 0xFF445566u), BitmapData_setPixel32(c, 8, 7, 0xFF778899u); }
			BitmapData_draw(s, c, &one, NULL, NULL, NULL, false);
			if (kind != 9) { BitmapData_draw(s, o, &beside, NULL, NULL, NULL, false); }
			Gpu_recording = false;
			if (k) { Gpu_playSoftwareView(&Gpu_list, s, NULL, false, true); }
		}
		if (was && !cv[1]->gpuSurface) { backs++; }
		was = cv[1]->gpuSurface;
		int px = 0; for (int i = 0; i < 160 * 120; i++) px += sc[0]->pixels[i] != sc[1]->pixels[i];
		if ((px || seen[0] != seen[1]) && bad++ < 5) { printf("frame %d: %d pixels different, read %08x and %08x\n", f, px, (unsigned)seen[0], (unsigned)seen[1]); }
	}
	printf("%d frames different, %d times back to the CPU, a surface at the end: %d\n", bad, backs, was);
	if (bad || backs || !was) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_canvas_back */
static int check_gfx_canvas_back(int argc, char **argv)
{
	Gpu_pixelsRecorded = 0; /* each pixel is one of a game that paints with them */
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData *screen = BitmapData_new(160, 120, false, 0xFF000000u), *man = BitmapData_new(8, 8, true, 0xFF00FF00u);
	BitmapData_pixelsNow(screen); BitmapData_setPixel32(man, 1, 1, 0xFF0000FFu);
	Gpu_autoSurfaces = true; Gpu_readSurface = test_read_surface; Gpu_playNow = test_no_play;
	Matrix one = {1, 0, 0, 1, 0, 0};
	BitmapData *c = BitmapData_new(160, 120, true, 0xFF000000u), *o = BitmapData_new(160, 120, true, 0xFF000000u);
	int back[2] = {0, 0}, flips = 0, reads[2] = {0, 0}; uint32_t kept = 0; bool was = false;
	for (int f = 1; f <= 300; f++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		bool fade = (f >= 10 && f < 30) || (f >= 110 && f < 130);
		BitmapData_fillRect(o, Rectangle_new(0, 0, 160, 120), 0xFF000080u + (uint32_t)(f & 63));
		BitmapData_copyPixels(o, man, Rectangle_new(0, 0, 8, 8), Point_new(f % 90, 20), true);
		if (f < 10 || fade) { BitmapData_copyPixels(c, o, Rectangle_new(0, 0, 160, 120), Point_new(0, 0), false); }
		else { BitmapData_fillRect(c, Rectangle_new(0, 0, 160, 120), 0xFF800000u + (uint32_t)f); }
		if (f < 10) { BitmapData_draw(screen, o, &one, NULL, NULL, NULL, false); }
		if (fade) { BitmapData_setPixel32(c, 3, 3, 0xFFFFFFFFu); }
		if (f == 10) { kept = BitmapData_getPixel32(c, 5, 5), reads[0] = test_reads; }
		BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
		if (f > 10 && c->gpuSurface != was) { flips++; }
		was = c->gpuSurface;
		if (f > 30 && f < 110 && was && back[0] == 0) { back[0] = f; }
		if (f > 130 && was && back[1] == 0) { back[1] = f; }
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
	}
	printf("read back %d, pixel %08x, a surface again at %d and %d, changes %d\n", reads[0], (unsigned)kept, back[0], back[1], flips);
	if (reads[0] < 1 || kept != 0xFF123456u || back[0] < 85 || back[0] > 95 || back[1] < 245 || back[1] > 255 || flips != 3) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @ripple_slant: flash/gpu.c ripple_strips: a vertical move that changes along the row, a pixel every 4 columns. One move
   a strip made a staircase of it (Kingdom's water in the wind: blocks). And what comes from outside the surface is the
   filter's colour (mode "color"): it was a hole. The picture must be the CPU filter's, pixel for pixel, with few strips */
static int check_ripple_slant(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int W = 64, H = 32;
	BitmapData *ref = BitmapData_new(W, H, true, 0), *surf = BitmapData_new(W, H, true, 0), *map = BitmapData_new(W, H, false, 0xFF808080u);
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF204060u), *want = BitmapData_new(W, H, false, 0xFF204060u);
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
		int at = x < 56 ? x : 55; /* the last strip ends outside the map and keeps its move */
		BitmapData_setPixel32(map, x, y, 0xFF800080u | (uint32_t)(128 + (int)floor((at + 0.5 - 32) / 4 + 0.5)) << 8);
		BitmapData_setPixel32(ref, x, y, 0xFF000000u | (uint32_t)(x * 4) << 16 | (uint32_t)(y * 8) << 8 | 0x55u);
	}
	NativeDisplacementMapFilter f = {map, {0, 0}, 1, 2, 256, 256, "color", 0xC08040, 0.5};
	Rectangle all = Rectangle_new(0, 0, W, H);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	surf->gpuSurface = true;
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
		BitmapData_fillRect(surf, Rectangle_new(x, y, 1, 1), BitmapData_getPixel32(ref, x, y));
	BitmapData_applyDisplacementFilter(surf, surf, all, Point_new(0, 0), &f);
	BitmapData_copyPixels(screen, surf, all, Point_new(0, 0), true);
	Gpu_recording = false;
	int strips = 0, commands = 0;
	for (int i = 0; i < Gpu_list.count; i++) {
		const GpuCmd *c = &Gpu_list.cmds[i];
		if (c->target == NULL) { commands++, strips += c->segN; }
	}
	Gpu_playSoftware(&Gpu_list, screen, false);
	BitmapData_applyDisplacementFilter(ref, ref, all, Point_new(0, 0), &f);
	BitmapData_copyPixels(want, ref, all, Point_new(0, 0), true);
	int differ = 0;
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
		uint32_t g = BitmapData_getPixel32(screen, x, y), c = BitmapData_getPixel32(want, x, y);
		for (int sh = 0; sh < 24; sh += 8) {
			if (abs((int)(g >> sh & 255) - (int)(c >> sh & 255)) > 2) { /* (a colour mixed by a tint: rounded another way) */
				if (differ++ < 3) { printf("(%d, %d): gpu %08x cpu %08x\n", x, y, (unsigned)g, (unsigned)c); }
				break;
			}
		}
	}
	printf("%d commands with %d pieces; %d pixels differ from the CPU filter\n", commands, strips, differ);
	if (differ != 0 || commands != 2 || strips > 4 * H) { return 1; }
	printf("ok\n");
	return 0;
}

/* @text_smooth: DisplayObject.drawContent: a text's layer on the stage picture is drawn smoothed while the top screen
   shows the stage smaller than it is (DisplayObject.layerSmooth, flash_port.c). Copied as it was, the GPU showed it at
   0.81 with every fifth column left out: Microputt's message box read "Flosh" and "fhe" (2026-12-19) */
static int check_text_smooth(int argc, char **argv)
{
	(void)argc, (void)argv;
	int fails = 0;
	for (int smooth = 0; smooth < 2; smooth++) {
		BitmapData *stage = BitmapData_new(120, 40, false, 0xFFFFFFFFu);
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = stage;
		DisplayObject_layerSmooth = smooth != 0;
		Gpu_recording = true;
		TextField *t = TextField_new();
		TextField_set_text(t, "Flash games");
		Matrix m = {1, 0, 0, 1, 4, 4};
		int before = Gpu_list.count;
		DisplayObject_drawContent((DisplayObject *)t, stage, &m, NULL);
		Gpu_recording = false;
		int drawn = 0, smoothed = 0;
		for (int i = before; i < Gpu_list.count; i++) {
			if (Gpu_list.cmds[i].target == NULL && Gpu_list.cmds[i].src != NULL) {
				drawn++;
				smoothed += Gpu_list.cmds[i].smooth != 0;
			}
		}
		printf("layerSmooth %d: %d draws of the text, %d smoothed\n", smooth, drawn, smoothed);
		if (drawn != 1 || smoothed != smooth) {
			fails++;
		}
		DisplayObject_layerTarget = NULL;
		DisplayObject_layerSmooth = false;
	}
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_filter_pieces: DisplayObject.renderFilteredGpu: an area too large for one GPU surface is filtered in pieces of 512x256.
   500x400: the same pixels as the whole area on surfaces of 512x512. 700x200 (two pieces side by side): the CPU filter's
   picture within a few steps of a colour. Big Pixel Racing's outlines, 55 to 112 ms a frame on the CPU (2026-12-22) */
static Sprite *pieces_scene(int w, int h)
{
	Sprite *s = Sprite_new();
	Graphics *g = Sprite_get_graphics(s);
	for (int i = 0; i < 9; i++) {
		Graphics_beginFill(g, 0x203040u * (uint32_t)(i + 1) & 0xFFFFFF, 1);
		Graphics_drawRect(g, 12 + (w - 80) * i / 8, 12 + (h - 60) * ((i * 5) % 9) / 8, 50, 30);
		Graphics_endFill(g);
	}
	return s;
}

static BitmapData *pieces_shown(int w, int h, bool whole, bool *took)
{
	BitmapData *stage = BitmapData_new(w + 20, h + 20, false, 0xFF66AA22u);
	Gpu_beginFrame(stage);
	DisplayObject_layersBegin();
	DisplayObject_layerTarget = stage;
	Gpu_recording = true;
	Sprite *s = pieces_scene(w, h);
	BlurFilter *blur = BlurFilter_new(8, 8, 1);
	As3List *filters = List_new();
	List_push(filters, any_obj(blur));
	Matrix m = {1, 0, 0, 1, 0, 0};
	int need = AS3_INT(any_to_num(dyn_callv(any_obj(blur), "gpuScratch", 0, NULL)));
	*took = whole ? DisplayObject_filteredPiece((DisplayObject *)s, stage, &m, NULL, filters, 1, 3, 5, w, h, 0, 0, w, h, need, 1)
	              : DisplayObject_renderFilteredGpu((DisplayObject *)s, stage, &m, NULL, filters, 1, 3, 5, w, h, 8, 8, need, 1);
	Gpu_recording = false;
	DisplayObject_layerTarget = NULL;
	Gpu_playSoftware(&Gpu_list, stage, false);
	return stage;
}

/* @gfx_filter_still: a filtered object that turns a little every frame with the same content: filtered on GPU surfaces for the
   first frames, then baked once (DisplayObject.FILTER_STILL) and drawn with its matrix: a few commands. Content that changes
   takes the surfaces again. Super Mario 63's file menu: 1948 commands a frame, 3 fps (Azahar, 2026-12-22) */
static int still_frame(Sprite *s, int n)
{
	BitmapData *stage = BitmapData_new(240, 200, false, 0xFF66AA22u);
	Gpu_beginFrame(stage);
	DisplayObject_layersBegin();
	DisplayObject_layerTarget = stage;
	Gpu_recording = true;
	Number a = 0.02 * (n % 7);
	Matrix m = {cos(a), sin(a), -sin(a), cos(a), 30, 30};
	DisplayObjectContainer_renderTree((DisplayObjectContainer *)s, stage, &m, NULL);
	Gpu_recording = false;
	DisplayObject_layerTarget = NULL;
	int surfaces = 0;
	for (int i = 0; i < Gpu_list.count; i++) {
		surfaces += Gpu_list.cmds[i].target != stage && Gpu_list.cmds[i].target != NULL;
	}
	return surfaces;
}
/* one too large to be filtered at its size (bigBlur), drawn anew in every second frame as in most cartoons: it never stands still.
   littleFoot's meadow was made on the CPU in every second frame, 218 ms each (Azahar, 2026-12-25) */
static int still_large(void)
{
	Sprite *s = pieces_scene(700, 460), *parent = Sprite_new();
	DisplayObjectContainer_addChild((DisplayObjectContainer *)parent, (DisplayObject *)s);
	As3List *filters = List_new();
	List_push(filters, any_obj(BlurFilter_new(10, 10, 1)));
	dyn_set(any_obj(s), "filters", any_obj(filters));
	int onCpu = 0, late = 0;
	for (int n = 0; n < 44; n++) {
		if (n < 24 && n % 2 == 0) {
			Graphics *g = Sprite_get_graphics(s);
			Graphics_beginFill(g, 0x112233u * (uint32_t)(n + 1) & 0xFFFFFF, 1);
			Graphics_drawRect(g, 20 + n, 40, 9, 9);
			Graphics_endFill(g);
		}
		int c = still_frame(parent, 0);
		onCpu += n < 24 && c == 0;
		late += n >= 40 ? c : 0;
	}
	if (onCpu != 0 || late != 0) {
		printf("a large one drawn in every second frame: %d of 24 frames without the GPU; standing still: %d surface commands\n", onCpu, late);
	}
	return onCpu != 0 || late != 0;
}
/* @new_filter: a cartoon puts a new object on the stage in every frame. Its filtered picture was made on the CPU "once" for
   each of them: 16 ms in every frame for 306x134 pixels (littleFoot's moon, Azahar, 2026-12-31). A small picture is still
   made at once: the CPU is quicker than the surfaces. One that stays is made on the CPU after FILTER_STILL frames */
static int check_new_filter(int argc, char **argv)
{
	(void)argc, (void)argv;
	const bool filtersOn = Gpu_surfaceFilters;
	Gpu_surfaceFilters = true;
	int fails = 0;
	for (int pass = 0; pass < 6; pass++) {
		const bool small = pass == 4, stays = pass == 5;
		Sprite *parent = Sprite_new(), *s = NULL;
		int without = 0, late = 0;
		for (int n = 0; n < 30; n++) {
			if (s == NULL || !stays) {
				if (s != NULL) {
					DisplayObjectContainer_removeChild((DisplayObjectContainer *)parent, (DisplayObject *)s);
				}
				s = small ? pieces_scene(90, 70) : pieces_scene(280 + n % 3, 134);
				DisplayObjectContainer_addChild((DisplayObjectContainer *)parent, (DisplayObject *)s);
				As3List *filters = List_new();
				if (pass & 1) {
					List_push(filters, any_obj(GlowFilter_new(0xFFFFFF, 1, 9, 9, 1, 1, false, false)));
				} else {
					List_push(filters, any_obj(BlurFilter_new(9, 9, 1)));
				}
				if (pass == 2 || pass == 3) {
					List_push(filters, any_obj(DropShadowFilter_new(4, 45, 0, 1, 4, 4, 1, 1, false, false, false)));
				}
				DisplayObject_set_filters((DisplayObject *)s, filters);
			}
			const int surfaces = still_frame(parent, 0);
			without += surfaces == 0;
			late += n >= 20 && surfaces != 0;
		}
		if (small ? without != 30 : stays ? late != 0 || without == 30 : without != 0) {
			printf("pass %d: %d of 30 frames without the GPU, %d late ones with it\n", pass, without, late);
			fails++;
		}
	}
	Gpu_surfaceFilters = filtersOn;
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
/* A persistent stage blur must not switch an entire backdrop to the CPU after eight frames. */
/* A directional glow stack and a single medium blur, shown below half scale.
   Do not spend the first frame baking a CPU cache before anything has repeated. */
static int check_stage_first_filter(int argc, char **argv)
{
	(void)argc, (void)argv;
	const bool filtersOn = Gpu_surfaceFilters;
	const Number scale = Gpu_shownScale;
	int missing = 0;
	Gpu_surfaceFilters = true;
	Gpu_shownScale = 0.4;
	BitmapData *stage = BitmapData_new(720, 595, false, 0);
	for (int pass = 0; pass < 3; pass++) {
		Sprite *s = pass == 2 ? pieces_scene(180, 89) : pieces_scene(185, 132);
		As3List *filters = List_new();
		if (pass == 0) {
			List_push(filters, any_obj(GlowFilter_new(0xFF0000, 1, 0, 12, 1, 1, false, false)));
			List_push(filters, any_obj(GlowFilter_new(0xFFFFFF, 1, 0, 8, 1, 1, false, false)));
		} else if (pass == 2) {
			List_push(filters, any_obj(GlowFilter_new(0xFFFFFF, 1, 0, 35, 1, 2, false, false)));
			List_push(filters, any_obj(DropShadowFilter_new(0, 0, 0, 1, 0, 100, 1, 1, false, false, false)));
		} else {
			List_push(filters, any_obj(BlurFilter_new(5, 5, 1)));
		}
		DisplayObject_set_filters((DisplayObject *)s, filters);
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = stage;
		Gpu_recording = true;
		Matrix m = {1, 0, 0, 1, 0, 0};
		DisplayObject_renderFiltered((DisplayObject *)s, stage, &m, NULL);
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		bool drawn = false;
		for (int j = 0; j < Gpu_list.count; j++) {
			const GpuCmd *cmd = &Gpu_list.cmds[j];
			drawn |= (!cmd->target || cmd->target == stage) && cmd->src && cmd->src->gpuScratch;
		}
		if (!drawn) {
			printf("filter %d baked on first use\n", pass);
			missing++;
		}
	}
	Gpu_shownScale = scale;
	Gpu_surfaceFilters = filtersOn;
	if (missing) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int check_stage_blur(int argc, char **argv)
{
	(void)argc, (void)argv;
	bool was = Gpu_surfaceFilters;
	Number scale = Gpu_shownScale;
	Gpu_surfaceFilters = true;
	Gpu_shownScale = 0.4;
	BitmapData *stage = BitmapData_new(720, 595, false, 0);
	int fails = 0;
	for (int pass = 0; pass < 3; pass++) {
		Sprite *s = pieces_scene(pass == 1 ? 280 : 720, pass == 1 ? 330 : 595), *parent = Sprite_new();
		DisplayObjectContainer_addChild((DisplayObjectContainer *)parent, (DisplayObject *)s);
		As3List *filters = List_new();
		if (pass == 2) {
			const Number half[20] = {0.5, 0, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 0, 1, 0};
			As3List *matrix = List_new();
			for (int i = 0; i < 20; i++) {
				List_push(matrix, any_num(half[i]));
			}
			List_push(filters, any_obj(ColorMatrixFilter_new(matrix)));
		} else {
			List_push(filters, any_obj(BlurFilter_new(12, 12, 1)));
		}
		dyn_set(any_obj(s), "filters", any_obj(filters));
		for (int n = 0; n < 16; n++) {
			Gpu_beginFrame(stage);
			DisplayObject_layersBegin();
			DisplayObject_layerTarget = stage;
			Gpu_recording = true;
			Matrix m = {1, 0, 0, 1, 0, 0};
			DisplayObjectContainer_renderTree((DisplayObjectContainer *)parent, stage, &m, NULL);
			Gpu_recording = false;
			DisplayObject_layerTarget = NULL;
			int surfaces = 0, scaled = 0;
			for (int i = 0; i < Gpu_list.count; i++) {
				const GpuCmd *cmd = &Gpu_list.cmds[i];
				surfaces += cmd->target != stage && cmd->target != NULL;
				scaled += (cmd->target == stage || !cmd->target) && cmd->src && cmd->src->gpuScratch &&
					cmd->a > 1 && cmd->d == cmd->a;
			}
			if (!surfaces || (!pass && scaled != 1)) {
				printf("stage blur %d, frame %d missing scaled GPU draw\n", pass, n);
				fails++;
			}
		}
	}
	Gpu_shownScale = scale;
	Gpu_surfaceFilters = was;
	if (fails) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
static int check_gfx_filter_still(int argc, char **argv)
{
	(void)argc, (void)argv;
	bool was = Gpu_surfaceFilters;
	Gpu_surfaceFilters = true;
	Sprite *s = pieces_scene(140, 110), *parent = Sprite_new();
	DisplayObjectContainer_addChild((DisplayObjectContainer *)parent, (DisplayObject *)s);
	As3List *filters = List_new();
	List_push(filters, any_obj(BlurFilter_new(8, 8, 1)));
	dyn_set(any_obj(s), "filters", any_obj(filters));
	int first = 0, late = 0, changed = 0;
	for (int n = 0; n < 40; n++) {
		if (n >= 30) { /* content that changes every frame */
			Graphics *g = Sprite_get_graphics(s);
			Graphics_beginFill(g, 0x112233u * (uint32_t)(n - 29) & 0xFFFFFF, 1);
			Graphics_drawRect(g, 20 + n, 40, 9, 9);
			Graphics_endFill(g);
		}
		int c = still_frame(parent, n);
		first += n >= 1 && n < 5 ? c : 0;
		late += n >= 20 && n < 30 ? c : 0;
		changed += n >= 32 ? c : 0;
	}
	if (still_large() != 0) {
		return 1;
	}
	Gpu_surfaceFilters = was;
	printf("commands on filter surfaces: frames 1-4 %d, 20-29 %d, while it changes %d\n", first, late, changed);
	if (first == 0 || late != 0 || changed == 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* room for a surface of 256x256 at most (no video memory for a larger one) */
/* platform/common/surface_px.h: a large canvas without transparency has three bytes a pixel, and is read back as it was */
#include "../../../../platform/common/surface_px.h"
static int check_surface_px(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int large = SurfacePx_bytes(true, 1024, 584), clear = SurfacePx_bytes(false, 1024, 584), little = SurfacePx_bytes(true, 256, 128);
	if (large != 3 || clear != 4 || little != 4) {
		printf("bytes %d %d %d\n", large, clear, little);
		return 1;
	}
	/* two canvases of 720x576, the screens (top, right eye, bottom) and the scene in two banks of 3 MB */
	const size_t canvas = (size_t)1024 * 584 * 3, bank = (size_t)3 << 20;
	if (canvas + (240 * 400 * 2 + 240 * 320) * 4 > bank || canvas + (size_t)512 * 248 * 4 > bank) {
		printf("two canvases do not fit\n");
		return 1;
	}
	/* A full row of a Morton tile can skip conversion only when all
	   eight alphas vanish, even when hidden RGB is nonzero. */
	uint32_t tile[64];
	for (int i = 0; i < 64; i++) {
		tile[i] = 0x11223300u;
	}
	for (unsigned i = 0; i < 64; i++) {
		tile[i] |= 1;
		if (SurfacePx_transparent8(tile) != ((i & 42u) != 0)) {
			printf("wrong transparent row at %u\n", i);
			return 1;
		}
		tile[i] &= ~255u;
	}
	if (SurfacePx_pieceRows(32768, 60, 4000000) != 16 ||
		SurfacePx_pieceRows(32768, 60, 100000) != 2 || SurfacePx_pieceRows(2048, 1, 4000000) != 1) {
		printf("wrong readback chunk size\n");
		return 1;
	}
	const uint8_t tiles[9] = {1, 2, 3, 0x30, 0x20, 0x10, 0, 0, 255};
	if (SurfacePx_read3(tiles, 0) != 0xFF030201u || SurfacePx_read3(tiles, 1) != 0xFF102030u || SurfacePx_read3(tiles, 2) != 0xFFFF0000u) {
		printf("a pixel is read wrong\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

static bool only_small(int w, int h, bool opaque)
{
	(void)opaque;
	return w <= 256 && h <= 256;
}

static int check_gfx_filter_pieces(int argc, char **argv)
{
	(void)argc, (void)argv;
	bool wasFilters = Gpu_surfaceFilters, a, b;
	Gpu_surfaceFilters = true;
	int fails = 0;
	BitmapData *whole = pieces_shown(500, 400, true, &a), *pieces = pieces_shown(500, 400, false, &b);
	int differ = 0, drawn = 0;
	for (int y = 0; y < whole->height; y++) {
		for (int x = 0; x < whole->width; x++) {
			uint32_t p = BitmapData_getPixel32(whole, x, y);
			drawn += p != 0xFF66AA22u;
			differ += p != BitmapData_getPixel32(pieces, x, y);
		}
	}
	printf("500x400: taken %d %d, %d pixels drawn, %d differ\n", a, b, drawn, differ);
	fails += !a || !b || drawn < 9000 || differ != 0;
	pieces = pieces_shown(700, 200, false, &b);
	BitmapData *ref = BitmapData_new(720, 220, false, 0xFF66AA22u), *layer = BitmapData_new(700, 200, true, 0);
	Matrix at = {1, 0, 0, 1, -3, -5};
	Gpu_surfaceFilters = false;
	DisplayObject_renderTree((DisplayObject *)pieces_scene(700, 200), layer, &at, NULL);
	Rectangle all = Rectangle_new(0, 0, 700, 200);
	Point origin = Point_new(0, 0);
	BlurFilter_applyTo(BlurFilter_new(8, 8, 1), layer, layer, &all, &origin);
	BitmapData_copyPixels(ref, layer, Rectangle_new(0, 0, 700, 200), Point_new(3, 5), true);
	int most = 0, off = 0;
	for (int y = 0; y < 220; y++) {
		for (int x = 0; x < 720; x++) {
			uint32_t p = BitmapData_getPixel32(ref, x, y), q = BitmapData_getPixel32(pieces, x, y);
			for (int sh = 0; sh < 24; sh += 8) {
				int d = abs((int)(p >> sh & 255) - (int)(q >> sh & 255));
				most = d > most ? d : most;
				off += d > 24;
			}
		}
	}
	printf("700x200: taken %d, the largest difference from the CPU filter %d, %d above 24\n", b, most, off);
	fails += !b || off != 0;
	/* no room for the large pieces: small ones on the GPU, the same picture as with large ones */
	Gpu_surfaceFilters = true;
	BitmapData *large = pieces_shown(700, 200, false, &a);
	Gpu_beginFrame(large);
	for (int f = 0; f < 6; f++) { /* the surfaces of before are given back */
		Gpu_beginFrame(large);
	}
	bool (*room)(int, int, bool) = Gpu_surfaceRoom;
	Gpu_surfaceRoom = only_small;
	BitmapData *tight = pieces_shown(700, 200, false, &b);
	Gpu_surfaceRoom = room;
	Gpu_surfaceFilters = wasFilters;
	int unlike = 0;
	for (int y = 0; y < large->height; y++) {
		for (int x = 0; x < large->width; x++) {
			unlike += BitmapData_getPixel32(large, x, y) != BitmapData_getPixel32(tight, x, y);
		}
	}
	printf("no room for large pieces: taken %d %d, %d pixels differ\n", a, b, unlike);
	fails += !a || !b || unlike != 0;
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_ripple: flash/gpu.c ripple_strips: DisplacementMapFilter on a surface */
static int check_gfx_ripple(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int W = 64, H = 24;
	int fails = 0;
	for (int mode = 0; mode < 2; mode++) {
	BitmapData *ref = BitmapData_new(W, H, true, 0), *surf = BitmapData_new(W, H, true, 0);
	BitmapData *screen = BitmapData_new(W, H, true, 0xFF000000u), *map = BitmapData_new(W, H, true, 0xFF808080u);
	BitmapData_pixelsNow(ref);
	BitmapData_pixelsNow(surf);
	BitmapData_pixelsNow(screen);
	BitmapData_pixelsNow(map);
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
		int inner = y >= 2 && y < H - 2; /* the outer rows: no move (no clamp at the top and bottom) */
		int d = 0, e = 0; /* the moves: d * 2 px across, e * 2 px down (scale 32) */
		if (mode == 0 && inner) { d = y % 5 - 2, e = y % 3 - 1; } /* the same along the row */
		int red = mode == 0 ? 128 + d * 16 : 128 + ((x < 16 ? 16 : x > 48 ? 48 : x) - 32) * 4; /* mode 1: (x - 32) / 2 px */
		if (mode == 1 && !inner) { red = 128; }
		BitmapData_setPixel32(map, x, y, 0xFF000000u | (uint32_t)red << 16 | (uint32_t)(128 + e * 16) << 8 | 128u);
		BitmapData_setPixel32(ref, x, y, 0xFF000000u | (uint32_t)(x * 4) << 16 | (uint32_t)(y * 10) << 8 | (uint32_t)((x * 7 + y * 13) & 255));
	}
	NativeDisplacementMapFilter f = {map, {0, 0}, 1, 2, 32, 32, "color", 0, 0}; /* red moves x, green moves y; outside: transparent, as the GPU strips draw it (they do not wrap: ADAPTATION; the CPU filter wraps since code scan KS-56) */
	Rectangle all = Rectangle_new(0, 0, W, H);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	surf->gpuSurface = true;
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) /* the surface's picture: recorded fills */
		BitmapData_fillRect(surf, Rectangle_new(x, y, 1, 1), BitmapData_getPixel32(ref, x, y));
	BitmapData_applyDisplacementFilter(surf, surf, all, Point_new(0, 0), &f); /* captured for the GPU */
	BitmapData_copyPixels(screen, surf, all, Point_new(0, 0), false);
	Gpu_recording = false;
	int withStrips = 0, strips = 0, others = 0;
	for (int i = 0; i < Gpu_list.count; i++) {
		const GpuCmd *c = &Gpu_list.cmds[i];
		if (c->target != NULL) { continue; } /* the fills into the surface */
		if (c->op == GPUCMD_IMAGE && c->segN > 0) { withStrips++, strips += c->segN; } else { others++; }
	}
	Gpu_playSoftware(&Gpu_list, screen, false);
	BitmapData_applyDisplacementFilter(ref, ref, all, Point_new(0, 0), &f); /* the CPU filter */
	int differ = 0, worst = 0;
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
		uint32_t g = BitmapData_getPixel32(screen, x, y), c = BitmapData_getPixel32(ref, x, y);
		if ((c >> 24) == 0) { c = 0xFF000000u; } /* moved in from outside the surface: nothing, the black screen shows */
		int off = abs((int)((g >> 16) & 255) / 4 - (int)((c >> 16) & 255) / 4); /* source columns (red = x * 4) */
		if (off > worst) { worst = off; }
		if (g != c && differ++ < 2 && mode == 0) { printf("(%d, %d): gpu %08x cpu %08x\n", x, y, (unsigned)g, (unsigned)c); }
	}
	printf("map %d: %d command with %d strips, %d other commands; %d pixels differ from the CPU filter, source column %d off at most\n",
		mode, withStrips, strips, others, differ, worst);
	if (withStrips != 1 || others != 0 || strips < 3 || strips > 26 || (mode == 0 && differ != 0) || (mode == 1 && worst > 1)) { fails++; }
	}
	if (fails) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gfx_filter_gpu: GPU filter prototype (flash/gpu.c Gpu_filterLayer, Gpu_filterBlur, Gpu_filterShadow, Gpu_colorMatrix):
   recorded filter passes on GPU surfaces give the CPU filters' picture (within rounding) in the software player. */
static int gpu_filter_worst(const BitmapData *got, const BitmapData *want, int *diffPixels)
{
	int worst = 0, diff = 0;
	for (int y = 0; y < got->height; y++) for (int x = 0; x < got->width; x++) {
		uint32_t a = BitmapData_getPixel32(got, x, y), b = BitmapData_getPixel32(want, x, y);
		int d = 0;
		for (int k = 0; k < 4; k++) {
			int da = abs((int)((a >> (k * 8)) & 255) - (int)((b >> (k * 8)) & 255));
			if (da > d) { d = da; }
		}
		if (d > worst) { worst = d; }
		if (d > 0) { diff++; }
	}
	if (diffPixels != NULL) { *diffPixels = diff; }
	return worst;
}

/* 2026-12-25, Waterlollies: the parts of a blur are drawn with weights of 1/255, and 0.1 + 0.8 + 0.1 came to 256 of them: a canvas blurred
   again and again grew brighter (23 % after 60 blurs, Azahar). The weights as the console rounds them (C2D_Color32f) are looked at in the
   commands of one blur, across and down: each pass must add up to 255 */
static int check_gfx_blur_weights(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	const bool wasFilters = Gpu_surfaceFilters;
	Gpu_surfaceFilters = true;
	int bad = 0, looked = 0;
	for (int b = 5; b <= 160; b++) { /* quarters of a pixel */
		BitmapData *screen = BitmapData_new(64, 64, false, 0xFF000000u);
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData *layer = Gpu_filterLayer(screen, 64, 64);
		const int from = Gpu_list.count;
		const bool done = layer != NULL && Gpu_filterBlur(layer, 64, 64, b / 4.0, 1, 1);
		/* every piece that covers the middle column of the picture once */
		int sum = 0;
		for (int i = from; done && i < Gpu_list.count; i++) {
			const GpuCmd *c = &Gpu_list.cmds[i];
			if (c->blend == GPUBLEND_PLUS && c->tx <= 32 && c->tx + c->sw * c->a > 32) {
				sum += (int)(c->tint[3] * 255.0f + 0.5f);
			}
		}
		Gpu_recording = false;
		looked += sum > 0;
		if (sum > 0 && sum != 255) {
			if (bad++ < 4) {
				printf("a blur of %g: the weights come to %d of 255\n", b / 4.0, sum);
			}
		}
	}
	Gpu_surfaceFilters = wasFilters;
	if (bad != 0 || looked < 120) {
		printf("%d wrong, %d looked at\n", bad, looked);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* 2026-12-24, Waterlollies: a canvas of the stage's size blurred by a pixel every few frames (trails) came back to the CPU for it, 120 ms,
   and went up again whole. It stays a surface and is blurred there in tiles, each with what lay round it before (gpu.c canvas_blur) */
static int blurRoom; /* the largest filter surface there is room for, in pixels; 0: any */
static bool blur_room(int w, int h, bool opaque)
{
	(void)opaque;
	return blurRoom == 0 || w * h <= blurRoom || w * h > 512 * 128; /* (the canvas itself has its place) */
}

static int check_gfx_canvas_blur(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	/* room 2026-12-25: with too little video memory for three tiles of 512x128 it was the CPU's again, 300 ms (Azahar, 64 MB) */
	static const struct { int w, h; Number bx, by; int q, tol; bool clear; int room; } K[] = {{720, 576, 1.25, 1.25, 1, 7, false, 128 * 64}, {720, 576, 1.25, 1.25, 1, 7, true, 256 * 64},
		{720, 300, 4, 4, 2, 12, true, 256 * 128}, {720, 576, 1.25, 1.25, 1, 7, false}, {720, 300, 4, 4, 2, 12, true},
		{530, 131, 0, 5, 1, 5, false}, {1000, 200, 6, 1, 1, 5, true}, {640, 480, 9, 9, 3, 22, false}}; /* (four blurs one after the other: each pass rounds; with weights the console can draw. Rounded one by one they were 13, 13, 3, 6 and 23 off) */
	bool wasFilters = Gpu_surfaceFilters, wasAuto = Gpu_autoSurfaces;
	Gpu_surfaceFilters = Gpu_autoSurfaces = true;
	int bad = 0;
	for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
		const int W = K[k].w, H = K[k].h;
		blurRoom = K[k].room, Gpu_surfaceRoom = blur_room;
		BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u), *pic = BitmapData_new(W, H, true, 0);
		BitmapData_pixelsNow(screen);
		uint32_t *px = BitmapData_pixelsNow(pic);
		pic->solid = false;
		for (int i = 0; i < W * H; i++) {
			const int x = i % W, y = i / W;
			px[i] = (x / 11 + y / 7) % 4 == 0 ? 0xFF000000u | (uint32_t)(x * 3 & 255) << 16 | (uint32_t)(y * 5 & 255) << 8 | (uint32_t)((x ^ y) & 255) : 0;
		}
		BitmapData *c = BitmapData_new(W, H, K[k].clear, K[k].clear ? 0 : 0xFF406080u), *cpu = BitmapData_new(W, H, K[k].clear, K[k].clear ? 0 : 0xFF406080u);
		BitmapData_pixelsNow(c), BitmapData_pixelsNow(cpu);
		Gpu_stageBitmap(c);
		Rectangle all = Rectangle_new(0, 0, W, H);
		Point origin = Point_new(0, 0);
		int surface = 0, far = 0, early = 0;
		for (int f = 1; f <= 12; f++) {
			Gpu_recording = false;
			BitmapData_copyPixels(cpu, pic, all, origin, true);
			if (f % 3 == 0) {
				FilterNative_blur(cpu, cpu, all, origin, K[k].bx, K[k].by, K[k].q);
			}
			Gpu_beginFrame(screen);
			Gpu_recording = true;
			const uint32_t played = Gpu_playedNow;
			BitmapData_copyPixels(c, pic, all, origin, true);
			if (f % 3 == 0) {
				FilterNative_blur(c, c, all, origin, K[k].bx, K[k].by, K[k].q);
			}
			early += f > 4 ? (int)(Gpu_playedNow - played) : 0;
			surface += f > 4 && c->gpuSurface;
			Matrix one = {1, 0, 0, 1, 0, 0};
			BitmapData_fillRect(screen, all, 0xFF000000u);
			BitmapData_draw(screen, c, &one, NULL, NULL, NULL, false);
			Gpu_recording = false;
			Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
			BitmapData *want = BitmapData_new(W, H, false, 0xFF000000u);
			BitmapData_draw(want, cpu, &one, NULL, NULL, NULL, false);
			const int d = f > 4 ? gpu_filter_worst(screen, want, NULL) : 0;
			far = d > far ? d : far;
			BitmapData_dispose(want);
		}
		const bool ok = surface == 8 && early == 0 && far <= K[k].tol;
		printf("%dx%d blur %g,%g x%d room %d: a surface in %d of 8 frames, played early %d, most off by %d%s\n", W, H, (double)K[k].bx, (double)K[k].by, K[k].q, K[k].room,
			surface, early, far, ok ? "" : "  <-- BAD");
		bad += !ok;
		BitmapData_dispose(c), BitmapData_dispose(cpu), BitmapData_dispose(pic), BitmapData_dispose(screen);
	}
	Gpu_surfaceRoom = NULL;
	Gpu_surfaceFilters = wasFilters, Gpu_autoSurfaces = wasAuto;
	if (bad != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* 2026-12-25, Waterlollies: a scene that fades in one colour had a white copy of each of its pictures, 29 of 256 KB each in one frame, and as
   many textures: a hundred pictures were not drawn for want of memory (Azahar, 64 MB). A large one is drawn from its own texture,
   the colour as the command's offset (BitmapData_draw); small ones keep the copy, which lets them share a batch */
static int check_gfx_one_colour(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	static const struct { int side; Number r, g, b, a, more; const char *blend; bool copy; } K[] = {{256, 20, 90, 160, 1, 0, NULL, false}, {256, 0, 0, 0, 0.5, 0, NULL, false},
		{200, 255, 255, 255, 0.25, 1, "normal", false}, {256, 40, 30, 20, 1, 0, "add", false}, {32, 20, 90, 160, 1, 0, NULL, true}};
	int bad = 0;
	for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
		const int S = K[k].side;
		BitmapData *screen = BitmapData_new(300, 300, false, 0xFF000000u), *want = BitmapData_new(300, 300, false, 0xFF000000u), *pic = BitmapData_new(S, S, true, 0);
		BitmapData_pixelsNow(screen), BitmapData_pixelsNow(want);
		uint32_t *px = BitmapData_pixelsNow(pic);
		pic->solid = false;
		for (int i = 0; i < S * S; i++) {
			const int x = i % S, y = i / S;
			px[i] = (x / 9 + y / 5) % 3 == 0 ? 0 : (uint32_t)(y % 7 == 0 ? 128 : 255) << 24 | (uint32_t)(x * 3 & 255) << 16 | (uint32_t)(y * 5 & 255) << 8 | 77u;
		}
		const ColorTransform ct = ColorTransform_new(0, 0, 0, K[k].a, K[k].r, K[k].g, K[k].b, K[k].more), same = ColorTransform_new(0, 0, 0, K[k].a, K[k].r, K[k].g, K[k].b, 0);
		Matrix at = {1, 0, 0, 1, 12, 7};
		const Rectangle all = Rectangle_new(0, 0, 300, 300);
		BitmapData_fillRect(want, all, 0xFF406080u);
		BitmapData_draw(want, pic, &at, &same, K[k].blend, NULL, false);
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_fillRect(screen, all, 0xFF406080u);
		BitmapData_draw(screen, pic, &at, &ct, K[k].blend, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		const int off = gpu_filter_worst(screen, want, NULL);
		const bool ok = off <= 2 && (pic->whiteMask != NULL) == K[k].copy;
		printf("%dx%d in %g,%g,%g * %g %s: a copy %d, most off by %d%s\n", S, S, (double)K[k].r, (double)K[k].g, (double)K[k].b, (double)K[k].a,
			K[k].blend != NULL ? K[k].blend : "-", pic->whiteMask != NULL, off, ok ? "" : "  <-- BAD");
		bad += !ok;
	}
	if (bad != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int check_gfx_filter_gpu(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int W = 36, H = 28;
	BitmapData *src = BitmapData_new(W, H, true, 0);
	BitmapData_pixelsNow(src);
	/* content right up to every border (the box blur clamps at the edges), varied colour and alpha */
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
		int in = x >= 2 && y >= 2 && (x < W - 1 || y < H - 1) && !(x > 24 && y > 18);
		uint32_t a = (uint32_t)(in ? 90 + ((x * 13 + y * 7) % 150) : (x < 2 ? 80 : 0));
		uint32_t r = (uint32_t)((x * 255) / (W - 1)), g = (uint32_t)((y * 255) / (H - 1)), b = (uint32_t)(((x + y) * 7) & 255);
		BitmapData_setPixel32(src, x, y, a << 24 | r << 16 | g << 8 | b);
	}
	Rectangle all = Rectangle_new(0, 0, W, H);
	Point origin = Point_new(0, 0);
	uint32_t bg = 0xFF203040u;
	bool wasFilters = Gpu_surfaceFilters, wasAuto = Gpu_autoSurfaces;
	Gpu_surfaceFilters = true;
	Gpu_autoSurfaces = false;
	int fails = 0;

	/* blur: every tap up to a width of 11 (a level a pass is lost to rounding, for every tap), binned tap radii (14-15, 20), one and more passes */
	struct { Number bx, by; int q; int scratch; int tol; const char *name; } blurs[] = {
		{2, 2, 1, 1, 4, "blur1"},
		{8, 4, 2, 1, 6, "blur2"},
		{9.4, 9.4, 1, 1, 5, "blur3"},
		{0, 0, 1, 1, 2, "blur0"},
		{2, 2, 3, 1, 8, "blur-p3"},
		{14, 15, 1, 1, 16, "blur14-15"},
		{20, 20, 1, 1, 16, "blur20"},
	};
	for (int k = 0; k < (int)(sizeof blurs / sizeof blurs[0]); k++) {
		BitmapData *ref = BitmapData_new(W, H, true, 0);
		BitmapData_copyPixels(ref, src, all, origin, false);
		FilterNative_blur(ref, ref, all, origin, blurs[k].bx, blurs[k].by, blurs[k].q);
		BitmapData *want = BitmapData_new(W, H, false, bg);
		Matrix id = Matrix_new();
		BitmapData_fillRect(want, all, bg);
		BitmapData_draw(want, ref, &id, NULL, NULL, NULL, false);

		BitmapData *screen = BitmapData_new(W, H, false, bg);
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_fillRect(screen, all, bg);
		BitmapData *buf = Gpu_filterLayer(screen, W, H);
		BitmapData *s1 = Gpu_filterLayer(screen, W, H);
		if (buf == NULL || s1 == NULL || !Gpu_filterAttach(buf, s1, NULL)) {
			printf("%s: no filter surfaces\n", blurs[k].name);
			return 1;
		}
		BitmapData_copyPixels(buf, src, all, origin, false);
		FilterNative_blur(buf, buf, all, origin, blurs[k].bx, blurs[k].by, blurs[k].q);
		BitmapData_copyPixels(screen, buf, all, origin, true);
		Gpu_filterDone(buf);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		int diff = 0, worst = gpu_filter_worst(screen, want, &diff);
		printf("%s (%g,%g q%d): worst %d, %d pixels differ (tol %d), %d commands\n", blurs[k].name, (double)blurs[k].bx,
			(double)blurs[k].by, blurs[k].q, worst, diff, blurs[k].tol, Gpu_list.count);
		if (worst > blurs[k].tol || Gpu_list.count == 0) { fails++; }
		BitmapData_dispose(ref); BitmapData_dispose(want); BitmapData_dispose(screen);
	}

	/* shadows / glows: outer, offset outer, hideObject, inner, inner knockout, no blur (scale copies) */
	struct { uint32_t color; Number alpha, bx, by, strength, dx, dy; int q; bool inner, knockout, hide; int tol; const char *name; } shadows[] = {
		{0x00FF8040u, 0.8, 6, 6, 2, 0, 0, 1, false, false, false, 6, "glow"},
		{0x00000000u, 0.7, 4, 4, 1.5, 3, 2, 1, false, false, false, 4, "dropshadow"},
		{0x0040C0FFu, 0.6, 2, 2, 1.2, 1, -1, 1, false, false, true, 4, "shadow-hide"},
		{0x00FFFFFFu, 1, 4, 4, 1, 2, 2, 1, true, false, false, 4, "inner"},
		{0x00000000u, 0.9, 3, 3, 1.5, 2, 2, 1, true, true, false, 3, "inner-knockout"},
		{0x00A0B0C0u, 2, 0, 0, 1.5, 1, 0, 1, false, false, false, 3, "noblur-scale"},
		{0x00999999u, 1, 2, 2, 1, 0, 0, 2, false, false, false, 4, "shadow-q2"},
	};
	for (int k = 0; k < 7; k++) {
		BitmapData *ref = BitmapData_new(W, H, true, 0);
		BitmapData_copyPixels(ref, src, all, origin, false);
		FilterNative_shadow(ref, ref, all, origin, shadows[k].color, shadows[k].alpha, shadows[k].bx, shadows[k].by,
			shadows[k].strength, shadows[k].q, shadows[k].dx, shadows[k].dy, shadows[k].inner, shadows[k].knockout, shadows[k].hide);
		BitmapData *want = BitmapData_new(W, H, false, bg);
		Matrix id = Matrix_new();
		BitmapData_fillRect(want, all, bg);
		BitmapData_draw(want, ref, &id, NULL, NULL, NULL, false);

		BitmapData *screen = BitmapData_new(W, H, false, bg);
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_fillRect(screen, all, bg);
		BitmapData *buf = Gpu_filterLayer(screen, W, H);
		BitmapData *s1 = Gpu_filterLayer(screen, W, H), *s2 = Gpu_filterLayer(screen, W, H);
		if (buf == NULL || s1 == NULL || s2 == NULL || !Gpu_filterAttach(buf, s1, s2)) {
			printf("%s: no filter surfaces\n", shadows[k].name);
			return 1;
		}
		BitmapData_copyPixels(buf, src, all, origin, false);
		FilterNative_shadow(buf, buf, all, origin, shadows[k].color, shadows[k].alpha, shadows[k].bx, shadows[k].by,
			shadows[k].strength, shadows[k].q, shadows[k].dx, shadows[k].dy, shadows[k].inner, shadows[k].knockout, shadows[k].hide);
		BitmapData_copyPixels(screen, buf, all, origin, true);
		Gpu_filterDone(buf);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		int diff = 0, worst = gpu_filter_worst(screen, want, &diff);
		printf("%s: worst %d, %d pixels differ (tol %d), %d commands\n", shadows[k].name, worst, diff, shadows[k].tol, Gpu_list.count);
		if (worst > shadows[k].tol || Gpu_list.count == 0) { fails++; }
		BitmapData_dispose(ref); BitmapData_dispose(want); BitmapData_dispose(screen);
	}

	/* a bevel: two inner shadows one after the other, the second on the first's pixels (BevelFilter.applyTo) */
	{
		BitmapData *ref = BitmapData_new(W, H, true, 0);
		BitmapData_copyPixels(ref, src, all, origin, false);
		FilterNative_shadow(ref, ref, all, origin, 0xFFFFFFu, 1, 4, 4, 1, 1, 1, 1, true, false, false);
		FilterNative_shadow(ref, ref, all, origin, 0, 1, 4, 4, 1, 1, -1, -1, true, false, false);
		BitmapData *want = BitmapData_new(W, H, false, bg);
		Matrix id = Matrix_new();
		BitmapData_fillRect(want, all, bg);
		BitmapData_draw(want, ref, &id, NULL, NULL, NULL, false);
		BitmapData *screen = BitmapData_new(W, H, false, bg);
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_fillRect(screen, all, bg);
		BitmapData *buf = Gpu_filterLayer(screen, W, H);
		BitmapData *s1 = Gpu_filterLayer(screen, W, H), *s2 = Gpu_filterLayer(screen, W, H);
		if (buf == NULL || s1 == NULL || s2 == NULL || !Gpu_filterAttach(buf, s1, s2)) { printf("bevel: no filter surfaces\n"); return 1; }
		BitmapData_copyPixels(buf, src, all, origin, false);
		FilterNative_shadow(buf, buf, all, origin, 0xFFFFFFu, 1, 4, 4, 1, 1, 1, 1, true, false, false);
		FilterNative_shadow(buf, buf, all, origin, 0, 1, 4, 4, 1, 1, -1, -1, true, false, false);
		BitmapData_copyPixels(screen, buf, all, origin, true);
		Gpu_filterDone(buf);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		int diff = 0, worst = gpu_filter_worst(screen, want, &diff);
		printf("bevel (two inner shadows): worst %d, %d pixels differ (tol 5)\n", worst, diff);
		if (worst > 5) { fails++; }
		BitmapData_dispose(ref); BitmapData_dispose(want); BitmapData_dispose(screen);
	}

	/* colour matrix on a surface: RGB matrix with an unchanged alpha row */
	{
		Number m[20] = {0.5, 0.25, 0.1, 0, 10, 0.1, 0.8, 0.2, 0, 0, 0.2, 0.1, 0.7, 0, -5, 0, 0, 0, 1, 0};
		BitmapData *ref = BitmapData_new(W, H, true, 0);
		BitmapData_copyPixels(ref, src, all, origin, false);
		BitmapData_applyColorMatrixFilter(ref, ref, all, origin, m);
		BitmapData *want = BitmapData_new(W, H, false, bg);
		Matrix id = Matrix_new();
		BitmapData_fillRect(want, all, bg);
		BitmapData_draw(want, ref, &id, NULL, NULL, NULL, false);
		BitmapData *screen = BitmapData_new(W, H, false, bg);
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_fillRect(screen, all, bg);
		BitmapData *buf = Gpu_filterLayer(screen, W, H);
		if (buf == NULL || !Gpu_filterAttach(buf, NULL, NULL)) { printf("matrix: no layer\n"); return 1; }
		BitmapData_copyPixels(buf, src, all, origin, false);
		BitmapData_applyColorMatrixFilter(buf, buf, all, origin, m);
		int matrices = 0;
		for (int i = 0; i < Gpu_list.count; i++) { matrices += Gpu_list.cmds[i].op == GPUCMD_MATRIX; }
		BitmapData_copyPixels(screen, buf, all, origin, true);
		Gpu_filterDone(buf);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		int diff = 0, worst = gpu_filter_worst(screen, want, &diff);
		printf("matrix: worst %d, %d pixels differ, %d matrices\n", worst, diff, matrices);
		if (worst > 2 || matrices != 1) { fails++; }
		BitmapData_dispose(ref); BitmapData_dispose(want); BitmapData_dispose(screen);
	}

	/* reuse of the surface pool over several frames, and no layer when the filters are off */
	BitmapData *screen = BitmapData_new(8, 8, true, 0);
	for (int f = 0; f < 4; f++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData *a = Gpu_filterLayer(screen, 8, 8);
		if (a == NULL) { printf("frame %d: no layer\n", f); return 1; }
		Gpu_filterDone(a);
		Gpu_recording = false;
	}
	Gpu_surfaceFilters = false;
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	if (Gpu_filterLayer(screen, 8, 8) != NULL) { printf("a layer although Gpu_surfaceFilters is off\n"); return 1; }
	Gpu_recording = false;
	Gpu_surfaceFilters = wasFilters;
	Gpu_autoSurfaces = wasAuto;
	BitmapData_dispose(screen);
	BitmapData_dispose(src);
	if (fails != 0) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @stereo_object (2026-12-22): DisplayObject.stereoDepth: a child with a depth, and all that is in it, is moved in the right eye;
 * the child after it lies on the screen again, and the left eye has everything where it was. */
static Sprite *depth_box(int x, uint32_t color)
{
	Sprite *s = Sprite_new();
	Graphics *g = Sprite_get_graphics(s);
	Graphics_beginFill(g, color, 1);
	Graphics_drawRect(g, x, 10, 20, 20);
	Graphics_endFill(g);
	return s;
}

static int first_of(const BitmapData *p, uint32_t color)
{
	for (int x = 0; x < p->width; x++) {
		if ((BitmapData_getPixel((BitmapData *)p, x, 20) & 0xFFFFFF) == color) {
			return x;
		}
	}
	return -1;
}

static int check_stereo_object(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *stage = BitmapData_new(200, 60, false, 0xFF66AA22u), *eye[2];
	Sprite *all = Sprite_new(), *deep = Sprite_new(), *in = depth_box(20, 0xFF0000), *flat = depth_box(100, 0x0000FF);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)deep, (DisplayObject *)in);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)deep);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)flat);
	deep->stereoDepth = 0.5;
	Stereo_maxShift = 8;
	Matrix m = {1, 0, 0, 1, 0, 0};
	ColorTransform ct = ColorTransform_new(1, 1, 1, 1, 0, 0, 0, 0);
	Gpu_beginFrame(stage);
	DisplayObject_layersBegin();
	DisplayObject_layerTarget = stage;
	Gpu_recording = true;
	DisplayObjectContainer_renderRange((DisplayObjectContainer *)all, stage, &m, &ct, 0, 2);
	Gpu_recording = false;
	DisplayObject_layerTarget = NULL;
	int after = Stereo_dx;
	for (int e = 0; e < 2; e++) {
		eye[e] = BitmapData_new(200, 60, false, 0xFF66AA22u);
		Gpu_playSoftware(&Gpu_list, eye[e], e != 0);
	}
	Stereo_maxShift = 0;
	int r0 = first_of(eye[0], 0xFF0000), r1 = first_of(eye[1], 0xFF0000), b0 = first_of(eye[0], 0x0000FF), b1 = first_of(eye[1], 0x0000FF);
	printf("deep child %d -> %d, the one after it %d -> %d, depth left on %d\n", r0, r1, b0, b1, after);
	/* and SwfClip does not make one picture of a run that has such a child: the picture would have one depth */
	DisplayObject_sigBad = false;
	DisplayObjectContainer_sigRange((DisplayObjectContainer *)all, 1, 0, 2);
	bool deepRun = DisplayObject_sigBad;
	DisplayObject_sigBad = false;
	DisplayObjectContainer_sigRange((DisplayObjectContainer *)all, 1, 1, 2);
	printf("a run with a deep child may be one picture: %d, one without: %d\n", !deepRun, !DisplayObject_sigBad);
	if (r0 != 20 || r1 != 24 || b0 != 100 || b1 != 100 || after != 0 || !deepRun || DisplayObject_sigBad) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
