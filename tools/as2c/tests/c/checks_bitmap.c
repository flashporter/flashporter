/* @ checks: BitmapData on the CPU (flash/flash.c, flash/raster.c, flash/filters.c). Each is `run_tests.py @name`; its return value is the program's exit code. */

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
	copy = Embed_unpackFile(copy, &size, work);
	bad += size != 24 || !soon_file(names[4], copy, size); /* (e: a as the worker thread leaves it) */
	free(copy);
	copy = malloc(30);
	memcpy(copy, pal, 30);
	size = 30;
	uint8_t *same = Embed_unpackFile(copy, &size, work); /* cut short: as it was */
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
				uint32_t p = s->pixels[(y - 2) * 256 + x + 3], sa = p >> 24, oa0 = o >> 24, oa = sa + oa0 * (255 - sa) / 255; want = oa << 24;
				for (int k = 0; k < 24; k += 8) {
					uint32_t c = (p >> k) & 255, b = (o >> k) & 255, f = c;
					if (m == 1) { f = c * b / 255; } if (m == 2) { f = 255 - (255 - c) * (255 - b) / 255; } if (m == 3) { f = c + b > 255 ? 255 : c + b; }
					if (m == 4) { f = b < 128 ? 2 * c * b / 255 : 255 - 2 * (255 - c) * (255 - b) / 255; }
					if (m == 5) { f = c < 128 ? 2 * c * b / 255 : 255 - 2 * (255 - c) * (255 - b) / 255; }
					if (m == 6) { f = c > b ? c : b; } if (m == 7) { f = c < b ? c : b; } if (m == 8) { f = c > b ? c - b : b - c; }
					if (m != 0) { f = (c * (255 - oa0) + f * oa0) / 255; }
					uint32_t v = (f * sa + b * oa0 * (255 - sa) / 255) / oa;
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
 * than 256 colours (by squares), and show the same after it. Not the one that the waiting function works on, nor one that would
 * hardly get smaller. Hack Slash Crawl makes six sheets of 960x960 in one frame: 3.6 MB each, the sixth found no room. */
enum { URGENT_W = 330, URGENT_H = 250, URGENT_KINDS = 4 };
static BitmapData *urgentPicture[URGENT_KINDS];
static uint32_t urgentPacked;
static uint32_t urgent_pixel(int kind, int x, int y)
{
	switch (kind) {
	case 0: return 0xFF000000u | (uint32_t)(x / 6 * 40 + y / 5); /* thousands of colours, few in a square */
	case 1: return (x + y) % 9 < 4 ? 0 : 0xFF00FF00u;            /* two */
	case 2: return 0xFF000000u | (uint32_t)(y * URGENT_W + x);   /* each pixel another */
	default: return 0x80000000u | (uint32_t)(x / 8);             /* the one in work */
	}
}
static bool urgent_room(int step)
{
	if (step != 2) {
		return false;
	}
	hugeLeft = 32u << 20;
	uint32_t n = BitmapData_packUrgent();
	hugeLeft = 0;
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
	BitmapData *volatile work = urgentPicture[3];
	uint32_t *volatile px = work->pixels;
	as3_gc_failBig = true;
	unsigned char *block = as3_alloc_atomic(3u << 20);
	as3_gc_failBig = false;
	if (work->pixels != px || px[9] != urgent_pixel(3, 9, 0)) {
		return "the picture in work was packed";
	}
	return block[(3u << 20) - 1] == 0 ? NULL : "the block is not clear";
}
static TEST_NOINLINE void scrub_stack(void);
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
	if (urgentPacked != 2 || urgentPicture[0]->packed == NULL || urgentPicture[1]->packed == NULL || urgentPicture[2]->pixels == NULL) {
		printf("%u packed: %d %d %d %d\n", (unsigned)urgentPacked, urgentPicture[0]->packed != NULL, urgentPicture[1]->packed != NULL,
			urgentPicture[2]->packed != NULL, urgentPicture[3]->packed != NULL);
		return 1;
	}
	size_t bytes = Packed_bytes(urgentPicture[0]->packed, URGENT_W, URGENT_H);
	if (bytes > URGENT_W * URGENT_H * 4 / 10 * 6) {
		printf("%u bytes for the picture of many colours\n", (unsigned)bytes);
		return 1;
	}
	as3_gc_collect();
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
