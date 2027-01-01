/* @ checks: BitmapData on the CPU (flash/flash.c, flash/raster.c, flash/filters.c). Each is `run_tests.py @name`; its return value is the program's exit code. */

/* @scan_edges (2026-12-24): the CPU's scan lines (flash/raster.c walk_row) fill the pixels that a look at every edge for every row
 * fills, the way it was done before: random shapes of 3 to 60 corners in several parts, with corners on the pixels' middles, level
 * and upright edges, parts outside the target, both filling rules, an opaque and a translucent colour (no pixel twice). */
static int scan_row(const double *pts, int n, bool nonZero, double cy, double *xs)
{
	int nx = 0, way[128];
	for (int s = 0, e; s < n; s = e + 2) {
		for (e = s; e < n && !isnan(pts[e]);) {
			e += 2;
		}
		for (int k = s; k < e; k += 2) {
			int j = k + 2 < e ? k + 2 : s;
			double ax = pts[k], ay = pts[k + 1], bx = pts[j], by = pts[j + 1];
			if ((ay <= cy && by > cy) || (by <= cy && ay > cy)) {
				double x = ax + (cy - ay) / (by - ay) * (bx - ax);
				int at = nx++;
				while (at > 0 && xs[at - 1] > x) {
					xs[at] = xs[at - 1], way[at] = way[at - 1], at--;
				}
				xs[at] = x, way[at] = by > ay ? 1 : -1;
			}
		}
	}
	if (nonZero) {
		int out = 0, round = 0;
		for (int i = 0; i < nx; i++) {
			int was = round;
			round += way[i];
			if ((was == 0) != (round == 0)) {
				xs[out++] = xs[i];
			}
		}
		nx = out;
	}
	return nx;
}

static int check_scan_edges(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int W = 90, H = 70;
	const double id[6] = {1, 0, 0, 1, 0, 0}, plain[8] = {1, 1, 1, 1, 0, 0, 0, 0};
	uint32_t seed = 4711;
	int wrong = 0, inside = 0;
	for (int round = 0; round < 3000; round++) {
		double pts[160], xs[128];
		int n = 0;
		const bool nonZero = round % 2 != 0;
		if (nonZero) {
			pts[n++] = NAN, pts[n++] = NAN;
		}
		seed = seed * 1664525u + 1013904223u;
		const int corners = 3 + (int)((seed >> 16) % 58);
		for (int i = 0; i < corners; i++) {
			seed = seed * 1664525u + 1013904223u;
			double x = (double)((seed >> 12) % 1400) / 10 - 25, y = (double)((seed >> 4) % 1100) / 10 - 20;
			if (round % 3 == 0) {
				x = floor(x) + 0.5, y = floor(y / 4) * 4 + 0.5; /* on the middles, many edges level or upright */
			}
			pts[n++] = x, pts[n++] = y;
			if (i % 7 == 6) {
				pts[n++] = NAN, pts[n++] = NAN;
			}
		}
		const uint32_t back = 0xFF204060u;
		const bool clear = round % 5 == 0;
		BitmapData *bd = BitmapData_new(W, H, false, back & 0xFFFFFF);
		BitmapData_pixelsNow(bd);
		As3List *fill = List_new();
		List_push(fill, any_str("solid"));
		List_push(fill, any_num(0xE0C080));
		List_push(fill, any_num(clear ? 0.5 : 1));
		GraphicsRaster_fillPolygon(bd, num_list(pts, n), fill, num_list(id, 6), num_list(plain, 8));
		uint32_t shown = 0;
		for (int y = 0; y < H; y++) {
			int nx = scan_row(pts, n, nonZero, y + 0.5, xs);
			for (int x = 0; x < W; x++) {
				bool in = false;
				for (int i = 0; i + 1 < nx; i += 2) {
					in = in || (x >= ceil(xs[i] - 0.5) && x <= ceil(xs[i + 1] - 0.5) - 1);
				}
				uint32_t c = BitmapData_getPixel32(bd, x, y);
				if (in) {
					shown = shown == 0 ? c : shown; /* the one colour of all of them */
				}
				wrong += in ? c != shown || c == back : c != back;
				inside += in;
			}
		}
		wrong += !clear && shown != 0 && shown != 0xFFE0C080u;
	}
	printf("3000 shapes, %d pixels inside, %d wrong\n", inside, wrong);
	if (wrong != 0 || inside < 100000) {
		return 1;
	}
	printf("ok\n");
	return 0;
}


/* @bitmap_matrix: the CPU picture and the recorded GPU list's: the same */
static int check_bitmap_matrix(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0;
	for (int k = 0; k < 9 && !bad; k++) {
		uint32_t cpu[256], gpu[256];
		matrix_run(k, false, cpu);
		matrix_run(k, true, gpu);
		for (int i = 0; i < 256; i++) {
			if (cpu[i] != gpu[i]) {
				printf("case %d pixel %d: cpu %08x, gpu %08x\n", k, i, (unsigned)cpu[i], (unsigned)gpu[i]);
				bad++;
				break;
			}
		}
	}
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @bitmap_check */
static int check_bitmap_check(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *bd = BitmapData_new(2, 2, true, 0);
	BitmapData_pixelsNow(bd);
	bd->packed = (uint32_t *)(uintptr_t)1; /* pixels and a packed block at once: impossible */
	BitmapData_check(bd, "the test");
	return 0; /* not reached: the check ends the program */
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @pack_dead: dead bitmaps in the pack list (flash.c packIdle) */
static int check_pack_dead(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	pack_dead_make(64);
	as3_gc_collect();
	for (int i = 0; i < 200; i++) { BitmapData_packIdle(); as3_gc_safe_point(); }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @pack_view: a packed bitmap made a view (flash.c copy_as_view) */
static int check_pack_view(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData *sheet = BitmapData_new(128, 64, true, 0);
	BitmapData_fillRect(sheet, Rectangle_new(0, 0, 64, 64), 0xFFFF0000u);
	BitmapData_fillRect(sheet, Rectangle_new(64, 0, 64, 64), 0xFF0000FFu);
	BitmapData *frame = BitmapData_new(64, 64, true, 0);
	BitmapData_copyPixels(frame, sheet, Rectangle_new(0, 0, 64, 64), Point_new(0, 0), false);
	BitmapData_pixelsNow(frame); /* drawn: its pixels made */
	for (int i = 0; i < 5000 && frame->packed == NULL; i++) BitmapData_packIdle();
	if (frame->packed == NULL) { printf("the frame was never packed\n"); return 1; }
	BitmapData_copyPixels(frame, sheet, Rectangle_new(64, 0, 64, 64), Point_new(0, 0), false);
	uint32_t seen = BitmapData_pixelsNow(frame)[0];
	if (seen != 0xFF0000FFu) { printf("the frame shows %08x, not the second frame (ff0000ff)\n", (unsigned)seen); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @view_temp: a small part copied out of a much larger picture made for the moment and then dropped keeps no hold on
   that picture (flash.c copy_as_view). Naya's Quest makes each letter of its big fonts so: a 96x96 picture, a 24x48 part
   of it kept; as views the 512 letters held 50 MB of dropped pictures and the game ran out of memory at its first frame
   in a 64 MB console (2026-12-19). A second part of the same picture (a sprite sheet's frames) is still a view. */
static int check_view_temp(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	enum { LETTERS = 200 };
	BitmapData *kept[LETTERS]; /* on the stack: the collector sees them */
	for (int i = 0; i < LETTERS; i++) {
		BitmapData *big = BitmapData_new(96, 96, true, 0);
		BitmapData_setPixel32(big, 1, 1, 0xFF00FF00u + (uint32_t)i);
		BitmapData *letter = BitmapData_new(24, 48, true, 0);
		BitmapData_copyPixels(letter, big, Rectangle_new(0, 0, 24, 48), Point_new(0, 0), false);
		kept[i] = letter;
		big = NULL;
	}
	as3_gc_collect();
	as3_gc_collect();
	/* the letters themselves: 200 x 4.5 KB; the dropped pictures were 200 x 36 KB */
	printf("live after %d letters: %u KB\n", LETTERS, (unsigned)as3_gc_lastLiveKB);
	if (as3_gc_lastLiveKB > 3000) { return 1; }
	BitmapData *first = kept[7];
	if (BitmapData_getPixel32(first, 1, 1) != 0xFF00FF07u) { printf("a letter lost its pixels\n"); return 1; }
	/* a sheet: its second frame is a view again */
	BitmapData *sheet = BitmapData_new(64, 64, true, 0);
	BitmapData_setPixel32(sheet, 17, 1, 0xFF0000FFu);
	BitmapData *frameA = BitmapData_new(16, 16, true, 0), *frameB = BitmapData_new(16, 16, true, 0);
	BitmapData_copyPixels(frameA, sheet, Rectangle_new(0, 0, 16, 16), Point_new(0, 0), false);
	BitmapData_copyPixels(frameB, sheet, Rectangle_new(16, 0, 16, 16), Point_new(0, 0), false);
	if (frameB->viewPixels == NULL) { printf("the sheet's second frame is not a view\n"); return 1; }
	if (BitmapData_getPixel32(frameB, 1, 1) != 0xFF0000FFu) { printf("the second frame shows the wrong pixels\n"); return 1; }
	printf("ok\n");
	return 0;
}

/* @pack_part: a part of a PACKED picture copied where it is no view (it reaches past the picture's edge) unpacks only
   that part, not the whole picture (flash.c BitmapData_copyPixels). Naya's Quest cuts its 1280x960 sprite sheet into
   30x20 frames of 64x64, half of them past its edge: the whole sheet was unpacked, 4.8 MB in one piece, and a console
   with 64 MB had no such piece left (2026-12-19). */
static int check_pack_part(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData *sheet = BitmapData_new(128, 64, true, 0);
	BitmapData_fillRect(sheet, Rectangle_new(0, 0, 64, 64), 0xFFFF0000u);
	BitmapData_fillRect(sheet, Rectangle_new(64, 0, 64, 64), 0xFF0000FFu);
	BitmapData_pixelsNow(sheet);
	for (int i = 0; i < 5000 && sheet->packed == NULL; i++) BitmapData_packIdle();
	if (sheet->packed == NULL) { printf("the sheet was never packed\n"); return 1; }
	BitmapData *frame = BitmapData_new(64, 64, true, 0);
	BitmapData_copyPixels(frame, sheet, Rectangle_new(64, 32, 64, 64), Point_new(0, 0), false); /* half past the edge */
	uint32_t in = BitmapData_getPixel32(frame, 1, 1), out = BitmapData_getPixel32(frame, 1, 40);
	printf("the frame: %08x inside, %08x past the edge; the sheet unpacked %d\n", (unsigned)in, (unsigned)out, sheet->pixels != NULL);
	if (in != 0xFF0000FFu || out != 0) { return 1; }
	if (sheet->pixels != NULL) { return 1; }
	/* a large one over a whole canvas: no second block as large as the canvas (Battle Panic, 2026-12-24) */
	BitmapData *canvas = BitmapData_new(800, 600, false, 0xFFFFFFFFu), *back = BitmapData_new(800, 600, false, 0xFF101010u);
	for (int i = 0; i < 60; i++) BitmapData_fillRect(back, Rectangle_new(i * 13, i * 10, 40, 10), 0xFF000000u | (uint32_t)(i * 3001));
	BitmapData_pixelsNow(back);
	for (int i = 0; i < 100000 && back->packed == NULL; i++) BitmapData_packIdle();
	if (back->packed == NULL) { printf("the background was never packed\n"); return 1; }
	BitmapData_setPixel32(canvas, 0, 0, 0xFF000001u);
	BitmapData_pixelsNow(canvas);
	as3_gc_failOver = 400000;
	for (int k = 0; k < 2; k++) {
		BitmapData_setPixel32(canvas, 5, 5, 0xFF00FF00u);
		BitmapData_copyPixels(canvas, back, Rectangle_new(0, 0, 800, 600), Point_new(k * -3, k * 7), false);
		for (int y = 7; y < 600; y++) {
			for (int x = 0; x < 790; x++) {
				if (BitmapData_getPixel32(canvas, x, y) != BitmapData_getPixel32(back, x + k * 3, y - k * 7)) { printf("the canvas is wrong at %d,%d\n", x, y); return 1; }
			}
		}
	}
	as3_gc_failOver = 0;
	if (back->pixels != NULL) { printf("the background was unpacked whole\n"); return 1; }
	/* a smaller one, drawn with its alpha, when there is no room for it whole: 165x650, 21 KB packed, asked for 419 KB with 7 MB free
	   in small holes and ended the game (Battle Panic, Azahar, 64 MB, 2026-12-24) */
	BitmapData *tall = BitmapData_new(165, 650, true, 0);
	for (int i = 0; i < 50; i++) BitmapData_fillRect(tall, Rectangle_new(i * 3, i * 13, 10, 9), 0xFF000000u | (uint32_t)(i * 5003));
	BitmapData_pixelsNow(tall);
	for (int i = 0; i < 100000 && tall->packed == NULL; i++) BitmapData_packIdle();
	if (tall->packed == NULL) { printf("the tall picture was never packed\n"); return 1; }
	BitmapData_fillRect(canvas, Rectangle_new(0, 0, 800, 600), 0xFFFFFFFFu);
	BitmapData_pixelsNow(canvas);
	as3_gc_failOver = 200000;
	BitmapData_copyPixels(canvas, tall, Rectangle_new(0, 0, 165, 650), Point_new(20, -30), true);
	as3_gc_failOver = 0;
	for (int y = 0; y < 600; y++) {
		for (int x = 0; x < 165; x++) {
			const uint32_t c = BitmapData_getPixel32(tall, x, y + 30), want = c == 0 ? 0xFFFFFFFFu : c;
			if (BitmapData_getPixel32(canvas, x + 20, y) != want) { printf("the tall picture is wrong at %d,%d\n", x, y); return 1; }
		}
	}
	printf("ok\n");
	return 0;
}

/* @pack_squares: a picture packed with a palette for each square of 32x32 (flash.h PACKED_SQUARES): read pixel by pixel,
   whole, by a part and through a clone, and a small copy into the clone, which stays packed. Big Pixel Racing's
   track: 25.5 MB at 4 bytes a pixel, out of memory at the first frame of a console with 64 MB (2026-12-22) */
#define SQ_W 200
#define SQ_H 150
static uint32_t square_colour(int x, int y)
{
	return 0xFF000000u | (uint32_t)((y / 32) * 7 + x / 32 + 1) << 16 | (uint32_t)((x % 32) / 2) << 8 | (uint32_t)((y % 32) / 4);
}
static int check_pack_squares(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_lazyPixels = true; /* as in a translated game: a clone is a view */
	enum { ACROSS = 7, DOWN = 5, EACH = 16 * 8 };
	BitmapData *track = BitmapData_new(SQ_W, SQ_H, false, 0);
	uint32_t *block = as3_alloc_atomic((3 + ACROSS * DOWN * (1 + EACH)) * sizeof(uint32_t) + SQ_W * SQ_H);
	block[0] = PACKED_SQUARES | (ACROSS * DOWN * EACH), block[1] = SQ_W, block[2] = SQ_H;
	uint32_t *pal = block + 3 + ACROSS * DOWN;
	for (int s = 0; s < ACROSS * DOWN; s++) {
		block[3 + s] = (uint32_t)(s * EACH);
		for (int i = 0; i < EACH; i++) pal[s * EACH + i] = square_colour(s % ACROSS * 32 + i % 16 * 2, s / ACROSS * 32 + i / 16 * 4);
	}
	uint8_t *ix = (uint8_t *)(pal + ACROSS * DOWN * EACH);
	for (int y = 0; y < SQ_H; y++)
		for (int x = 0; x < SQ_W; x++) ix[y * SQ_W + x] = (uint8_t)(y % 32 / 4 * 16 + x % 32 / 2);
	as3_store_ptr(&track->packed, block);
	if (Packed_bytes(block, SQ_W, SQ_H) != (size_t)(ix - (uint8_t *)block) + SQ_W * SQ_H) { printf("wrong size\n"); return 1; }
	BitmapData *copy = BitmapData_clone(track), *line = BitmapData_new(20, 10, true, 0xFF123456u);
	BitmapData_setPixel32(line, 3, 3, 0);
	BitmapData_copyPixels(copy, line, Rectangle_new(0, 0, 20, 10), Point_new(55.4, 28), true);
	BitmapData_copyPixels(copy, line, Rectangle_new(0, 0, 20, 10), Point_new(190, 145), false); /* past two edges */
	BitmapData_copyPixels(copy, line, Rectangle_new(0, 0, 20, 10), Point_new(900, 0), false); /* outside */
	if (copy->pixels != NULL || copy->packed == NULL) { printf("the clone was unpacked for a small copy\n"); return 1; }
	if (Packed_bytes(copy->packed, SQ_W, SQ_H) > SQ_W * SQ_H / 2) { printf("the clone holds the whole picture again\n"); return 1; }
	as3_gc_collect(); /* the old block is held by the new one alone from here on, in the clone */
	const uint32_t *whole = BitmapData_pixelsNow(BitmapData_clone(copy));
	for (int i = 0; i < SQ_W * SQ_H; i++)
		if (whole[i] != BitmapData_getPixel32(copy, i % SQ_W, i / SQ_W)) { printf("the changed clone unpacked wrong at %d\n", i); return 1; }
	BitmapData *part = BitmapData_new(40, 40, true, 0);
	BitmapData_copyPixels(part, track, Rectangle_new(170, 20, 40, 40), Point_new(0, 0), false);
	for (int y = 0; y < SQ_H; y++) {
		for (int x = 0; x < SQ_W; x++) {
			uint32_t want = square_colour(x, y), changed = want;
			if (x >= 55 && x < 75 && y >= 28 && y < 38 && !(x == 58 && y == 31)) { changed = 0xFF123456u; }
			if (x >= 190 && y >= 145) { changed = x == 193 && y == 148 ? BitmapData_getPixel32(copy, x, y) : 0xFF123456u; }
			if (BitmapData_getPixel32(track, x, y) != want || BitmapData_getPixel32(copy, x, y) != changed) {
				printf("%d,%d: %08x %08x, not %08x %08x\n", x, y, (unsigned)BitmapData_getPixel32(track, x, y),
					(unsigned)BitmapData_getPixel32(copy, x, y), (unsigned)want, (unsigned)changed);
				return 1;
			}
			if (x >= 170 && y >= 20 && y < 60 && BitmapData_getPixel32(part, x - 170, y - 20) != want) { printf("the part is wrong\n"); return 1; }
		}
	}
	if (track->pixels != NULL) { printf("the picture was unpacked\n"); return 1; }
	const uint32_t *px = BitmapData_pixelsNow(track);
	for (int i = 0; i < SQ_W * SQ_H; i++)
		if (px[i] != square_colour(i % SQ_W, i / SQ_W)) { printf("unpacked wrong at %d\n", i); return 1; }
	printf("ok\n");
	return 0;
}

/* @pack_age: flash.c packIdle: a new bitmap's idle frames */
static int check_pack_age(int argc, char **argv)
{
	(void)argc, (void)argv;
	for (int i = 0; i < 1900; i++) { BitmapData *b = BitmapData_new(64, 64, true, 0xFF00FF00u); BitmapData_pixelsNow(b); }
	for (int i = 0; i < 7; i++) BitmapData_packIdle(); /* in the middle of a round of 30 frames */
	BitmapData *fresh = BitmapData_new(64, 64, true, 0xFF0000FFu);
	BitmapData_pixelsNow(fresh);
	int frames = 0;
	while (frames < 400 && fresh->packed == NULL) { BitmapData_packIdle(); frames++; }
	printf("packed after %d frames\n", frames);
	if (fresh->packed == NULL || frames < 30) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @pack_used: flash.c packIdle: a bitmap whose pixels are read again and again is not idle, though nobody writes it; one
   needed again soon after it was packed waits longer the next time, however long the wait is by then */
static int check_pack_used(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *sheet = BitmapData_new(64, 64, true, 0xFF00FF00u);
	BitmapData_setPixel32(sheet, 1, 1, 0xFF0000FFu);
	for (int i = 0; i < 2000; i++) {
		if (i % 8 == 0 && BitmapData_getPixel32(sheet, 1, 1) != 0xFF0000FFu) { printf("a wrong pixel\n"); return 1; }
		BitmapData_packIdle();
		if (sheet->packed != NULL) { printf("read every 8 frames, packed at frame %d\n", i); return 1; }
	}
	int waits[8];
	for (int k = 0; k < 8; k++) {
		waits[k] = 0;
		while (waits[k] < 9000 && sheet->packed == NULL) { BitmapData_packIdle(); waits[k]++; }
		if (sheet->packed == NULL) { printf("never packed\n"); return 1; }
		BitmapData_packIdle();
		if (BitmapData_pixelsNow(sheet)[64 + 1] != 0xFF0000FFu) { printf("a wrong pixel after packing\n"); return 1; }
	}
	printf("packed after %d %d %d %d %d %d %d %d frames\n", waits[0], waits[1], waits[2], waits[3], waits[4], waits[5], waits[6], waits[7]);
	if (waits[4] < 16 * 30 || waits[7] < 64 * 30) { return 1; }
	printf("ok\n");
	return 0;
}

/* @embed_damaged: flash.c embedded .argb with a damaged size (code scan KS-61) */
static int check_embed_damaged(int argc, char **argv)
{
	(void)argc, (void)argv;
	char path[600];
	own_files();
	snprintf(path, sizeof path, "%s/ks61_damaged.argb", Embed_root);
	FILE *f = fopen(path, "wb");
	if (f == NULL) { printf("cannot write %s\n", path); return 1; }
	uint32_t header[2] = {2u, 0x80000002u}; /* width 2, height with bit 31: width * height wraps in 32 bits */
	uint32_t px[4] = {0xFFFF0000u, 0xFFFF0000u, 0xFFFF0000u, 0xFFFF0000u};
	fwrite(header, sizeof header, 1, f);
	fwrite(px, sizeof px, 1, f);
	fclose(f);
	BitmapData *bd = Embed_bitmapData("ks61_damaged");
	int w = bd != NULL ? (int)bd->width : -1, h = bd != NULL ? (int)bd->height : -1;
	remove(path);
	printf("damaged image: %s (%d x %d)\n", bd == NULL ? "none" : "made", w, h);
	if (bd != NULL && (w <= 0 || h <= 0 || h > 16384)) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

#include "flash/readahead.h"
/* @embed_ahead: flash.h Embed_ahead / Embed_readAhead: the pictures told are read one a call, then the list is done;
   a picture read ahead is made without reading its file again (Microputt's score card read 17 in one frame, 2026-12-18) */
static int check_embed_ahead(int argc, char **argv)
{
	(void)argc, (void)argv;
	const char *names[2] = {"ahead_a", "ahead_b"};
	char path[600];
	for (int i = 0; i < 2; i++) {
		snprintf(path, sizeof path, "%s/%s.argb", Embed_root, names[i]);
		FILE *f = fopen(path, "wb");
		if (f == NULL) { printf("cannot write %s\n", path); return 1; }
		uint32_t header[2] = {2u, 2u};
		uint32_t px[4] = {0xFF102030u + (uint32_t)i, 0xFF405060u, 0xFF708090u, 0x80A0B0C0u};
		fwrite(header, sizeof header, 1, f);
		fwrite(px, sizeof px, 1, f);
		fclose(f);
		Embed_ahead(names[i]);
	}
	bool first = Embed_readAhead(), second = Embed_readAhead(), third = Embed_readAhead();
	uint32_t reads = Flash_fileReads;
	BitmapData *a = Embed_bitmapData("ahead_a"), *b = Embed_bitmapData("ahead_b");
	uint32_t after = Flash_fileReads;
	for (int i = 0; i < 2; i++) {
		snprintf(path, sizeof path, "%s/%s.argb", Embed_root, names[i]);
		remove(path);
	}
	bool pixels = BitmapData_getPixel32(a, 0, 0) == 0xFF102030u && BitmapData_getPixel32(b, 0, 0) == 0xFF102031u &&
		BitmapData_getPixel32(b, 1, 1) == 0x80A0B0C0u;
	printf("read ahead %d %d %d, files read to make them %u, pixels %d\n", first, second, third, (unsigned)(after - reads), pixels);
	if (!first || !second || third || after != reads || !pixels) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @embed_soon: flash.h Embed_soon. The pictures asked for are read one a call, the likely ones last (one asked for again as
   coming now goes before them), then made without reading a file; and Embed_unpackFile leaves the same picture */
static bool soon_file(const char *name, const void *bytes, size_t n)
{
	char path[600];
	own_files();
	snprintf(path, sizeof path, "%s/%s.argb", Embed_root, name);
	if (bytes == NULL) {
		return remove(path) == 0;
	}
	FILE *f = fopen(path, "wb");
	bool ok = f != NULL && fwrite(bytes, n, 1, f) == 1;
	if (f != NULL) {
		fclose(f);
	}
	return ok;
}
/* @soon_reader: every picture that was told is told to the reader at once, and one whose file takes long keeps none of the others waiting. The list told the first six
   names and waited for the first of them (2027-01-01) */
#define PRETEND 64
static struct { char path[200]; void *token; uint32_t *data; bool left, failed; } pretend[PRETEND];
static int pretendCount;
static int pretend_find(const char *path)
{
	for (int i = 0; i < pretendCount; i++) {
		if (strcmp(pretend[i].path, path) == 0) {
			return i;
		}
	}
	return -1;
}
static void pretend_want(const char *path, int prio, void *token)
{
	(void)prio;
	if (pretend_find(path) < 0 && pretendCount < PRETEND) {
		snprintf(pretend[pretendCount].path, sizeof pretend[0].path, "%s", path);
		pretend[pretendCount].data = NULL, pretend[pretendCount].left = pretend[pretendCount].failed = false;
		pretend[pretendCount++].token = token;
	}
}
static int pretend_state(const char *path)
{
	const int i = pretend_find(path);
	return i < 0 ? 0 : pretend[i].failed ? 4 : pretend[i].data != NULL ? 3 : 1;
}
static int pretend_next(int from, void **token)
{
	for (int i = from + 1; i < pretendCount; i++) {
		if (pretend[i].data != NULL && !pretend[i].left) {
			*token = pretend[i].token;
			return i;
		}
	}
	return -1;
}
static void pretend_leave(int i)
{
	pretend[i].left = true;
}
static bool pretend_offer(const char *path, const char *name)
{
	const int i = pretend_find(path);
	if (i < 0 || pretend[i].data == NULL || !Embed_accept(name, pretend[i].data, 12)) {
		return false;
	}
	pretend[i].data = NULL;
	return true;
}
static bool pretend_peek(const char *path, void *to, size_t n)
{
	const int i = pretend_find(path);
	if (i < 0 || pretend[i].data == NULL) {
		return false;
	}
	memcpy(to, pretend[i].data, n);
	return true;
}

static int check_soon_reader(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const AheadInstead reader = {pretend_want, pretend_state, pretend_next, pretend_leave, pretend_offer, pretend_peek};
	BitmapData_packing = true;
	enum { N = 40, PACKED = 7 };
	char name[40];
	int bad = 0;
	pretendCount = 0;
	aheadInstead = &reader;
	for (int i = 0; i < N; i++) {
		snprintf(name, sizeof name, "told_%d", i);
		Embed_soon(name, false);
	}
	Embed_readAhead();
	if (pretendCount != N) {
		printf("the reader was told %d of %d\n", pretendCount, N);
		bad++;
	}
	for (int i = 1; i < pretendCount; i++) { /* all but the first are there; one found no room to be unpacked */
		uint32_t *data = malloc(12);
		data[0] = i == PACKED ? 1 | 0x10000000u : 1, data[1] = 1, data[2] = 0xFF000000u + (uint32_t)i;
		pretend[i].data = data;
	}
	for (int i = 0; i < 4; i++) {
		Gpu_frameNo++;
		Embed_readAhead();
	}
	int there = 0;
	for (int i = 0; i < N; i++) {
		BitmapData view;
		there += Embed_pending(i, &view);
	}
	if (there != N - 2) {
		printf("%d pictures were taken, not %d\n", there, N - 2);
		bad++;
	}
	if (pretendCount == N && pretend[PACKED].data == NULL) {
		printf("the packed file was taken and lost\n");
		bad++;
	}
	/* the first one's file could not be read: it leaves the list, and no file is opened for it here. Asked for again it is told again, so it was off the list */
	pretend[0].failed = true;
	const uint32_t reads = Flash_fileReads;
	Gpu_frameNo += 20;
	Embed_readAhead();
	pretend[0].path[0] = 0;
	const int before = pretendCount;
	Embed_soon("told_0", false);
	Embed_readAhead();
	if (Flash_fileReads != reads || pretendCount != before + 1) {
		printf("a file that the reader could not read: %u opened, told again %d times\n", (unsigned)(Flash_fileReads - reads), pretendCount - before);
		bad++;
	}
	aheadInstead = NULL;
	as3_gc_squeeze_hook();
	if (!bad) {
		printf("ok\n");
	}
	return bad;
}

/* A completed worker read has one owner, even when the cache is squeezed
   before the bitmap is shown. No file exists for these names. */
static int check_soon_offer(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	const uint32_t files[3][8] = {
		{1, 1, 0xffabcde1},
		{0x40000001, 1, 1, 0xffabcde2, 0},
		{0xc0000001, 1, 1, PACKED_SQUARES | 1, 1, 1, 0, 0xffabcde3}
	};
	const size_t lengths[3] = {12, 17, 33};
	uint32_t reads = Flash_fileReads;
	for (int i = 0; i < 3; i++) {
		char name[32];
		snprintf(name, sizeof name, "offer_%d", i);
		Embed_soon(name, false);
		uint32_t *data = calloc(9, 4);
		memcpy(data, files[i], sizeof files[i]);
		if (Embed_accept(name, data, lengths[i] - 1) || !Embed_accept(name, data, lengths[i]) ||
			Embed_accept(name, data, lengths[i])) {
			return 1;
		}
		BitmapData view;
		if (!Embed_pending(0, &view) || (i == 0 ? view.pixels : view.packed) != data + (i == 2 ? 3 : 2)) {
			return 1;
		}
		BitmapData *bd = Embed_bitmapData(name);
		if (BitmapData_getPixel32(bd, 0, 0) != 0xffabcde1u + i || Embed_pending(0, &view) || Flash_fileReads != reads) {
			return 1;
		}
	}
	Embed_soon("offer_drop", false);
	uint32_t *raw = malloc(12);
	memcpy(raw, files[0], 12);
	if (!Embed_accept("offer_drop", raw, 12)) {
		return 1;
	}
	as3_gc_squeeze_hook();
	BitmapData unused;
	if (Embed_pending(0, &unused)) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

static uint32_t scene_free_kb(void);
static int check_soon_overtaken(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	const uint32_t raw[] = {1, 1, 0xffaabbcc};
	if (!soon_file("overtaken", raw, sizeof raw)) {
		return 1;
	}
	Flash_squeezeVideos();
	as3_gc_squeeze_hook();
	as3_gc_free_kb = scene_free_kb;
	Embed_soon("overtaken", false);
	BitmapData *bd = Embed_bitmapData("overtaken");
	uint32_t reads = Flash_fileReads;
	bool repeated = Embed_readAhead();
	soon_file("overtaken", NULL, 0);
	if (BitmapData_getPixel32(bd, 0, 0) != raw[2] || repeated || Flash_fileReads != reads) {
		printf("picture read again after its draw\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

static uint32_t scene_free_kb(void)
{
	return 16384;
}

/* Memory pressure must not prevent a later scene from preparing images
   when the heap has recovered. Keep the permanent image cache off. */
static int check_soon_resume(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	const uint32_t raw[] = {1, 1, 0xFF114455u};
	if (!soon_file("scene_resume", raw, sizeof raw)) {
		return 1;
	}
	Flash_squeezeVideos();
	as3_gc_squeeze_hook();
	as3_gc_free_kb = scene_free_kb;
	Embed_soon("scene_resume", false);
	Embed_readAhead();
	uint32_t reads = Flash_fileReads;
	BitmapData *pic = Embed_bitmapData("scene_resume");
	bool loaded = Flash_fileReads == reads;
	soon_file("scene_resume", NULL, 0);
	if (!loaded || BitmapData_getPixel32(pic, 0, 0) != raw[2]) {
		printf("preload still off with 16 MB free\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* A timeline can leave enough unseen files behind to fill the whole queue.
   After the lookahead horizon the next scene must get a slot, not wait
   for each of the old files to be read on successive frames. */
static int check_soon_expiry(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	uint32_t old = Gpu_frameNo;
	const uint32_t raw[] = {1, 1, 0xFF114455u};
	if (!soon_file("scene_next", raw, sizeof raw)) {
		return 1;
	}
	for (int k = 0; k < 192; k++) {
		char name[64];
		snprintf(name, sizeof name, "offscreen_%d", k);
		Embed_soon(name, false);
	}
	Gpu_frameNo += 120;
	Embed_soon("scene_next", false);
	Embed_readAhead();
	uint32_t reads = Flash_fileReads;
	BitmapData *pic = Embed_bitmapData("scene_next");
	bool loaded = Flash_fileReads == reads;
	Gpu_frameNo = old;
	soon_file("scene_next", NULL, 0);
	if (!loaded || BitmapData_getPixel32(pic, 0, 0) != raw[2]) {
		printf("new scene had to read its image in the draw frame\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}
/* A clip can announce the same imminent page as another clip. At age 65,
   only the page confirmed two frames ago should keep its former priority.
   A speculative hint must not keep an abandoned imminent page alive. */
static int check_soon_renew(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	uint32_t saved = Gpu_frameNo;
	Gpu_frameNo = UINT32_MAX - 40;
	const char *names[] = {"confirmed_ready", "confirmed_waiting", "abandoned", "weak_only", "promoted"};
	for (int i = 0; i < 5; i++) {
		Embed_soon(names[i], i == 4);
	}
	uint32_t *ready = malloc(12);
	ready[0] = ready[1] = 1;
	ready[2] = 0xFF13579Bu;
	if (!Embed_accept(names[0], ready, 12)) {
		free(ready);
		return 1;
	}
	for (int i = 5; i < 192; i++) {
		char name[48];
		snprintf(name, sizeof name, "old_imminent_%d", i);
		Embed_soon(name, false);
	}
	Gpu_frameNo += 63;
	Embed_soon(names[0], false);
	Embed_soon(names[1], false);
	Embed_soon(names[3], true);
	Embed_soon(names[4], false);
	Gpu_frameNo += 2;
	Embed_soon("fresh_after_cut", false);
	BitmapData view;
	bool kept = Embed_pending(0, &view) && view.pixels == ready + 2 && view.pixels[0] == 0xFF13579Bu;
	unsigned accepted = 0;
	for (int i = 0; i < 5; i++) {
		uint32_t *data = malloc(12);
		data[0] = data[1] = 1;
		data[2] = 0xFF000010u + i;
		if (Embed_accept(names[i], data, 12)) {
			accepted |= 1u << i;
		} else {
			free(data);
		}
	}
	bool ordered = Embed_pending(1, &view) && view.pixels[0] == 0xFF000011u &&
		Embed_pending(2, &view) && view.pixels[0] == 0xFF000014u;
	Gpu_frameNo = saved;
	as3_gc_squeeze_hook();
	if (!kept || !ordered || accepted != ((1u << 1) | (1u << 4))) {
		printf("imminent renewal: kept %d ordered %d accepted %u expected 18\n", kept, ordered, accepted);
		return 1;
	}
	puts("ok");
	return 0;
}

/* A placed shape can stay clipped or offstage past the lookahead.
   Refresh only an existing imminent entry at placement, even when
   there is no worker or the file has already been delivered. */
static int check_soon_placed(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	uint32_t saved = Gpu_frameNo;
	Gpu_frameNo = UINT32_MAX - 54;
	for (int i = 0; i < 192; i++) {
		char name[32];
		snprintf(name, sizeof name, "placement_%d", i);
		Embed_soon(name, i == 191);
	}
	uint32_t *data = malloc(12);
	data[0] = data[1] = 1;
	data[2] = 0xffdead12u;
	if (!Embed_accept("placement_0", data, 12)) {
		free(data);
		return 1;
	}
	Gpu_frameNo += 50;
	Embed_now("placement_0");
	Embed_now("placement_1");
	Embed_now("placement_191");
	Embed_now("not_queued");
	Gpu_frameNo += 16;
	Embed_soon("new_scene", false);
	Gpu_frameNo += 11;
	BitmapData view;
	bool kept = Embed_pending(0, &view) && view.pixels == data + 2 && view.pixels[0] == 0xffdead12u;
	uint32_t reads = Flash_fileReads;
	unsigned accepted = 0;
	const char *names[] = {"placement_1", "placement_2", "placement_191", "not_queued"};
	for (int i = 0; i < 4; i++) {
		uint32_t *block = malloc(12);
		block[0] = block[1] = 1;
		block[2] = 0xff123456u;
		if (Embed_accept(names[i], block, 12)) {
			accepted |= 1u << i;
		} else {
			free(block);
		}
	}
	bool hit = kept && BitmapData_getPixel32(Embed_bitmapData("placement_0"), 0, 0) == 0xffdead12u &&
		reads == Flash_fileReads;
	Gpu_frameNo = saved;
	as3_gc_squeeze_hook();
	if (!hit || accepted != 1) {
		printf("placed hit %d accepted %u expected 1\n", hit, accepted);
		return 1;
	}
	puts("ok");
	return 0;
}

/* A renewal may leave the oldest page behind the queue head. Idle expiry
   must still find that page, including after a wrap of the frame counter. */
static int check_soon_renew_idle(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	as3_gc_free_kb = scene_free_kb;
	uint32_t saved = Gpu_frameNo;
	Gpu_frameNo = UINT32_MAX - 120;
	for (int i = 0; i < 2; i++) {
		const char *name = i ? "idle_old" : "idle_live";
		Embed_soon(name, false);
		uint32_t *data = malloc(12);
		data[0] = data[1] = 1;
		data[2] = 0xFF223344u + i;
		if (!Embed_accept(name, data, 12)) {
			free(data);
			return 1;
		}
	}
	Gpu_frameNo += 3599;
	Embed_soon("idle_live", false);
	Gpu_frameNo++;
	Embed_readAhead();
	BitmapData view;
	bool boundary = Embed_pending(1, &view) && view.pixels[0] == 0xFF223345u;
	Gpu_frameNo++;
	Embed_readAhead();
	bool live = Embed_pending(0, &view) && view.pixels[0] == 0xFF223344u;
	bool stale = Embed_pending(1, &view);
	Gpu_frameNo = saved;
	as3_gc_squeeze_hook();
	if (!boundary || !live || stale) {
		printf("idle expiry: boundary %d live %d stale %d\n", boundary, live, stale);
		return 1;
	}
	puts("ok");
	return 0;
}

/* An abandoned queue of speculative pages must not suppress every later
   prediction. Do not consume a current request or its ready pixels. */
static int check_soon_rollover(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	const uint32_t raw[] = {1, 1, 0xff5a4884u};
	if (!soon_file("still_ready", raw, sizeof raw) || !soon_file("later_page", raw, sizeof raw) ||
		!soon_file("renewed_guess", raw, sizeof raw) || !soon_file("age64", raw, sizeof raw)) {
		return 1;
	}
	uint32_t saved = Gpu_frameNo;
	Gpu_frameNo = UINT32_MAX - 50;
	Embed_soon("still_ready", true);
	Embed_readAhead();
	Embed_soon("renewed_guess", true);
	for (int i = 2; i < 191; i++) {
		char name[48];
		snprintf(name, sizeof name, "abandoned_page_%d", i);
		Embed_soon(name, true);
	}
	Gpu_frameNo++;
	Embed_soon("age64", true);
	Gpu_frameNo += 64;
	Embed_soon("renewed_guess", true);
	Embed_soon("later_page", true);
	Embed_readAhead();
	Embed_readAhead();
	Embed_readAhead();
	uint32_t reads = Flash_fileReads;
	BitmapData *a = Embed_bitmapData("still_ready");
	BitmapData *b = Embed_bitmapData("later_page");
	BitmapData *c = Embed_bitmapData("renewed_guess");
	BitmapData *d = Embed_bitmapData("age64");
	int failed = reads != Flash_fileReads || BitmapData_getPixel32(c, 0, 0) != raw[2] ||
		BitmapData_getPixel32(d, 0, 0) != raw[2] || BitmapData_getPixel32(a, 0, 0) != raw[2] ||
		BitmapData_getPixel32(b, 0, 0) != raw[2];
	Gpu_frameNo = saved;
	soon_file("still_ready", NULL, 0);
	soon_file("later_page", NULL, 0);
	soon_file("renewed_guess", NULL, 0);
	soon_file("age64", NULL, 0);
	if (failed) {
		printf("stale speculation displaced a ready page or blocked new work\n");
		return 1;
	}
	puts("ok");
	return 0;
}

/* A byte limit below this picture makes a permanent copy impossible.
   Reading just the header a second time loses the worker's ready file. */
static int check_embed_direct(int argc, char **argv)
{
	(void)argc, (void)argv;
	const uint32_t raw[] = {2, 1, 0xFF224466u, 0xFF987654u};
	if (!soon_file("scene_direct", raw, sizeof raw)) {
		return 1;
	}
	size_t keep = Embed_cacheBytes;
	Embed_cacheBytes = 4;
	BitmapData_packing = true;
	uint32_t start = Flash_fileReads;
	BitmapData *first = Embed_bitmapData("scene_direct");
	uint32_t initial = Flash_fileReads - start;
	uint32_t reads = Flash_fileReads;
	BitmapData *again = Embed_bitmapData("scene_direct");
	uint32_t extra = Flash_fileReads - reads;
	Embed_cacheBytes = keep;
	soon_file("scene_direct", NULL, 0);
	if (initial != 1 || extra != 1 || BitmapData_getPixel32(first, 0, 0) != raw[2] || BitmapData_getPixel32(again, 1, 0) != raw[3]) {
		printf("uncacheable image took %u then %u reads\n", (unsigned)initial, (unsigned)extra);
		return 1;
	}
	printf("ok\n");
	return 0;
}

static void *no_unpack_room(size_t bytes)
{
	(void)bytes;
	return NULL;
}

static int check_embed_soon(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = true;
	/* 2 x 2: a palette picture (two colours), and one of pixels; both deflated (a stored block) */
	const uint8_t index[4] = {0, 1, 1, 0};
	uint8_t pal[64], raw[64];
	uint32_t head[7] = {2u | 0x40000000u | 0x10000000u, 2, 2, 0xFF112233u, 0xFF445566u, 9, 4};
	memcpy(pal, head, sizeof head);
	const uint8_t stored4[5] = {1, 4, 0, 0xFB, 0xFF}, stored16[5] = {1, 16, 0, 0xEF, 0xFF};
	memcpy(pal + 28, stored4, 5), memcpy(pal + 33, index, 4);
	uint32_t head2[4] = {2u | 0x10000000u, 2, 21, 16}, px[4] = {0xFF010203u, 0xFF040506u, 0x80070809u, 0xFF0A0B0Cu};
	memcpy(raw, head2, sizeof head2), memcpy(raw + 16, stored16, 5), memcpy(raw + 21, px, 16);
	const char *names[5] = {"soon_a", "soon_b", "soon_c", "soon_d", "soon_e"};
	int bad = 0;
	for (int i = 0; i < 4; i++) {
		bad += !soon_file(names[i], i % 2 ? raw : pal, 37);
	}
	uint8_t *copy = malloc(37);
	memcpy(copy, pal, 37);
	size_t size = 37;
	void *work = malloc(as3_inflate_work());
	EmbedUnpack info;
	uint8_t *refused = Embed_unpackWith(copy, &size, work, no_unpack_room, &info);
	bad += refused != copy || size != 37 || memcmp(copy, pal, size) ||
		info.reason != UNPACK_NO_ROOM || info.wanted != 24;
	copy = Embed_unpackWith(copy, &size, work, malloc, &info);
	bad += info.reason != UNPACK_DONE || info.wanted != 24;
	bad += Embed_unpackWith(copy, &size, work, malloc, &info) != copy || info.reason != UNPACK_PLAIN;
	bad += size != 24 || !soon_file(names[4], copy, size); /* (e: a as the worker thread leaves it) */
	free(copy);
	copy = malloc(30);
	memcpy(copy, pal, 30);
	size = 30;
	uint8_t *same = Embed_unpackWith(copy, &size, work, malloc, &info);
	bad += info.reason != UNPACK_INVALID; /* cut short: as it was */
	bad += same != copy || size != 30;
	free(same), free(work);
	printf("files: %d wrong\n", bad);
	Embed_soon("soon_a", true), Embed_soon("soon_b", true), Embed_soon("soon_c", false), Embed_soon("soon_e", false), Embed_soon("soon_b", false), Embed_soon("soon_none", false);
	/* c, e, b, none, a: after three reads, all but a are made without a file */
	int reads = 0;
	for (int i = 0; i < 3; i++) {
		reads += Embed_readAhead();
	}
	uint32_t before = Flash_fileReads;
	BitmapData *c = Embed_bitmapData("soon_c"), *e = Embed_bitmapData("soon_e"), *b = Embed_bitmapData("soon_b");
	uint32_t made = Flash_fileReads - before;
	Embed_readAhead(), Embed_readAhead();
	before = Flash_fileReads;
	BitmapData *a = Embed_bitmapData("soon_a"), *d = Embed_bitmapData("soon_d");
	uint32_t later = Flash_fileReads - before;
	for (int i = 0; i < 5; i++) {
		soon_file(names[i], NULL, 0);
	}
	bool right = true;
	for (int i = 0; i < 4; i++) {
		uint32_t colour = index[i] ? 0xFF445566u : 0xFF112233u;
		right = right && BitmapData_getPixel32(a, i % 2, i / 2) == colour && BitmapData_getPixel32(c, i % 2, i / 2) == colour && BitmapData_getPixel32(e, i % 2, i / 2) == colour &&
			BitmapData_getPixel32(b, i % 2, i / 2) == px[i] && BitmapData_getPixel32(d, i % 2, i / 2) == px[i];
	}
	/* Embed_rest: only one with a texture gives its pixels back, and they are read again for who asks */
	for (int i = 0; i < 2; i++) {
		soon_file(names[i], i % 2 ? raw : pal, 37);
	}
	BitmapData *rest[2] = {Embed_bitmapData("soon_a"), Embed_bitmapData("soon_b")};
	for (int k = 0; k < 2; k++) {
		BitmapData *bd = rest[k];
		uint32_t gen = bd->gen;
		bool none = !Embed_rest(bd) && !bd->away;
		void *texture = &rest;
		bd->gpu = texture; /* (as if the platform had made one) */
		bool gone = Embed_rest(bd) && Embed_rest(bd) && bd->away && bd->pixels == NULL && bd->packed == NULL && !BITMAP_ONE_COLOUR(bd);
		uint32_t got = BitmapData_getPixel32(bd, 1, 0);
		bool back = !bd->away && got == (k == 0 ? 0xFF445566u : px[1]) && bd->gen == gen && bd->embedGen == gen && (bd->packed != NULL) == (k == 0);
		back = back && Embed_rest(bd) && BitmapData_pixelsNow(bd)[2] == (k == 0 ? 0xFF445566u : BitmapData_getPixel32(b, 0, 1));
		bd->gpu = NULL;
		if (!none || !gone || !back) {
			printf("rest %d: %d %d %d\n", k, none, gone, back);
			bad++;
		}
	}
	for (int i = 0; i < 2; i++) {
		soon_file(names[i], NULL, 0);
	}
	/* Releasing the bitmap copy does not invalidate a cached file.
	   Repeated restores must not seek, inflate or change its generation. */
	for (int k = 0; k < 2; k++) {
		const char *name = k ? "rest_raw" : "rest_packed";
		if (!soon_file(name, k ? raw : pal, 37)) {
			return 1;
		}
		BitmapData *pic = Embed_bitmapData(name);
		uint32_t generation = pic->gen, files = Flash_fileReads;
		pic->gpu = &rest;
		for (int i = 0; i < 2; i++) {
			bad += !Embed_rest(pic);
			bad += BitmapData_getPixel32(pic, 1, 0) != (k ? px[1] : 0xff445566u);
			bad += pic->gen != generation || pic->embedGen != generation || pic->away;
		}
		pic->gpu = NULL;
		soon_file(name, NULL, 0);
		if (Flash_fileReads != files) {
			printf("cached %s restored with %u reads\n", name, (unsigned)(Flash_fileReads - files));
			bad++;
		}
	}
	printf("read %d ahead; files read to make those %u, a and d %u; pixels %d\n", reads, (unsigned)made, (unsigned)later, right);
	if (bad || reads != 3 || made != 0 || later != 2 || !right) { /* (d: its header, then its pixels) */
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @view_tint: flash.c getPixel32 of a view with a pending tint (code scan KS-62) */
static int check_view_tint(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true; /* views need the collector (copy_as_view) */
	BitmapData_lazyPixels = true;
	BitmapData *sheet = BitmapData_new(4, 2, true, 0xFFFFFFFFu);
	BitmapData_setPixel32(sheet, 3, 1, 0xFF123456u);
	BitmapData *view = BitmapData_new(2, 2, true, 0);
	BitmapData_copyPixels(view, sheet, Rectangle_new(0, 0, 2, 2), Point_new(0, 0), false);
	bool isView = view->pixels == NULL && view->viewPixels != NULL;
	BitmapData *screen = BitmapData_new(4, 4, true, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	ColorTransform half = ColorTransform_new(0.5, 0.5, 0.5, 1, 0, 0, 0, 0);
	BitmapData_colorTransform(view, Rectangle_new(0, 0, 2, 2), &half);
	bool pending = view->ctPending;
	uint32_t got = BitmapData_getPixel32(view, 0, 0);
	Gpu_recording = false;
	printf("view %d, pending %d; read %08x (about ff7f7f7f wanted)\n", (int)isView, (int)pending, (unsigned)got);
	if (!isView || !pending) { printf("the scene was not made: the test proves nothing\n"); return 1; }
	unsigned r = (got >> 16) & 255;
	if (r < 0x7E || r > 0x81) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @rows_uniform: flash.h BitmapData_rowsUniform, flash/raster.c gradient_rows */
static int check_rows_uniform(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	const int W = 40, H = 24;
	unsigned seed = 12345, known = 0, wrong = 0, differ = 0;
	for (int opaque = 0; opaque < 2; opaque++) {
		BitmapData *a[2], *b[2];
		for (int k = 0; k < 2; k++) {
			a[k] = BitmapData_new(W, H, !opaque, 0x80203040u); b[k] = BitmapData_new(W, H, !opaque, 0x80203040u);
			BitmapData_pixelsNow(a[k]); BitmapData_pixelsNow(b[k]);
		}
		for (int step = 0; step < 4000; step++) {
			seed = seed * 1103515245u + 12345u;
			unsigned r = seed >> 8; int k = r & 1, op = (r >> 1) % 8, y = (r >> 5) % H, h = 1 + (r >> 11) % H;
			uint32_t c = (r & 0x10000) ? 0xFF000000u | r : r * 2654435761u;
			bool side = op >= 5 && ((r >> 17) & 3) != 0; /* the writes that end it: less often */
			for (int who = 0; who < 2; who++) {
				BitmapData **v = who ? b : a;
				if (who) { b[0]->rowsGen = b[1]->rowsGen = 0, b[0]->solid = b[1]->solid = false; }
				if (op == 0) { BitmapData_fillRect(v[k], Rectangle_new(0, 0, W, H), c); }
				else if (op == 1 || (side && op == 5)) { BitmapData_fillRect(v[k], Rectangle_new(-3, y, W + 9, h), c); }
				else if (op == 2 || op == 3 || (side && op == 6)) { gradient_into(v[k], W, op == 3 ? H : h); }
				else if (op == 4 || side) { BitmapData_copyPixels(v[k], v[1 - k], Rectangle_new(0, 0, W, H), Point_new(0, 0), false); }
				else if (op == 5) { BitmapData_setPixel32(v[k], (int)(r >> 3) % W, y, c); }
				else if (op == 6) { gradient_into(v[k], W - 1 - (int)((r >> 3) % 9), h); }
				else { BitmapData_fillRect(v[k], Rectangle_new(1 + (r >> 3) % 9, y, 20, h), c); }
			}
			const uint32_t *p = BitmapData_pixelsNow(a[k]), *q = BitmapData_pixelsNow(b[k]);
			differ += memcmp(p, q, sizeof(uint32_t) * W * H) != 0;
			if (BitmapData_rowsUniform(a[k])) {
				known++;
				for (int yy = 0; yy < H; yy++) for (int x = 1; x < W; x++) if (p[yy * W + x] != p[yy * W]) { wrong++; yy = H; break; }
			}
		}
	}
	printf("rows known to be one colour %u times of 8000, wrongly %u; pixels differ from the long way %u times\n", known, wrong, differ);
	if (known < 2000 || wrong || differ) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @fine_colours: squares of 1 .. 256 colours, packed as BitmapData_packUrgent does and read back: the same pixels, in the same number
   of bytes (192 colours and more are kept as pixels) */
static uint32_t fine_colour(int x, int y)
{
	const int k = (y / 16) * 32 + x / 16, n = (y % 16) * 16 + x % 16;
	return k < 256 ? 0xFF000000u | (uint32_t)(n % (k + 1)) * 0x010307u : 0xFF445566u;
}
static int check_fine_colours(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = BitmapData_packing = true;
	static BitmapData *bd;
	as3_gc_add_root(&bd, sizeof bd);
	bd = BitmapData_new(512, 512, true, 0);
	uint32_t *px = BitmapData_pixelsNow(bd);
	for (int i = 0; i < 512 * 512; i++) {
		px[i] = fine_colour(i % 512, i / 512);
	}
	px = NULL;
	scrub_stack();
	(void)BitmapData_packUrgent();
	if (bd->packed == NULL) {
		printf("not packed\n");
		return 1;
	}
	const unsigned bytes = (unsigned)Packed_bytes(bd->packed, 512, 512);
	int differ = 0;
	for (int i = 0; i < 512 * 512; i++) {
		differ += BitmapData_getPixel32(bd, i % 512, i / 512) != fine_colour(i % 512, i / 512);
	}
	printf("%u bytes, %d pixels are others\n", bytes, differ);
	size_t want = 4 * 4 + 32 * (4 * (1 + 32) + sizeof(uint32_t *));
	for (int k = 0; k < 256; k++) {
		want += 4 * (k == 0 ? 2 : k + 1 >= 192 ? 257 : 1 + k + 1 + (k + 1 <= 16 ? 32 : 64));
	}
	want += 4 * 2 * 24; /* (one square of the plain colour a row of squares) */
	if (differ != 0 || bytes != want) {
		printf("%u bytes wanted\n", (unsigned)want);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @noise_again: a large noise asked for once more with the same numbers shares the pixels of the first (Happy Wheels' menu makes its
   two smokes so, 1.7 s each: Azahar, 2026-12-24); not with another number, nor after the first was painted on; a write into one is
   not seen in the other */
static int check_noise_again(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = BitmapData_lazyPixels = true;
	enum { W = 300, H = 260 };
	Point at[1] = {Point_new(3, 4)};
	BitmapData *b[6];
	for (int k = 0; k < 6; k++) {
		b[k] = BitmapData_new(W, H, true, 0xFFFFFFFFu);
		if (k == 3) {
			BitmapData_setPixel32(b[2], 5, 5, 0x12345678u);
		}
		BitmapData_perlinNoise(b[k], W, H, 3, k == 2 || k == 3 ? 9 : 4, true, true, 8, true, at, k == 5 ? 0 : 1);
	}
	const bool shared[6] = {false, b[1]->viewPixels != NULL, b[2]->viewPixels != NULL, b[3]->viewPixels != NULL, b[4]->viewPixels != NULL, b[5]->viewPixels != NULL};
	if (!shared[1] || shared[2] || shared[3] || shared[4] || shared[5]) {
		printf("shared: %d %d %d %d %d (1 0 0 0 0 wanted)\n", shared[1], shared[2], shared[3], shared[4], shared[5]);
		return 1;
	}
	const uint32_t was = BitmapData_getPixel32(b[0], 7, 7);
	BitmapData_setPixel32(b[1], 7, 7, ~was | 0xFF000000u);
	int differ = 0;
	for (int i = 0; i < W * H; i++) {
		differ += BitmapData_getPixel32(b[0], i % W, i / W) != BitmapData_getPixel32(b[4], i % W, i / W);
		differ += i != 7 * W + 7 && BitmapData_getPixel32(b[1], i % W, i / W) != BitmapData_getPixel32(b[4], i % W, i / W);
	}
	if (differ != 0 || BitmapData_getPixel32(b[0], 7, 7) != was) {
		printf("%d pixels are others\n", differ);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @noise_same: flash/filters.c BitmapData_perlinNoise */
static int check_noise_same(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t sum = 2166136261u;
	for (int k = 0; k < 24; k++) {
		BitmapData *bd = BitmapData_new(37 + k, 21 + k % 5, k % 3 != 0, 0);
		Point at[3] = {Point_new(k * 13.7 - 60, 4.2 * k), Point_new(-k * 3.0, 0.2), Point_new(7, -9.9 * k)};
		BitmapData_perlinNoise(bd, k % 7 == 6 ? 0 : 32 - k, 4 + k * 0.3, 1 + k % 5, 12312 - 700 * k, false, (k & 1) != 0, 1 + k % 15, (k & 2) != 0, at, k % 4);
		const uint32_t *p = BitmapData_pixelsNow(bd);
		for (int i = 0; i < bd->width * bd->height; i++) sum = (sum ^ p[i]) * 16777619u;
	}
	printf("sum of the pixels %08x\n", (unsigned)sum);
	if (sum != 0x39066dbcu) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @smooth_same: a smoothed drawing of areas of one colour, of none, and of edges, at many scales and places, cut and not: the pixels as they
   were when each was looked at by itself; and how many were. The level's start of Happy Wheels draws 17 million at 1.04 (2026-12-24) */
static int check_smooth_same(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t sum = 2166136261u;
	static const Number scales[] = {1, 1.04, 2.08, 0.5, 0.97, 3.3, 1.0001, 0.31};
	BitmapData *s[2];
	for (int k = 0; k < 2; k++) {
		s[k] = BitmapData_new(120, 40, k == 0, 0);
		BitmapData_fillRect(s[k], Rectangle_new(10, 4, 60, 30), 0xFF3366CCu);
		BitmapData_fillRect(s[k], Rectangle_new(40, 10, 50, 12), 0x80FF8800u);
		BitmapData_fillRect(s[k], Rectangle_new(100, 0, 20, 40), 0xFFEEDD11u);
		for (int i = 0; i < 30; i++) {
			BitmapData_setPixel32(s[k], (i * 37) % 120, (i * 11) % 40, 0xFF000000u + (uint32_t)i * 0x050709u);
		}
	}
	BitmapData_smoothLooked = 0;
	for (int k = 0; k < 96; k++) {
		BitmapData *d = BitmapData_new(200, 70, (k & 1) != 0, 0x60203040u);
		Matrix m = {scales[k % 8], 0, 0, scales[(k / 8 + k) % 8], k % 7 * 2.3 - 9, k % 5 * 1.7 - 4};
		Rectangle clipTo = Rectangle_new(k % 11, k % 3, 90, 41);
		BitmapData_draw(d, s[(k >> 1) & 1], &m, NULL, NULL, k % 3 == 0 ? &clipTo : NULL, true);
		const uint32_t *p = BitmapData_pixelsNow(d);
		for (int i = 0; i < 200 * 70; i++) {
			sum = (sum ^ p[i]) * 16777619u;
		}
	}
	printf("sum of the pixels %08x, %u looked at\n", (unsigned)sum, (unsigned)BitmapData_smoothLooked);
	if (sum != 0x407fc49bu || BitmapData_smoothLooked > 250000) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @draw_turned_plain: a turned draw without smoothing against the same formula worked out here for every pixel, of small things in
   large empty pictures (Naya's Quest turns 1,536 letters, each in a picture of 16 times its size: 3.1 s of its start, Azahar,
   2026-12-30); and how many pixels were looked at */
static int check_draw_turned_plain(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_turnedLooked = 0;
	uint32_t shown = 0, all = 0, seed = 7;
	for (int k = 0; k < 120; k++) {
		BitmapData *s = BitmapData_new(64 + k % 5, 60, k % 10 != 9, 0), *d = BitmapData_new(70, 66, k % 4 != 3, k % 4 == 3 ? 0xFF305070u : 0);
		const int w = k % 6 == 0 ? 1 : 9 + k % 4, h = k % 6 == 0 ? 1 : 14, x0 = k % 6 == 0 ? 0 : k * 7 % 50, y0 = k % 6 == 0 ? 0 : k * 11 % 44;
		for (int i = 0; i < w * h && k % 12 != 7; i++) { /* k % 6 == 0: the one pixel at the origin; 7: nothing at all */
			seed = seed * 1103515245u + 12345u;
			BitmapData_setPixel32(s, x0 + i % w, y0 + i / w, i % 5 == 1 ? 0 : i % 5 == 2 ? (seed & 0xFFFFFFu) | 0x90000000u : seed | 0xFF000000u);
		}
		const Number turn = 0.3 + k * 0.41, size = k % 3 == 0 ? 1 : 0.6 + k % 7 * 0.23;
		Matrix m = {cos(turn) * size, sin(turn) * size, -sin(turn) * size, cos(turn) * size * (k % 5 == 4 ? -1 : 1), k % 9 + 12.3, k % 7 + 9.7}, inv = m;
		Matrix_invert(&inv);
		Rectangle clipTo = Rectangle_new(9, 7, 45, 41);
		BitmapData_draw(d, s, &m, NULL, NULL, k % 8 == 5 ? &clipTo : NULL, false);
		all += (uint32_t)(d->width * d->height);
		for (int y = 0; y < d->height; y++) {
			for (int x = 0; x < d->width; x++) {
				const Number px = x + 0.5 - m.tx, py = y + 0.5 - m.ty;
				const int32_t sx = (int32_t)floor(inv.a * px + inv.c * py), sy = (int32_t)floor(inv.b * px + inv.d * py);
				const bool in = sx >= 0 && sy >= 0 && sx < s->width && sy < s->height && (k % 8 != 5 || (x >= 9 && x < 54 && y >= 7 && y < 48));
				const uint32_t p = in ? BitmapData_getPixel32(s, sx, sy) : 0, got = BitmapData_getPixel32(d, x, y);
				if (p >> 24 == 0 ? got != (d->transparent ? 0 : 0xFF305070u) : (d->transparent || p >> 24 == 255) && got != p) {
					printf("draw %d, pixel %d %d: %08x, not %08x\n", k, x, y, (unsigned)got, (unsigned)p);
					return 1;
				}
				shown += p >> 24 != 0;
			}
		}
	}
	printf("%u of %u pixels show something, %u looked at\n", (unsigned)shown, (unsigned)all, (unsigned)BitmapData_turnedLooked);
	if (shown < 5000 || BitmapData_turnedLooked > all / 4) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @draw_same: flash/flash.c BitmapData_draw on the CPU */
static int check_draw_same(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t sum = 2166136261u, seed = 99;
	for (int k = 0; k < 64; k++) {
		BitmapData *s = BitmapData_new(23 + k % 9, 11 + k % 5, k % 4 != 1, 0), *d = BitmapData_new(31, 17, (k & 2) != 0, 0x60203040u);
		for (int i = 0; i < s->width * s->height; i++) {
			seed = seed * 1103515245u + 12345u;
			BitmapData_setPixel32(s, i % s->width, i / s->width, (seed & 0x30000) == 0 ? seed : (seed & 0x10000) ? seed | 0xFF000000u : 0);
		}
		Matrix m = {k & 1 ? -1 : 1, 0, 0, k % 8 == 5 ? -1 : 1, k & 1 ? s->width : 0, k % 8 == 5 ? s->height : 0};
		if (k >= 24) { m.a *= 1 + (k % 5) * 0.37, m.d *= 1 + (k % 3) * 0.5, m.tx += k % 13 - 6.3, m.ty += k % 7 - 3; }
		if (k >= 48) { m.a = m.d = 1, m.tx = k - 57, m.ty = 51 - k; }
		Rectangle clipTo = Rectangle_new(2, 1, 20, 12);
		BitmapData_draw(d, s, k == 0 ? NULL : &m, NULL, NULL, k % 6 == 4 ? &clipTo : NULL, false);
		const uint32_t *p = BitmapData_pixelsNow(d);
		for (int i = 0; i < d->width * d->height; i++) sum = (sum ^ p[i]) * 16777619u;
	}
	printf("sum of the pixels %08x\n", (unsigned)sum);
	if (sum != 0x436c8feau) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @changed_box: after some writes of every kind, no pixel outside the box that BitmapData_changedSince gives is another one, and for the
   writers that games use for sheets the box is known; a picture with pixels and one drawn by parts (flash/bitmap_sheet.h) */
static uint32_t boxSeed = 77;
static int box_of(int n)
{
	boxSeed = boxSeed * 1103515245u + 12345u;
	return (int)((boxSeed >> 8) % (uint32_t)n);
}
static Sprite *sheet_figure(void);
static int check_changed_box(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	int known = 0, fails = 0, moved = 0, rounds = 0;
	BitmapData *small = BitmapData_new(40, 30, true, 0x80FF8000u);
	for (int i = 0; i < 300; i++) {
		BitmapData_setPixel32(small, box_of(40), box_of(30), 0xFF000000u | (uint32_t)box_of(1 << 24));
	}
	Sprite *figure = sheet_figure();
	for (int parts = 0; parts < 2; parts++) {
		BitmapData_packing = BitmapData_lazyPixels = BitmapData_sheets = parts == 1;
		BitmapData *bd = BitmapData_new(900, 600, true, 0x40302010u);
		const size_t n = 900u * 600u;
		uint32_t *was = malloc(n * sizeof *was), *is = malloc(n * sizeof *is);
		if (parts == 0) {
			(void)BitmapData_pixelsNow(bd);
		}
		if (parts == 1) { /* a cell cleared where nothing was drawn (Hack Slash Crawl does before each figure): not a write */
			BitmapData_fillRect(bd, Rectangle_new(0, 0, 50, 50), 0xFF00FF00u);
			const uint32_t before = bd->gen;
			BitmapData_fillRect(bd, Rectangle_new(120, 240, 120, 120), 0x40302010u);
			const bool wrote = bd->gen != before;
			BitmapData_fillRect(bd, Rectangle_new(40, 40, 120, 120), 0x40302010u);
			if (wrote || BitmapData_getPixel32(bd, 45, 45) != 0x40302010u || BitmapData_getPixel32(bd, 39, 39) != 0xFF00FF00u) {
				printf("the fill of a clear part: %s\n", wrote ? "written" : "wrong");
				fails++;
			}
		}
		BitmapData_setPixel32(small, 0, 0, 0xFF010203u);
		for (int k = 0; k < 60; k++) {
			for (int y = 0; y < 600; y++) {
				for (int x = 0; x < 900; x++) {
					was[y * 900 + x] = BitmapData_getPixel32(bd, x, y);
				}
			}
			const uint32_t since = bd->gen;
			BitmapData_boxSeen(bd); /* as after an upload */
			const int x = box_of(960) - 40, y = box_of(660) - 40;
			for (int j = 0; j < 1 + k % 3; j++) {
				switch ((k + j) % (parts == 1 ? 4 : 6)) {
				case 0:
					BitmapData_fillRect(bd, Rectangle_new(x + 5 * j, y, 1 + box_of(60), 1 + box_of(40)), 0xFF000000u | (uint32_t)box_of(1 << 24));
					break;
				case 1:
					BitmapData_copyPixels(bd, small, Rectangle_new(3, 2, 30, 25), Point_new(x, y + 7 * j), true);
					break;
				case 2: {
					const Matrix m = {1.3 + j * 0.2, 0.4, -0.5, k % 2 ? 1.1 : -1.1, x, y};
					DisplayObject_drawOnto((DisplayObject *)figure, bd, true, (Matrix *)&m, false, NULL, NULL, NULL, true);
					break;
				}
				case 3: {
					Bitmap *b = Bitmap_new(small, NULL, true);
					const Matrix m = {1.3, 0.4 * j, -0.5 * j, 1.1, x, y};
					DisplayObject_drawOnto((DisplayObject *)b, bd, true, (Matrix *)&m, false, NULL, NULL, NULL, true);
					break;
				}
				case 4: {
					const Matrix m = {j ? 1 : 0.7, 0, 0, 1, x, y};
					const Rectangle cut = Rectangle_new(x + 3, y + 3, 30, 20);
					BitmapData_draw(bd, small, &m, NULL, k % 2 ? "multiply" : NULL, k % 3 ? &cut : NULL, k % 2 == 0);
					break;
				}
				default:
					BitmapData_setPixel32(bd, x + j, y, 0xFF123456u + (uint32_t)k);
					break;
				}
			}
			int32_t box[4] = {0, 0, 900, 600};
			const bool told = BitmapData_changedSince(bd, since, box);
			known += told;
			rounds++;
			int outside = 0;
			for (int v = 0; v < 600; v++) {
				for (int u = 0; u < 900; u++) {
					if (BitmapData_getPixel32(bd, u, v) != was[v * 900 + u]) {
						moved++;
						outside += told && (u < box[0] || v < box[1] || u >= box[2] || v >= box[3]);
					}
				}
			}
			if (outside > 0 || (told && (int64_t)(box[2] - box[0]) * (box[3] - box[1]) > 300 * 300)) {
				printf("parts %d round %d: %d pixels changed outside %d,%d..%d,%d\n", parts, k, outside, box[0], box[1], box[2], box[3]);
				fails++;
			}
		}
		free(was);
		free(is);
	}
	BitmapData_packing = BitmapData_lazyPixels = BitmapData_sheets = false;
	printf("%d pixels changed; the box was known in %d of %d rounds\n", moved, known, rounds);
	if (fails != 0 || known * 10 < rounds * 9) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @copy_box: a whole picture copied over one that is nearly the same tells only the part where they differ (BitmapData_changedSince):
   Waterlollies copies its 720x480 canvas of a few hundred dots into the one it shows at every frame, and all of it was uploaded, 52 ms
   (Azahar, 2026-12-25). Opaque and transparent ones, the whole and a part at another place; every pixel is still the source's */
static int check_copy_box(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 720, H = 480 };
	int bad = 0;
	for (int k = 0; k < 24; k++) {
		const bool from = k & 1, to = k & 2, part = k & 4;
		BitmapData *a = BitmapData_new(W, H, from, 0), *b = BitmapData_new(W, H, to, 0);
		uint32_t *pa = BitmapData_pixelsNow(a);
		(void)BitmapData_pixelsNow(b);
		a->solid = b->solid = false;
		for (int i = 0; i < W * H; i++) {
			pa[i] = (from ? (uint32_t)(i % 5 * 60) << 24 : 0xFF000000u) | (uint32_t)(i * 7919) >> 8;
		}
		const Rectangle r = part ? Rectangle_new(40, 30, 500, 300) : Rectangle_new(0, 0, W, H);
		const Point p = part ? Point_new(11, 90) : Point_new(0, 0);
		BitmapData_copyPixels(b, a, r, p, false);
		BitmapData_boxSeen(b); /* as after an upload */
		const uint32_t since = b->gen;
		int32_t want[4] = {W, H, 0, 0};
		for (int j = 0; j < k / 8 * 5; j++) { /* (none the first time) */
			const int x = 200 + box_of(150), y = 100 + box_of(90);
			BitmapData_setPixel32(a, x, y, 0xFF000001u + (uint32_t)j * 0x10203u);
			const int u = x - (int)r.x + (int)p.x, v = y - (int)r.y + (int)p.y;
			want[0] = u < want[0] ? u : want[0], want[1] = v < want[1] ? v : want[1];
			want[2] = u + 1 > want[2] ? u + 1 : want[2], want[3] = v + 1 > want[3] ? v + 1 : want[3];
		}
		if (k < 8) {
			want[0] = want[1] = want[2] = want[3] = 0;
			BitmapData_setPixel32(a, 0, 0, BitmapData_getPixel32(a, 0, 0)); /* written, and the same */
		}
		BitmapData_copyPixels(b, a, r, p, false);
		int32_t box[4] = {0, 0, W, H};
		const bool told = b->gen == since || BitmapData_changedSince(b, since, box);
		if (b->gen == since) {
			box[0] = box[1] = box[2] = box[3] = 0;
		}
		int wrong = 0;
		if (!from && to) { /* else blended or cut: the same rows either way, looked at in this case and the plain ones */
			for (int y = 0; y < (int)r.height; y++) {
				for (int x = 0; x < (int)r.width; x++) {
					wrong += BitmapData_getPixel32(b, (int)p.x + x, (int)p.y + y) != BitmapData_getPixel32(a, (int)r.x + x, (int)r.y + y);
				}
			}
		}
		const bool blended = from && !to; /* (a transparent source on an opaque picture) */
		if (wrong > 0 || (!blended && (!told || memcmp(box, want, sizeof box) != 0))) {
			printf("%s to %s%s: told %d,%d..%d,%d, changed %d,%d..%d,%d, %d wrong\n", from ? "transparent" : "opaque", to ? "transparent" : "opaque",
				part ? ", a part" : "", (int)box[0], (int)box[1], (int)box[2], (int)box[3], (int)want[0], (int)want[1], (int)want[2], (int)want[3], wrong);
			bad++;
		}
		BitmapData_dispose(a), BitmapData_dispose(b);
	}
	/* Two corners can change without touching any of the rows between
	   them. A later write or a missed generation invalidates this answer. */
	BitmapData *src = BitmapData_new(W, H, true, 0), *dst = BitmapData_new(W, H, true, 0);
	BitmapData_pixelsNow(src), BitmapData_pixelsNow(dst);
	BitmapData_setPixel32(src, 0, 0, 0xFFFFFFFFu);
	BitmapData_setPixel32(src, W - 1, H - 1, 0xFFAA3300u);
	const uint32_t gen = dst->gen;
	BitmapData_copyPixels(dst, src, Rectangle_new(0, 0, W, H), Point_new(0, 0), false);
	int32_t band[4] = {0, 0, W, H};
	bad += !BitmapData_copyBand(dst, gen, -1, band) || band[0] != 0 || band[2] != 1;
	bad += !BitmapData_copyBand(dst, gen, H - 3, band) || band[0] != W - 1 || band[2] != W;
	bad += !BitmapData_copyBand(dst, gen, 250, band) || band[2] > band[0];
	bad += BitmapData_copyBand(dst, gen - 1, 250, band);
	BitmapData_setPixel32(dst, 500, 251, 0xFF000000u);
	bad += BitmapData_copyBand(dst, gen, 250, band);
	BitmapData_dispose(src), BitmapData_dispose(dst);
	if (bad > 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @draw_turned: a turned, smoothed draw on the CPU (flash.c draw_turned) against the same numbers worked out in doubles here: at most
   3 of 255 steps apart in each channel times its alpha; with and without a colour transform, a clip, an opaque source and target */
static void turned_exact(const BitmapData *s, Number x, Number y, Number out[4])
{
	const int x0 = (int)floor(x), y0 = (int)floor(y);
	out[0] = out[1] = out[2] = out[3] = 0;
	for (int k = 0; k < 4; k++) {
		const int sx = x0 + (k & 1), sy = y0 + (k >> 1);
		if (sx >= 0 && sy >= 0 && sx < s->width && sy < s->height) {
			const uint32_t p = BitmapData_getPixel32(s, sx, sy);
			const Number w = ((k & 1) ? x - x0 : 1 - (x - x0)) * ((k >> 1) ? y - y0 : 1 - (y - y0)) * (p >> 24) / 255.0;
			out[0] += w * 255, out[1] += w * (p >> 16 & 255), out[2] += w * (p >> 8 & 255), out[3] += w * (p & 255);
		}
	}
}
static int check_draw_turned(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t seed = 5;
	int worst = 0, seen = 0;
	uint32_t sum = 2166136261u; /* of every pixel drawn, to compare two engines by (not asked for: it hangs on the last digit of cos) */
	for (int k = 0; k < 96; k++) {
		const bool alpha = k % 3 != 0, cut = k % 5 == 2, tint = k % 4 >= 2, onto = k % 2 == 1;
		BitmapData *s = BitmapData_new(19 + k % 7, 13 + k % 5, alpha, 0), *d = BitmapData_new(50, 44, !onto, onto ? 0xFF305070u : 0);
		for (int i = 0; i < s->width * s->height; i++) {
			seed = seed * 1103515245u + 12345u;
			const uint32_t p = (seed >> 7 & 3) == 0 ? 0 : (seed >> 7 & 3) == 1 ? seed : seed | 0xFF000000u;
			BitmapData_setPixel32(s, i % s->width, i / s->width, k % 8 < 4 ? p : p | 0xFF000000u);
		}
		const Number turn = 0.21 + k * 0.37, size = 0.45 + k % 11 * 0.21;
		Matrix m = {cos(turn) * size, sin(turn) * size, -sin(turn) * size, cos(turn) * size * (k % 6 == 5 ? -1.3 : 1), 20.3 + k % 9, 17.8 + k % 7};
		Rectangle clipTo = Rectangle_new(9, 7, 25, 21);
		const ColorTransform ct = ColorTransform_new(0.8, 0.5, 1, k % 8 == 3 ? 0.6 : 1, 10, 0, -20, 0);
		BitmapData_draw(d, s, &m, tint ? &ct : NULL, NULL, cut ? &clipTo : NULL, true);
		const Number det = m.a * m.d - m.b * m.c;
		for (int i = 0; i < d->width * d->height; i++) {
			sum = (sum ^ BitmapData_getPixel32(d, i % d->width, i / d->width)) * 16777619u;
		}
		for (int y = 0; y < d->height; y++) {
			for (int x = 0; x < d->width; x++) {
				const Number px = x + 0.5 - m.tx, py = y + 0.5 - m.ty;
				Number is[4] = {0, 0, 0, 0};
				if (!cut || (x >= 9 && x < 34 && y >= 7 && y < 28)) {
					turned_exact(s, (m.d * px - m.c * py) / det - 0.5, (m.a * py - m.b * px) / det - 0.5, is);
				}
				const Number wide = (fabs(m.a) * s->width + fabs(m.c) * s->height) / 2, high = (fabs(m.b) * s->width + fabs(m.d) * s->height) / 2;
				const Number midX = m.tx + (m.a * s->width + m.c * s->height) / 2, midY = m.ty + (m.b * s->width + m.d * s->height) / 2;
				if (fabs(x + 0.5 - midX) > wide - 1 || fabs(y + 0.5 - midY) > high - 1) {
					continue; /* (the half pixel around the picture is cut at its box) */
				}
				if (is[0] < 3 && is[0] > 0 && tint) {
					continue; /* its colour is worked out from next to nothing, then the offsets */
				}
				if (tint && is[0] > 0) {
					const Number mul[3] = {ct.redMultiplier, ct.greenMultiplier, ct.blueMultiplier}, add[3] = {ct.redOffset, ct.greenOffset, ct.blueOffset};
					const Number a = is[0] * ct.alphaMultiplier;
					for (int c = 0; c < 3; c++) {
						const Number v = is[c + 1] / is[0] * 255 * mul[c] + add[c];
						is[c + 1] = (v < 0 ? 0 : v > 255 ? 255 : v) * a / 255;
					}
					is[0] = a;
				}
				const uint32_t p = BitmapData_getPixel32(d, x, y);
				for (int c = 0; c < 4; c++) {
					const Number back = onto ? (0xFF305070u >> (24 - 8 * c) & 255) * (1 - is[0] / 255) : 0;
					const Number got = c == 0 ? p >> 24 : (p >> (24 - 8 * c) & 255) * (Number)(p >> 24) / 255;
					const int far = (int)ceil(fabs(got - (is[c] + back)) - 0.001);
					worst = far > worst ? far : worst;
				}
				seen += is[0] > 0;
			}
		}
	}
	printf("%d pixels, at most %d steps apart, sum %08x\n", seen, worst, sum);
	if (seen < 20000 || worst > 3) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @draw_pieces: 2026-12-24: the tiles of a large picture, turned: every one faded out at its edges, so what is behind showed in thin
   lines between them (The YuYu's sky). One colour cut into four over another colour: no pixel within may have any of that one */
static int check_draw_pieces(int argc, char **argv)
{
	(void)argc, (void)argv;
	int mixed = 0;
	for (int k = 0; k < 40; k++) {
		BitmapData *d = BitmapData_new(80, 80, k % 2 != 0, 0xFFFF0000u);
		const Number turn = 0.05 + k * 0.31, size = 0.7 + k % 7 * 0.3;
		Matrix m = {cos(turn) * size, sin(turn) * size, -sin(turn) * size, cos(turn) * size * (k % 3 == 2 ? -1 : 1), 0, 0};
		const Number left = 40 - m.a * 24 - m.c * 20, top = 40 - m.b * 24 - m.d * 20;
		for (int i = 0; i < 4; i++) {
			BitmapData *t = BitmapData_new(i % 2 ? 23 : 25, i / 2 ? 17 : 23, k % 4 < 2, 0xFF0000FFu);
			NativePicture_piece(t);
			m.tx = left + m.a * (i % 2 * 25) + m.c * (i / 2 * 23);
			m.ty = top + m.b * (i % 2 * 25) + m.d * (i / 2 * 23);
			BitmapData_draw(d, t, &m, NULL, NULL, NULL, true);
		}
		const Number det = m.a * m.d - m.b * m.c;
		for (int y = 0; y < 80; y++) {
			for (int x = 0; x < 80; x++) {
				const Number px = x + 0.5 - left, py = y + 0.5 - top, u = (m.d * px - m.c * py) / det, v = (m.a * py - m.b * px) / det;
				mixed += u > 0.01 && v > 0.01 && u < 47.99 && v < 39.99 && BitmapData_getPixel32(d, x, y) != 0xFF0000FFu;
			}
		}
	}
	if (mixed != 0) {
		printf("%d pixels between the tiles show what is behind them\n", mixed);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @colour_bounds: getColorBoundsRect against every pixel looked at: rows of all lengths round the eight that are asked at once */
static int check_colour_bounds(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t seed = 9;
	int bad = 0, some = 0;
	for (int k = 0; k < 600; k++) {
		const int w = 1 + k % 37, h = 1 + k % 11;
		BitmapData *b = BitmapData_new(w, h, k % 3 != 0, k % 5 == 0 ? 0xFF204060u : 0);
		for (int i = 0; i < k % 6; i++) {
			seed = seed * 1103515245u + 12345u;
			BitmapData_setPixel32(b, (int)(seed >> 8) % w, (int)(seed >> 20) % h, k % 2 ? 0xFF336699u : 0x40000001u + (seed >> 9 & 255));
		}
		const uint32_t masks[4] = {0xFF000000u, 0xFFFFFFFFu, 0x00FFFFFFu, 0xFFFFFFFFu}, colours[4] = {0, k % 5 == 0 ? 0xFF204060u : 0, 0, 0xFF336699u};
		for (int q = 0; q < 8; q++) {
			const uint32_t mask = masks[q & 3], colour = colours[q & 3];
			const bool find = q >= 4;
			int x0 = w, y0 = h, x1 = -1, y1 = -1;
			for (int y = 0; y < h; y++) {
				for (int x = 0; x < w; x++) {
					const uint32_t p = BitmapData_getPixel32(b, x, y) | (k % 3 != 0 ? 0 : 0xFF000000u);
					if (((p & mask) == colour) == find) {
						x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y;
					}
				}
			}
			const Rectangle r = BitmapData_getColorBoundsRect(b, mask, colour, find), want = x1 < 0 || (x1 == 0 && y1 == 0) /* (T_ThresholdMask) */ ? Rectangle_new(0, 0, 0, 0) : Rectangle_new(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
			bad += r.x != want.x || r.y != want.y || r.width != want.width || r.height != want.height;
			some += x1 >= 0 && (x1 - x0 + 1 < w || y1 - y0 + 1 < h);
		}
	}
	if (bad != 0 || some < 300) { printf("%d boxes wrong, %d looked for\n", bad, some); return 1; }
	printf("ok\n");
	return 0;
}

/* @ink_bounds: a canvas on the GPU that is painted, asked where it has something, and cleared there (a particle effect): the answer
   is Flash's or a pixel larger on a side, the picture is the same, and the canvas is read back only when the answer is not certain
   (Waterlollies: 23 of the 53 ms of a frame, Azahar, 2026-12-31) */
static int check_ink_bounds(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	static BitmapData *canvas[2], *screen[2], *fly[2], *fade[1];
	as3_gc_add_root(canvas, sizeof canvas), as3_gc_add_root(screen, sizeof screen), as3_gc_add_root(fly, sizeof fly), as3_gc_add_root(fade, sizeof fade);
	fly[0] = BitmapData_new(12, 9, true, 0), fly[1] = BitmapData_new(30, 30, true, 0), fade[0] = BitmapData_new(200, 120, true, 0x80000000u);
	for (int i = 0; i < 20; i++) {
		BitmapData_setPixel32(fly[0], 3 + i % 5, 2 + i / 5, 0xFF3060C0u + (uint32_t)i);
		BitmapData_setPixel32(fly[1], i + 5, 29 - i, 0xFFC06030u);
	}
	for (int k = 0; k < 2; k++) {
		canvas[k] = BitmapData_new(200, 120, true, 0), screen[k] = BitmapData_new(200, 120, false, 0xFF102030u);
		BitmapData_pixelsNow(screen[k]);
	}
	uint32_t seed = 77, sureReads = 0;
	int sure = 0, wide = 0;
	for (int f = 0; f < 400; f++) {
		const int kind = f < 60 ? 0 : f % 40; /* mostly particles; now and then something else */
		const uint32_t before = seed, played = Gpu_playedNow;
		Rectangle box[2];
		uint32_t reads = 0;
		for (int k = 0; k < 2; k++) { /* 0: on the CPU, 1: on the GPU */
			BitmapData *c = canvas[k];
			seed = before;
			Gpu_autoSurfaces = k == 1;
			if (k == 1) {
				Gpu_beginFrame(screen[1]);
			}
			Gpu_recording = k == 1;
			const int flies = f % 17 == 0 ? 0 : 1 + f % 9;
			for (int i = 0; i < flies; i++) {
				seed = seed * 1103515245u + 12345u;
				Matrix m = {1, 0, 0, 1, (Number)(seed >> 8 & 255) - 20 + (seed >> 16 & 3) * 0.25 + 0.1, (Number)(seed >> 20 & 127) - 8};
				if (kind == 7) {
					m.b = 0.5, m.c = -0.5;
				}
				BitmapData_draw(c, fly[i % 2], &m, NULL, kind == 9 ? "add" : NULL, NULL, false);
			}
			if (kind == 11) {
				BitmapData_fillRect(c, Rectangle_new(40, 30, 90, 60), 0); /* a part of it only */
			} else if (kind == 13) {
				BitmapData_setPixel32(c, 150, 100, 0xFFFFFFFFu);
			} else if (kind == 15) {
				BitmapData_draw(c, fade[0], NULL, NULL, "erase", NULL, false);
			} else if (kind == 17) {
				BitmapData_fillRect(c, Rectangle_new(190, 3, 6, 4), 0xFF00FF00u);
			}
			BitmapData_draw(screen[k], c, NULL, NULL, NULL, NULL, false);
			const uint32_t at = Gpu_playedNow;
			box[k] = BitmapData_getColorBoundsRect(c, 0xFF000000u, 0, false);
			reads = k == 1 ? Gpu_playedNow - at : 0;
			BitmapData_fillRect(c, box[k], 0);
			if (kind == 21) {
				box[k] = BitmapData_getColorBoundsRect(c, 0xFF000000u, 0, false); /* asked twice: nothing is left */
			}
			Gpu_recording = false;
			if (k == 1) {
				Gpu_playSoftwareView(&Gpu_list, screen[1], NULL, false, true);
			}
		}
		(void)played;
		const Rectangle a = box[0], b = box[1];
		const bool same = a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
		if (!same && (a.width == 0 || b.x > a.x || b.y > a.y || b.x < a.x - 1 || b.y < a.y - 1 || b.x + b.width < a.x + a.width || b.y + b.height < a.y + a.height ||
			b.x + b.width > a.x + a.width + 1 || b.y + b.height > a.y + a.height + 1)) {
			printf("frame %d (%d): %g,%g %gx%g on the CPU, %g,%g %gx%g on the GPU\n", f, kind, a.x, a.y, a.width, a.height, b.x, b.y, b.width, b.height);
			return 1;
		}
		wide += !same;
		for (int i = 0; i < 200 * 120; i++) {
			if (screen[0]->pixels[i] != screen[1]->pixels[i]) {
				printf("frame %d (%d): pixel %d,%d is %08X, not %08X\n", f, kind, i % 200, i / 200, (unsigned)screen[1]->pixels[i], (unsigned)screen[0]->pixels[i]);
				return 2;
			}
		}
		if (f > 20 && kind != 7 && kind != 11 && kind != 13 && kind != 15 && kind != 14 && kind != 12 && kind != 16 && kind != 8) {
			sure++, sureReads += reads;
		}
	}
	printf("%d frames that are certain, %u read back, %d boxes a pixel larger, %u answers\n", sure, (unsigned)sureReads, wide, (unsigned)Gpu_inkAnswers);
	if (!canvas[1]->gpuSurface || sure < 250 || sureReads > 5) {
		return 3;
	}
	printf("ok\n");
	return 0;
}

/* @pack_same: flash.c copyPixels: a packed source's whole copy again */
static int check_pack_same(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData *sheet = BitmapData_new(64, 64, true, 0);
	BitmapData_fillRect(sheet, Rectangle_new(0, 0, 32, 64), 0xFFFF0000u);
	BitmapData_fillRect(sheet, Rectangle_new(32, 0, 32, 64), 0xFF0000FFu);
	BitmapData_pixelsNow(sheet);
	for (int i = 0; i < 5000 && sheet->packed == NULL; i++) BitmapData_packIdle();
	if (sheet->packed == NULL) { printf("the sheet was never packed\n"); return 1; }
	BitmapData *frame = BitmapData_new(64, 64, true, 0);
	BitmapData_pixelsNow(frame)[0] = 0xFF00FF00u; /* pixels of its own: a real copy, not a view */
	Rectangle all = Rectangle_new(0, 0, 64, 64);
	BitmapData_copyPixels(frame, sheet, all, Point_new(0, 0), false);
	uint32_t g1 = frame->gen;
	BitmapData_copyPixels(frame, sheet, all, Point_new(0, 0), false);
	bool skipped = frame->gen == g1;
	bool oneColour = BitmapData_rowsUniform(frame); /* left half red, right half blue */
	uint32_t left = BitmapData_getPixel32(frame, 0, 0), right = BitmapData_getPixel32(frame, 40, 0);
	BitmapData_setPixel32(sheet, 5, 5, 0xFF123456u); /* the source changes */
	BitmapData_copyPixels(frame, sheet, all, Point_new(0, 0), false);
	uint32_t changed = BitmapData_getPixel32(frame, 5, 5);
	printf("second copy skipped %d; pixels %08x %08x; after the change %08x; rows said to be one colour %d\n", (int)skipped, (unsigned)left, (unsigned)right, (unsigned)changed, (int)oneColour);
	if (!skipped || oneColour || left != 0xFFFF0000u || right != 0xFF0000FFu || changed != 0xFF123456u) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @ct_small: the small path of colorTransform against the table */
static int check_ct_small(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0;
	uint32_t seed = 12345;
	for (int round = 0; round < 200 && bad < 5; round++) {
		seed = seed * 1103515245u + 12345u; uint32_t p = seed;
		seed = seed * 1103515245u + 12345u;
		Number m1 = (seed % 300) / 100.0, m2 = ((seed >> 9) % 300) / 100.0, o1 = (Number)((int)((seed >> 18) % 300) - 150);
		ColorTransform t = ColorTransform_new(m1, m2, 0.5, m2 / 3, o1, -o1 / 2, 7.5, o1 / 3);
		BitmapData *one = BitmapData_new(1, 1, true, 0), *big = BitmapData_new(16, 16, true, 0);
		BitmapData_setPixel32(one, 0, 0, p);
		BitmapData_fillRect(big, Rectangle_new(0, 0, 16, 16), p);
		BitmapData_setPixel32(big, 1, 1, p ^ 0x00FFFFFFu); /* pixels, not one colour */
		BitmapData_colorTransform(one, Rectangle_new(0, 0, 1, 1), &t);
		BitmapData_colorTransform(big, Rectangle_new(0, 0, 16, 16), &t);
		uint32_t a = BitmapData_getPixel32(one, 0, 0), b = BitmapData_getPixel32(big, 0, 0);
		if (a != b) { printf("pixel %08x: one pixel %08x, table %08x\n", (unsigned)p, (unsigned)a, (unsigned)b); bad++; }
	}
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @blend_same */
static int check_blend_same(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const char *const names[] = {"normal", "multiply", "screen", "add", "overlay", "hardlight", "lighten", "darken", "difference"};
	static const uint32_t alphas[] = {0, 1, 2, 77, 127, 128, 200, 254, 255}; long bad = 0;
	Matrix at = {1, 0, 0, 1, -3, 2}; /* (cut at the left, one row of the target left out) */
	for (int m = 0; m < 9; m++) for (int a = 0; a < 9; a++) for (int t = 0; t < 2; t++) for (int da = t ? 0 : 8; da < 9; da += 4) {
		BitmapData *s = BitmapData_new(256, 256, true, 0), *d = BitmapData_new(256, 258, t != 0, 0); BitmapData_pixelsNow(s); BitmapData_pixelsNow(d);
		for (uint32_t y = 0; y < 256; y++) for (uint32_t x = 0; x < 256; x++) BitmapData_setPixel32(s, (int)x, (int)y, alphas[a] << 24 | x << 16 | (255 - x) << 8 | (x * 7 & 255));
		for (uint32_t y = 0; y < 258; y++) for (uint32_t x = 0; x < 256; x++) BitmapData_setPixel32(d, (int)x, (int)y, alphas[da] << 24 | y % 256 << 16 | (y * 3 & 255) << 8 | (255 - y % 256));
		BitmapData *was = BitmapData_clone(d); BitmapData_pixelsNow(was);
		BitmapData_drawPixels(d, s, &at, NULL, names[m], NULL, false);
		for (int y = 0; y < 258; y++) for (int x = 0; x < 256; x++) {
			uint32_t o = was->pixels[y * 256 + x], want = o;
			if (x + 3 < 256 && y >= 2 && alphas[a] != 0) {
				uint32_t p = s->pixels[(y - 2) * 256 + x + 3], sa = p >> 24, oa0 = o >> 24, oa = sa + oa0 * (255 - sa) / 255; if (m == 3) { oa = sa + oa0 > 255 ? 255 : sa + oa0; } want = oa << 24;
				for (int k = 0; k < 24; k += 8) {
					uint32_t c = (p >> k) & 255, b = (o >> k) & 255, f = c;
					if (m == 1) { f = c * b / 255; } if (m == 2) { f = 255 - (255 - c) * (255 - b) / 255; } 
					if (m == 4) { f = b < 128 ? 2 * c * b / 255 : 255 - 2 * (255 - c) * (255 - b) / 255; }
					if (m == 5) { f = c < 128 ? 2 * c * b / 255 : 255 - 2 * (255 - c) * (255 - b) / 255; }
					if (m == 6) { f = c > b ? c : b; } if (m == 7) { f = c < b ? c : b; } if (m == 8) { f = c > b ? c - b : b - c; }
					if (m != 0) { f = (c * (255 - oa0) + f * oa0) / 255; }
					uint32_t v = (f * sa + b * oa0 * (255 - sa) / 255) / oa;
					if (m == 3) { v = (c * sa + b * oa0) / oa; } /* the premultiplied colours added: Flash Player 32 (T_FilterBlend) */
					if (v > 255) { v = 255; } /* (two translucent whites: oa truncated down can divide to 256) */
					want |= v << k;
				}
			}
			if (d->pixels[y * 256 + x] != want && bad++ < 5) { printf("%s alpha %u on %08x: %08x, not %08x\n", names[m], (unsigned)alphas[a], (unsigned)o, (unsigned)d->pixels[y * 256 + x], (unsigned)want); }
		}
	}
	/* a pale translucent source over a translucent near-white destination: the floored alpha share
	   divided a colour channel to 257, whose overflow corrupted the neighbouring bytes */
	{
		BitmapData *s1 = BitmapData_new(1, 1, true, 0), *d1 = BitmapData_new(1, 1, true, 0);
		BitmapData_setPixel32(s1, 0, 0, 0x33FFFFFFu);
		BitmapData_setPixel32(d1, 0, 0, 0x38FFFFCCu);
		Matrix id = {1, 0, 0, 1, 0, 0};
		BitmapData_drawPixels(d1, s1, &id, NULL, "normal", NULL, false);
		uint32_t got = BitmapData_getPixel32(d1, 0, 0);
		if (got != 0x5FFFFFE9u) { printf("translucent white over translucent white: %08x, not 5fffffe9\n", (unsigned)got); bad++; }
		BitmapData_dispose(s1);
		BitmapData_dispose(d1);
	}
	if (bad) { printf("%ld different\n", bad); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @blend_div: flash.c Flash_divSmall against the divide */
static int check_blend_div(int argc, char **argv)
{
	(void)argc, (void)argv;
	long bad = 0;
	for (uint32_t d = 1; d < 256; d++) for (uint32_t x = 0; x < 131588u; x++)
		if (Flash_divSmall(x, d) != x / d) { if (bad++ < 3) { printf("%u / %u: %u, not %u\n", (unsigned)x, (unsigned)d, (unsigned)Flash_divSmall(x, d), (unsigned)(x / d)); } }
	/* flash.h Flash_ifloor against (int32_t)floor: whole numbers, halves, the doubles next to them, both signs */
	for (int32_t n = -70000; n <= 70000; n++) {
		double vs[6] = {n, n + 0.5, n - 0.5, nextafter((double)n, -1e300), nextafter((double)n, 1e300), n * 0.37};
		for (int k = 0; k < 6; k++)
			if (Flash_ifloor(vs[k]) != (int32_t)floor(vs[k])) { if (bad++ < 3) { printf("floor(%.17g): %d, not %d\n", vs[k], (int)Flash_ifloor(vs[k]), (int)floor(vs[k])); } }
	}
	if (Flash_ifloor(-0.0) != 0 || Flash_ifloor(2147483646.5) != 2147483646 || Flash_ifloor(-2147483647.5) != -2147483647 - 1) { bad++; }
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @graphics_copy_pool: repeated copies should reuse every retired path and point list. */
static int check_graphics_copy_pool(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	Graphics *src = Graphics_new();
	Graphics *dst = Graphics_new();
	Graphics_beginFill(src, 0xff0000, 1);
	Graphics_drawRect(src, 0, 0, 20, 20);
	Graphics_endFill(src);
	for (int i = 0; i < 64; i++) {
		Graphics_copyFrom(dst, src);
	}
	if (dst->_paths->length != 1 || (dst->_freePaths && dst->_freePaths->length) ||
		(dst->_freePoints && dst->_freePoints->length)) {
		printf("Graphics.copyFrom retained too many free paths or points\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @palette_map: BitmapData.paletteMap sums the four arrays' entries; a null array keeps its channel
   (Ruffle's avm2_bitmapdata_palettemap_index) */
static int check_palette_map(int argc, char **argv)
{
	(void)argc, (void)argv;
	static uint32_t red[256], green[256], blue[256], alpha[256], zeroRed[256], none[256];
	for (uint32_t i = 0; i < 256; i++) {
		red[i] = i << 16, green[i] = i << 8, blue[i] = i, alpha[i] = i << 24;
		zeroRed[i] = i == 0 ? 0xAA0000u : 0;
		none[i] = 0;
	}
	static const struct {
		bool transparent;
		uint32_t from, expected;
		const uint32_t *r, *g, *b, *a;
	} cases[] = {
		{false, 0xFF102030u, 0xFF102030u, red, green, blue, alpha},
		{true, 0xFF000000u, 0xFFAA0000u, zeroRed, none, none, alpha},
		{true, 0x80102030u, 0x80102030u, red, green, blue, alpha},
		{false, 0xFF102030u, 0xFF102030u, NULL, green, blue, alpha},
	};
	for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; k++) {
		BitmapData *from = BitmapData_new(1, 1, cases[k].transparent, cases[k].from);
		BitmapData *to = BitmapData_new(1, 1, cases[k].transparent, 0xFF000000u);
		BitmapData_paletteMap(to, from, Rectangle_new(0, 0, 1, 1), (Point){0, 0}, cases[k].r, cases[k].r ? 256 : 0,
			cases[k].g, 256, cases[k].b, 256, cases[k].a, 256);
		uint32_t got = BitmapData_getPixel32(to, 0, 0);
		if (got != cases[k].expected) {
			printf("paletteMap case %u gave %08X, expected %08X\n", k, got, cases[k].expected);
			return 1;
		}
	}
	/* a part outside the target is left out; the rest lands at destPoint */
	BitmapData *from = BitmapData_new(2, 1, false, 0xFF000010u);
	BitmapData *to = BitmapData_new(2, 1, false, 0xFF000000u);
	BitmapData_paletteMap(to, from, Rectangle_new(0, 0, 2, 1), (Point){1, 0}, NULL, 0, NULL, 0, NULL, 0, NULL, 0);
	if (BitmapData_getPixel32(to, 0, 0) != 0xFF000000u || BitmapData_getPixel32(to, 1, 0) != 0xFF000010u) {
		printf("paletteMap at destPoint: %08X %08X\n", BitmapData_getPixel32(to, 0, 0), BitmapData_getPixel32(to, 1, 0));
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @pack_draw (2026-12-22): a large packed picture drawn at another size stays packed, and shows what the unpacked one shows: smaller,
 * larger, smoothed or not, with a clip, half transparent. Big Pixel Racing's map asked for 1.1 MB in one piece on a console of 64 MB. */
static BitmapData *pack_draw_picture(bool packed)
{
	BitmapData *bd = BitmapData_new(640, 450, true, 0xFF336699u);
	BitmapData_pixelsNow(bd);
	for (int y = 0; y < 450; y++) {
		for (int x = 0; x < 640; x++) {
			uint32_t v = (uint32_t)((x / 5 + y / 7 * 3) % 14);
			BitmapData_setPixel32(bd, x, y, v == 0 ? 0 : v == 1 ? 0x80FF0000u : 0xFF000000u | v * 0x100F0Bu);
		}
	}
	for (int i = 0; packed && i < 5000 && bd->packed == NULL; i++) {
		BitmapData_packIdle();
	}
	return bd;
}

static int check_pack_draw(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	BitmapData *packed = pack_draw_picture(true), *plain = pack_draw_picture(false);
	if (packed->packed == NULL || packed->pixels != NULL) {
		printf("never packed\n");
		return 1;
	}
	const Matrix sizes[4] = {{0.5, 0, 0, 0.5, 0, 0}, {0.53, 0, 0, 0.61, -31.3, -12.7}, {2.3, 0, 0, 1.7, -300.4, -200.9}, {1, 0, 0, 1, -100, -50}};
	Rectangle clip = Rectangle_new(20, 31, 150, 90);
	ColorTransform faded = ColorTransform_new(1, 0.5, 1, 0.5, 0, 20, 0, 0);
	int fails = 0;
	for (int k = 0; k < 16; k++) {
		BitmapData *a = BitmapData_new(240, 200, false, 0xFF112233u), *b = BitmapData_new(240, 200, false, 0xFF112233u);
		BitmapData_draw(a, packed, &sizes[k % 4], k & 8 ? &faded : NULL, NULL, k & 8 ? &clip : NULL, (k & 4) != 0);
		BitmapData_draw(b, plain, &sizes[k % 4], k & 8 ? &faded : NULL, NULL, k & 8 ? &clip : NULL, (k & 4) != 0);
		int differ = 0, drawn = 0, most = 0;
		for (int y = 0; y < 200; y++) {
			for (int x = 0; x < 240; x++) {
				uint32_t p = BitmapData_getPixel32(a, x, y), q = BitmapData_getPixel32(b, x, y);
				drawn += q != 0xFF112233u, differ += p != q;
				for (int sh = 0; sh < 24; sh += 8) {
					int d = abs((int)(p >> sh & 255) - (int)(q >> sh & 255));
					most = d > most ? d : most;
				}
			}
		}
		/* (one column or row: where the middle of a target pixel lies exactly between two of the picture, either may be taken) */
		if (differ > 200 || (k % 4 != 1 && differ != 0) || ((k & 4) != 0 && most > 1) || drawn < 5000 || packed->pixels != NULL) {
			printf("size %d, %s, %s: %d of %d pixels differ, the most %d; unpacked %d\n", k % 4, k & 4 ? "smoothed" : "plain", k & 8 ? "clipped and faded" : "whole",
				differ, drawn, most, packed->pixels != NULL);
			fails++;
		}
	}
	printf("%d of 16 wrong\n", fails);
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @etc1_pica: a Stage3D texture keeps its ETC1 blocks and levels, and the 3DS's form of them (flash/etc1_pica.h), read by a
   decoder written from the hardware's layout, is the same picture upside down */
static int check_etc1_pica(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 32, H = 16, LEVELS = 2 };
	static const int table[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};
	BitmapData_lazyPixels = true;
	int bad = 0, near_ = 0;
	uint32_t seed = 12345;
	As3Bytes *data = As3Bytes_new();
	const uint32_t level0 = W * H, level1 = W * H / 4; /* bytes with the alpha */
	for (uint32_t b = 0; b < (level0 + level1) / 8u; b++) {
		uint32_t w[2];
		for (int i = 0; i < 2; i++) {
			seed = seed * 1664525u + 1013904223u;
			w[i] = seed ^ seed >> 13;
		}
		bool grey = b < level0 / 8u ? b >= level0 / 16u : b - level0 / 8u >= level1 / 16u;
		if ((w[0] & 2u) != 0u) { /* the second colour, a step from the first, must exist */
			for (int at = 8; at < 32; at += 8) {
				uint32_t five = 4u + (w[0] >> (at + 3) & 31u) % 24u;
				w[0] = (w[0] & ~(0xF8u << at)) | five << (at + 3);
			}
		}
		if (grey) {
			w[0] = (w[0] & 255u) | (w[0] >> 24) * 0x01010100u;
		}
		for (int i = 0; i < 8; i++) {
			As3Bytes_writeByte(data, (int32_t)(w[i >> 2] >> (24 - 8 * (i & 3)) & 255u));
		}
	}
	BitmapData *bd = Stage3DRender_textureFromETC1Alpha(W, H, data, 0);
	Stage3DRender_addETC1Level(bd, W, H, data, 0, (int32_t)level0); /* not half as large: left out */
	Stage3DRender_addETC1Level(bd, W / 2, H / 2, data, (int32_t)level0, (int32_t)level1);
	if (bd->pixels != NULL || bd->etc == NULL || bd->etcLevels != LEVELS) {
		printf("the blocks are not kept: %d levels\n", bd->etcLevels);
		return 1;
	}
	const uint8_t *from = bd->etc;
	for (int l = 0; l < LEVELS; l++) {
		int w = W >> l, h = H >> l;
		uint8_t pica[W * H];
		Etc1_toPica(pica, from, from + w * h / 2, w, h);
		from += w * h;
		BitmapData *want = Stage3DRender_textureFromETC1Alpha(w, h, data, l == 0 ? 0 : (int32_t)level0);
		const uint32_t *px = BitmapData_pixelsNow(want);
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				const uint8_t *q = pica + ((y / 8 * (w / 8) + x / 8) * 4 + (y / 4 % 2) * 2 + x / 4 % 2) * 16;
				uint64_t a = 0, c = 0;
				for (int i = 7; i >= 0; i--) {
					a = a << 8 | q[i];
					c = c << 8 | q[8 + i];
				}
				int i = x % 4 * 4 + y % 4, half = (c >> 32 & 1 ? y : x) % 4 / 2;
				int t = table[c >> (half ? 34 : 37) & 7][c >> i & 1] * (c >> (16 + i) & 1 ? -1 : 1);
				uint32_t p = px[(h - 1 - y) * w + x];
				int most = 0, over = 0;
				for (int ch = 0; ch < 3; ch++) {
					int v = (int)(c >> (56 - 8 * ch) & 255), base;
					bool four = false;
					if (c >> 33 & 1) {
						int step = (v & 7) - (v & 4 ? 8 : 0);
						four = step == 3; /* it may have been the 4 that does not fit */
						base = (v >> 3) + (half ? step : 0);
						base = base << 3 | base >> 2;
					} else {
						base = (half ? v & 15 : v >> 4) * 17;
					}
					base += t;
					base = base < 0 ? 0 : base > 255 ? 255 : base;
					int d = abs(base - (int)(p >> (16 - 8 * ch) & 255));
					most = d > most ? d : most;
					over += d > (four ? 9 : 0);
				}
				int alpha = (int)(a >> (4 * i) & 15) * 17;
				near_ += most != 0;
				if (over != 0 || abs(alpha - (int)(p >> 24)) > 8) {
					if (bad++ < 5) {
						printf("level %d, %d,%d: %08x, colours %d off, alpha %d\n", l, x, y, (unsigned)p, most, alpha);
					}
				}
			}
		}
	}
	printf("%d wrong, %d a little\n", bad, near_);
	if (bad != 0 || near_ > W * H / 4) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @pack_urgent (2026-12-23): memory has run out: large pictures the program has just made are packed at once, also those of more
 * than 256 colours (by squares: 16x16 pixels never have more than that; one of a single colour takes a word), and show the same after it. Not the one that the waiting function works on, nor one that would
 * hardly get smaller. Hack Slash Crawl makes six sheets of 960x960 in one frame: 3.6 MB each, the sixth found no room. */
enum { URGENT_W = 330, URGENT_H = 250, URGENT_KINDS = 5, URGENT_WORK = 3 };
static BitmapData *urgentPicture[URGENT_KINDS];
static uint32_t urgentPacked;
static uint32_t urgent_pixel(int kind, int x, int y)
{
	switch (kind) {
	case 0: return 0xFF000000u | (uint32_t)(x / 6 * 40 + y / 5); /* thousands of colours, few in a square */
	case 1: return (x + y) % 9 < 4 ? 0 : 0xFF00FF00u;            /* two */
	case 2: return 0xFF000000u | (uint32_t)(y * URGENT_W + x);   /* each pixel another */
	case URGENT_WORK: return 0x80000000u | (uint32_t)(x / 8);
	default: /* a sheet of drawn figures: nothing between them, and where one is each pixel another colour */
		return (x + 11) % 90 < 40 && (y + 5) % 90 < 40 ? 0xFF000000u | (uint32_t)(y * URGENT_W + x) : 0;
	}
}
static bool urgent_room(int step)
{
	if (step != 2) {
		return false;
	}
	as3_gc_failBig = false; /* no large hole, but small ones: the packed rows are a few KB each */
	uint32_t n = BitmapData_packUrgent();
	urgentPacked += n;
	as3_gc_failBig = n == 0; /* (the old pixels' room) */
	return n > 0;
}
static TEST_NOINLINE void urgent_make(void)
{
	for (int k = 0; k < URGENT_KINDS; k++) {
		urgentPicture[k] = BitmapData_new(URGENT_W, URGENT_H, true, 0x11223344u);
		uint32_t *px = BitmapData_pixelsNow(urgentPicture[k]);
		for (int i = 0; i < URGENT_W * URGENT_H; i++) {
			px[i] = urgent_pixel(k, i % URGENT_W, i / URGENT_W);
		}
	}
}
static TEST_NOINLINE const char *urgent_ask(void)
{
	BitmapData *volatile work = urgentPicture[URGENT_WORK];
	uint32_t *volatile px = work->pixels;
	as3_gc_failBig = true;
	unsigned char *block = as3_alloc_atomic(3u << 20);
	as3_gc_failBig = false;
	if (work->pixels != px || px[9] != urgent_pixel(URGENT_WORK, 9, 0)) {
		return "the picture in work was packed";
	}
	return block[(3u << 20) - 1] == 0 ? NULL : "the block is not clear";
}
static TEST_NOINLINE void scrub_stack(void);
/* @pack_in_vain: 400 pictures and no room to pack any: a few are tried, not all, and the stack is not walked for each. Battle Panic
   packed 1187 in vain at every step, a frame of 30 s (Azahar, 2026-12-24). Nor are the pictures measured again while they do not change:
   37 MB of them at the start of a level of Happy Wheels, the same ones at each step */
static uint32_t vainTried, vainWalks, vainRows;
static bool vain_room(int step)
{
	if (step == 2 && vainTried == 0) {
		const uint32_t walks = as3_gc_stackWalks;
		as3_gc_failBig = as3_gc_failPool = true;
		BitmapData_urgentSpareGive();
		(void)BitmapData_packUrgent();
		as3_gc_failPool = false;
		vainTried = BitmapData_urgentLeft[URGENT_NO_ROOM];
		const uint32_t rows = BitmapData_fineRows;
		as3_gc_failPool = true;
		(void)BitmapData_packUrgent();
		as3_gc_failPool = false;
		vainRows = BitmapData_fineRows - rows;
		as3_gc_failBig = false;
		(void)BitmapData_packUrgent();
		vainWalks = as3_gc_stackWalks - walks;
	}
	as3_gc_failBig = step != 2;
	return step == 2;
}
static TEST_NOINLINE void vain_ask(void)
{
	as3_gc_failBig = true;
	(void)as3_alloc_atomic(3u << 20);
	as3_gc_failBig = false;
}
static int check_pack_in_vain(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 400 };
	static BitmapData *many[MANY];
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = BitmapData_packing = true;
	as3_gc_add_root(many, sizeof many);
	for (int k = 0; k < MANY; k++) {
		many[k] = BitmapData_new(90, 80, true, 0);
		uint32_t *px = BitmapData_pixelsNow(many[k]);
		for (int i = 0; i < 90 * 80; i++) px[i] = urgent_pixel(1, i % 90, i / 90);
	}
	scrub_stack();
	as3_gc_last_hook = vain_room;
	vain_ask();
	as3_gc_last_hook = NULL;
	if (vainTried == 0 || vainTried > 40 || vainWalks > MANY / 2 || vainRows > vainTried) {
		printf("%u pictures packed in vain, the stack walked %u times, %u rows measured again\n", (unsigned)vainTried, (unsigned)vainWalks, (unsigned)vainRows);
		return 1;
	}
	for (int i = 0; i < 90 * 80; i++) if (BitmapData_getPixel32(many[MANY / 2], i % 90, i / 90) != urgent_pixel(1, i % 90, i / 90)) { printf("wrong at %d\n", i); return 1; }
	printf("ok\n");
	return 0;
}
/* Waterlollies 7690: once the waiting allocation fits, leave the other sheets alone.
   As in pack_urgent, the hook restores the heap for packed rows and the next retry. */
static TEST_NOINLINE int fit_ask(void)
{
	as3_gc_failBig = true;
	unsigned char *p = as3_alloc_atomic(234580);
	as3_gc_failBig = false;
	for (size_t i = 0; i < 234580; ++i) {
		if (p[i] != 0) {
			return 1;
		}
	}
	return 0;
}
static int check_pack_fit(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = BitmapData_packing = true;
	as3_gc_add_root(urgentPicture, sizeof urgentPicture);
	urgent_make();
	scrub_stack();
	as3_gc_last_hook = urgent_room;
	int bad = fit_ask();
	as3_gc_last_hook = NULL;
	if (bad || urgentPacked != 1) {
		printf("bad block %d, %u packed for one request\n", bad, (unsigned)urgentPacked);
		return 1;
	}
	for (int k = 0; k < URGENT_KINDS; ++k) {
		for (int i = 0; i < URGENT_W * URGENT_H; ++i) {
			int x = i % URGENT_W, y = i / URGENT_W;
			if (BitmapData_getPixel32(urgentPicture[k], x, y) != urgent_pixel(k, x, y)) {
				printf("picture %d changed at %d\n", k, i);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* Releasing enough bytes need not create a usable span. The normal end-of-batch
   retry must still run. The next request must not inherit the earlier fit. */
static bool fit_refused_room(int step)
{
	if (step != 2) {
		return false;
	}
	as3_gc_failBig = false;
	as3_gc_failOver = 200000;
	urgentPacked = BitmapData_packUrgent();
	as3_gc_failOver = 0;
	return true;
}
static int check_pack_no_fit(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = BitmapData_packing = true;
	as3_gc_add_root(urgentPicture, sizeof urgentPicture);
	urgent_make();
	scrub_stack();
	as3_gc_last_hook = urgent_room;
	int bad = fit_ask();
	if (bad || urgentPacked != 1) {
		return 1;
	}
	scrub_stack();
	as3_gc_last_hook = fit_refused_room;
	bad = fit_ask();
	as3_gc_last_hook = NULL;
	if (bad || urgentPacked != 3) {
		printf("bad retry %d, %u packed after a refused fit\n", bad, (unsigned)urgentPacked);
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int check_pack_urgent(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = true;
	as3_gc_spare_alloc = huge_take, as3_gc_spare_free = huge_free, as3_gc_spare_has = huge_has;
	as3_gc_add_root(urgentPicture, sizeof urgentPicture);
	urgent_make();
	scrub_stack();
	as3_gc_last_hook = urgent_room;
	const char *wrong = urgent_ask();
	as3_gc_last_hook = NULL;
	if (wrong != NULL) {
		printf("%s\n", wrong);
		return 1;
	}
	if (urgentPacked != 3 || urgentPicture[4]->packed == NULL || urgentPicture[0]->packed == NULL || urgentPicture[1]->packed == NULL || urgentPicture[2]->pixels == NULL) {
		printf("%u packed: %d %d %d %d %d\n", (unsigned)urgentPacked, urgentPicture[0]->packed != NULL, urgentPicture[1]->packed != NULL,
			urgentPicture[2]->packed != NULL, urgentPicture[3]->packed != NULL, urgentPicture[4]->packed != NULL);
		return 1;
	}
	size_t bytes = Packed_bytes(urgentPicture[0]->packed, URGENT_W, URGENT_H);
	if (bytes > URGENT_W * URGENT_H * 4 / 10 * 6) {
		printf("%u bytes for the picture of many colours\n", (unsigned)bytes);
		return 1;
	}
	bytes = Packed_bytes(urgentPicture[4]->packed, URGENT_W, URGENT_H);
	if (bytes > URGENT_W * URGENT_H * 4 / 2) {
		printf("%u bytes for the sheet of figures\n", (unsigned)bytes);
		return 1;
	}
	/* no large one is left: the small ones, the larger of them first (Battle Panic: 438 of its 439 pictures) */
	static BitmapData *small[40];
	as3_gc_add_root(small, sizeof small);
	for (int k = 0; k < 40; k++) {
		int w = k < 20 ? 405 : 80;
		small[k] = BitmapData_new(w, 59, true, 0);
		uint32_t *px = BitmapData_pixelsNow(small[k]);
		for (int i = 0; i < w * 59; i++) px[i] = urgent_pixel(k == 7 ? 2 : k < 20 ? 4 : 1, i % w, i / w);
	}
	scrub_stack();
	BitmapData_packUrgent(); /* (the large one that was in work before) */
	bool sheets = BitmapData_sheets;
	BitmapData_sheets = false;
	uint32_t first = BitmapData_packUrgent(), then = BitmapData_packUrgent(), left = BitmapData_packUrgent();
	if (first != 19 || then != 20 || left != 0 || small[7]->pixels == NULL || BitmapData_sheets) {
		printf("small pictures: %u, then %u, then %u packed\n", (unsigned)first, (unsigned)then, (unsigned)left);
		return 1;
	}
	BitmapData_sheets = sheets;
	for (int k = 0; k < 40; k++)
		for (int i = 0, w = k < 20 ? 405 : 80; i < w * 59; i++)
			if (BitmapData_getPixel32(small[k], i % w, i / w) != urgent_pixel(k == 7 ? 2 : k < 20 ? 4 : 1, i % w, i / w)) {
				printf("small picture %d is wrong at %d\n", k, i);
				return 1;
			}
	as3_gc_collect();
	static AS3_PLAIN uint32_t part[70 * 50];
	PackedPixels from = Packed_open(urgentPicture[4]->packed, URGENT_W);
	if (Packed_onePalette(&from)) { /* (the console's textures: gpu.c) */
		printf("a picture of squares passes for one with a palette\n");
		return 1;
	}
	Packed_read(&from, 255, 187, 70, 50, part, 70);
	for (int i = 0; i < 70 * 50; i++) {
		if (part[i] != urgent_pixel(4, 255 + i % 70, 187 + i / 70) || Packed_at(&from, 255 + i % 70, 187 + i / 70) != part[i]) {
			printf("a part of the sheet is wrong at %d\n", i);
			return 1;
		}
	}
	for (int k = 0; k < URGENT_KINDS; k++) {
		for (int y = 0; y < URGENT_H; y++) {
			for (int x = 0; x < URGENT_W; x++) {
				if (BitmapData_getPixel32(urgentPicture[k], x, y) != urgent_pixel(k, x, y)) {
					printf("picture %d is wrong at %d,%d\n", k, x, y);
					return 1;
				}
			}
		}
	}
	/* written again: its own pixels */
	BitmapData_setPixel32(urgentPicture[0], 5, 5, 0xFFFFFFFFu);
	if (BitmapData_getPixel32(urgentPicture[0], 5, 5) != 0xFFFFFFFFu || BitmapData_getPixel32(urgentPicture[0], 6, 5) != urgent_pixel(0, 6, 5)) {
		printf("written after it: wrong\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @pack_again (2026-12-23, flash.h BitmapData_packAgain): pictures that were packed and then read have pixels and the packed form. No
   room for a block: the pixels go first, and not those of one that changed or that is in work. `@pack_again off`: as before it (the
   pictures of a few colours keep their pixels, the check fails). */
static bool againOff;
static uint32_t againCount;
static bool again_room(int step)
{
	const uint32_t n = step == 3 && !againOff ? BitmapData_packAgain() : 0;
	againCount += n;
	as3_gc_failBig = n == 0; /* (their pixels' room) */
	return n > 0;
}
static TEST_NOINLINE void again_make(void)
{
	for (int k = 0; k < URGENT_KINDS; k++) {
		BitmapData *bd = urgentPicture[k] = BitmapData_new(URGENT_W, URGENT_H, true, 0);
		uint32_t *px = BitmapData_pixelsNow(bd);
		for (int i = 0; i < URGENT_W * URGENT_H; i++) {
			px[i] = 0xFF000000u | (uint32_t)((i * (k + 3)) % 7 * 30);
		}
		bd->gen++;
	}
	for (int f = 0; f < 400; f++) {
		BitmapData_packIdle();
	}
	for (int k = 0; k < URGENT_KINDS; k++) {
		(void)BitmapData_pixelsNow(urgentPicture[k]);
	}
	BitmapData_setPixel32(urgentPicture[1], 3, 3, 0xFF123456u);
}
static TEST_NOINLINE bool again_ask(void)
{
	BitmapData *volatile work = urgentPicture[2];
	uint32_t *volatile px = work->pixels;
	as3_gc_failBig = true;
	unsigned char *block = as3_alloc_atomic(3u << 20);
	as3_gc_failBig = false;
	return block != NULL && work->pixels == px;
}
static int check_pack_again(int argc, char **argv)
{
	againOff = argc > 2 && strcmp(argv[2], "off") == 0;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = true;
	as3_gc_spare_alloc = huge_take, as3_gc_spare_free = huge_free, as3_gc_spare_has = huge_has;
	as3_gc_add_root(urgentPicture, sizeof urgentPicture);
	again_make();
	scrub_stack();
	as3_gc_last_hook = again_room;
	const uint32_t before = as3_gc_runs;
	const bool kept = again_ask();
	as3_gc_last_hook = NULL;
	int fails = kept ? 0 : 1;
	if (as3_gc_runs != before) {
		printf("the memory was collected for it\n"); /* 100 ms, for what is no work */
		fails++;
	}
	for (int k = 0; k < URGENT_KINDS; k++) {
		const bool packed = urgentPicture[k]->pixels == NULL && urgentPicture[k]->packed != NULL;
		if (k != URGENT_KINDS - 1 && packed != (k != 1 && k != 2)) { /* (the last one made: an old word of the stack may name it) */
			printf("picture %d is %s\n", k, packed ? "packed" : "not packed");
			fails++;
		}
		for (int i = 0; i < URGENT_W * URGENT_H; i += 7) {
			const uint32_t is = k == 1 && i == 3 * URGENT_W + 3 ? 0xFF123456u : 0xFF000000u | (uint32_t)((i * (k + 3)) % 7 * 30);
			if (BitmapData_getPixel32(urgentPicture[k], i % URGENT_W, i / URGENT_W) != is) {
				printf("picture %d is wrong at %d\n", k, i);
				fails++;
				break;
			}
		}
	}
	if (fails != 0) {
		printf("%d wrong, %u were packed again\n", fails, (unsigned)againCount);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @big_cheap: no room for a large block a moment after a collection. The engine's caches go first and not the collector again, which
   can free only what was made since; when much was made, it runs */
static void cheap_squeeze(void)
{
	as3_gc_failBig = false;
}
static int check_big_cheap(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	void (*const was)(void) = as3_gc_squeeze_hook;
	as3_gc_squeeze_hook = cheap_squeeze;
	int fails = 0;
	for (int much = 0; much < 2; much++) {
		as3_gc_collect();
		for (int k = 0; k < (much ? 60 : 1); k++) {
			(void)as3_alloc_atomic(100000);
		}
		const uint32_t before = as3_gc_runs;
		as3_gc_failBig = true;
		void *volatile block = as3_alloc_atomic(300000);
		as3_gc_failBig = false;
		const uint32_t runs = as3_gc_runs - before;
		printf("%s made since: %u collections\n", much ? "much" : "little", (unsigned)runs);
		if (block == NULL || (much ? runs == 0 : runs != 0)) {
			fails++;
		}
	}
	as3_gc_squeeze_hook = was;
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @bake_room (2026-12-24): a clip that stays still is drawn as one picture (SwfClip.bake), which only saves time. Without room for
   the picture the clip is drawn child by child, the same pixels: Immortall and Hack Slash Crawl ended for pictures of 1.4 and 0.9 MB
   that they could do without (Azahar, 64 MB). With room again the picture is made. */
static int check_bake_room(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 420, H = 140 };
	DisplayObject *clip = SwfTimeline_create(10, NULL);
	Matrix m = {4, 0, 0, 4, 3, 3};
	BitmapData *area = BitmapData_new(W, H, true, 0);
	uint32_t *px = BitmapData_pixelsNow(area), *first = as3_alloc_atomic(W * H * sizeof *first);
	int fails = 0;
	for (int part = 0; part < 2; part++) { /* no room, room */
		const int32_t was = SwfClip_bakes;
		for (int n = 0; n < 80; n++) {
			DisplayObject_layersBegin();
			BitmapData_fillRect(area, Rectangle_new(0, 0, W, H), 0);
			px = BitmapData_pixelsNow(area);
			as3_gc_failBig = part == 0 && n > 0; /* (the first draw reads the children's pictures) */
			DisplayObject_drawOnto(clip, area, true, &m, false, NULL, NULL, NULL, true);
			as3_gc_failBig = false;
			if (part == 0 && n == 0) {
				memcpy(first, px, W * H * sizeof *first);
			} else if (memcmp(first, area->pixels, W * H * sizeof *first) != 0) {
				printf("part %d, draw %d: other pixels\n", part, n);
				fails++;
				break;
			}
		}
		printf("%s: %d pictures\n", part == 0 ? "no room" : "room", (int)(SwfClip_bakes - was));
		fails += part == 0 ? SwfClip_bakes != was : SwfClip_bakes == was;
	}
	if (first[(H / 2) * W + 20] == 0) {
		printf("nothing drawn\n");
		fails++;
	}
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @kept_filter (2026-12-24, DisplayObject.bigBlur): the filtered picture of a large object is kept while memory comes and goes. It was
   made at full size with room and at half without, and the kept one was drawn with the scale of the other case: The Last of the
   Dashkin showed the whole scene at half its size in the corner of the screen (Azahar, 64 MB, frame 2600). */
/* 2026-12-24, The Last of the Dashkin: the grass in front of a scene was sharp in Azahar with 64 MB and soft on the PC. A blur asked malloc
   for two buffers of the picture's size, and without them it left the picture as it was, without a word; a shadow was not there. */
static int check_filter_no_room(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 301, H = 203 };
	static const struct { Number bx, by; int q, sx, sy, dx, dy; } K[] = {{24, 24, 1, 0, 0, 0, 0}, {5, 0, 2, 0, 0, 0, 0}, {0, 7.5, 3, 0, 0, 0, 0},
		{200, 180, 2, 0, 0, 0, 0}, {1.25, 1.25, 1, 0, 0, 0, 0}, {9, 6, 2, 7, 3, 2, 11}, {40, 300, 1, 0, 0, 0, 0}};
	int fails = 0;
	for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
		for (int kind = 0; kind < 2; kind++) { /* a blur, a shadow */
			BitmapData *pic[2];
			for (int i = 0; i < 2; i++) {
				pic[i] = BitmapData_new(W, H, true, 0);
				uint32_t *px = BitmapData_pixelsNow(pic[i]);
				for (int at = 0; at < W * H; at++) {
					int x = at % W, y = at / W;
					px[at] = x > 60 && x < 200 && y > 50 && (x / 9 + y / 7) % 3 != 0 ? (uint32_t)(at % 5 == 0 ? 0x80 : 0xFF) << 24 | (uint32_t)(x * 8 % 256) << 16 | (uint32_t)(y % 256) : 0;
				}
				as3_gc_failOver = i == 0 || kind == 1 || k == 5 ? 0 : 70000; /* (5: from another place, it needs one buffer) */
				Rectangle all = Rectangle_new(K[k].sx, K[k].sy, W, H);
				Point to = Point_new(K[k].dx, K[k].dy);
				FlashWork_fails = i != 0; /* (malloc has none, the collector finds some) */
				if (kind == 0) {
					FilterNative_blur(pic[i], pic[i], all, to, K[k].bx, K[k].by, K[k].q);
				} else {
					FilterNative_shadow(pic[i], pic[i], all, to, 0x112233, 1, K[k].bx, K[k].by, 1, K[k].q, 3, 4, false, false, false);
				}
				FlashWork_fails = 0;
				as3_gc_failOver = 0;
			}
			int n = 0;
			for (int at = 0; at < W * H; at++) {
				n += pic[0]->pixels[at] != pic[1]->pixels[at];
			}
			if (n != 0) {
				printf("%s %zu: %d pixels differ without room\n", kind == 0 ? "blur" : "shadow", k, n);
				fails++;
			}
		}
	}
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* A blur and a shadow keep the rows their window needs, not a second picture. Without room for one they went over the whole picture in
   strips of 8 columns, copied out and back: 5 of the 15 seconds in which Happy Wheels builds its level (Azahar, 64 MB, 2026-12-25).
   Their numbers: @filter_no_room, T_BlurWidths and the others */
static int check_blur_rows(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	static const Number K[][2] = {{7, 7}, {24, 24}, {4, 100}, {9, 0}, {0, 6}};
	for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
		for (int kind = 0; kind < 2; kind++) {
			BitmapData *pic = BitmapData_new(400, 300, true, 0);
			BitmapData_fillRect(pic, Rectangle_new(50, 50, 200, 100), 0xFF336699);
			(void)BitmapData_pixelsNow(pic);
			FlashWork_wholes = 0;
			Rectangle all = Rectangle_new(0, 0, 400, 300);
			if (kind == 0) {
				FilterNative_blur(pic, pic, all, Point_new(0, 0), K[k][0], K[k][1], 3);
			} else {
				FilterNative_shadow(pic, pic, all, Point_new(0, 0), 0x112233, 1, K[k][0], K[k][1], 1, 3, 3, 4, false, false, false);
			}
			if (FlashWork_wholes != 0) {
				printf("%s %zu: worked with a second picture\n", kind == 0 ? "blur" : "shadow", k);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* Same-size, same-generation bitmaps, one filter above the bitmap.
   Translation alone must reuse the local layer. A swap or alias write must
   show fresh pixels even though the filtered container did not change. */
static int check_bitmap_filter_swap(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 48, H = 45 };
	BitmapData *red = BitmapData_new(W, H, false, 0xFFFF0000u);
	BitmapData *blue = BitmapData_new(W, H, false, 0xFF0000FFu);
	Bitmap *leaf = Bitmap_new(red, "auto", false);
	Bitmap *alias = Bitmap_new(blue, "auto", false);
	Sprite *box = Sprite_new(), *holder = Sprite_new();
	DisplayObjectContainer_addChild((DisplayObjectContainer *)box, (DisplayObject *)leaf);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)holder, (DisplayObject *)box);
	As3List *filters = List_new();
	List_push(filters, any_obj(BlurFilter_new(3, 3, 1)));
	DisplayObject_set_filters((DisplayObject *)box, filters);
	BitmapData *area = BitmapData_new(96, 96, false, 0);
	const uint32_t want[] = {0xFF0000, 0xFF0000, 0xFF0000, 0x0000FF, 0x00FF00, 0xFF0000};
	BitmapData *saved = NULL;
	uint32_t revision = 0;
	for (int i = 0; i < 6; i++) {
		DisplayObject_layerFrame++;
		if (i == 1) {
			Bitmap_set_bitmapData(leaf, red);
		} else if (i == 3) {
			if (red->gen != blue->gen) {
				printf("different generations\n");
				return 1;
			}
			Bitmap_set_bitmapData(leaf, blue);
		} else if (i == 4) {
			BitmapData_fillRect(Bitmap_get_bitmapData(alias), Rectangle_new(0, 0, W, H), 0xFF00FF00u);
		} else if (i == 5) {
			Bitmap_set_bitmapData(leaf, red);
		}
		int x = i >= 2 ? 19 : 9;
		Matrix m = {1, 0, 0, 1, x, 10};
		BitmapData_fillRect(area, Rectangle_new(0, 0, 96, 96), 0);
		BitmapData_pixelsNow(area);
		DisplayObject_drawOnto((DisplayObject *)holder, area, true, &m, false, NULL, NULL, NULL, false);
		uint32_t got = BitmapData_getPixel(area, x + W / 2, 10 + H / 2);
		if (got != want[i] || !box->_filterBd) {
			printf("pass %d expected %06x got %06x cached %d\n", i, (unsigned)want[i], (unsigned)got, box->_filterBd != NULL);
			return 1;
		}
		if (i == 0) {
			saved = box->_filterBd;
			revision = saved->gen;
		} else if (i <= 2 && (saved != box->_filterBd || revision != saved->gen)) {
			printf("unnecessary rebuild at pass %d\n", i);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

static int check_kept_filter(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 720, H = 480 };
	int fails = 0;
	for (int first = 0; first < 2; first++) { /* made with room, made without */
		Sprite *box = Sprite_new();
		Graphics *g = Sprite_get_graphics(box);
		Graphics_beginFill(g, 0x0000FF, 1);
		Graphics_drawRect(g, 0, 0, W, H);
		Graphics_beginFill(g, 0xFF0000, 1);
		Graphics_drawRect(g, W / 2, H / 2, W / 2, H / 2);
		Graphics_endFill(g);
		const Number half[20] = {0.5, 0, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 0, 0.5, 0, 0, 0, 0, 0, 1, 0};
		As3List *m = List_new(), *filters = List_new();
		for (int i = 0; i < 20; i++) {
			List_push(m, any_num(half[i]));
		}
		List_push(filters, any_obj(ColorMatrixFilter_new(m)));
		DisplayObject_set_filters((DisplayObject *)box, filters);
		Sprite *holder = Sprite_new();
		DisplayObjectContainer_addChild((DisplayObjectContainer *)holder, (DisplayObject *)box);
		BitmapData *area = BitmapData_new(W, H, false, 0);
		for (int n = 0; n < 6; n++) {
			BitmapData_flushDisposed(); /* (a new frame: no room kept for a picture) */
			BitmapData_fillRect(area, Rectangle_new(0, 0, W, H), 0);
			BitmapData_pixelsNow(area); /* (one without pixels is drawn in strips) */
			as3_gc_failOver = (n >= 3) == (first == 0) ? 600u << 10 : 0;
			DisplayObject_drawOnto((DisplayObject *)holder, area, true, NULL, false, NULL, NULL, NULL, true);
			as3_gc_failOver = 0;
			const uint32_t a = BitmapData_getPixel(area, W / 2 - 20, H / 2 - 20), b = BitmapData_getPixel(area, W - 20, H - 20);
			if ((a & 0xFF) < 0x70 || (a & 0xFF) > 0x90 || a >> 16 != 0 || b >> 16 < 0x70 || b >> 16 > 0x90 || (b & 0xFF) != 0) {
				printf("made %s, draw %d: %06x and %06x\n", first == 0 ? "with room" : "without", n, (unsigned)a, (unsigned)b);
				fails++;
			}
		}
	}
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @sheets (2026-12-23, flash/bitmap_sheet.h): a large picture without pixels gets none for a small drawing once memory has run out, and shows what
   one with pixels shows; a view keeps what it saw. Hack Slash Crawl's 45 sheets of 960x960: OUT OF MEMORY with 64 MB (Azahar).
   `@sheets off`: as before it (it fails: the pictures have pixels). `@sheets fresh` (2026-12-24, Relic of War's maps): memory has
   not run out, but the picture was not shown yet: the same; once shown it is drawn into its pixels. */
enum { SHEET_W = 1000, SHEET_H = 700 };
static Sprite *sheet_figure(void)
{
	Sprite *s = Sprite_new();
	Graphics *g = Sprite_get_graphics(s);
	Graphics_beginFill(g, 0x3060C0, 0.6);
	Graphics_moveTo(g, -20.3, -8);
	Graphics_lineTo(g, 25.1, -14.4);
	Graphics_lineTo(g, 12.7, 22.9);
	Graphics_lineTo(g, -20.3, -8);
	Graphics_endFill(g);
	return s;
}

static int sheet_differ(const char *what, BitmapData *a, BitmapData *b)
{
	for (int y = 0; y < a->height; y++) {
		for (int x = 0; x < a->width; x++) {
			if (BitmapData_getPixel32(a, x, y) != BitmapData_getPixel32(b, x, y)) {
				printf("%s: %08X, not %08X, at %d,%d\n", what, (unsigned)BitmapData_getPixel32(a, x, y), (unsigned)BitmapData_getPixel32(b, x, y), x, y);
				return 1;
			}
		}
	}
	return 0;
}

static int check_sheets(int argc, char **argv)
{
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	const bool off = argc > 2 && strcmp(argv[2], "off") == 0, fresh = argc > 2 && strcmp(argv[2], "fresh") == 0;
	const bool on = !off && !fresh;
	int fails = 0;
	for (int kind = 0; kind < 2; kind++) { /* transparent, opaque */
		BitmapData *sheet = BitmapData_new(SHEET_W, SHEET_H, kind == 0, 0xFF204060u * (uint32_t)kind), *plain = BitmapData_new(SHEET_W, SHEET_H, kind == 0, 0xFF204060u * (uint32_t)kind);
		BitmapData *stamp = BitmapData_new(90, 70, true, 0), *seen[2] = {NULL, NULL};
		uint32_t *px = BitmapData_pixelsNow(stamp);
		stamp->solid = false;
		for (int i = 0; i < 90 * 70; i++) {
			px[i] = ((uint32_t)(i % 90 * 2) << 24) | (uint32_t)(i * 37 & 0xFF);
		}
		Sprite *figure = sheet_figure();
		(void)BitmapData_pixelsNow(plain);
		if (off) {
			sheet->gpuReadFrame = 1; /* (shown once) */
		}
		uint32_t r = 12345;
		for (int step = 0; step < 400; step++) {
			r = r * 1103515245u + 12345u;
			const int x = (int)(r >> 8) % (SHEET_W + 60) - 30, y = (int)(r >> 12) % (SHEET_H + 60) - 30, w = (int)(r >> 5) % 90 + 1, h = (int)(r >> 17) % 70 + 1;
			for (int k = 0; k < 2; k++) {
				BitmapData *to = k == 0 ? sheet : plain;
				BitmapData_sheets = on && k == 0;
				if (step % 3 == 0) {
					BitmapData_fillRect(to, Rectangle_new(x, y, w, h), r | 0x80000000u);
				} else if (step % 3 == 1) {
					BitmapData_copyPixels(to, stamp, Rectangle_new(0, 0, w, h), Point_new(x, y), step % 2 == 0);
				} else {
					Matrix m = {1.3, 0.2, -0.2, 1.3, x + 0.4, y + 0.7};
					DisplayObject_drawOnto((DisplayObject *)figure, to, true, &m, false, NULL, NULL, NULL, false);
				}
				if (step == 200) {
					seen[k] = BitmapData_clone(to);
				}
			}
			if (step % 100 == 99) {
				as3_gc_collect();
			}
		}
		if (sheet->pixels != NULL || sheet->packed == NULL) {
			printf("kind %d: the sheet has pixels\n", kind);
			fails++;
			continue;
		}
		const size_t bytes = Packed_bytes(sheet->packed, SHEET_W, SHEET_H);
		if (bytes > SHEET_W * SHEET_H * 4 * 2 / 3) {
			printf("kind %d: %u bytes packed\n", kind, (unsigned)bytes);
			fails++;
		}
		BitmapData_sheets = false;
		fails += sheet_differ("the view", seen[0], seen[1]);
		fails += sheet_differ("the sheet", sheet, plain);
		if (fresh) {
			/* Hack Slash Crawl's figures: a sheet that was shown, then cleared and drawn into again, with no room for all its pixels at
			   once and memory not run out before. (With room for them it has them: a part costs more) */
			for (int room = 0; room < 2; room++) {
				BitmapData *used = BitmapData_new(960, 960, kind == 0, 0xFF102030u), *whole = BitmapData_new(960, 960, kind == 0, 0xFF102030u);
				(void)BitmapData_pixelsNow(whole);
				BitmapData *stamp = BitmapData_new(60, 50, true, 0xC0FF8000u);
				bool lost = false;
				for (int step = 0; step < 5 && !lost; step++) {
					for (int k = 0; k < 2; k++) {
						BitmapData *to = k == 0 ? used : whole;
						as3_gc_failOver = k == 0 && room == 0 ? 3000000u : 0u;
						if (step == 0 || step == 3) {
							BitmapData_copyPixels(to, stamp, Rectangle_new(0, 0, 60, 50), Point_new(100 + 30 * step, 200), true);
						} else if (step == 1) {
							BitmapData_fillRect(to, Rectangle_new(0, 0, 960, 960), kind == 0 ? 0 : 0xFF445566u);
						} else if (step == 2) {
							DisplayObject_drawOnto((DisplayObject *)figure, to, true, (Matrix *)&(Matrix){2, 0, 0, 2, 300, 300}, false, NULL, NULL, NULL, false);
						} else {
							BitmapData_fillRect(to, Rectangle_new(310, 100, 300, 300), 0x80203040u);
						}
					}
					as3_gc_failOver = 0;
					if (step == 0) {
						used->gpuReadFrame = 1; /* shown, long ago */
						Gpu_frameNo += 10;
						lost = used->pixels != NULL || used->packed == NULL;
					} else if (step == 1) {
						lost = used->pixels != NULL || used->packed != NULL;
					} else {
						lost = (used->pixels != NULL) != (room == 1);
					}
					if (lost) {
						printf("kind %d, room %d, step %d: a shown sheet is kept otherwise\n", kind, room, step);
						fails++;
					}
				}
				BitmapData_sheets = false;
				used->gpuReadFrame = 0;
				fails += sheet_differ("the shown sheet", used, whole);
			}
			/* Battle Panic puts a new picture as large as the stage into a Bitmap and draws into it then (new Bitmap(bd); bd.draw(clip)): a
			   canvas for the GPU to take. With no room for its pixels it is drawn in parts, and only it */
			for (int room = 0; room < 2; room++) {
				BitmapData *shown = BitmapData_new(800, 600, kind == 0, 0), *whole = BitmapData_new(800, 600, kind == 0, 0);
				(void)BitmapData_pixelsNow(whole);
				Gpu_stageBitmap(shown);
				for (int k = 0; k < 2; k++) {
					as3_gc_failOver = k == 0 && room == 0 ? 1000000u : 0u;
					BitmapData *to = k == 0 ? shown : whole;
					DisplayObject_drawOnto((DisplayObject *)figure, to, true, (Matrix *)&(Matrix){40, 0.3, -0.3, 40, 300, 200}, false, NULL, NULL, NULL, false);
					BitmapData_fillRect(to, Rectangle_new(20, 30, 700, 200), 0x80203040u);
					as3_gc_failOver = 0;
				}
				if ((shown->pixels != NULL) != (room == 1) || BitmapData_sheets) {
					printf("kind %d, room %d: the canvas %s pixels, the others %s\n", kind, room, shown->pixels != NULL ? "has" : "has no", BitmapData_sheets ? "too" : "do");
					fails++;
				}
				BitmapData_sheets = false;
				fails += sheet_differ("the canvas", shown, whole);
			}
			/* one of 361x315, no canvas: 446 KB found no room with 17 MB free in holes (Battle Panic, Azahar, 64 MB, 2026-12-24). It is
			   drawn in parts, and only it; with room it has pixels at once, as before */
			for (int room = 0; room < 2; room++) {
				BitmapData *mid = BitmapData_new(361, 315, kind == 0, 0), *whole = BitmapData_new(361, 315, kind == 0, 0), *next = BitmapData_new(361, 315, true, 0);
				BitmapData *from = BitmapData_new(400, 330, true, 0);
				BitmapData_fillRect(from, Rectangle_new(30, 20, 300, 280), 0xC0806020u);
				(void)BitmapData_pixelsNow(from);
				(void)BitmapData_pixelsNow(whole);
				for (int k = 0; k < 2; k++) {
					as3_gc_failOver = k == 0 && room == 0 ? 200000u : 0u;
					BitmapData *to = k == 0 ? mid : whole;
					BitmapData_copyPixels(to, from, Rectangle_new(10, 5, 361, 315), Point_new(0, 0), true);
					DisplayObject_drawOnto((DisplayObject *)figure, to, true, (Matrix *)&(Matrix){9, 0.3, -0.3, 9, 100, 80}, false, NULL, NULL, NULL, false);
					BitmapData_fillRect(to, Rectangle_new(20, 30, 330, 100), 0x80203040u);
					as3_gc_failOver = 0;
				}
				BitmapData_fillRect(next, Rectangle_new(1, 1, 50, 50), 0xFFFF0000u);
				if ((mid->pixels != NULL) != (room == 1) || next->pixels == NULL || BitmapData_sheets) {
					printf("kind %d, room %d: 361x315 %s pixels, the next one %s\n", kind, room, mid->pixels != NULL ? "has" : "has no", next->pixels != NULL ? "too" : "none");
					fails++;
				}
				BitmapData_sheets = false;
				fails += sheet_differ("361x315", mid, whole);
			}
			/* 800x600 (Battle Panic): drawn over whole, a strip was more than a quarter of it; a fill, a copy over most of it; then
			   cleared whole (Hack Slash Crawl's sheets of figures): never the pixels of all of it (Azahar, 64 MB, 2026-12-24) */
			BitmapData *wide = BitmapData_new(800, 600, kind == 0, 0), *same = BitmapData_new(800, 600, kind == 0, 0), *much = BitmapData_new(700, 500, true, 0);
			uint32_t *mpx = BitmapData_pixelsNow(much);
			much->solid = false;
			for (int i = 0; i < 700 * 500; i++) {
				mpx[i] = ((uint32_t)(i / 700 / 40 * 20) << 24) | (uint32_t)(i % 700 / 50 * 3);
			}
			(void)BitmapData_pixelsNow(same);
			const Matrix over = {40, 0.3, -0.3, 40, -9.4, -8.7};
			for (int step = 0; step < 4; step++) {
				for (int k = 0; k < 2; k++) {
					BitmapData *to = k == 0 ? wide : same;
					if (step == 0) {
						DisplayObject_drawOnto((DisplayObject *)figure, to, true, (Matrix *)&over, false, NULL, NULL, NULL, false);
					} else if (step == 1) {
						BitmapData_copyPixels(to, much, Rectangle_new(3, 4, 690, 480), Point_new(20, 37), true);
					} else if (step == 2) {
						BitmapData_fillRect(to, Rectangle_new(11, 13, 700, 550), 0x80102030u);
					} else {
						BitmapData_fillRect(to, Rectangle_new(0, 0, 800, 600), 0);
					}
				}
				if (wide->pixels != NULL) {
					printf("kind %d, step %d: the wide picture has pixels\n", kind, step);
					fails++;
					break;
				}
				fails += sheet_differ("the wide picture", wide, same);
			}
			BitmapData *shown = BitmapData_new(SHEET_W, SHEET_H, kind == 0, 0);
			shown->gpuReadFrame = 1;
			BitmapData_fillRect(shown, Rectangle_new(5, 5, 9, 9), 0xFF112233u);
			if (shown->pixels == NULL) {
				printf("a picture that was shown is still written in pieces\n");
				fails++;
			}
		}
	}
	if (fails) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @sheet_whole: a figure as large as a picture of more than 4 MB, drawn into it while memory has not run out yet: the picture never
   gets pixels (strips of it do, one after another) and looks as one drawn at once. Happy Wheels draws its five backdrops so, 16 to
   27 MB each: OUT OF MEMORY at the first with 64 MB (Azahar, 2026-12-23) */
static int check_sheet_whole(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	int fails = 0;
	for (int kind = 0; kind < 3; kind++) { /* transparent, opaque, turned */
		const uint32_t back = kind == 1 ? 0xFF204060u : 0;
		BitmapData *sheet = BitmapData_new(1700, 700, kind != 1, back), *plain = BitmapData_new(1700, 700, kind != 1, back);
		(void)BitmapData_pixelsNow(plain);
		Sprite *figure = sheet_figure();
		const Matrix m = {40, kind == 2 ? 3 : 0, kind == 2 ? -3 : 0, 30, 20.4, 10.7};
		DisplayObject_drawOnto((DisplayObject *)figure, sheet, true, (Matrix *)&m, false, NULL, NULL, NULL, false);
		DisplayObject_drawOnto((DisplayObject *)figure, plain, true, (Matrix *)&m, false, NULL, NULL, NULL, false);
		if (sheet->pixels != NULL || sheet->packed == NULL) {
			printf("kind %d: the picture has pixels\n", kind);
			fails++;
		}
		uint32_t shown = 0;
		for (int y = 5; y < 700; y += 10) {
			for (int x = 5; x < 1700; x += 10) {
				shown += BitmapData_getPixel32(plain, x, y) != back;
			}
		}
		printf("kind %d: the figure is on %u of 11900 places\n", kind, (unsigned)shown);
		/* a packed picture of 300x300 over some strips: read in parts, it gets no pixels itself */
		BitmapData *face = BitmapData_new(300, 300, true, 0);
		uint32_t *fpx = BitmapData_pixelsNow(face);
		for (int i = 0; i < 300 * 300; i++) {
			fpx[i] = 0x01000000u * (uint32_t)(i / 300 % 6 * 50) + (uint32_t)(i % 300 / 7 % 5 * 40);
		}
		face->gen++;
		for (int f = 0; f < 400; f++) {
			BitmapData_packIdle();
		}
		const bool wasPacked = face->packed != NULL;
		Sprite *holder = Sprite_new();
		Bitmap *seen = Bitmap_new(face, "auto", false);
		DisplayObjectContainer_addChild((DisplayObjectContainer *)holder, (DisplayObject *)seen);
		const Matrix at = {5, 0, 0, 2, 100, 40};
		DisplayObject_drawOnto((DisplayObject *)holder, sheet, true, (Matrix *)&at, false, NULL, NULL, NULL, false);
		if (!wasPacked || face->pixels != NULL) {
			printf("kind %d: the picture drawn into it %s\n", kind, wasPacked ? "was unpacked" : "was not packed");
			fails++;
		}
		DisplayObject_drawOnto((DisplayObject *)holder, plain, true, (Matrix *)&at, false, NULL, NULL, NULL, false);
		fails += shown < 3000;
		fails += sheet_differ("the picture", sheet, plain);
	}
	if (fails) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @blur_strips: a child under a wide blur in a figure that is drawn into a picture of many strips is blurred once. Each strip blurred its
   part again, and the rows around it: 38 blurs for five clouds of Happy Wheels' backdrops, 5 of the 15 seconds in which it builds a level
   (Azahar, 64 MB, 2026-12-25). It looks as one that is blurred at its size */
static uint32_t small_far(const char *what, const BitmapData *a, const BitmapData *b);
static int check_blur_strips(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData *sheet = BitmapData_new(1700, 700, true, 0), *plain = BitmapData_new(1700, 700, true, 0);
	(void)BitmapData_pixelsNow(plain);
	Sprite *figure = sheet_figure();
	Sprite *cloud = Sprite_new();
	Graphics *g = Sprite_get_graphics(cloud);
	Graphics_beginFill(g, 0x3366CC, 1);
	Graphics_drawRect(g, 4, 3, 9, 14);
	Graphics_endFill(g);
	As3List *with = List_new();
	List_push(with, any_obj(BlurFilter_new(30, 30, 3)));
	DisplayObject_set_filters((DisplayObject *)cloud, with);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)figure, (DisplayObject *)cloud);
	const Matrix m = {40, 0, 0, 30, 20.4, 10.7};
	FlashWork_blurred = 0;
	DisplayObject_drawOnto((DisplayObject *)figure, sheet, true, (Matrix *)&m, false, NULL, NULL, NULL, false);
	const uint32_t strips = FlashWork_blurred;
	DisplayObject_drawOnto((DisplayObject *)figure, plain, true, (Matrix *)&m, false, NULL, NULL, NULL, false);
	const uint32_t object = (9 * 40 + 90) * (14 * 30 + 90);
	printf("blurred in strips: %u thousandths of the object's pixels\n", (unsigned)(strips / (object / 1000)));
	if (sheet->pixels != NULL || strips == 0 || strips > object / 2) {
		return 1;
	}
	if (small_far("the picture", sheet, plain) > 60) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @sheet_small: a screen that shows 0.4 pixels for one of the stage. A picture of 1701x701 that the program draws is kept at half its
   size (flash.h BitmapData.small): shown at 0.4 by a Bitmap and as a fill it looks like the whole one, a pixel that is read is right,
   and what is written after that as well */
static TEST_NOINLINE uint32_t small_far(const char *what, const BitmapData *a, const BitmapData *b)
{
	uint64_t sum = 0;
	for (int y = 0; y < a->height; y++) {
		for (int x = 0; x < a->width; x++) {
			const uint32_t p = BitmapData_getPixel32(a, x, y), q = BitmapData_getPixel32(b, x, y);
			for (int s = 0; s < 32; s += 8) {
				sum += (uint32_t)abs((int)(p >> s & 255) - (int)(q >> s & 255));
			}
		}
	}
	const uint32_t far = (uint32_t)(sum * 100 / 4 / ((uint64_t)a->width * (uint64_t)a->height));
	printf("%s: %u hundredths of a step a channel apart\n", what, (unsigned)far);
	return far;
}
static int check_sheet_small(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	int fails = 0;
	for (int kind = 0; kind < 2; kind++) { /* transparent, opaque */
		const uint32_t back = kind == 1 ? 0xFF204060u : 0;
		BitmapData *sheet = BitmapData_new(1701, 701, kind == 0, back), *plain = BitmapData_new(1701, 701, kind == 0, back);
		(void)BitmapData_pixelsNow(plain);
		Sprite *figure = sheet_figure();
		BitmapData_screenFit = 0.4;
		for (int n = 0; n < 2; n++) { /* twice: the second goes onto the first */
			const Matrix m = {n == 0 ? 40 : 9, 0, 0, n == 0 ? 30 : 9, 20.4 + 300 * n, 10.7 + 200 * n};
			DisplayObject_drawOnto((DisplayObject *)figure, sheet, true, (Matrix *)&m, false, NULL, NULL, NULL, false);
			DisplayObject_drawOnto((DisplayObject *)figure, plain, true, (Matrix *)&m, false, NULL, NULL, NULL, false);
		}
		if (sheet->pixels != NULL || sheet->packed != NULL || !sheet->away) {
			printf("kind %d: the picture has its whole size\n", kind);
			fails++;
		}
		BitmapData *view[2][2];
		for (int k = 0; k < 2; k++) {
			BitmapData *of = k == 0 ? sheet : plain;
			view[k][0] = BitmapData_new(681, 281, false, 0xFF808080u);
			view[k][1] = BitmapData_new(681, 281, false, 0xFF808080u);
			const Matrix at = {0.4, 0, 0, 0.4, 0, 0};
			BitmapData_draw(view[k][0], of, &at, NULL, NULL, NULL, true);
			Sprite *s = Sprite_new();
			Graphics *g = Sprite_get_graphics(s);
			Matrix put = Matrix_new();
			put.tx = 30;
			Graphics_beginBitmapFill(g, of, &put, true, true);
			Graphics_drawRect(g, 30, 0, 1600, 701);
			Graphics_endFill(g);
			DisplayObject_drawOnto((DisplayObject *)s, view[k][1], true, (Matrix *)&at, false, NULL, NULL, NULL, false);
		}
		fails += small_far("as a Bitmap", view[0][0], view[1][0]) > 300;
		fails += small_far("as a fill", view[0][1], view[1][1]) > 300;
		if (!sheet->away && fails == 0) {
			printf("kind %d: shown, it got its whole size\n", kind);
			fails++;
		}
		fails += small_far("read", sheet, plain) > 400;
		BitmapData_fillRect(sheet, Rectangle_new(100, 100, 50, 50), 0xFF00FF00u);
		if (BitmapData_getPixel32(sheet, 120, 120) != 0xFF00FF00u || sheet->away) {
			printf("kind %d: written after it: wrong\n", kind);
			fails++;
		}
		/* a copy of one that was never read */
		BitmapData *other = BitmapData_new(1701, 701, kind == 0, back), *part = BitmapData_new(300, 200, true, 0), *is = BitmapData_new(300, 200, true, 0);
		const Matrix m = {40, 0, 0, 30, 20.4, 10.7};
		DisplayObject_drawOnto((DisplayObject *)figure, other, true, (Matrix *)&m, false, NULL, NULL, NULL, false);
		BitmapData_copyPixels(part, other, Rectangle_new(700, 80, 300, 100), Point_new(0, 0), false);
		BitmapData_copyPixels(is, plain, Rectangle_new(700, 80, 300, 100), Point_new(0, 0), false);
		fails += small_far("copied", part, is) > 400;
		BitmapData_screenFit = 1;
	}
	if (fails) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @bitmap_store (2026-12-24, flash/bitmap_store.h): when nothing else is left to let go, pictures the program made go to the card and come
   back the same, in each way they are held; one that did not change goes again without writing; what lies over the whole of one that is
   away stays; and a block without room gets there (step 4). Battle Panic draws 2000 pictures as it starts: 64 MB ended at frame 246 */
enum { STORED = 12, STORED_W = 70, STORED_H = 50 }; /* (small ones, as a figure's frames) */
static BitmapData *stored[STORED];
static uint32_t stored_colour(int i, int32_t x, int32_t y)
{
	const uint32_t k = (uint32_t)(y * STORED_W + x);
	switch (i % 3) {
	case 0: /* too many colours to be packed */
		return 0xFF000000u | ((k + (uint32_t)i) * 2654435761u >> 8);
	case 1: /* few in all */
		return 0xFF000000u | ((k / 7 + (uint32_t)i) % 5) * 0x203040u;
	default: /* few in each square */
		return 0xFF000000u | (uint32_t)(x / 16) << 16 | (uint32_t)(y / 16) << 8 | (uint32_t)(i + (x & 3) * 16);
	}
}
static bool stored_right(const char *when, int i, uint32_t first)
{
	for (int32_t y = 0; y < STORED_H; y++) {
		for (int32_t x = 0; x < STORED_W; x++) {
			const uint32_t want = x + y == 0 ? first : stored_colour(i, x, y), got = BitmapData_getPixel32(stored[i], x, y);
			if (got != want) {
				printf("%s: picture %d at %d, %d: %08x, not %08x\n", when, i, (int)x, (int)y, (unsigned)got, (unsigned)want);
				return false;
			}
		}
	}
	return true;
}
static int storedSteps;
static void **storedSmall;
static bool stored_room(int step)
{
	if (step != 4) {
		return false;
	}
	storedSteps++;
	as3_gc_failBig = as3_gc_failPool = false;
	return BitmapData_storeUrgent(1 << 20) > 0;
}
static int check_bitmap_store(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(stored, sizeof stored);
	as3_gc_add_root(&storedSmall, sizeof storedSmall);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData_storeBegin();
	for (int i = 0; i < STORED; i++) {
		stored[i] = BitmapData_new(STORED_W, STORED_H, true, 0);
		for (int32_t k = 0; k < STORED_W * STORED_H; k++) {
			BitmapData_setPixel32(stored[i], k % STORED_W, k / STORED_W, stored_colour(i, k % STORED_W, k / STORED_W));
		}
		if (i == STORED / 2) {
			(void)BitmapData_packUrgent(); /* the first ones packed in squares, the last as pixels */
		}
	}
	/* each was looked at by a view that is gone: that keeps none of them here */
	for (int i = 0; i < STORED; i++) {
		BitmapData *view = BitmapData_new(STORED_W, STORED_H, true, 0);
		BitmapData_copyPixels(view, stored[i], Rectangle_new(0, 0, STORED_W, STORED_H), Point_new(0, 0), false);
		if (view->viewPixels == NULL) {
			printf("picture %d: no view was made\n", i);
			return 1;
		}
		BitmapData_dispose(view);
	}
	uint32_t gens[STORED];
	bool packed[STORED];
	int kinds[2] = {0, 0};
	for (int i = 0; i < STORED; i++) {
		gens[i] = stored[i]->gen, packed[i] = stored[i]->packed != NULL;
		kinds[packed[i]]++;
	}
	if (kinds[0] == 0 || kinds[1] == 0) {
		printf("not of both kinds: %d %d\n", kinds[0], kinds[1]);
		return 1;
	}
	scrub_stack();
	for (int turn = 0; turn < 3; turn++) {
		const uint32_t before = BitmapData_storeWrites, gone = BitmapData_storeUrgent(64 << 20);
		as3_gc_collect();
		const uint32_t wrote = BitmapData_storeWrites - before, want = turn == 0 ? STORED : turn == 1 ? 0 : 1;
		if (gone != STORED || wrote != want) {
			printf("turn %d: %u went, %u were written\n", turn, (unsigned)gone, (unsigned)wrote);
			return 1;
		}
		for (int i = 0; i < STORED; i++) {
			if (!stored[i]->away || stored[i]->pixels != NULL || stored[i]->packed != NULL || BITMAP_ONE_COLOUR(stored[i])) {
				printf("turn %d: picture %d is still here\n", turn, i);
				return 1;
			}
		}
		for (int i = 0; i < STORED; i++) {
			if (!stored_right("read back", i, turn == 2 && i == 4 ? 0xFF123456u : stored_colour(i, 0, 0))) {
				return 1;
			}
			if (stored[i]->away || (turn < 2 && (stored[i]->gen != gens[i] || (stored[i]->packed != NULL) != packed[i]))) {
				printf("turn %d: picture %d came back as another\n", turn, i);
				return 1;
			}
		}
		if (turn == 1) {
			BitmapData_setPixel32(stored[4], 0, 0, 0xFF123456u);
		}
	}
	/* over the whole of one that is away: a fill, and a copy, which is a view of the other's pixels */
	BitmapData *other = BitmapData_new(STORED_W * 2, STORED_H, true, 0);
	BitmapData_fillRect(other, Rectangle_new(3, 3, 200, 50), 0xFF00AA00u);
	(void)BitmapData_storeUrgent(64 << 20);
	BitmapData_fillRect(stored[0], Rectangle_new(0, 0, STORED_W, STORED_H), 0xFF0000FFu);
	BitmapData_copyPixels(stored[1], other, Rectangle_new(0, 0, STORED_W, STORED_H), Point_new(0, 0), false);
	BitmapData_copyPixels(stored[2], other, Rectangle_new(0, 0, STORED_W, STORED_H), Point_new(0, 0), false);
	(void)BitmapData_pixelsNow(stored[0]);
	(void)BitmapData_pixelsNow(stored[1]);
	(void)BitmapData_pixelsNow(stored[2]);
	if (BitmapData_getPixel32(stored[0], 9, 9) != 0xFF0000FFu || BitmapData_getPixel32(stored[1], 9, 9) != 0xFF00AA00u ||
		BitmapData_getPixel32(stored[2], 9, 9) != 0xFF00AA00u || BitmapData_getPixel32(stored[2], 1, 1) != 0) {
		printf("the old picture lies over the new one\n");
		return 1;
	}
	/* one that a view does look at: it stays while others give enough, and goes with the view when they do not */
	BitmapData *view = BitmapData_new(STORED_W, STORED_H, true, 0);
	BitmapData_copyPixels(view, stored[6], Rectangle_new(0, 0, STORED_W, STORED_H), Point_new(0, 0), false); /* (it is away: read for this) */
	if (BitmapData_getPixel32(view, 7, 7) != stored_colour(6, 7, 7)) {
		printf("a copy out of one that is away: wrong\n");
		return 1;
	}
	(void)BitmapData_getPixel32(stored[6], 0, 0);
	BitmapData_dispose(view);
	view = BitmapData_new(STORED_W, STORED_H, true, 0);
	BitmapData_copyPixels(view, stored[6], Rectangle_new(0, 0, STORED_W, STORED_H), Point_new(0, 0), false);
	(void)BitmapData_getPixel32(stored[7], 0, 0);
	(void)BitmapData_storeUrgent(1);
	as3_gc_collect();
	if (stored[6]->away || view->away) {
		printf("a picture went though a view looks at it, and others were there\n");
		return 1;
	}
	scrub_stack();
	(void)BitmapData_storeUrgent(64 << 20);
	as3_gc_collect();
	if (!stored[6]->away || !view->away) {
		printf("a picture and its view hold each other\n");
		return 1;
	}
	if (BitmapData_getPixel32(view, 7, 7) != stored_colour(6, 7, 7) || BitmapData_getPixel32(stored[6], 7, 7) != stored_colour(6, 7, 7)) {
		printf("a picture and its view came back wrong\n");
		return 1;
	}
	BitmapData_dispose(view);
	/* no room: a large block, and a small one */
	bool (*hook)(int) = as3_gc_last_hook;
	as3_gc_last_hook = stored_room;
	for (int small = 0; small < 2; small++) {
		for (int i = 3; i < STORED; i++) {
			(void)BitmapData_getPixel32(stored[i], 0, 0);
		}
		storedSteps = 0;
		if (small) {
			storedSmall = as3_gc_alloc(200000 * sizeof *storedSmall, 0);
			for (int n = 0; n < 200000 && storedSteps == 0; n++) { /* (all kept: else a collection makes the room) */
				as3_gc_failPool = as3_gc_failBig = true;
				void *p = as3_gc_alloc(48, 0);
				AS3_STORE_WB(void *, storedSmall[n], p);
			}
		} else {
			as3_gc_failBig = true;
			(void)as3_alloc_atomic(3 << 20);
		}
		as3_gc_failBig = as3_gc_failPool = false;
		int gone = 0; /* (a register or the stack may still name one or two) */
		for (int i = 3; i < STORED; i++) {
			gone += stored[i]->away;
		}
		if (storedSteps != 1 || gone < STORED - 3 - 4) {
			printf("%s block: asked %d times, the pictures are still here\n", small ? "small" : "large", storedSteps);
			return 1;
		}
	}
	as3_gc_last_hook = hook;
	for (int i = 3; i < STORED; i++) {
		if (!stored_right("at the end", i, i == 4 ? 0xFF123456u : stored_colour(i, 0, 0))) {
			return 1;
		}
	}
	BitmapData_storeBegin();
	printf("ok\n");
	return 0;
}

/* @store_many (2026-12-24): pieces.h: the 2600th picture still comes into the list of those that can go to the card, and finds a place in its file,
   when no large piece of memory is left. Both lists doubled: past 2048 pictures nothing went any more (Battle Panic, Azahar, 64 MB) */
static int check_store_many(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 2600, SIDE = 24 };
	static BitmapData *many[MANY];
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(many, sizeof many);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData_storeBegin();
	as3_gc_tableMost = 2048u * sizeof(void *) + 64; /* no larger piece of memory is left */
	for (int i = 0; i < MANY; i++) {
		many[i] = BitmapData_new(SIDE, SIDE, true, 0);
		for (int k = 0; k < SIDE; k++) {
			BitmapData_setPixel32(many[i], k, k, 0xFF000000u + (uint32_t)(i * 31 + k));
		}
	}
	scrub_stack();
	const uint32_t gone = BitmapData_storeUrgent(64 << 20);
	as3_gc_tableMost = 0;
	if (gone < MANY - 1) {
		printf("%u of %d went to the card\n", (unsigned)gone, MANY);
		return 1;
	}
	for (int i = 0; i < MANY; i++) {
		for (int k = 0; k < SIDE; k += SIDE - 1) {
			if (BitmapData_getPixel32(many[i], k, k) != 0xFF000000u + (uint32_t)(i * 31 + k)) {
				printf("picture %d came back as another\n", i);
				return 1;
			}
		}
	}
	BitmapData_storeBegin();
	printf("ok\n");
	return 0;
}

static uint32_t rows_colour(int which, int32_t x, int32_t y)
{
	return 0xFF000000u | (((uint32_t)(y * 800 + x) + (uint32_t)which * 77u) * 2654435761u >> 8);
}
/* @store_stays (2027-01-01): the pictures a program uses in every frame came back from the card and went there again in the next frame: 50 of them
   a frame, 70 ms each, 4 s of a frame of 4.4 (Hack Slash Crawl, Azahar, 64 MB). One that came back stays a while, the others go first; and a
   picture of many rows is read on, not looked for row by row */
static int check_store_stays(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { USED = 10, FRAMES = 100, SIDE = 100 };
	static BitmapData *used[USED], *others[FRAMES], *wide;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(used, sizeof used);
	as3_gc_add_root(others, sizeof others);
	as3_gc_add_root(&wide, sizeof wide);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData_storeBegin();
	for (int i = 0; i < USED; i++) {
		used[i] = BitmapData_new(SIDE, SIDE, true, 0);
		for (int k = 0; k < SIDE * SIDE; k++) { BitmapData_setPixel32(used[i], k % SIDE, k / SIDE, rows_colour(i, k % SIDE, k / SIDE)); }
	}
	scrub_stack();
	if (BitmapData_storeUrgent(64 << 20) < USED) { printf("the pictures did not go to the card\n"); return 1; }
	for (int i = 0; i < USED; i++) { (void)BitmapData_pixelsNow(used[i]); }
	const uint32_t frame = Gpu_frameNo;
	int again = 0, gone = 0;
	for (int f = 0; f < FRAMES; f++) {
		Gpu_frameNo++;
		others[f] = BitmapData_new(SIDE, SIDE, true, 0); /* made, and not looked at again */
		for (int k = 0; k < SIDE * SIDE; k++) { BitmapData_setPixel32(others[f], k % SIDE, k / SIDE, rows_colour(f + 50, k % SIDE, k / SIDE)); }
		scrub_stack();
		gone += (int)BitmapData_storeUrgent(SIDE * SIDE * 4 * 2); /* (a little more than there is to go) */
		for (int i = 0; i < USED; i++) {
			again += used[i]->away;
			if (BitmapData_pixelsNow(used[i])[SIDE + 7] != rows_colour(i, 7, 1)) { printf("picture %d came back as another\n", i); return 1; }
		}
	}
	if (gone < FRAMES / 2 || again > FRAMES / 10) { printf("%d pictures went, %d times one that is used in every frame\n", gone, again); return 1; }
	/* nothing else is left: some of them go after all */
	(void)BitmapData_storeUrgent(64 << 20);
	again = 0;
	for (int i = 0; i < USED; i++) { again += used[i]->away; }
	if (again == 0) { printf("none of the used ones goes when there is nothing else\n"); return 1; }
	Gpu_frameNo = frame;
	wide = BitmapData_new(900, 900, true, 0);
	for (int k = 0; k < 900 * 900; k++) { BitmapData_setPixel32(wide, k % 900, k / 900, 0xFF000000u + (uint32_t)((k % 900 / 30 + k / 900 / 30) % 7)); }
	BITMAP_WRITTEN(wide);
	scrub_stack();
	(void)BitmapData_packUrgent();
	if (wide->packed == NULL || (wide->packed[0] & PACKED_FINE) == 0) { printf("not packed in rows of squares\n"); return 1; }
	(void)BitmapData_storeUrgent(64 << 20);
	const uint32_t before = BitmapData_storeSeeks;
	if (!wide->away || BitmapData_getPixel32(wide, 50, 60) != 0xFF000000u + (50 / 30 + 60 / 30) % 7 || BitmapData_getPixel32(wide, 899, 899) != 0xFF000000u + (29 + 29) % 7) { printf("the wide one is not as it was\n"); return 1; }
	if (BitmapData_storeSeeks - before > 8) { printf("%u moves in the file for one picture\n", (unsigned)(BitmapData_storeSeeks - before)); return 1; }
	BitmapData_storeBegin();
	printf("ok\n");
	return 0;
}

/* @store_rows (2026-12-24, flash/bitmap_store.h store_back_rows): a canvas of 800x600 in many colours is on the card, and no block of its
   size is left: it comes back in rows of squares, as what is copied from and as what is copied onto */
static int check_store_rows(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	static BitmapData *two[2];
	as3_gc_add_root(two, sizeof two);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData_storeBegin();
	for (int turn = 0; turn < 2; turn++) { /* the whole canvas is replaced; only a part of it */
		for (int i = 0; i < 2; i++) {
			two[i] = BitmapData_new(800, 600, false, 0);
			uint32_t *px = BitmapData_pixelsNow(two[i]);
			for (int32_t k = 0; k < 800 * 600; k++) {
				px[k] = rows_colour(i, k % 800, k / 800);
			}
			two[i]->solid = false;
			BITMAP_WRITTEN(two[i]);
		}
		scrub_stack();
		(void)BitmapData_storeUrgent(64 << 20); /* (the pictures of the turn before may go too) */
		if (!two[0]->away || !two[1]->away) {
			printf("turn %d: the pictures did not go to the card\n", turn);
			return 1;
		}
		as3_gc_collect();
		as3_gc_failOver = 400000;
		const int32_t dx = turn == 0 ? 0 : 300, dy = turn == 0 ? 0 : 205;
		BitmapData_copyPixels(two[0], two[1], Rectangle_new(0, 0, 800, 600), Point_new(dx, dy), false);
		as3_gc_failOver = 0;
		for (int32_t y = 0; y < 600; y++) {
			for (int32_t x = 0; x < 800; x++) {
				const uint32_t want = x >= dx && y >= dy ? rows_colour(1, x - dx, y - dy) : rows_colour(0, x, y), got = BitmapData_getPixel32(two[0], x, y);
				if (got != want || BitmapData_getPixel32(two[1], x, y) != rows_colour(1, x, y)) {
					printf("turn %d: wrong at %d,%d: %08x, not %08x\n", turn, (int)x, (int)y, (unsigned)got, (unsigned)want);
					return 1;
				}
			}
		}
		if (two[0]->pixels != NULL || two[1]->pixels != NULL) {
			printf("turn %d: a whole block was made\n", turn);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @view_store (2026-12-24): a picture cut out of a larger one that was disposed since is a view that alone holds the larger one's block: it
   goes to the card as its own part, and the block is free. Battle Panic had 936 of them, 7 MB, as it ran out of memory (Azahar, 64 MB).
   Out of pixels and out of a packed block, twice */
static int check_view_store(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(stored, sizeof stored);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData_storeBegin();
	for (int i = 0; i < STORED; i++) {
		BitmapData *large = BitmapData_new(120, 100, true, 0);
		for (int32_t k = 0; k < STORED_W * STORED_H; k++) {
			BitmapData_setPixel32(large, 40 + k % STORED_W, 30 + k / STORED_W, stored_colour(i, k % STORED_W, k / STORED_W));
		}
		if (i % 2 == 0) {
			(void)BitmapData_packUrgent();
		}
		stored[i] = BitmapData_new(STORED_W, STORED_H, true, 0);
		BitmapData_copyPixels(stored[i], large, Rectangle_new(40, 30, STORED_W, STORED_H), Point_new(0, 0), false);
		BitmapData_dispose(large);
		if (stored[i]->viewPixels == NULL) {
			printf("picture %d is no view\n", i);
			return 1;
		}
	}
	scrub_stack();
	as3_gc_collect();
	const uint32_t held = as3_gc_lastLiveKB;
	for (int turn = 0; turn < 2; turn++) {
		(void)BitmapData_storeUrgent(64 << 20);
		scrub_stack();
		as3_gc_collect();
		int gone = 0;
		for (int i = 0; i < STORED; i++) {
			gone += stored[i]->away;
		}
		if (gone < STORED - 1 || as3_gc_lastLiveKB + 200 > held) {
			printf("turn %d: %d of %d went, %u KB live of %u\n", turn, gone, STORED, (unsigned)as3_gc_lastLiveKB, (unsigned)held);
			return 1;
		}
		for (int i = 0; i < STORED; i++) {
			if (!stored_right("a view read back", i, stored_colour(i, 0, 0))) {
				return 1;
			}
		}
	}
	BitmapData_storeBegin();
	printf("ok\n");
	return 0;
}

/* @still_picture: a picture of the program's own that went to the card and came back is as still as one of a file, until it is written */
static int check_still_picture(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(stored, sizeof stored);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData_storeBegin();
	for (int i = 0; i < 6; i++) {
		stored[i] = BitmapData_new(STORED_W, STORED_H, true, 0);
		for (int32_t k = 0; k < STORED_W * STORED_H; k++) {
			BitmapData_setPixel32(stored[i], k % STORED_W, k / STORED_W, stored_colour(i, k % STORED_W, k / STORED_W));
		}
	}
	const bool before = BitmapData_still(stored[2]);
	scrub_stack();
	(void)BitmapData_storeUrgent(64 << 20);
	const bool away = BitmapData_still(stored[2]);
	if (!stored_right("read back", 2, stored_colour(2, 0, 0))) { return 1; }
	const bool back = BitmapData_still(stored[2]);
	BitmapData_setPixel32(stored[2], 3, 3, 0xFF123456u);
	const bool written = BitmapData_still(stored[2]);
	BitmapData_storeBegin();
	if (before || !away || !back || written) { printf("still: %d before, %d away, %d back, %d written\n", before, away, back, written); return 1; }
	printf("ok\n");
	return 0;
}

/* @dispose_at_once (2026-12-24): a picture that nothing recorded in this frame draws gives its pixels back when it is disposed, not at the next
   frame. Battle Panic makes some 2000 pictures in one frame, each through a larger one that it disposes: 14 MB of those waited when a
   64 MB console's memory ended. One that a command draws still waits */
static int check_dispose_at_once(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData *screen = BitmapData_new(400, 240, true, 0), *drawn = BitmapData_new(200, 100, true, 0xFFFF0000u);
	BitmapData_setPixel32(drawn, 0, 0, 0xFF00FF00u);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	int fails = 0;
	for (int k = 0; k < 3; k++) { /* pixels, one colour, drawn from by the CPU */
		BitmapData *made = BitmapData_new(200, 150, true, 0xFF102030u), *small = BitmapData_new(150, 60, true, 0);
		if (k != 1) {
			BitmapData_setPixel32(made, 5, 5, 0xFFABCDEFu);
		}
		if (k == 2) {
			BitmapData_copyPixels(small, made, Rectangle_new(2, 2, 150, 60), Point_new(0, 0), false);
		}
		BitmapData_dispose(made);
		if (made->width != 0 || made->height != 0) {
			printf("kind %d: its pixels wait for the next frame\n", k);
			fails++;
		}
		if (k == 2 && (BitmapData_getPixel32(small, 3, 3) != 0xFFABCDEFu || BitmapData_getPixel32(small, 9, 9) != 0xFF102030u)) {
			printf("the picture copied out of it went as well\n");
			fails++;
		}
	}
	BitmapData_copyPixels(screen, drawn, Rectangle_new(0, 0, 200, 100), Point_new(10, 10), false);
	BitmapData_dispose(drawn);
	Gpu_recording = false;
	if (drawn->width != 200 || drawn->pixels == NULL) {
		printf("one that is still to be drawn went\n");
		fails++;
	}
	Gpu_playSoftware(&Gpu_list, screen, false);
	if (BitmapData_getPixel32(screen, 10, 10) != 0xFF00FF00u || BitmapData_getPixel32(screen, 50, 50) != 0xFFFF0000u) {
		printf("it was not drawn\n");
		fails++;
	}
	Gpu_beginFrame(screen);
	if (drawn->width != 0) {
		printf("it stayed after its frame\n");
		fails++;
	}
	if (fails) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @jpeg <dir> (run_tests.py jpeg_cases): every file read by flash/jpeg_decode.inc against Pillow's pixels: colour planes of the
 * picture's size and smaller ones, grey, restart markers, and the same coefficients sent progressively (refused before
 * 2026-12-24). A CMYK file is refused. A file that is cut off or damaged never reads or writes outside its blocks (the address
 * sanitizer's run), and shows a picture of its size when its picture data had begun. */
static BitmapData *jpeg_of(const unsigned char *bytes, size_t n)
{
	As3Bytes *b = As3Bytes_new();
	As3Bytes_set_length(b, (uint32_t)n);
	for (size_t i = 0; i < n; i++) {
		As3Bytes_set(b, (int32_t)i, bytes[i]);
	}
	return NativePicture_decodeJpeg(b);
}

static int check_jpeg(int argc, char **argv)
{
	if (argc < 3) {
		return 3;
	}
	int bad = 0, k;
	BitmapData *before = NULL;
	for (k = 0;; k++) {
		char p[600];
		size_t n, rn;
		snprintf(p, sizeof p, "%s/%d.jpg", argv[2], k);
		unsigned char *file = read_all(p, &n);
		if (file == NULL) {
			break;
		}
		snprintf(p, sizeof p, "%s/%d.raw", argv[2], k);
		unsigned char *raw = read_all(p, &rn);
		snprintf(p, sizeof p, "%s/%d.same", argv[2], k);
		unsigned char *same = read_all(p, &rn);
		BitmapData *bd = jpeg_of(file, n);
		if (raw == NULL && same == NULL) {
			if (bd != NULL) {
				printf("case %d: not refused\n", k), bad++;
			}
		} else if (bd == NULL) {
			printf("case %d: not read\n", k), bad++;
		} else if (same != NULL) {
			int differ = 0;
			for (int i = 0; before != NULL && i < bd->width * bd->height; i++) {
				differ += BitmapData_getPixel32(bd, i % bd->width, i / bd->width) != BitmapData_getPixel32(before, i % bd->width, i / bd->width);
			}
			if (before == NULL || bd->width != before->width || bd->height != before->height || differ != 0) {
				printf("case %d: %d pixels are not those of the case before it\n", k, differ), bad++;
			}
		} else {
			int32_t head[4];
			memcpy(head, raw, sizeof head);
			int largest = 0;
			double sum = 0;
			for (int i = 0; bd->width == head[0] && bd->height == head[1] && i < head[0] * head[1]; i++) {
				uint32_t c = BitmapData_getPixel32(bd, i % head[0], i / head[0]);
				for (int s = 0; s < 3; s++) {
					int d = abs((int)((c >> (16 - 8 * s)) & 255) - raw[16 + i * 3 + s]);
					largest = d > largest ? d : largest, sum += d;
				}
			}
			double average = sum / (head[0] * head[1] * 3.0);
			printf("case %d: largest difference %d, average %.3f\n", k, largest, average);
			if (bd->width != head[0] || bd->height != head[1] || largest > head[2] || average * 100 > head[3]) {
				printf("case %d: wrong\n", k), bad++;
			}
			before = bd;
		}
		for (size_t cut = 0; cut < n && bd != NULL; cut += 1 + n / 60) {
			BitmapData *part = jpeg_of(file, cut);
			if (part != NULL ? part->width != bd->width || part->height != bd->height : cut > n - n / 60) {
				printf("case %d cut at %u: wrong\n", k, (unsigned)cut), bad++;
			}
		}
		uint32_t seed = 12345;
		for (int round = 0; round < 200; round++) {
			unsigned char *broken = malloc(n);
			memcpy(broken, file, n);
			for (int i = 0; i < 4; i++) {
				seed = seed * 1664525u + 1013904223u;
				broken[(seed >> 8) % (i % 2 ? n : (n < 700 ? n : 700))] = (unsigned char)(seed >> 3);
			}
			if (broken[0] == 0xFF && broken[1] == 0xD8) {
				jpeg_of(broken, n);
			}
			free(broken);
		}
		free(file), free(raw), free(same);
	}
	if (bad || k < 5) {
		return 1;
	}
	printf("ok (%d files)\n", k);
	return 0;
}

/* @sheet_format (2026-12-24): a large packed picture of few colours (a byte a pixel, no fine squares) that is drawn into when there is no
   room for its pixels gets fine squares first and is written in parts: Battle Panic's canvas of 800x600 asked for 1875 KB in one piece
   and ended the game with 15 MB free in holes (Azahar, 64 MB) */
static int check_sheet_format(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData *canvas = BitmapData_new(800, 600, false, 0xFFFFFFFFu), *same = BitmapData_new(800, 600, false, 0xFFFFFFFFu);
	BitmapData *figure = BitmapData_new(40, 30, true, 0);
	BitmapData_fillRect(figure, Rectangle_new(5, 5, 20, 20), 0xFF336699u);
	for (int which = 0; which < 2; which++) {
		uint32_t *px = BitmapData_pixelsNow(which ? same : canvas);
		for (int32_t k = 0; k < 800 * 600; k++) {
			px[k] = 0xFF000000u | (uint32_t)((k * 7 + k / 800 * 13) % 200) * 0x010203u;
		}
		(which ? same : canvas)->solid = false;
		BITMAP_WRITTEN(which ? same : canvas);
	}
	for (int i = 0; i < 100000 && canvas->packed == NULL; i++) {
		BitmapData_packIdle();
	}
	if (canvas->packed == NULL || (canvas->packed[0] & PACKED_FINE) != 0) {
		printf("not packed by its colours\n");
		return 1;
	}
	(void)BitmapData_pixelsNow(same);
	as3_gc_failOver = 400000;
	BitmapData_copyPixels(canvas, figure, Rectangle_new(0, 0, 40, 30), Point_new(333, 444), true);
	as3_gc_failOver = 0;
	BitmapData_copyPixels(same, figure, Rectangle_new(0, 0, 40, 30), Point_new(333, 444), true);
	if (canvas->pixels != NULL) {
		printf("a whole block was made\n");
		return 1;
	}
	for (int32_t y = 0; y < 600; y++) {
		for (int32_t x = 0; x < 800; x++) {
			if (BitmapData_getPixel32(canvas, x, y) != BitmapData_getPixel32(same, x, y)) {
				printf("wrong at %d,%d\n", (int)x, (int)y);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @sheet_clone (2026-12-30): a clone of a large packed picture looks at that one's block. Drawn into when there is no room for its pixels it
   is written in parts as a packed picture is (@sheet_format), and the picture it was made of stays as it was. Big Pixel Racing clones its
   city of 2880x2321 and copies the start line onto it: 26 MB asked in one piece, the end at the second race (Azahar, 64 MB). Of few
   colours (a byte a pixel) and of fine squares */
static int check_sheet_clone(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData *figure = BitmapData_new(40, 30, true, 0);
	BitmapData_fillRect(figure, Rectangle_new(5, 5, 20, 20), 0xFF336699u);
	for (int fine = 0; fine < 2; fine++) {
		BitmapData *city = BitmapData_new(1200, 900, false, 0xFFFFFFFFu);
		uint32_t *px = BitmapData_pixelsNow(city);
		for (int32_t k = 0; k < 1200 * 900; k++) {
			px[k] = 0xFF000000u | (uint32_t)((k * 7 + k / 1200 * 13) % 200) * 0x010203u;
		}
		city->solid = false;
		BITMAP_WRITTEN(city);
		for (int i = 0; i < 100000 && city->packed == NULL; i++) {
			BitmapData_packIdle();
		}
		if (city->packed == NULL || (city->packed[0] & PACKED_FINE) != 0) {
			printf("not packed by its colours\n");
			return 1;
		}
		if (fine) { /* (drawn into itself, without room: @sheet_format) */
			as3_gc_failOver = 1000000;
			BitmapData_copyPixels(city, figure, Rectangle_new(0, 0, 40, 30), Point_new(700, 100), true);
			as3_gc_failOver = 0;
			if (city->packed == NULL || (city->packed[0] & PACKED_FINE) == 0) {
				printf("no fine squares\n");
				return 1;
			}
		}
		BitmapData *copy = BitmapData_clone(city);
		if (copy->viewPixels != city->packed) {
			printf("the clone does not look at the packed block\n");
			return 1;
		}
		as3_gc_failOver = 1000000;
		BitmapData_copyPixels(copy, figure, Rectangle_new(0, 0, 40, 30), Point_new(333, 444), true);
		as3_gc_failOver = 0;
		if (copy->pixels != NULL || copy->packed == NULL || copy->viewPixels != NULL) {
			printf("fine %d: not written in parts\n", fine);
			return 1;
		}
		for (int32_t y = 0; y < 900; y++) {
			for (int32_t x = 0; x < 1200; x++) {
				const int32_t k = y * 1200 + x;
				const uint32_t was = fine && x >= 705 && x < 725 && y >= 105 && y < 125 ? 0xFF336699u :
					0xFF000000u | (uint32_t)((k * 7 + k / 1200 * 13) % 200) * 0x010203u;
				const bool drawn = x >= 338 && x < 358 && y >= 449 && y < 469;
				if (BitmapData_getPixel32(city, x, y) != was || BitmapData_getPixel32(copy, x, y) != (drawn ? 0xFF336699u : was)) {
					printf("fine %d: wrong at %d,%d\n", fine, (int)x, (int)y);
					return 1;
				}
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @sheet_busy (2026-12-24): flash/bitmap_sheet.h: a sheet without pixels that the program draws into in every frame is opened when there
   is room: the squares under each drawing were unpacked and packed again, a quarter of Hack Slash Crawl's 57 ms a frame while a
   character is chosen. One that is filled within a few frames, or drawn into now and then, stays as it is. One that is copied
   as a whole a few times every fifteen frames is a canvas too (Waterlollies' plant, off the stage, plays so while the collector marks) */
static int check_sheet_busy(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	BitmapData_sheets = true;
	BitmapData *busy = BitmapData_new(960, 960, true, 0), *rare = BitmapData_new(960, 960, true, 0), *once = BitmapData_new(960, 960, true, 0);
	BitmapData *figure = BitmapData_new(60, 54, true, 0xFF336699u), *whole = BitmapData_new(960, 960, true, 0), *from = BitmapData_new(960, 960, true, 0);
	BitmapData_copyPixels(from, figure, Rectangle_new(0, 0, 60, 54), Point_new(100, 100), true);
	int early = 0;
	for (int frame = 0; frame < 200; frame++) {
		Gpu_frameNo++;
		BitmapData_copyPixels(busy, figure, Rectangle_new(0, 0, 60, 54), Point_new(frame % 10 * 70, 40), true);
		early += frame < 10 && busy->pixels != NULL;
		if (frame % 30 == 0) {
			BitmapData_copyPixels(rare, figure, Rectangle_new(0, 0, 60, 54), Point_new(frame, 40), true);
		}
		for (int k = 0; frame % 15 == 0 && k < 3; k++) {
			BitmapData_copyPixels(whole, from, Rectangle_new(0, 0, 960, 960), Point_new(0, k + frame), true);
		}
		for (int k = 0; frame == 0 && k < 100; k++) {
			BitmapData_copyPixels(once, figure, Rectangle_new(0, 0, 60, 54), Point_new(k % 10 * 70, k / 10 * 70), true);
		}
	}
	BitmapData_sheets = false;
	const bool right = BitmapData_getPixel32(busy, 640, 60) == 0xFF336699u && BitmapData_getPixel32(busy, 640, 10) == 0;
	printf("drawn into in every frame: pixels %d (within ten frames %d), right %d; now and then: %d; in one frame: %d; copied as a whole: %d\n", busy->pixels != NULL, early, right,
		rare->pixels != NULL, once->pixels != NULL, whole->pixels != NULL);
	if (whole->pixels == NULL || busy->pixels == NULL || early != 0 || !right || rare->pixels != NULL || once->pixels != NULL) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
