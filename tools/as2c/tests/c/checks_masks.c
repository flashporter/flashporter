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

/* @mask_shown: on a screen that shows the stage smaller, a masked picture is put together as large as the screen shows it, in one piece, with
   surfaces and, where there is no room for them, on the CPU (DisplayObject.clipAsShown) */
/* A bitmap mask can be a sibling. Its owner's saved composite is not on
   the mask's parent chain. Never rewrite a layer read earlier this frame. */
static int check_bitmap_mask_swap(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	BitmapData *shown = BitmapData_new(48, 48, true, 0xFFFFFFFFu);
	BitmapData *hidden = BitmapData_new(48, 48, true, 0);
	BitmapData *area = BitmapData_new(96, 96, false, 0);
	Bitmap *picture = Bitmap_new(BitmapData_new(48, 48, false, 0xFF00FF00u), "auto", false);
	Bitmap *mask = Bitmap_new(shown, "auto", false);
	Sprite *all = Sprite_new();
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)picture);
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)mask);
	DisplayObject_set_cacheAsBitmap((DisplayObject *)picture, true);
	DisplayObject_set_cacheAsBitmap((DisplayObject *)mask, true);
	DisplayObject_set_mask((DisplayObject *)picture, (DisplayObject *)mask);
	BitmapData *first = NULL;
	for (int pass = 0; pass < 4; ++pass) {
		if (pass != 1) {
			DisplayObject_layerFrame++;
		}
		Bitmap_set_bitmapData(mask, pass % 2 ? hidden : shown);
		BitmapData_fillRect(area, Rectangle_new(0, 0, 96, 96), 0);
		BitmapData_pixelsNow(area);
		DisplayObject_drawOnto((DisplayObject *)all, area, true, NULL, false, NULL, NULL, NULL, false);
		if (!pass) {
			first = picture->_clipBd;
		}
		uint32_t got = BitmapData_getPixel(area, 24, 24);
		if (!first || got != (pass % 2 ? 0u : 0x00FF00u) || BitmapData_getPixel(first, 24, 24) != 0x00FF00u) {
			printf("mask pass %d got %06x kept %d\n", pass, (unsigned)got, first != NULL);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

static int check_mask_shown(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0;
	bool right, whole;
	const int before = mask_surfaces(860, 480, 2, &whole);
	Gpu_shownScale = 0.45;
	const int shown = mask_surfaces(860, 480, 2, &right);
	bad += !right || !whole || shown == 0 || shown * 3 > before;
	printf("commands into surfaces: %d, as large as shown %d; right %d %d\n", before, shown, whole, right);
	const int none = mask_surfaces_on(860, 480, 2, &right, false); /* (no surfaces at all) */
	bad += !right || none != 0;
	Gpu_shownScale = 1;
	printf("%s\n", bad != 0 ? "wrong" : "ok");
	return bad != 0;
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
		((DisplayObject *)b)->_alpha = i == 2 ? 0.5 : 1;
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
	((DisplayObject *)group)->_alpha = 0.8;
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

/* @file_records: platform/common/handles.h. The driver's part of an open file lies at an address that 8 divides (12 bytes behind the
   start in the C library: a 64-bit position over the end of a page), and the first files need nothing of malloc */
static int recordsAsked;
static void *records_more(size_t n) { recordsAsked++; return malloc(n); }
static void *records_none(size_t n) { (void)n; return NULL; }
static int check_file_records(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { OPEN_FILES = RECORDS + 3 };
	FileRecord *open[OPEN_FILES];
	for (int i = 0; i < OPEN_FILES; i++) {
		open[i] = FileRecord_take(24, records_more);
		if (open[i] == NULL || ((uintptr_t)open[i]->part & 7) != 0) { printf("record %d: the driver's part is at %p\n", i, open[i] != NULL ? (void *)open[i]->part : NULL); return 1; }
		for (int k = 0; k < 24; k++) if (open[i]->part[k] != 0) { printf("record %d is not clear\n", i); return 1; }
		memset(open[i]->part, 0xA5, 24);
		for (int k = 0; k < i; k++) if (open[k] == open[i]) { printf("two files with one record\n"); return 1; }
	}
	if (recordsAsked != 3) { printf("%d records from malloc, not 3\n", recordsAsked); return 1; }
	FileRecord_give(open[5], free);
	FileRecord *again = FileRecord_take(24, records_none), *large = FileRecord_take(RECORD_ROOM + 1, records_more);
	if (again != open[5] || again->part[0] != 0) { printf("a record given back is not used again, or not clear\n"); return 1; }
	if (large == NULL || recordsAsked != 4 || ((uintptr_t)large->part & 7) != 0) { printf("a large part has no record of its own\n"); return 1; }
	if (FileRecord_take(24, records_none) != NULL) { printf("a record from nowhere\n"); return 1; }
	FileRecord_give(large, free);
	for (int i = 0; i < OPEN_FILES; i++) { FileRecord_give(open[i], free); }
	for (int i = 0; i < RECORDS; i++) if (FileRecord_take(24, records_none) == NULL) { printf("not all came back\n"); return 1; }
	printf("ok\n");
	return 0;
}

/* platform/common/tiletexels.h TileTexels_shows: which tiles of a square are written again, against each of their pixels asked one by one
   (a square has a pixel of its neighbours around it and repeats the picture's edge) */
static int check_tiles_touched(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int w = 61, h = 45;
	int bad = 0, shown = 0;
	uint32_t seed = 9;
	for (int k = 0; k < 400; k++) {
		int32_t v[4];
		for (int i = 0; i < 4; i++) {
			seed = seed * 1103515245u + 12345u;
			v[i] = (int32_t)((seed >> 9) % (uint32_t)(i & 1 ? h : w));
		}
		const int32_t box[4] = {v[0] < v[2] ? v[0] : v[2], v[1] < v[3] ? v[1] : v[3], (v[0] < v[2] ? v[2] : v[0]) + 1, (v[1] < v[3] ? v[3] : v[1]) + 1};
		for (int ty = -1; ty < h + 16; ty += 8) {
			for (int tx = -1; tx < w + 16; tx += 8) {
				bool any = false;
				for (int i = 0; i < 64; i++) {
					const int x = tx + (i & 7), y = ty + (i >> 3), px = x < 0 ? 0 : x < w ? x : w - 1, py = y < 0 ? 0 : y < h ? y : h - 1;
					any = any || (px >= box[0] && px < box[2] && py >= box[1] && py < box[3]);
				}
				bad += any != TileTexels_shows(box, tx, ty, w, h);
				shown += any;
			}
		}
	}
	if (bad > 0 || shown < 1000) {
		printf("%d wrong, %d shown\n", bad, shown);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* platform/common/tiletexels.h: a picture of indices as 8x8 tiles, as one pixel after the other gives it; the rest is left alone */
static int check_tile_texels(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 45, H = 27, WIDE = 8, HIGH = 5 };
	static const uint8_t spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	static AS3_PLAIN uint8_t src[W * H];
	static AS3_PLAIN uint32_t texel[256], got[WIDE * HIGH * 64], want[WIDE * HIGH * 64];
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

/* @tile_halve: a texture at half its size, in place: each texel the mean of the four at its place, for every number of filled tiles;
   beside them it is clear (Alter's grass, Azahar, 64 MB) */
static uint32_t *tile_at(uint32_t *texels, int across, int x, int y)
{
	static const uint8_t spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	return &texels[((y >> 3) * across + (x >> 3)) * 64 + spread[y & 7] * 2 + spread[x & 7]];
}
static int check_tile_halve(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { WIDE = 8, HIGH = 4 };
	static AS3_PLAIN uint32_t was[WIDE * HIGH * 64], got[WIDE * HIGH * 64];
	int wrong = 0;
	for (int w = 1; w <= WIDE; w++) {
		for (int h = 1; h <= HIGH; h++) {
			for (int i = 0; i < WIDE * HIGH * 64; i++) {
				was[i] = got[i] = (uint32_t)i * 2654435761u ^ (uint32_t)(i * i);
			}
			TileTexels_halve(got, WIDE, w, h);
			for (int y = 0; y < (h + 1) / 2 * 8; y++) {
				for (int x = 0; x < (w + 1) / 2 * 8; x++) {
					uint32_t want = 0;
					for (int s = 0; s < 32 && x < w * 4 && y < h * 4; s += 8) {
						uint32_t sum = 2;
						for (int k = 0; k < 4; k++) { sum += *tile_at(was, WIDE, x * 2 + (k & 1), y * 2 + (k >> 1)) >> s & 255; }
						want |= sum / 4 << s;
					}
					wrong += *tile_at(got, WIDE / 2, x, y) != want;
				}
			}
		}
	}
	printf("wrong texels: %d\n%s\n", wrong, wrong != 0 ? "wrong" : "ok");
	return wrong != 0;
}

/* @tile_thrift: pictures shown in turn that have no room together: the oldest goes for the next, which is the one wanted soonest. After
   one round they are half as large (tiletexels.h TileTexels_thrifty) and none is made anew any more; with room all stay whole */
static int check_tile_thrift(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { SHOWN = 7, FULL = 4 };
	int bad = 0;
	for (int room = SHOWN * 2; room <= SHOWN * FULL; room += 7) {
		int size[SHOWN] = {0}, late = 0, small = 0;
		uint32_t used[SHOWN] = {0}, given[SHOWN] = {0};
		for (uint32_t now = 1; now < 400; now++) {
			const int want = (int)(now % SHOWN);
			if (size[want] == 0) {
				late += now > 100;
				const int kind = TileTexels_thrifty(TILETEXELS_FULL, given[want], now), need = TileTexels_bytes(kind);
				for (;;) {
					int all = need, oldest = -1;
					for (int i = 0; i < SHOWN; i++) {
						all += size[i];
						if (size[i] > 0 && (oldest < 0 || used[i] < used[oldest])) { oldest = i; }
					}
					if (all <= room || oldest < 0) { break; }
					size[oldest] = 0, given[oldest] = now;
				}
				size[want] = need;
			}
			used[want] = now;
		}
		for (int i = 0; i < SHOWN; i++) { small += size[i] == 2; }
		if (late != 0 || (room == SHOWN * FULL && small != 0)) { bad++; printf("room %d: %d made anew, %d small\n", room, late, small); }
	}
	/* Even at two bytes per pixel a short loop may still be larger than memory.
	   At least half the reads must hit. Do not evict last frame's pictures or
	   keep a picture that has been idle for a second ahead of the loop. */
	uint32_t last[SHOWN] = {0};
	int misses = 0;
	for (uint32_t frame = 1; frame <= 210; frame++) {
		const int want = (int)(frame % SHOWN);
		if (last[want] == 0) {
			int victim = -1, held = 0;
			for (int j = 0; j < SHOWN; j++) {
				if (last[j] == 0) {
					continue;
				}
				held++;
				if (victim < 0 || TileTexels_goesFirst(frame - last[j], 0, frame - last[victim], 0)) {
					victim = j;
				}
			}
			if (held >= 5) {
				last[victim] = 0;
			}
			misses += frame > 70;
		}
		last[want] = frame;
	}
	/* Three old 64 KiB allocations separated by live data cannot satisfy
	   a request for 128 KiB. A cold exact fit should win before a larger
	   block, independent of traversal order. Age wraps at UINT32_MAX. */
	const uint32_t ages[] = {300, 200, 100, 59, 122, 76, 84};
	const size_t kib[] = {64, 64, 64, 128, 256, 128, 128};
	for (int reverse = 0; reverse <= 1; reverse++) {
		size_t held = 0;
		uint32_t age = 0;
		int choice = -1;
		for (int n = 0; n < 7; n++) {
			int i = reverse ? 6 - n : n;
			uint32_t seen = 12u - ages[i];
			if (TileTexels_betterFit(128, 60, kib[i], 12u - seen, held, age)) {
				held = kib[i];
				age = 12u - seen;
				choice = i;
			}
		}
		bad += choice != 6;
	}
	bad += TileTexels_betterFit(128, 60, 256, 59, 0, 0);
	bad += !TileTexels_betterFit(128, 60, 128, 60, 0, 0);
	bad += TileTexels_betterFit(128, 60, 64, 300, 0, 0);
	printf("loop reloads: %d of 140\n", misses);
	bad += misses > 70 || !TileTexels_goesFirst(25, 1, 2, 2) || TileTexels_goesFirst(1, 2, 3, 1);
	bad += TileTexels_thrifty(TILETEXELS_ALPHA, 5, 6) != TILETEXELS_ALPHA || TileTexels_thrifty(TILETEXELS_FULL, 5, 5 + TILETEXELS_SOON) != TILETEXELS_FULL;
	printf("wrong: %d\n%s\n", bad, bad != 0 ? "wrong" : "ok");
	return bad != 0;
}

/* @few_points: an outline with fewer points has the same box through any matrix (raster.c GraphicsRaster_pointsFew); of many scattered
   ones few are left. Boxes on a grid, a cloud, a circle, a line, one place */
As3List *GraphicsRaster_pointsNew(void);
void GraphicsRaster_pointsFew(As3List *points);
void GraphicsRaster_pointsCorners(As3List *to, Number l, Number t, Number r, Number bo, Number a, Number b, Number c, Number d, Number tx, Number ty);
static int check_few_points(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0;
	uint32_t seed = 7;
	for (int kind = 0; kind < 5; kind++) {
		for (int boxes = 1; boxes < 300; boxes = boxes * 3 + 1) {
			As3List *all = GraphicsRaster_pointsNew(), *few = GraphicsRaster_pointsNew();
			for (int i = 0; i < boxes; i++) {
				seed = seed * 1664525u + 1013904223u;
				Number x = seed >> 20, y = (seed >> 8) & 4095, w = 1 + (seed & 63) / 7.0;
				if (kind == 1) { x = i % 17 * 40, y = i / 17 * 40, w = 40; }
				if (kind == 2) { x = 900 * cos(i * 0.7), y = 900 * sin(i * 0.7), w = 0; }
				if (kind == 3) { x = i * 1.1, y = i * 3.3, w = 0; }
				if (kind == 4) { x = 5, y = 6, w = 0; }
				GraphicsRaster_pointsCorners(all, x, y, x + w, y + w, 1, 0, 0, 1, 0, 0);
				GraphicsRaster_pointsCorners(few, x, y, x + w, y + w, 1, 0, 0, 1, 0, 0);
			}
			GraphicsRaster_pointsFew(few);
			for (int turn = 0; turn < 64; turn++) {
				const Number c = cos(turn * 0.0981747704), s = sin(turn * 0.0981747704);
				Number most[2] = {-1e30, -1e30};
				for (int k = 0; k < 2; k++) {
					const As3List *l = k == 0 ? all : few;
					const Number *p = (const Number *)(const void *)l->items;
					for (uint32_t i = 0; i + 1 < l->length; i += 2) { most[k] = fmax(most[k], p[i] * c + p[i + 1] * s); }
				}
				if (fabs(most[0] - most[1]) > 1e-9 && bad++ < 5) { printf("kind %d, %d boxes, turn %d: %f, not %f\n", kind, boxes, turn, most[1], most[0]); }
			}
			if ((kind < 2 && boxes > 100 && few->length > 100) || few->length > all->length) { bad++; printf("kind %d, %d boxes: %u numbers left\n", kind, boxes, (unsigned)few->length); }
		}
	}
	printf("wrong: %d\n%s\n", bad, bad != 0 ? "wrong" : "ok");
	return bad != 0;
}

/* @tile_side: the squares of a still picture: small where it is mostly empty, large where they would save nothing or be too many; the
   last pixel of a row and of the picture counts */
static int tile_side_of(int w, int h, int kind)
{
	static TileSide look;
	uint32_t row[256];
	TileSide_begin(&look, w, h);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x += 256) {
			int n = w - x < 256 ? w - x : 256;
			for (int i = 0; i < n; i++) {
				int at = x + i;
				bool on = kind == 0 || (kind == 1 && at / 20 == y / 40 && y % 150 < 40) || (kind == 2 && at == w - 1 && y == h - 1) || (kind == 3 && at % 60 == 0 && y % 60 == 0);
				row[i] = on ? 0x40FFFFFFu : 0;
			}
			TileSide_look(&look, x, y, row, n);
		}
	}
	int seen = 0;
	for (int i = 0; i < TILESIDE_ACROSS * TILESIDE_ACROSS; i++) { seen += look.seen[2][i]; }
	return kind == 2 && seen != 1 ? -seen : TileSide_best(&look);
}
static int check_tile_side(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int got[7] = {tile_side_of(157, 653, 0), tile_side_of(157, 653, 1), tile_side_of(500, 500, 2), tile_side_of(1000, 1000, 3), tile_side_of(3000, 100, 2) > 0 ? 1 : 0,
		tile_side_of(300, 40, 1), tile_side_of(62, 62, 2)};
	/* full; a few lines; one pixel; everywhere a little; too large to look at (nothing is marked) ... */
	if (got[0] != 254 || got[1] != 126 || got[2] != 62 || got[3] != 254 || got[4] != 0) {
		printf("sides %d %d %d %d %d %d %d\n", got[0], got[1], got[2], got[3], got[4], got[5], got[6]);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @tile_folds: how small a picture's texture may be (TileTexels_folds): never fewer texels than pixels, and which textures go when a few of
   the last frame drew are wanted again and two more came (TileTexels_goesFirst): 10 with room for 10, two are made, not one after the
   other all of them (Prowlies: 1.3 MB a frame, Azahar, 64 MB) */
static int check_tile_folds(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = TileTexels_folds(1, 0, 0, 1, 0.5f) != 1 || TileTexels_folds(0.41f, 0, 0, 0.41f, 0.5f) != 2 || TileTexels_folds(0.41f, 0, 0, 1.2f, 0.5f) != 0 ||
		TileTexels_folds(0, 0.5f, -0.5f, 0, 0.5f) != 2 || TileTexels_folds(0, 0.51f, -0.5f, 0, 0.5f) != 1 || TileTexels_folds(1, 0, 0, 1, 1) != 0;
	/* A skew can stretch the diagonal past a screen pixel even though both axes fit.
	   The unit diagonal (1, 1)/sqrt(2) reaches (0.7, 0.3)/sqrt(2), longer than 1/2.
	   Reflections, a quarter-sized copy and a true rotation at the limit. */
	bad += TileTexels_folds(0.4f, 0, 0.3f, 0.3f, 1) != 0;
	bad += TileTexels_folds(-0.4f, 0, 0.3f, 0.3f, 0.5f) != 1;
	bad += TileTexels_folds(0.3f, 0.4f, -0.4f, 0.3f, 0.5f) != 2;
	bad += TileTexels_folds(0.3f, 0, 0.1f, 0.3f, 1) != 1;
	enum { ALL = 12, ROOM = 10 };
	uint32_t used[ALL] = {0}, turn[ALL] = {0}, turns = 0, made = 0;
	bool there[ALL] = {false};
	for (int i = 2; i < ALL; i++) {
		there[i] = true, used[i] = 1, turn[i] = ++turns;
	}
	for (uint32_t frame = 2; frame <= 2; frame++) {
		for (int i = 0; i < ALL; i++) {
			int held = 0, goes = -1;
			for (int k = 0; k < ALL; k++) {
				held += there[k];
				if (there[k] && frame > used[k] && (goes < 0 || TileTexels_goesFirst(frame - used[k], turn[k], frame - used[goes], turn[goes]))) {
					goes = k;
				}
			}
			if (!there[i]) {
				if (held == ROOM && goes < 0) {
					continue; /* (all of them are drawn in this frame: it is left out) */
				}
				if (held == ROOM) {
					there[goes] = false;
				}
				there[i] = true;
				made++;
			}
			used[i] = frame, turn[i] = ++turns;
		}
	}
	printf("wrong sizes %d, made in the frame: %u\n", bad, (unsigned)made);
	if (bad || made > 2) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* a pixel of a picture at half its size (platform/common/tiletexels.h TileTexels_mean): the plain sums, a clear pixel adds no colour */
static int check_half_texels(int argc, char **argv)
{
	(void)argc, (void)argv;
	uint32_t seed = 1;
	int wrong = 0;
	for (int i = 0; i < 250000; i++) {
		uint32_t p[4], a = 0, r = 0, g = 0, b = 0;
		for (int k = 0; k < 4; k++) {
			seed = seed * 1664525u + 1013904223u;
			uint32_t v = seed ^ seed >> 13;
			p[k] = i % 4 == 0 ? v | 0xFF000000u : i % 4 == 1 ? (k > 0 ? p[0] : v) : i % 4 == 2 && k < 2 ? v & 0xFFFFFFu : v;
			if (i >= 200000) { /* (one colour, each pixel as clear as it likes: a soft light's edge; every eighth pixel of another colour) */
				p[k] = k == 0 || (v & 7) == 0 ? v : (p[0] & 0xFFFFFFu) | (i % 8 == 0 ? (v >> 30) << 24 : v & 0xFF000000u);
			}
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
	/* A page can start out opaque and grey. A single coloured translucent texel
	   anywhere in the filled tiles requires all four bytes. Ignore row padding. */
	for (int pos = 0; pos < 256; pos++) {
		uint32_t src[256], dst[130];
		for (int i = 0; i < 256; i++) {
			src[i] = i == pos ? 0x32008090u : 0x333333FFu;
		}
		bad += TileTexels_kind(src, 2, 1, 2) != ((pos & 64) ? TILETEXELS_GREY : TILETEXELS_FULL);
		dst[0] = dst[129] = 0xABCDEF01u;
		TileTexels_pack(dst + 1, src, 2, TILETEXELS_FULL);
		bad += dst[0] != 0xABCDEF01u || dst[129] != 0xABCDEF01u || memcmp(src, dst + 1, 128 * sizeof(uint32_t)) != 0;
	}
	printf("wrong smaller texels: %d\n%s\n", bad, wrong + bad != 0 ? "wrong" : "ok");
	return wrong + bad != 0;
}

/* @blend_moving (2026-12-24): a drawing with a blend mode that moves in every frame is put together on a GPU surface and blended from
   there, the same picture as the CPU's. The smoke over Happy Wheels' menu, 900x500, was filled on the CPU: 412 ms a frame. */
static BitmapData *smoke_scene(bool gpu, const char *mode, int *into)
{
	enum { W = 440, H = 240 };
	BitmapData *stage = BitmapData_new(W, H, false, 0xFF6080A0u), *tile = BitmapData_new(32, 32, true, 0xFFC04020u);
	BitmapData_fillRect(tile, Rectangle_new(0, 0, 16, 16), 0xFF20C0E0u);
	Sprite *all = Sprite_new(), *smoke = Sprite_new();
	Graphics *g = Sprite_get_graphics(smoke);
	Graphics_beginBitmapFill(g, tile, NULL, true, false);
	Graphics_drawRect(g, 0, 0, W * 2, H * 2);
	Graphics_endFill(g);
	((DisplayObject *)smoke)->blendMode = mode;
	((DisplayObject *)smoke)->_alpha = 0.5;
	DisplayObjectContainer_addChild((DisplayObjectContainer *)all, (DisplayObject *)smoke);
	Matrix m = {1, 0, 0, 1, 0, 0};
	ColorTransform ct = ColorTransform_new(1, 1, 1, 1, 0, 0, 0, 0);
	Gpu_maskLayers = gpu;
	for (int frame = 0; frame < 3; frame++) {
		((DisplayObject *)smoke)->x = -3 * frame;
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = stage;
		Gpu_recording = true;
		BitmapData_fillRect(stage, Rectangle_new(0, 0, W, H), 0xFF6080A0u);
		DisplayObjectContainer_renderRange((DisplayObjectContainer *)all, stage, &m, &ct, 0, 1);
		*into = 0;
		for (int i = 0; i < Gpu_list.count; i++) {
			const BitmapData *at = Gpu_list.cmds[i].target;
			*into += at != NULL && at != stage && at->gpuSurface;
		}
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		Gpu_playSoftware(&Gpu_list, stage, false);
	}
	Gpu_maskLayers = false;
	return stage;
}

static int check_blend_moving(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const char *const modes[] = {"hardlight", "add", "multiply"};
	int bad = 0;
	for (int k = 0; k < 3; k++) {
		int into, none, differ = 0;
		BitmapData *cpu = smoke_scene(false, modes[k], &none), *gpu = smoke_scene(true, modes[k], &into);
		for (int y = 0; y < 240; y++) {
			for (int x = 0; x < 440; x++) {
				uint32_t a = BitmapData_getPixel(cpu, x, y), b = BitmapData_getPixel(gpu, x, y);
				bool same = true;
				for (int s = 0; s < 24; s += 8) {
					int d = (int)(a >> s & 255) - (int)(b >> s & 255);
					same = same && d <= 2 && d >= -2;
				}
				differ += !same;
			}
		}
		bool plain = (BitmapData_getPixel(gpu, 300, 100) & 0xFFFFFF) == 0x6080A0;
		printf("%s: %d pixels differ, %d commands into surfaces%s\n", modes[k], differ, into, plain ? ", nothing drawn" : "");
		bad += differ > 0 || into == 0 || plain;
	}
	if (bad == 0) {
		printf("ok\n");
	}
	return bad ? 1 : 0;
}
