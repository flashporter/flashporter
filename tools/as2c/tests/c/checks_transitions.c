/* A reduced grid can be the next actual draw, even with more than eight cells.
   It must not wait behind a full-resolution speculative rendering. */
static int check_transition_grid(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	SwfCharacter *c = SwfCharacter_new();
	c->kind = 5;
	c->id = 415;
	c->width = 1536;
	c->height = 1536;
	c->halfTiles = true;
	Gpu_shownScale = 0.4;
	SwfCharacter_soon(c, false);
	uint32_t *data = malloc(12);
	data[0] = data[1] = 1;
	data[2] = 0xff123456;
	BitmapData view;
	if (!Embed_accept("_swf/415_h_0", data, 12) || !Embed_pending(0, &view) || view.pixels != data + 2) {
		printf("selected grid is still speculative\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* Only the bounded visible tile range may be promoted. Never enqueue
   an extra read for the first page, which the caller is about to consume. */
static int check_transition_visible(int argc, char **argv)
{
	(void)argc, (void)argv;
	SwfCharacter *c = SwfCharacter_new();
	c->kind = 5;
	c->id = 415;
	c->width = 1152;
	c->height = 774;
	if (SwfCharacter_promoteVisible(c, 1, 3, 0, 1, 5) != 5 ||
		SwfCharacter_promoteVisible(c, 1, 1, 1, 1, 5) != 0 ||
		SwfCharacter_promoteVisible(c, 0, 4, 0, 3, 5) != 6) {
		return 1;
	}
	puts("ok");
	return 0;
}

static int transition_jobs;
static void transition_reverse(void (*fn)(void *, int32_t, int32_t), void *ctx, int32_t rows)
{
	transition_jobs++;
	fn(ctx, rows / 2, rows);
	fn(ctx, 0, rows / 2);
}

#include "platform/common/tilejobs.h"

/* The two jobs can finish in either order. Compare the entire texture,
   including unused margins, border pixels and the dither phase. */
static int check_transition_tiles(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { TW = 256, TH = 256, W = 251, H = 225, HIGH = 232, WIDE = 256 };
	static uint32_t a[TW * TH], b[TW * TH], raw[W * H], pal[256];
	static uint16_t lut[256][16];
	static uint8_t ix[W * H];
	for (unsigned i = 0; i < 256; i++) {
		pal[i] = i * 0x31071a99u;
		for (unsigned j = 0; j < 16; j++) {
			lut[i][j] = (uint16_t)(i * 97u + j);
		}
	}
	for (int i = 0; i < W * H; i++) {
		ix[i] = (uint8_t)(i ^ (i >> 7));
		raw[i] = pal[ix[i]];
	}
	uint32_t first[64];
	for (int i = 0; i < 64; i++) {
		first[i] = (uint32_t)i * 4;
	}
	for (int k = 0; k < 12; k++) {
		memset(a, 91, sizeof a);
		memcpy(b, a, sizeof b);
		TileJob j = {.dst = b, .tw = TW, .th = TH, .w = W, .h = H, .wide = WIDE,
			.high = HIGH, .x = -1, .y = -1, .ix = ix, .pal = pal, .count = 256};
		if (k < 2 || k >= 9) {
			j.raw = raw;
			const int kinds[] = {TILETEXELS_FULL, TILETEXELS_SHORT, TILETEXELS_ALPHA, TILETEXELS_GREY, TILETEXELS_COVERED};
			j.kind = kinds[k >= 9 ? k - 7 : k];
			TileTexels_rawPage(a, TW, TH, raw, W, H, -1, -1, WIDE, HIGH, 0, j.kind);
		} else if (k == 2) {
			j.lut = lut;
			TileTexels_indexShort((uint16_t *)a, TW, TH, ix, W, H, -1, -1, WIDE, HIGH, lut);
		} else if (k == 3) {
			j.grey = true;
			TileTexels_greyPage((uint16_t *)a, TW, ix, W, H, pal, NULL, 256, -1, -1, WIDE, HIGH, 0);
		} else if (k == 4) {
			TileTexels_palettePage(a, TW, ix, W, H, pal, NULL, 256, -1, -1, WIDE, HIGH, 0);
		} else {
			if (k >= 7) {
				/* Local palettes change on both axes, including inside the
				   first and last 8-row groups of a band. */
				j.first = first;
				for (int i = 0; i < W * H; i++) {
					ix[i] &= 3;
				}
			}
			j.by = k == 5 || k == 7 ? 2 : 4;
			j.x = j.y = 0;
			j.wide = 256 / j.by;
			j.high = 232 / j.by + (j.by == 2 ? 4 : 6);
			TileTexels_foldIndex(a, TW, ix, W, H, pal, j.first, 0, 0, j.wide, j.high, j.by, 0);
		}
		transition_jobs = 0;
		TileJob_run(&j, transition_reverse);
		if (transition_jobs != 1 || memcmp(a, b, sizeof a)) {
			printf("different texture or no split at %d\n", k);
			return 1;
		}
		memset(b, 91, sizeof b);
		TileJob_run(&j, NULL);
		if (memcmp(a, b, sizeof a)) {
			printf("different texture without worker at %d\n", k);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* The lower half writes first, including the row just below the join.
   No output from it may enter the other half's source window. */
static int check_transition_pixels(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 305, H = 243 };
	Rectangle rect = Rectangle_new(0, 0, W, H);
	BitmapData *ref = BitmapData_new(W, H, true, 0);
	BitmapData *pic = BitmapData_new(W, H, true, 0);
	BitmapData *src = BitmapData_new(147, 119, true, 0);
	BitmapData_pixelsNow(ref);
	BitmapData_pixelsNow(pic);
	BitmapData_pixelsNow(src);
	for (int i = 0; i < 147 * 119; i++) {
		src->pixels[i] = (i + 5u) * 0xDA135679u;
	}
	int bad = 0;
	for (int k = 0; k < 5; k++) {
		for (int i = 0; i < W * H; i++) {
			ref->pixels[i] = pic->pixels[i] = (i + 1u) * 0x157CA799u;
		}
		transition_jobs = 0;
		for (int split = 0; split < 2; split++) {
			BitmapData *p = split ? pic : ref;
			FlashParallel_split = split ? transition_reverse : NULL;
			if (k < 2) {
				FilterNative_shadow(p, p, rect, Point_new(0, 0), 0x112233, 1, k ? 22 : 27, k ? 22 : 7, 1, 3, 1, -2, k != 0, false, false);
			} else if (k < 4) {
				FilterNative_blur(p, p, rect, Point_new(0, 0), k == 2 ? 27 : 16.7, k == 2 ? 27 : 3.3, 2);
			} else {
				Matrix m = {2.35, 0, 0, 2.1, -2.3, 1.55};
				BitmapData_drawPixels(p, src, &m, NULL, NULL, NULL, true);
			}
			FlashParallel_split = NULL;
		}
		if (!transition_jobs || memcmp(ref->pixels, pic->pixels, W * H * 4)) {
			printf("kernel %d jobs %d mismatch %d\n", k, transition_jobs, memcmp(ref->pixels, pic->pixels, W * H * 4) != 0);
			bad++;
		}
	}
	if (bad) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
