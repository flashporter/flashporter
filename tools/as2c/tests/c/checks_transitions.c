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

static int transition_jobs;
static void transition_reverse(void (*fn)(void *, int32_t, int32_t), void *ctx, int32_t rows)
{
	transition_jobs++;
	fn(ctx, rows / 2, rows);
	fn(ctx, 0, rows / 2);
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
