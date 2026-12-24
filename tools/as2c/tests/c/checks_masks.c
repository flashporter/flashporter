/* @mask_still (2026-12-22): a masked picture that stands still is kept as a bitmap after a few frames, made once more on the CPU;
   one larger than what is kept was made on the CPU at EVERY frame from then on (Lume's title: 84 ms a frame in Azahar).
   It stays on the GPU. A small one is still kept: no surface is drawn into for it any more.
   One larger than a surface may be (512x256) is put together in pieces: Bloons' title, 424x267 on the console's stage, was
   made on the CPU, 260 ms a frame (Azahar). The same picture as the CPU's. */
static BitmapData *maskStage;
static int mask_surfaces_on(int w, int h, int frames, bool *right, bool gpu)
{
	int sw = w + 40 > 440 ? w + 40 : 440, sh = h + 20 > 220 ? h + 20 : 220;
	BitmapData *stage = maskStage = BitmapData_new(sw, sh, false, 0xFF66AA22u);
	Sprite *all = Sprite_new(), *picture = Sprite_new(), *mask = Sprite_new();
	Graphics *g = Sprite_get_graphics(picture), *mg = Sprite_get_graphics(mask);
	Graphics_beginFill(g, 0xFF0000, 1);
	Graphics_drawRect(g, 0, 0, w, h);
	Graphics_endFill(g);
	Graphics_beginFill(mg, 0, 1);
	Graphics_drawRect(mg, 0, 0, w, h / 2);
	Graphics_drawRect(mg, 0, h / 2, w / 2, h - h / 2);
	Graphics_endFill(mg);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)picture);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)mask);
	DisplayObject_set_mask((DisplayObject *)picture, (DisplayObject *)mask);
	Matrix m = {1, 0, 0, 1, 10, 10};
	ColorTransform ct = ColorTransform_new(1, 1, 1, 1, 0, 0, 0, 0);
	int into = 0;
	Gpu_maskLayers = gpu;
	for (int f = 0; f < frames; f++) {
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = stage;
		Gpu_recording = true;
		BitmapData_fillRect(stage, Rectangle_new(0, 0, sw, sh), 0xFF66AA22u);
		DisplayObjectContainer_renderRange((DisplayObjectContainer *)all, stage, &m, &ct, 0, 2);
		into = 0;
		for (int i = 0; i < Gpu_list.count; i++) {
			into += Gpu_list.cmds[i].target != NULL && Gpu_list.cmds[i].target != stage && Gpu_list.cmds[i].target->gpuSurface;
		}
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		Gpu_playSoftware(&Gpu_list, stage, false);
	}
	Gpu_maskLayers = false;
	*right = (BitmapData_getPixel(stage, 10 + w - 5, 14) & 0xFFFFFF) == 0xFF0000 && (BitmapData_getPixel(stage, 14, 10 + h - 5) & 0xFFFFFF) == 0xFF0000 &&
		(BitmapData_getPixel(stage, 10 + w - 5, 10 + h - 5) & 0xFFFFFF) == 0x66AA22;
	return into;
}

static int mask_surfaces(int w, int h, int frames, bool *right)
{
	return mask_surfaces_on(w, h, frames, right, true);
}

static bool mask_pieces_same(int w, int h)
{
	bool a, b;
	mask_surfaces_on(w, h, 2, &a, false);
	BitmapData *cpu = maskStage;
	int into = mask_surfaces(w, h, 2, &b), differ = 0;
	for (int y = 0; y < cpu->height; y++) {
		for (int x = 0; x < cpu->width; x++) {
			differ += BitmapData_getPixel(cpu, x, y) != BitmapData_getPixel(maskStage, x, y);
		}
	}
	printf("%dx%d: %d commands into surfaces, right %d %d, %d pixels differ from the CPU's\n", w, h, into, a, b, differ);
	return into > 0 && a && b && differ == 0;
}

static int check_mask_still(int argc, char **argv)
{
	(void)argc, (void)argv;
	bool right[3];
	if (!mask_pieces_same(400, 200) || !mask_pieces_same(424, 267) || !mask_pieces_same(700, 600)) {
		return 1;
	}
	int moving = mask_surfaces(400, 200, 2, &right[0]), still = mask_surfaces(400, 200, 20, &right[1]), small = mask_surfaces(100, 100, 20, &right[2]);
	printf("commands into surfaces: large, new %d, large, still %d, small, still %d; pictures right %d %d %d\n", moving, still, small, right[0], right[1], right[2]);
	if (moving == 0 || still != moving || small != 0 || !right[0] || !right[1] || !right[2]) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @mask_rect (2026-12-22): a mask that is an upright filled rectangle, and a scrollRect, cut the recorded commands themselves
   (NativePicture_clipBegin): no surface and no layer. Every day the same dream drew all it shows on the CPU, 420 ms a frame in
   Azahar. The same picture as the CPU's, also with a mask inside a mask and a translucent child; the right eye's clip lies at
   the mask's depth; what is wholly outside is not in the list. */
static BitmapData *rect_scene(bool gpu, bool rightEye, int *into, int *commands)
{
	BitmapData *stage = BitmapData_new(440, 240, false, 0xFF66AA22u), *photo = BitmapData_new(64, 64, true, 0);
	for (int y = 0; y < 64; y++) {
		for (int x = 0; x < 64; x++) {
			BitmapData_setPixel32(photo, x, y, 0xFF000000u | (uint32_t)(x * 4) << 16 | (uint32_t)(y * 4) << 8 | (uint32_t)((x ^ y) & 1) * 255u);
		}
	}
	Sprite *all = Sprite_new(), *room = Sprite_new(), *mask = Sprite_new(), *inner = Sprite_new(), *innerMask = Sprite_new(), *rolled = Sprite_new();
	Graphics *mg = Sprite_get_graphics(mask), *ig = Sprite_get_graphics(innerMask);
	Graphics_beginFill(mg, 0x123456, gpu ? 0.9 : 1); /* (Flash: a mask's transparency does not count) */
	Graphics_drawRect(mg, 0, 0, 200, 100);
	Graphics_endFill(mg);
	Graphics_beginFill(ig, 0, 1);
	Graphics_drawRect(ig, 10, 5, 40, 150);
	Graphics_endFill(ig);
	for (int i = 0; i < 6; i++) {
		Bitmap *b = Bitmap_new(photo, "auto", false);
		((DisplayObject *)b)->x = i * 60 - 20;
		((DisplayObject *)b)->y = i * 14 - 10;
		((DisplayObject *)b)->alpha = i == 2 ? 0.5 : 1;
		DisplayObjectContainer_addChild((DisplayObjectContainer *)(i < 4 ? room : inner), (DisplayObject *)b);
	}
	Bitmap *in = Bitmap_new(photo, "auto", false), *cut = Bitmap_new(photo, "auto", false), *off = Bitmap_new(photo, "auto", false);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)inner, (DisplayObject *)in);
	((DisplayObject *)in)->y = 60;
	((DisplayObject *)off)->x = 300;
	DisplayObjectContainer_addChild((DisplayObjectContainer *)room, (DisplayObject *)off);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)room, (DisplayObject *)inner);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)room, (DisplayObject *)innerMask);
	DisplayObject_set_mask((DisplayObject *)inner, (DisplayObject *)innerMask);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)rolled, (DisplayObject *)cut);
	as3_store_ptr(&((DisplayObject *)rolled)->scrollRect, Rectangle_alloc(10, 12, 30, 34));
	((DisplayObject *)rolled)->x = 250;
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)rolled);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)room);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)mask);
	DisplayObject_set_mask((DisplayObject *)room, (DisplayObject *)mask);
	Matrix m = {1, 0, 0, 1, 30, 20};
	ColorTransform ct = ColorTransform_new(1, 1, 1, 1, 0, 0, 0, 0);
	Gpu_maskLayers = gpu;
	Gpu_beginFrame(stage);
	DisplayObject_layersBegin();
	DisplayObject_layerTarget = stage;
	Gpu_recording = true;
	BitmapData_fillRect(stage, Rectangle_new(0, 0, 440, 240), 0xFF66AA22u);
	int was = Stereo_dx;
	Stereo_dx = rightEye ? 7 : 0;
	DisplayObjectContainer_renderRange((DisplayObjectContainer *)all, stage, &m, &ct, 0, 3);
	Stereo_dx = was;
	*into = 0, *commands = Gpu_list.count;
	for (int i = 0; i < Gpu_list.count; i++) {
		*into += Gpu_list.cmds[i].target != NULL;
	}
	Gpu_recording = false;
	DisplayObject_layerTarget = NULL;
	Gpu_playSoftware(&Gpu_list, stage, rightEye);
	Gpu_maskLayers = false;
	return stage;
}

/* @layer_group (2026-12-23): a "layer" with an "erase" child: the GPU puts only the part that is erased together on a surface and
   draws the rest straight, the same picture as the CPU's. Demons vs Fairyland's tower range was cut out of the map (black).
   An "erase" object that is in no layer changes nothing on the stage. */
static BitmapData *layer_scene(bool gpu, bool grouped, int w, int h, int *into, int *largest)
{
	BitmapData *stage = BitmapData_new(w, h, false, 0xFF66AA22u), *hole = BitmapData_new(60, 40, true, 0xFFFF0000u);
	Sprite *all = Sprite_new(), *group = Sprite_new(), *dark = Sprite_new(), *cutter = Sprite_new();
	Graphics *g = Sprite_get_graphics(dark), *cg = Sprite_get_graphics(cutter);
	Graphics_beginFill(g, 0x000000, 0.5);
	Graphics_drawRect(g, 0, 0, w - 20, h - 20);
	Graphics_endFill(g);
	Bitmap *b = Bitmap_new(hole, "auto", false);
	((DisplayObject *)b)->x = w > 600 ? 40 : 100;
	((DisplayObject *)b)->y = 50;
	((DisplayObject *)b)->scaleX = w > 600 ? 10 : 1; /* (more than one surface wide) */
	DisplayObjectContainer_addChild((DisplayObjectContainer *)cutter, (DisplayObject *)b);
	Graphics_beginFill(cg, 0x00FF00, 1);
	Graphics_drawRect(cg, 200, 120, 30, 30);
	Graphics_endFill(cg);
	((DisplayObject *)cutter)->blendMode = "erase";
	((DisplayObject *)group)->blendMode = grouped ? "layer" : "normal";
	((DisplayObject *)group)->alpha = 0.8;
	DisplayObjectContainer_addChild((DisplayObjectContainer *)group, (DisplayObject *)dark);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)group, (DisplayObject *)cutter);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)group);
	Matrix m = {1, 0, 0, 1, 10, 10};
	ColorTransform ct = ColorTransform_new(1, 1, 1, 1, 0, 0, 0, 0);
	Gpu_maskLayers = gpu;
	Gpu_beginFrame(stage);
	DisplayObject_layersBegin();
	DisplayObject_layerTarget = stage;
	Gpu_recording = true;
	BitmapData_fillRect(stage, Rectangle_new(0, 0, w, h), 0xFF66AA22u);
	DisplayObjectContainer_renderRange((DisplayObjectContainer *)all, stage, &m, &ct, 0, 1);
	*into = 0, *largest = 0;
	for (int i = 0; i < Gpu_list.count; i++) {
		const BitmapData *at = Gpu_list.cmds[i].target;
		if (at != NULL && at != stage && at->gpuSurface) {
			++*into;
			*largest = at->width * at->height > *largest ? at->width * at->height : *largest;
		} else if (Gpu_list.cmds[i].blend == GPUBLEND_ERASE) {
			*largest = 1 << 30; /* the screen's own alpha: black on the console */
		}
	}
	Gpu_recording = false;
	DisplayObject_layerTarget = NULL;
	Gpu_playSoftware(&Gpu_list, stage, false);
	Gpu_maskLayers = false;
	return stage;
}

static int check_layer_group(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0;
	for (int k = 0; k < 3; k++) {
		int w = k == 1 ? 800 : 440, h = k == 1 ? 600 : 240, into, largest, x, y;
		bool grouped = k < 2;
		BitmapData *cpu = layer_scene(false, grouped, w, h, &x, &y), *gpu = layer_scene(true, grouped, w, h, &into, &largest);
		int differ = 0;
		for (y = 0; y < h; y++) {
			for (x = 0; x < w; x++) {
				uint32_t a = BitmapData_getPixel(cpu, x, y), b = BitmapData_getPixel(gpu, x, y);
				bool same = true;
				for (int s = 0; s < 24; s += 8) {
					int d = (int)(a >> s & 255) - (int)(b >> s & 255);
					same = same && d <= 2 && d >= -2;
				}
				differ += !same;
			}
		}
		uint32_t hole = BitmapData_getPixel(gpu, 130, 80) & 0xFFFFFF, drawn = BitmapData_getPixel(gpu, 220, 140) & 0xFFFFFF, dark = BitmapData_getPixel(gpu, 30, 30) & 0xFFFFFF;
		printf("%dx%d %s: %d pixels differ, erased %06x %06x, dark %06x, %d into surfaces, largest %d\n", w, h, grouped ? "layer" : "no layer", differ,
			(unsigned)hole, (unsigned)drawn, (unsigned)dark, into, largest);
		bad += differ != 0 || dark == 0x66AA22 || (grouped ? hole != 0x66AA22 || drawn != 0x66AA22 || into == 0 || largest > 512 * 256 : hole != dark || drawn != dark || largest != 0);
	}
	printf(bad ? "wrong\n" : "ok\n");
	return bad != 0;
}

static int check_mask_rect(int argc, char **argv)
{
	(void)argc, (void)argv;
	int into, commands, cpuInto, cpuCommands, bad = 0;
	for (int eye = 0; eye < 2; eye++) {
		BitmapData *cpu = rect_scene(false, eye, &cpuInto, &cpuCommands), *gpu = rect_scene(true, eye, &into, &commands);
		int differ = 0, shown = 0;
		for (int y = 0; y < 240; y++) {
			for (int x = 0; x < 440; x++) {
				uint32_t a = BitmapData_getPixel(cpu, x, y), b = BitmapData_getPixel(gpu, x, y);
				/* (a translucent picture through a layer and straight onto the target: one step of rounding) */
				bool same = true;
				for (int s = 0; s < 24; s += 8) {
					int d = (int)(a >> s & 255) - (int)(b >> s & 255);
					same = same && d <= 2 && d >= -2;
				}
				differ += !same;
				shown += (b & 0xFFFFFF) != 0x66AA22;
			}
		}
		printf("%s eye: %d pixels differ, %d drawn, %d commands (%d into surfaces)\n", eye ? "right" : "left", differ, shown, commands, into);
		bad += differ != 0 || shown < 5000 || into != 0 || commands > 8;
	}
	/* a filled rectangle with an outline of alpha 0 is one fill, not a layer drawn on the CPU (Graphics.recordableOn) */
	BitmapData *stage = BitmapData_new(440, 240, false, 0);
	Sprite *all = Sprite_new(), *black = Sprite_new();
	Graphics *g = Sprite_get_graphics(black);
	Graphics_lineStyle(g, 1, 0xFF00, 0, false, "normal", NULL, NULL, 3);
	Graphics_beginFill(g, 0, 1);
	Graphics_drawRect(g, 0, 0, 440, 240);
	Graphics_endFill(g);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)black);
	Matrix m = {1, 0, 0, 1, 0, 0};
	Gpu_beginFrame(stage);
	DisplayObject_layersBegin();
	DisplayObject_layerTarget = stage;
	Gpu_recording = true;
	DisplayObjectContainer_renderRange((DisplayObjectContainer *)all, stage, &m, NULL, 0, 1);
	Gpu_recording = false;
	DisplayObject_layerTarget = NULL;
	bool fill = Gpu_list.count == 1 && Gpu_list.cmds[0].op == GPUCMD_FILL;
	printf("an outline of alpha 0: %d commands, a fill %d\n", Gpu_list.count, fill);
	bad += !fill;
	printf(bad ? "wrong\n" : "ok\n");
	return bad != 0;
}

/* platform/common/tiletexels.h: a picture of indices as 8x8 tiles, as one pixel after the other gives it; the rest is left alone */
static int check_tile_texels(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 45, H = 27, WIDE = 8, HIGH = 5 };
	static const uint8_t spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	static uint8_t src[W * H];
	static uint32_t texel[256], got[WIDE * HIGH * 64], want[WIDE * HIGH * 64];
	for (int i = 0; i < 256; i++)
		texel[i] = 0x01020304u * (uint32_t)i + 7;
	int wrong = 0;
	for (int w = 1; w <= W; w += 4)
		for (int h = 1; h <= H; h++) {
			for (int i = 0; i < W * H; i++) /* a tile of one colour, one with a single other pixel, noise */
				src[i] = (uint8_t)(i % W < 16 ? 9 + (i == 11 * W + 12) : i * 37 + i / W * 11);
			for (int i = 0; i < WIDE * HIGH * 64; i++)
				got[i] = want[i] = 0xDEADu;
			TileTexels_picture(got, WIDE, src, W, w, h, texel);
			for (int y = 0; y < h; y++)
				for (int x = 0; x < w; x++)
					want[((y >> 3) * WIDE + (x >> 3)) * 64 + spread[y & 7] * 2 + spread[x & 7]] = texel[src[y * W + x]];
			wrong += memcmp(got, want, sizeof got) != 0;
		}
	printf("wrong pictures: %d\n%s\n", wrong, wrong != 0 ? "wrong" : "ok");
	return wrong != 0;
}

/* a pixel of a picture at half its size (platform/common/tiletexels.h TileTexels_mean): the plain sums, a clear pixel adds no colour */
static int check_half_texels(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t seed = 1;
	int wrong = 0;
	for (int i = 0; i < 200000; i++) {
		uint32_t p[4], a = 0, r = 0, g = 0, b = 0;
		for (int k = 0; k < 4; k++) {
			seed = seed * 1664525u + 1013904223u;
			uint32_t v = seed ^ seed >> 13;
			p[k] = i % 4 == 0 ? v | 0xFF000000u : i % 4 == 1 ? (k > 0 ? p[0] : v) : i % 4 == 2 && k < 2 ? v & 0xFFFFFFu : v;
			uint32_t pa = p[k] >> 24;
			a += pa, r += ((p[k] >> 16) & 255) * pa, g += ((p[k] >> 8) & 255) * pa, b += (p[k] & 255) * pa;
		}
		uint32_t got = TileTexels_mean(p[0], p[1], p[2], p[3]);
		uint32_t want = a == 0 ? 0 : ((a + 2) / 4) << 24 | ((r + a / 2) / a) << 16 | ((g + a / 2) / a) << 8 | (b + a / 2) / a;
		if (p[0] == p[1] && p[0] == p[2] && p[0] == p[3]) {
			want = p[0];
		}
		wrong += got != want;
	}
	printf("wrong pixels: %d\n", wrong);
	/* the smaller texels: which kind, and what the GPU makes of them again; the mean of 4 x 4 of one colour is that colour */
	static const uint32_t colour[5][2] = {{0x00000080u, 0x000000FFu}, {0x40404080u, 0x101010FFu}, {0x204060FFu, 0xFFFFFFFFu}, {0x20406080u, 0x000000FFu}, {0, 0}};
	static const int kinds[5] = {TILETEXELS_ALPHA, TILETEXELS_GREY, TILETEXELS_COVERED, TILETEXELS_FULL, TILETEXELS_ALPHA};
	int bad = 0;
	for (int i = 0; i < 5; i++) {
		uint32_t tiles[4 * 64];
		for (int k = 0; k < 4 * 64; k++) {
			tiles[k] = k >= 2 * 64 ? 0x12345678u : k < 64 ? colour[i][0] : colour[i][1]; /* (two tiles of the four are looked at) */
		}
		bad += TileTexels_kind(tiles, 4, 2, 1) != kinds[i];
		for (int kind = kinds[i]; kind >= 0; kind = kind == TILETEXELS_SHORT ? -1 : TILETEXELS_SHORT) {
			uint16_t out[2 * 64];
			if (kind == TILETEXELS_FULL) {
				continue;
			}
			TileTexels_pack(out, tiles, 2, kind);
			for (int k = 0; k < 2 * 64; k += 16) {
				double sum[4] = {0};
				for (int j = k; j < k + 16; j++) {
					double r = 0, g = 0, b = 0, a = 255;
					uint32_t v = out[j];
					if (kind == TILETEXELS_ALPHA) {
						a = ((uint8_t *)out)[j];
					} else if (kind == TILETEXELS_GREY) {
						r = g = b = v >> 8, a = v & 255;
					} else if (kind == TILETEXELS_COVERED) {
						r = (v >> 11) * 255.0 / 31, g = (v >> 5 & 63) * 255.0 / 63, b = (v & 31) * 255.0 / 31;
					} else {
						r = (v >> 12) * 17, g = (v >> 8 & 15) * 17, b = (v >> 4 & 15) * 17, a = (v & 15) * 17;
						bad += r > a || g > a || b > a;
					}
					sum[0] += r / 16, sum[1] += g / 16, sum[2] += b / 16, sum[3] += a / 16;
				}
				double off = kind == TILETEXELS_SHORT || kind == TILETEXELS_COVERED ? 1.1 : 0;
				for (int part = 0; part < 4; part++) {
					bad += fabs(sum[part] - (double)(tiles[k] >> (24 - 8 * part) & 255)) > off;
				}
			}
		}
	}
	printf("wrong smaller texels: %d\n%s\n", bad, wrong + bad != 0 ? "wrong" : "ok");
	return wrong + bad != 0;
}

/* @blur_small (2026-12-24): a wide blur worked out in cells of several pixels (flash/filters.c blur_cell) beside the same blur at the
 * full size: no channel (as it lies on black) farther off than 10 of 255, a flat opaque picture stays as it is, in place and from
 * another bitmap give the same, a source rectangle that reaches beyond the bitmap is read as empty there. A picture drawn on up to
 * its edge and a narrow blur are not touched. Run with the address sanitizer: sizes that are no whole number of cells, one pixel wide or high too. */
extern bool FilterNative_blurFull;
static int blur_worst(const BitmapData *a, const BitmapData *b)
{
	int worst = 0;
	for (int y = 0; y < a->height; y++) {
		for (int x = 0; x < a->width; x++) {
			uint32_t c = BitmapData_getPixel32(a, x, y), d = BitmapData_getPixel32(b, x, y);
			for (int s = 0; s < 32; s += 8) {
				int p = s == 24 ? (int)(c >> 24) : (int)(((c >> s) & 255) * (c >> 24) / 255), q = s == 24 ? (int)(d >> 24) : (int)(((d >> s) & 255) * (d >> 24) / 255);
				worst = abs(p - q) > worst ? abs(p - q) : worst;
			}
		}
	}
	return worst;
}

static int check_blur_small(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int sizes[][2] = {{160, 120}, {131, 77}, {33, 200}, {1, 60}, {60, 1}, {7, 5}};
	const struct { double x, y; int q; bool same; } blurs[] = {{16, 16, 3, true}, {60, 60, 1, true}, {20, 20, 2, false}, {40, 12, 3, false}, {6, 90, 2, false},
		{70, 70, 1, false}, {100, 140, 3, false}, {255, 255, 1, false}};
	int fails = 0, small = 0;
	uint32_t seed = 77;
	for (int k = 0; k < (int)(sizeof sizes / sizeof *sizes); k++) {
		const int w = sizes[k][0], h = sizes[k][1];
		BitmapData *src = BitmapData_new(w, h, true, 0), *flat = BitmapData_new(w, h, true, 0xFF3080C0u);
		BitmapData_pixelsNow(src);
		for (int i = 0; i < 30; i++) {
			seed = seed * 1664525u + 1013904223u;
			BitmapData_fillRect(src, Rectangle_new((int)((seed >> 7) % (unsigned)w), (int)((seed >> 15) % (unsigned)h), 3 + i, 28 - i / 2.0),
				(i % 3 ? 0xFF000000u : 0x70000000u) | (seed >> 8));
		}
		for (int b = 0; b < (int)(sizeof blurs / sizeof *blurs); b++) {
			const Rectangle all = Rectangle_new(0, 0, w, h), more = Rectangle_new(-9, -13, w + 30, h + 25);
			BitmapData *out[2], *beyond[2];
			for (int full = 0; full < 2; full++) {
				FilterNative_blurFull = full != 0;
				out[full] = BitmapData_new(w, h, true, 0), beyond[full] = BitmapData_new(w + 30, h + 25, true, 0x80FFFFFFu);
				FilterNative_blur(out[full], src, all, Point_new(0, 0), blurs[b].x, blurs[b].y, blurs[b].q);
				FilterNative_blur(beyond[full], src, more, Point_new(0, 0), blurs[b].x, blurs[b].y, blurs[b].q);
			}
			FilterNative_blurFull = false;
			BitmapData *place = BitmapData_new(w, h, true, 0), *plain = BitmapData_new(w, h, true, 0);
			BitmapData_copyPixels(place, src, all, Point_new(0, 0), false);
			FilterNative_blur(place, place, all, Point_new(0, 0), blurs[b].x, blurs[b].y, blurs[b].q);
			FilterNative_blur(plain, flat, all, Point_new(0, 0), blurs[b].x, blurs[b].y, blurs[b].q);
			const int one = blur_worst(out[0], out[1]), two = blur_worst(beyond[0], beyond[1]), most = blurs[b].same ? 0 : 10; /* one: up to its edge */
			small += two > 0;
			if (one > 0 || two > most || blur_worst(place, out[0]) != 0 || blur_worst(plain, flat) != 0) {
				printf("%d x %d, blur %g x %g quality %d: %d and %d beside the full size, in place %d, a flat colour %d\n", w, h, blurs[b].x, blurs[b].y,
					blurs[b].q, one, two, blur_worst(place, out[0]), blur_worst(plain, flat));
				fails++;
			}
		}
	}
	printf("%d blurs at a smaller size\n", small);
	if (fails || small < 10) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
