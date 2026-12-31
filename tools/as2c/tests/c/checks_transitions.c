/* Two playbacks of the same short timeline share its character. A later
   placement must reach the image queue even if no page has been evicted
   from the display list since the first look. */
static int check_transition_revisit(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	uint32_t saved = Gpu_frameNo;
	As3List *old = SwfTimeline__characters;
	SwfCharacter *picture = SwfCharacter_new();
	picture->kind = 1;
	picture->id = 0;
	SwfTimeline__characters = List_new();
	List_push(SwfTimeline__characters, any_obj(picture));
	SwfCharacter *clip = SwfCharacter_new();
	clip->kind = 2;
	As3Bytes *bytes = As3Bytes_new();
	/* Empty frame followed by one unfiltered placement of character 0. */
	for (int i = 0; i < 39; i++) {
		As3Bytes_writeByte(bytes, i == 5 ? 1 : 0);
	}
	bytes->position = 0;
	SwfCharacter_opened(clip, SwfFrames_new(bytes, 2, 0));
	Gpu_frameNo = UINT32_MAX - 25;
	SwfCharacter_look(clip, 1, 2);
	uint32_t *first = malloc(12);
	first[0] = first[1] = 1;
	first[2] = 0xff123457u;
	if (!Embed_accept("_swf/0", first, 12)) {
		free(first);
		printf("missing initial placement\n");
		return 1;
	}
	for (int i = 1; i < 192; i++) {
		char name[40];
		snprintf(name, sizeof name, "old_scene_%d", i);
		Embed_soon(name, false);
	}
	Gpu_frameNo += 63;
	SwfCharacter_look(clip, 1, 2);
	Gpu_frameNo += 2;
	Embed_soon("next_scene", false);
	BitmapData view;
	bool kept = Embed_pending(0, &view) && view.pixels == first + 2 && view.pixels[0] == 0xff123457u;
	/* With no further placement, the same buffer must eventually leave.
	   Another look can now recover it without a global cache flush. */
	Gpu_frameNo += 3601;
	Embed_readAhead();
	bool stale = Embed_pending(0, &view);
	SwfCharacter_look(clip, 1, 2);
	uint32_t *second = malloc(12);
	second[0] = second[1] = 1;
	second[2] = 0xff123457u;
	bool retried = Embed_accept("_swf/0", second, 12);
	if (!retried) {
		free(second);
	}
	SwfTimeline__characters = old;
	Gpu_frameNo = saved;
	as3_gc_squeeze_hook();
	if (!kept || stale || !retried) {
		printf("timeline revisit: kept %d stale %d retried %d\n", kept, stale, retried);
		return 1;
	}
	puts("ok");
	return 0;
}

/* The 50-frame lookahead still fits exactly at age 14. At 15 the
   earlier notice expires before a future placement can use it. */
static int check_transition_horizon(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	uint32_t saved = Gpu_frameNo;
	/* Zero is reserved. Even if the computed stamp wraps exactly to
	   zero, collapse a duplicate but allow an eviction in this frame. */
	Gpu_frameNo = UINT32_MAX - 15;
	uint32_t first = NativePicture_hintStamp(0, 1);
	if (!first || NativePicture_hintStamp(first, 1) || !NativePicture_hintStamp(first, 2)) {
		Gpu_frameNo = saved;
		printf("zero stamp or lost same-frame eviction\n");
		return 1;
	}
	Gpu_frameNo = UINT32_MAX - 10;
	SwfCharacter *pages[3];
	for (int i = 0; i < 3; i++) {
		pages[i] = SwfCharacter_new();
		pages[i]->kind = 1;
		pages[i]->id = i + 1;
		SwfCharacter_soon(pages[i], false);
	}
	for (int i = 3; i < 192; i++) {
		char name[48];
		snprintf(name, sizeof name, "horizon_%d", i);
		Embed_soon(name, false);
	}
	Gpu_frameNo += 14;
	SwfCharacter_soon(pages[0], false);
	Gpu_frameNo++;
	SwfCharacter_soon(pages[1], false);
	SwfCharacter_soon(pages[2], true);
	Gpu_frameNo += 50;
	Embed_soon("horizon_next", false);
	unsigned accepted = 0;
	for (int i = 0; i < 3; i++) {
		char name[32];
		snprintf(name, sizeof name, "_swf/%d", i + 1);
		uint32_t *data = malloc(12);
		data[0] = data[1] = 1;
		data[2] = 0xffd0c0b0u + i;
		if (Embed_accept(name, data, 12)) {
			accepted |= 1u << i;
		} else {
			free(data);
		}
	}
	Gpu_frameNo = saved;
	if (accepted) {
		as3_gc_squeeze_hook();
	}
	if (accepted != 2) {
		printf("only the later imminent placement should remain: got %u\n", accepted);
		return 1;
	}
	puts("ok");
	return 0;
}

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

/* A repeated placement says nothing about the transform. Do not keep
   refreshing a distant overview when the clip has never sampled it.
   The first prediction and a previously drawn overview still qualify. */
static int check_transition_overview(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	uint32_t saved = Gpu_frameNo;
	unsigned got = 0;
	for (int i = 0; i < 3; i++) {
		SwfCharacter *c = SwfCharacter_new();
		c->id = 200 + i;
		c->kind = 5;
		c->quarter = true;
		c->width = c->height = 768;
		c->_drawn = i == 2 ? 1 : 0;
		Gpu_frameNo = 100;
		SwfCharacter_announce(c, false, i != 0);
		char path[48];
		snprintf(path, sizeof path, "_swf/%d", 200 + i);
		uint32_t *data = malloc(12);
		data[0] = data[1] = 1;
		data[2] = 0xff00ff00u;
		if (Embed_accept(path, data, 12)) {
			got |= 1u << i;
		} else {
			free(data);
		}
	}
	Gpu_frameNo = saved;
	if (got) {
		as3_gc_squeeze_hook();
	}
	if (got != 5) {
		printf("overview admission %u, expected 5\n", got);
		return 1;
	}
	puts("ok");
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

#include "platform/common/rowshare.h"

static int transition_jobs;
static void transition_reverse(void (*fn)(void *, int32_t, int32_t), void *ctx, int32_t rows)
{
	transition_jobs++;
	/* (as many parts as the console's helper and the game share, the last one first: platform/common/rowshare.h) */
	const int32_t parts = rows < ROWSHARE_PARTS ? rows : ROWSHARE_PARTS;
	for (int32_t n = parts - 1; n >= 0; n--) {
		fn(ctx, (int32_t)((int64_t)rows * n / parts), (int32_t)((int64_t)rows * (n + 1) / parts));
	}
}

#include "platform/common/tilejobs.h"

/* The two jobs can finish in either order. Compare the entire texture,
   including unused margins, border pixels and the dither phase. */
static int check_transition_tiles(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { TW = 256, TH = 256, W = 251, H = 225, HIGH = 232, WIDE = 256 };
	static AS3_PLAIN uint32_t a[TW * TH], b[TW * TH], raw[W * H], pal[256];
	static uint16_t lut[256][16];
	static AS3_PLAIN uint8_t ix[W * H];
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

/* Compare against a scalar quarter-step matrix, including shifted self
   copies. Oversized rectangles may split only the rows that can be written. */
static int transition_matrix_rows;
static void transition_matrix_split(void (*fn)(void *, int32_t, int32_t), void *ctx, int32_t rows)
{
	transition_matrix_rows += rows;
	transition_reverse(fn, ctx, rows);
}

static int check_transition_matrix(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 97, H = 59 };
	static AS3_PLAIN uint32_t before[W * H], want[W * H];
	Number m[20] = {1, -.5, .25, .5, -30, 0, .5, .5, 0, 20, -.25, 0, 1, 0, -1, .25, 0, 0, .75, 4};
	for (int k = 0; k < 8; k++) {
		bool transparent = !(k & 1);
		BitmapData *src = BitmapData_new(W, H, transparent, 0);
		BitmapData *dst = k & 2 ? src : BitmapData_new(W, H, transparent, 0);
		BitmapData_pixelsNow(src);
		BitmapData_pixelsNow(dst);
		for (int i = 0; i < W * H; i++) {
			uint32_t p = i % 29 < 19 ? 0x00113344u : (i + 1u) * 0xBCD3137u;
			before[i] = src->pixels[i] = transparent ? p : p | 0xFF000000u;
			want[i] = dst->pixels[i] = src == dst ? before[i] : 0xFF101211u;
		}
		int x = k & 4 ? -9 : 2, y = k & 4 ? 6 : -3;
		int dx = k == 7 ? 3 * W : k & 1 ? x : -4, dy = k & 1 ? y : 4;
		int rows = 0;
		for (int j = 0; j < 2 * H; j++) {
			bool seen = false;
			for (int i = 0; i < W + 7; i++) {
				if ((unsigned)(i+x) >= W || (unsigned)(i+dx) >= W ||
					(unsigned)(j+y) >= H || (unsigned)(j+dy) >= H) {
					continue;
				}
				seen = true;
				uint32_t p = before[(j+y) * W + i+x];
				int c[4] = {(p >> 16) & 255, (p >> 8) & 255, p & 255, p >> 24};
				uint32_t out = 0;
				for (int r = 0; r < 4; r++) {
					Number v = m[5*r+4];
					for (int t = 0; t < 4; t++) {
						v += m[5*r+t] * c[t];
					}
					uint32_t value = v < 0 ? 0 : v >= 255 ? 255 : (uint32_t)(v + .5);
					out |= value << (r == 3 ? 24 : 16 - 8*r);
				}
				want[(j+dy) * W + i+dx] = transparent ? out : out | 0xFF000000u;
			}
			rows += seen;
		}
		transition_matrix_rows = 0;
		FlashParallel_split = transition_matrix_split;
		BitmapData_applyColorMatrixFilter(dst, src, Rectangle_new(x, y, W+7, 2*H), Point_new(dx, dy), m);
		FlashParallel_split = NULL;
		int different = memcmp(dst->pixels, want, sizeof want) != 0;
		if (different || transition_matrix_rows != rows) {
			printf("matrix %d mismatch %d dispatched %d expected %d\n", k, different, transition_matrix_rows, rows);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* The blur already splits. The shifted alpha and final in-place blend must
   also use disjoint rows, even without a blur or with clipped input. */
static int check_transition_shadow(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 305, H = 243 };
	BitmapData *ref = BitmapData_new(W, H, true, 0);
	BitmapData *pic = BitmapData_new(W, H, true, 0);
	BitmapData_pixelsNow(ref);
	BitmapData_pixelsNow(pic);
	for (int k = 0; k < 8; k++) {
		for (int i = 0; i < W * H; i++) {
			uint32_t value = i % 5 == 0 ? 0 : i % 3 == 0 ? 0xFF221100u : (i + 1u) * 0x157CA799u;
			ref->pixels[i] = pic->pixels[i] = value;
		}
		transition_jobs = 0;
		int left = k & 1 ? -17 : 3, top = k & 2 ? 5 : -6;
		Rectangle rect = Rectangle_new(left, top, W, H);
		for (int split = 0; split < 2; split++) {
			BitmapData *p = split ? pic : ref;
			FlashParallel_split = split ? transition_reverse : NULL;
			FilterNative_shadow(p, p, rect, Point_new(left, top), 0x661133, 0.87, k & 4 ? 16.7 : 0,
				k & 4 ? 8 : 0, 1.25, 3, k == 6 ? 350 : k & 1 ? -9 : 1, -2, k & 1, k & 2, k & 4);
			FlashParallel_split = NULL;
		}
		/* At offset 350 the whole mask lies outside the 305-pixel image.
		   Only extraction and blending remain for that uniform plane. */
		if (transition_jobs != ((k & 4) && k != 6 ? 5 : 2) || memcmp(ref->pixels, pic->pixels, W * H * 4)) {
			printf("shadow %d jobs %d mismatch %d\n", k, transition_jobs, memcmp(ref->pixels, pic->pixels, W * H * 4) != 0);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

static As3List *numbers_of(int n, const double *v)
{
	As3List *l = List_new();
	for (int i = 0; i < n; i++) {
		List_push(l, any_num(v[i]));
	}
	return l;
}

/* The gradient filters: the same pixels when the rows are split, in place, from another place and from another picture (that one is
   not split: its rows may be the target's). littleFoot's hill, 306x134, took 16 ms in every frame (Azahar, 2026-12-31) */
static int check_transition_gradient(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 306, H = 134 };
	BitmapData *ref = BitmapData_new(W, H, true, 0), *pic = BitmapData_new(W, H, true, 0), *from = BitmapData_new(W, H, true, 0);
	BitmapData_pixelsNow(ref);
	BitmapData_pixelsNow(pic);
	BitmapData_pixelsNow(from);
	static const double cols[3] = {26316, 39372, 51}, als[3] = {1, 0, 1}, ras[3] = {0, 128, 255};
	As3List *colors = numbers_of(3, cols), *alphas = numbers_of(3, als), *ratios = numbers_of(3, ras);
	for (int k = 0; k < 36; k++) {
		for (int i = 0; i < W * H; i++) {
			const int x = i % W, y = i / W;
			const uint32_t value = y * 3 < x ? 0 : (x + y) % 7 != 0 ? 0xFF221100u : (i + 1u) * 0x157CA799u;
			ref->pixels[i] = pic->pixels[i] = from->pixels[i] = value;
		}
		const int place = k % 3, way = k / 12;
		const bool bevel = k / 3 % 2 != 0, knockout = k / 6 % 2 != 0;
		transition_jobs = 0;
		for (int split = 0; split < 2; split++) {
			BitmapData *p = split ? pic : ref;
			FlashParallel_split = split ? transition_reverse : NULL;
			FilterNative_gradient(p, way == 2 ? from : p, Rectangle_new(way == 1 ? 9 : 0, way == 1 ? -4 : 0, W, H), Point_new(0, 0),
				colors, alphas, ratios, 14, 6, 1.4, 1, 5, -3, bevel, place, knockout);
			FlashParallel_split = NULL;
		}
		const bool same = memcmp(ref->pixels, pic->pixels, W * H * sizeof(uint32_t)) == 0;
		/* (the alpha, the blur's bands, and the colours but for another picture) */
		if (!same || transition_jobs != (way == 2 ? 2 : 3)) {
			printf("gradient %d jobs %d %s\n", k, transition_jobs, same ? "the same" : "different");
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* An object too large to be filtered at its size, seen only through a filter that changes in every frame (littleFoot's hill): the
   object is drawn once, the filter runs on a copy; what is shown is what a new object with that filter shows */
static Sprite *hill_of(As3List *filters)
{
	Sprite *s = pieces_scene(730, 320);
	DisplayObject_set_filters((DisplayObject *)s, filters);
	return s;
}
static As3List *hill_filter(int n)
{
	static const double cols[3] = {26316, 39372, 51}, als[3] = {1, 0, 1}, ras[3] = {0, 128, 255};
	As3List *filters = List_new();
	List_push(filters, any_obj(GradientBevelFilter_new(7 - n, 204 + 9 * n, numbers_of(3, cols), numbers_of(3, als), numbers_of(3, ras),
		33 + 4 * n, 5 + 3 * n, 0.8, 1, "inner", true)));
	return filters;
}
static void hill_shown(Sprite *s, BitmapData *on)
{
	Matrix m = {1, 0, 0, 1, -4, 20};
	DisplayObject_layersBegin();
	BitmapData_fillRect(on, Rectangle_new(0, 0, on->width, on->height), 0xFF66AA22u);
	DisplayObject_renderFiltered((DisplayObject *)s, on, &m, NULL);
}
static int check_shadow_source(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData *a = BitmapData_new(720, 360, false, 0), *b = BitmapData_new(720, 360, false, 0), *kept = NULL;
	Sprite *s = hill_of(hill_filter(0));
	int fails = 0;
	for (int n = 0; n < 5; n++) {
		DisplayObject_set_filters((DisplayObject *)s, hill_filter(n));
		hill_shown(s, a);
		hill_shown(hill_of(hill_filter(n)), b);
		BitmapData_pixelsNow(a);
		BitmapData_pixelsNow(b);
		if (memcmp(a->pixels, b->pixels, (size_t)a->width * (size_t)a->height * sizeof(uint32_t)) != 0) {
			printf("filter %d: not what a new object shows\n", n);
			fails++;
		}
		BitmapData *now = ((DisplayObject *)s)->_filterSrcBd;
		if (n >= 1 && (now == NULL || (n >= 2 && now != kept))) {
			printf("filter %d: the object was drawn again\n", n);
			fails++;
		}
		kept = now;
	}
	/* the object itself changes: another picture */
	Graphics *g = Sprite_get_graphics(s);
	Graphics_beginFill(g, 0x112233, 1);
	Graphics_drawRect(g, 300, 100, 90, 90);
	Graphics_endFill(g);
	memcpy(b->pixels, a->pixels, (size_t)a->width * (size_t)a->height * sizeof(uint32_t));
	DisplayObject_set_filters((DisplayObject *)s, hill_filter(3));
	hill_shown(s, a);
	BitmapData_pixelsNow(a);
	Sprite *other = hill_of(hill_filter(3));
	g = Sprite_get_graphics(other);
	Graphics_beginFill(g, 0x112233, 1);
	Graphics_drawRect(g, 300, 100, 90, 90);
	Graphics_endFill(g);
	hill_shown(other, b);
	BitmapData_pixelsNow(b);
	if (memcmp(a->pixels, b->pixels, (size_t)a->width * (size_t)a->height * sizeof(uint32_t)) != 0) {
		printf("a changed object: its old picture\n");
		fails++;
	}
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* The middle of an otherwise constant image can be far smaller than the
   backing surface. Include the full reach of every pass, also when a
   cropped row still has the original image pitch. The low-memory strip
   path is an independent, uncropped reference. */
static int check_transition_sparse_blur(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 389, H = 271 };
	BitmapData *ref = BitmapData_new(W, H, true, 0);
	BitmapData *pic = BitmapData_new(W, H, true, 0);
	BitmapData_pixelsNow(ref);
	BitmapData_pixelsNow(pic);
	for (int i = 0; i < 16; i++) {
		bool shadow = (i & 1) != 0, wide = (i & 4) != 0;
		int left = (i & 8) ? 0 : 67, top = (i & 8) ? H - 37 : 25;
		int right = left + (wide ? 232 : 33), bottom = wide ? H : top + 32;
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				uint32_t color = x >= left && x < right && y >= top && y < bottom ?
					(uint32_t)(y * W + x + 1) * 0xF3953D81u : 0x00123456u;
				ref->pixels[y * W + x] = pic->pixels[y * W + x] = color;
			}
		}
		transition_jobs = 0;
		Rectangle area = Rectangle_new(0, 0, W, H);
		for (int fast = 0; fast < 2; fast++) {
			BitmapData *p = fast ? pic : ref;
			FlashWork_fails = !fast;
			FlashParallel_split = fast ? transition_reverse : NULL;
			Number bx = (i & 2) ? 8 : 13.75, by = (i & 8) && (i & 2) ? 0 : 7.5;
			if (shadow) {
				FilterNative_shadow(p, p, area, Point_new(0, 0), 0xC04411, 0.75, bx, by,
					1.15, 3, -5, 3, (i & 2) != 0, false, false);
			} else {
				FilterNative_blur(p, p, area, Point_new(0, 0), bx, by, 3);
			}
			FlashWork_fails = false;
			FlashParallel_split = NULL;
		}
		/* Only the large central case needs two parallel blur bands.
		   Shadow extraction and blending still each visit the whole image. */
		int jobs = (shadow ? 2 : 0) + (wide && !(i & 8) ? 3 : 0);
		int diff = memcmp(ref->pixels, pic->pixels, W * H * sizeof(uint32_t));
		if (diff || transition_jobs != jobs) {
			printf("sparse blur %d jobs %d expected %d mismatch %d\n", i, transition_jobs, jobs, diff != 0);
			return 1;
		}
	}
	puts("ok");
	return 0;
}

/* Independent horizontal mask reference. Check both ends of long
   transparent and opaque runs, including partial end taps and clamping. */
static int check_transition_mask_runs(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 331, H = 117 };
	BitmapData *pic = BitmapData_new(W, H, true, 0);
	BitmapData_pixelsNow(pic);
	static const int radius[] = {0, 3, 13, 11};
	static const int whole[] = {2, 1, 1, 4};
	static const int edge[] = {1, 0, 0, 3};
	static const Number width[] = {2, 7, 27, 24.5};
	for (int k = 0; k < 4; k++) {
		uint8_t a[W];
		for (int x = 0; x < W; x++) {
			a[x] = x < 70 || x >= 205 ? 255 : x == 131 ? 17 : x == 203 ? 128 : 0;
		}
		for (int i = 0; i < W * H; i++) {
			pic->pixels[i] = (uint32_t)a[i % W] << 24;
		}
		FilterNative_shadow(pic, pic, Rectangle_new(0, 0, W, H), Point_new(0, 0),
			0x445566, 1, width[k], 0, 1, 1, 0, 0, false, false, true);
		for (int x = 0; x < W; x++) {
			int sum = 0, div = 0, r = radius[k] + 1;
			for (int d = -r; d <= r; d++) {
				int i = x + d, weight = d == -r || d == r ? edge[k] : whole[k];
				sum += weight * a[i < 0 ? 0 : i >= W ? W - 1 : i];
				div += weight;
			}
			if (pic->pixels[(H - 1) * W + x] != (((uint32_t)(sum / div) << 24) | 0x445566u)) {
				printf("mask %d mismatch at %d\n", k, x);
				return 1;
			}
		}
	}
	puts("ok");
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
