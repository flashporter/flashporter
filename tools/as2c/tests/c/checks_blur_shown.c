/* @blur_shown: a blur on the stage is not made finer than the screen shows it. The YuYu's blurred parts (756x351 on a stage of 720x480, seen at half
   its size) took 272 layers of up to 512x256 a frame: 88 ms of a New 3DS's GPU [estimated, gpu_cost.h], which Azahar does not show (2026-12-31). Each case: the pixels the GPU
   fills in its filter surfaces, and the picture, as large as the screen shows it, beside the one made at full size. (Edges on whole pixels of the smaller picture: the fill of a plain rectangle has no half ones) */
typedef struct { Number bx, by; int quality; int w, h; Number x, y; double most; int differ; } BlurShown;

static double blur_shown_pixels(void)
{
	double pixels = 0;
	for (int i = 0; i < Gpu_list.count; i++) {
		const GpuCmd *c = &Gpu_list.cmds[i];
		if (c->op == GPUCMD_IMAGE && c->target != NULL && c->target->gpuScratch) {
			pixels += (double)c->sw * c->a * c->sh * c->d;
		}
	}
	return pixels;
}

static int check_blur_shown(int argc, char **argv)
{
	(void)argc, (void)argv;
	const bool oldFilters = Gpu_surfaceFilters;
	const Number oldScale = Gpu_shownScale;
	static const BlurShown cases[] = {
		{29, 29, 2, 576, 224, 64, 96, 0.08, 8}, /* the YuYu's */
		{14, 14, 2, 480, 208, 48, 80, 0.30, 16}, /* the Dashkin's */
		{8, 0, 1, 320, 208, 96, 96, 0.30, 30}, /* along one axis: the row at an edge that is not blurred is mixed with the empty one beside it here, drawn twice as large and seen at half; on the screen the two are one to one */
		{6, 6, 1, 128, 128, 304, 208, 0.30, 6},
		{2, 2, 1, 300, 200, 100, 100, 1.01, 1}, /* too fine for less: as it is */
	};
	int fails = 0;
	Gpu_surfaceFilters = true;
	for (int k = 0; k < (int)(sizeof cases / sizeof cases[0]); k++) {
		const BlurShown *b = &cases[k];
		BitmapData *stage[2];
		double pixels[2] = {0, 0};
		for (int shown = 0; shown < 2; shown++) { /* 0: a screen that shows every pixel of the stage, 1: half of them */
			stage[shown] = BitmapData_new(720, 480, false, 0xFF203040u);
			Sprite *box = Sprite_new();
			Graphics *g = Sprite_get_graphics(box);
			for (int i = 0; i < 4; i++) {
				Graphics_beginFill(g, i % 2 ? 0xF0C040 : 0xC03060, 1);
				Graphics_drawRect(g, b->x + b->w / 4.0 * i, b->y, b->w / 4.0, b->h);
				Graphics_endFill(g);
			}
			As3List *filters = List_new();
			List_push(filters, any_obj(BlurFilter_new(b->bx, b->by, b->quality)));
			DisplayObject_set_filters((DisplayObject *)box, filters);
			Gpu_beginFrame(stage[shown]);
			DisplayObject_layersBegin();
			DisplayObject_layerTarget = stage[shown];
			Gpu_shownScale = shown ? 0.5 : 1;
			Gpu_recording = true;
			const Matrix m = {1, 0, 0, 1, 0, 0};
			DisplayObject_renderFiltered((DisplayObject *)box, stage[shown], &m, NULL);
			Gpu_recording = false;
			DisplayObject_layerTarget = NULL;
			pixels[shown] = blur_shown_pixels();
			Gpu_playSoftwareView(&Gpu_list, stage[shown], NULL, false, true);
		}
		int most = 0;
		for (int y = 0; y < 480; y += 2) {
			for (int x = 0; x < 720; x += 2) {
				for (int c = 0; c < 24; c += 8) { /* the screen's pixel: the mean of four */
					int sum[2] = {0, 0};
					for (int i = 0; i < 4; i++) {
						for (int s = 0; s < 2; s++) {
							sum[s] += (int)(BitmapData_getPixel(stage[s], x + i % 2, y + i / 2) >> c & 255);
						}
					}
					most = abs(sum[0] - sum[1]) / 4 > most ? abs(sum[0] - sum[1]) / 4 : most;
				}
			}
		}
		const double share = pixels[0] > 0 ? pixels[1] / pixels[0] : 9;
		printf("blur %gx%g: %.0f K pixels at full size, %.0f K at half (%.2f), the picture differs by %d levels\n", (double)b->bx, (double)b->by, pixels[0] / 1000, pixels[1] / 1000, share, most);
		fails += share > b->most || most > b->differ;
	}
	Gpu_surfaceFilters = oldFilters;
	Gpu_shownScale = oldScale;
	if (!fails) {
		printf("ok\n");
	}
	return fails;
}

/* @colour_large: a stage-sized object with a colour matrix goes through GPU surfaces, and no memory is asked for the copy that the processor would make.
   The question was asked first, with a block of 1.7 MB, in every frame of a scene: in 64 MB it took the room of the finished frames that wait for the screen, and one of
   162 ms was seen (Waterlollies 7891, Azahar, 2026-12-31) */
static int check_colour_large(int argc, char **argv)
{
	(void)argc, (void)argv;
	const bool oldFilters = Gpu_surfaceFilters;
	const Number oldScale = Gpu_shownScale;
	Gpu_surfaceFilters = true;
	int fails = 0;
	BitmapData *stage = BitmapData_new(720, 480, false, 0xFF203040u);
	Sprite *box = Sprite_new();
	Graphics *g = Sprite_get_graphics(box);
	Graphics_beginFill(g, 0xC03060, 1);
	Graphics_drawRect(g, 8, 8, 696, 456);
	Graphics_endFill(g);
	As3List *filters = List_new(), *values = List_new();
	for (int i = 0; i < 20; i++) {
		List_push(values, any_num(i == 18 ? 1 : i % 6 == 0 ? 0.5 : i == 5 ? 0.25 : 0)); /* (green takes some of the red: no colour transform does that) */
	}
	List_push(filters, any_obj(ColorMatrixFilter_new(values)));
	DisplayObject_set_filters((DisplayObject *)box, filters);
	for (int frame = 0; frame < 20; frame++) { /* it moves, then stands still. (The first one makes the lists) */
		BitmapData_flushDisposed();
		DisplayObject_layerFrame++;
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = stage;
		Gpu_shownScale = 0.5;
		Gpu_recording = true;
		uint64_t made = 0;
		for (int i = 0; i < 6; i++) {
			made -= as3_gc_madeBytes[i];
		}
		const Matrix m = {1, 0, 0, 1, frame < 6 ? frame : 6, 0};
		DisplayObject_renderFiltered((DisplayObject *)box, stage, &m, NULL);
		for (int i = 0; i < 6; i++) {
			made += as3_gc_madeBytes[i];
		}
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		int inSurfaces = 0;
		for (int i = 0; i < Gpu_list.count; i++) {
			inSurfaces += Gpu_list.cmds[i].target != NULL && Gpu_list.cmds[i].target->gpuScratch;
		}
		Gpu_playSoftwareView(&Gpu_list, stage, NULL, false, true);
		const uint32_t c = BitmapData_getPixel(stage, 300, 200);
		if ((frame > 0 && made > 300000) || (frame == 0 && made > 800000) || inSurfaces == 0 || abs((int)(c >> 16) - 0x60) > 2 || abs((int)(c & 255) - 0x30) > 2) {
			printf("frame %d: %u KB made, %d commands into surfaces, colour %06X\n", frame, (unsigned)(made / 1024), inSurfaces, (unsigned)c);
			fails++;
		}
	}
	Gpu_surfaceFilters = oldFilters;
	Gpu_shownScale = oldScale;
	if (!fails) {
		printf("ok\n");
	}
	return fails;
}

/* @blur_nested: a large blurred part of an object that is filtered itself (Waterlollies: a blur of 27 below a colour matrix) stands still, and the GPU goes on blurring it, as
   it does for one straight on the stage. After eight frames it was blurred once by the processor, to be kept: 95 to 150 ms in one frame, at the start of each
   scene, which emptied the queue of finished frames (7789, 7845, 7867; Azahar, 2026-12-31) */
static int check_blur_nested(int argc, char **argv)
{
	(void)argc, (void)argv;
	const bool oldFilters = Gpu_surfaceFilters;
	const Number oldScale = Gpu_shownScale;
	Gpu_surfaceFilters = true;
	int fails = 0;
	for (int kind = 0; kind < 3; kind++) { /* on the stage, below a colour matrix, larger than FILTER_MAX_PIXELS with a blur along one axis */
		const bool nested = kind == 1, large = kind == 2;
		BitmapData *stage = BitmapData_new(720, 480, false, 0xFF203040u);
		Sprite *box = Sprite_new(), *outer = Sprite_new(), *root = Sprite_new();
		Graphics *g = Sprite_get_graphics(box);
		Graphics_beginFill(g, 0xC03060, 1);
		Graphics_drawRect(g, 80, 60, large ? 600 : 400, large ? 280 : 300);
		Graphics_endFill(g);
		As3List *blur = List_new(), *filters = List_new(), *values = List_new();
		List_push(blur, any_obj(BlurFilter_new(16, large ? 0 : 16, 1)));
		DisplayObject_set_filters((DisplayObject *)box, blur);
		Graphics *own = Sprite_get_graphics(outer);
		Graphics_beginFill(own, 0x4060C0, 1);
		Graphics_drawRect(own, 8, 8, 696, 456);
		Graphics_endFill(own);
		for (int i = 0; i < 20; i++) {
			List_push(values, any_num(i == 18 ? 1 : i % 6 == 0 ? 0.5 : i == 5 ? 0.25 : 0));
		}
		List_push(filters, any_obj(ColorMatrixFilter_new(values)));
		if (nested) {
			DisplayObject_set_filters((DisplayObject *)outer, filters);
		}
		DisplayObjectContainer_addChild((DisplayObjectContainer *)outer, (DisplayObject *)box);
		DisplayObjectContainer_addChild((DisplayObjectContainer *)root, (DisplayObject *)outer);
		for (int frame = 0; frame < 20; frame++) {
			BitmapData_flushDisposed();
			DisplayObject_layerFrame++;
			Gpu_beginFrame(stage);
			DisplayObject_layersBegin();
			DisplayObject_layerTarget = stage;
			Gpu_shownScale = 0.5;
			Gpu_recording = true;
			FlashWork_blurred = 0;
			const Matrix m = {1, 0, 0, 1, 0, 0};
			DisplayObjectContainer_renderTree((DisplayObjectContainer *)root, stage, &m, NULL);
			Gpu_recording = false;
			DisplayObject_layerTarget = NULL;
			const uint32_t blurred = FlashWork_blurred;
			Gpu_playSoftwareView(&Gpu_list, stage, NULL, false, true);
			if (blurred != 0) {
				printf("%s, frame %d: %u pixels blurred by the processor\n", nested ? "below a colour matrix" : large ? "a larger one" : "on the stage", frame, (unsigned)blurred);
				fails++;
			}
			const uint32_t c = BitmapData_getPixel(stage, 280, 210), want = nested ? 0x604830u : 0xC03060u;
			for (int i = 0; i < 24; i += 8) {
				if (abs((int)(c >> i & 255) - (int)(want >> i & 255)) > 3) {
					printf("frame %d: %06X, not %06X\n", frame, (unsigned)c, (unsigned)want);
					fails++;
					break;
				}
			}
		}
	}
	Gpu_surfaceFilters = oldFilters;
	Gpu_shownScale = oldScale;
	if (!fails) {
		printf("ok\n");
	}
	return fails;
}

/* @children_large: a clip of still pictures is drawn as one picture of them (SwfClip). On a stage that is seen at half its size or less a large one is made at half its
   size: the processor paints it, and at its full size that took 110 to 190 ms for eight pictures of the stage's size (Waterlollies 7729, 7764, 7818, 7874;
   Azahar, 2026-12-31). To make none was no answer: the Dashkin's fog has so many children that the GPU then needed 69 ms a frame [estimated], not 8. T_SwfTimeline makes the clip and tells the timeline its classes */
static int check_children_large(int argc, char **argv)
{
	(void)argc, (void)argv;
	const Number oldScale = Gpu_shownScale;
	const bool traced = As3_traceOn;
	As3_traceOn = false;
	T_SwfTimeline_run();
	As3_traceOn = traced;
	int fails = 0;
	int32_t pixels[3];
	for (int kind = 0; kind < 3; kind++) { /* small at half, large at full size, large at half */
		MovieClip *still = SwfPanelCase_new()->still;
		MovieClip_gotoAndStop(still, any_num(1), NULL);
		for (int i = 0; kind > 0 && i < DisplayObjectContainer_get_numChildren((DisplayObjectContainer *)still); i++) {
			DisplayObjectContainer_getChildAt((DisplayObjectContainer *)still, i)->scaleY = 6;
		}
		BitmapData *area = BitmapData_new(400, 400, true, 0);
		Gpu_shownScale = kind == 1 ? 1 : 0.5;
		const int32_t was = SwfClip_bakes;
		SwfClip_bakedPixels = 0;
		uint32_t first = 0, last = 0;
		for (int n = 0; n < 12; n++) {
			DisplayObject_layersBegin();
			BitmapData_fillRect(area, Rectangle_new(0, 0, 400, 400), 0);
			const Number s = kind == 0 ? 1 : 4;
			const Matrix m = {s, 0, 0, s, 0, 0};
			DisplayObject_layerTarget = area;
			DisplayObject_drawOnto((DisplayObject *)still, area, true, &m, false, NULL, NULL, NULL, false);
			DisplayObject_layerTarget = NULL;
			last = BitmapData_getPixel32(area, (int)(5 * s), (int)(5 * s));
			first = n == 0 ? last : first;
		}
		const int32_t made = SwfClip_bakes - was;
		pixels[kind] = SwfClip_bakedPixels;
		if (made <= 0 || (kind == 2 && pixels[2] * 3 > pixels[1]) || last != first || last >> 24 == 0) {
			printf("%s: %d pictures made, %d pixels, %08X then %08X\n", kind == 0 ? "small, seen at half" : kind == 1 ? "large, seen as it is" : "large, seen at half", (int)made, (int)pixels[kind], (unsigned)first, (unsigned)last);
			fails++;
		}
	}
	Gpu_shownScale = oldScale;
	if (!fails) {
		printf("ok\n");
	}
	return fails;
}

/* @glow_shown: the same for the blurred part of a glow, a shadow and a blur beside a colour matrix; the object itself stays as sharp as it was */
static int check_glow_shown(int argc, char **argv)
{
	(void)argc, (void)argv;
	const bool oldFilters = Gpu_surfaceFilters;
	const Number oldScale = Gpu_shownScale;
	Gpu_surfaceFilters = true;
	int fails = 0;
	for (int kind = 0; kind < 5; kind++) { /* a glow, a wide one, a shadow, an inner glow of double strength, a blur and a colour matrix */
		BitmapData *stage[2];
		double pixels[2];
		for (int shown = 0; shown < 2; shown++) {
			stage[shown] = BitmapData_new(720, 480, false, 0xFF203040u);
			Sprite *box = Sprite_new();
			Graphics *g = Sprite_get_graphics(box);
			Graphics_beginFill(g, 0xC03060, 1);
			Graphics_drawRect(g, 112, 96, 320, 224);
			Graphics_drawRect(g, 144, 128, 64, 32);
			Graphics_endFill(g);
			As3List *filters = List_new();
			const Number wide = kind == 1 ? 24 : 12;
			if (kind == 4) {
				List_push(filters, any_obj(BlurFilter_new(12, 12, 2)));
				List_push(filters, any_obj(ColorMatrixFilter_new(NULL)));
			} else if (kind == 2) {
				List_push(filters, any_obj(DropShadowFilter_new(8, 45, 0, 1, 12, 12, 1, 2, false, false, false)));
			} else {
				List_push(filters, any_obj(GlowFilter_new(0xFFFF00, 1, wide, wide, 2, 2, kind == 3, false)));
			}
			DisplayObject_set_filters((DisplayObject *)box, filters);
			Gpu_beginFrame(stage[shown]);
			DisplayObject_layersBegin();
			DisplayObject_layerTarget = stage[shown];
			Gpu_shownScale = shown ? 0.5 : 1;
			Gpu_recording = true;
			const Matrix m = {1, 0, 0, 1, 0, 0};
			DisplayObject_renderFiltered((DisplayObject *)box, stage[shown], &m, NULL);
			Gpu_recording = false;
			DisplayObject_layerTarget = NULL;
			pixels[shown] = blur_shown_pixels();
			Gpu_playSoftwareView(&Gpu_list, stage[shown], NULL, false, true);
		}
		int most = 0, atX = 0, atY = 0;
		for (int y = 0; y < 480; y += 2) {
			for (int x = 0; x < 720; x += 2) {
				for (int c = 0; c < 24; c += 8) {
					int sum[2] = {0, 0};
					for (int i = 0; i < 4; i++) {
						for (int s = 0; s < 2; s++) {
							sum[s] += (int)(BitmapData_getPixel(stage[s], x + i % 2, y + i / 2) >> c & 255);
						}
					}
					if (abs(sum[0] - sum[1]) / 4 > most) {
						most = abs(sum[0] - sum[1]) / 4, atX = x, atY = y;
					}
				}
			}
		}
		const double share = pixels[0] > 0 ? pixels[1] / pixels[0] : 9;
		printf("kind %d: %.0f K pixels at full size, %.0f K at half (%.2f), the picture differs by %d levels at %d,%d\n", kind, pixels[0] / 1000, pixels[1] / 1000, share, most, atX, atY);
		/* (an edge of the object is a pixel of the smaller picture: drawn twice as large and smoothed, then seen at half here, it gives an eighth to each side. On
		   the screen the two are one to one) */
		fails += share > 0.45 || most > 56;
	}
	Gpu_surfaceFilters = oldFilters;
	Gpu_shownScale = oldScale;
	if (!fails) {
		printf("ok\n");
	}
	return fails;
}
