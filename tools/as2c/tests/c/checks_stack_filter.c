/* A wide blur before a glow, viewed at less than half size. The soft image needs
   fewer samples even without room for GPU filter surfaces. Keep full detail at native size and for readback. */
static bool stack_room(int w, int h, bool opaque)
{
	(void)opaque;
	return w <= 128 && h <= 128;
}

static int check_stack_filter(int argc, char **argv)
{
	(void)argc, (void)argv;
	const bool oldFilters = Gpu_surfaceFilters;
	const Number oldScale = Gpu_shownScale;
	Gpu_surfaceFilters = true;
	int fails = 0;
	for (int pass = -1; pass < 16; pass++) {
		bool (*room)(int, int, bool) = Gpu_surfaceRoom;
		if (pass == -1) {
			Gpu_surfaceRoom = stack_room;
		}
		BitmapData *stage = BitmapData_new(720, 480, false, 0xFF000000u);
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = pass == 2 ? NULL : stage;
		Gpu_shownScale = pass == 1 ? 1 : 0.4;
		Gpu_recording = true;
		Sprite *box = Sprite_new();
		Graphics *g = Sprite_get_graphics(box);
		Graphics_beginFill(g, 0xFF0000, 1);
		Graphics_drawRect(g, 180, 100, 261, 261);
		Graphics_endFill(g);
		As3List *filters = List_new();
		/* At half scale an animated blur can cross 3, or be vertical only.
		   Do not expand the whole stack for either. Keep a fine blur full size. */
		Number bx = pass == -1 ? 5 : pass == 3 ? 5 : pass == 4 ? 2.9 : pass == 5 ? 0 : pass == 6 ? 1.5 : pass == 7 ? 2.1 : pass == 8 ? 2 : pass == 9 ? 1.8 : 18;
		if (pass == 13) {
			List_push(filters, any_obj(BlurFilter_new(9, 9, 2)));
		} else if (pass >= 10) {
			// The blur fades out before the two remaining wide glows.
			List_push(filters, any_obj(GlowFilter_new(0xFFFF00, 1, pass == 15 ? 1.7 : pass == 14 ? 3.2 : 27, pass == 15 ? 1.7 : pass == 14 ? 3.2 : 27, 1, 2, false, false)));
		} else {
			List_push(filters, any_obj(BlurFilter_new(bx, pass == 4 || pass >= 7 ? bx : 18, 2)));
		}
		List_push(filters, any_obj(GlowFilter_new(0xFFFF00, 1, pass == 10 ? 6.4 : pass == 11 ? 3.2 : pass == 12 || pass >= 14 ? 0 : 20, pass == 10 ? 6.4 : pass == 11 ? 3.2 : pass == 12 || pass >= 14 ? 0 : 20, 1, 2, false, false)));
		DisplayObject_set_filters((DisplayObject *)box, filters);
		Matrix m = {1, 0, 0, 1, 0, 0};
		DisplayObject_renderFiltered((DisplayObject *)box, stage, &m, NULL);
		Gpu_surfaceRoom = room;
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		int surfaces = 0, small = 0, scratch = 0, step = pass == -1 ? 3 : pass >= 3 && pass != 13 ? 2 : 4;
		for (int j = 0; j < Gpu_list.count; j++) {
			const GpuCmd *c = &Gpu_list.cmds[j];
			surfaces += c->target && c->target->gpuScratch;
			if (c->src && c->target == NULL && c->a == step && c->d == step) { /* (what the stage shows) */
				small++;
				scratch += c->src->gpuScratch;
			}
		}
		Gpu_playSoftwareView(&Gpu_list, stage, NULL, false, true); /* (in order: Gpu_playSoftware makes a chain of surfaces again for each that reads it) */
		uint32_t center = BitmapData_getPixel(stage, 310, 230), edge = BitmapData_getPixel(stage, 178, 230);
		printf("pass %d small %d center %06x edge %06x\n", pass, small, center, edge);
		fails += (pass == 8 && !surfaces) || scratch != small || small != (pass == -1 || pass == 0 || pass == 3 || pass == 4 || pass == 5 || pass >= 7) || center != 0xFF0000 || !edge || BitmapData_getPixel(stage, 10, 10);
	}
	Gpu_surfaceFilters = oldFilters;
	Gpu_shownScale = oldScale;
	if (!fails) {
		printf("ok\n");
	}
	return fails;
}
