/* A distant tiled character has one prefiltered image. At full scale,
   under shear, or when drawing into bitmap pixels, its tiles still win. */
static int check_distant_tiles(int argc, char **argv)
{
	(void)argc, (void)argv;
	Number scale = Gpu_shownScale;
	SwfCharacter *pic = SwfCharacter_new();
	pic->kind = 5;
	pic->width = 1024;
	pic->height = 512;
	pic->scale = 1;
	pic->regions = List_new();
	for (int i = 0; i < 16; i++) {
		List_push(pic->regions, any_num(0));
	}
	pic->_picture = BitmapData_new(256, 128, true, 0xFF82A1E0u);
	SwfCharacter *half = SwfCharacter_new();
	half->_picture = BitmapData_new(128, 64, true, 0xFF82A1E0u);
	pic->_half = half;
	SwfShape *s = SwfShape_new(pic);
	BitmapData *stage = BitmapData_new(720, 480, false, 0);
	int fails = 0;
	for (int pass = 0; pass < 9; pass++) {
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = pass == 2 ? NULL : stage;
		Gpu_shownScale = pass == 1 ? 1 : pass >= 6 ? 0.25 : 0.5;
		pic->halfSize = pass != 7;
		pic->_drawn = half->_drawn = -1;
		pic->quarter = pass != 4;
		Matrix m = {0.5, 0, pass == 3 || pass == 8 ? 0.3 : 0, 0.5, pass == 5 ? 750 : 10, 20};
		Gpu_recording = true;
		SwfShape_renderContent(s, stage, &m, NULL);
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		int found = 0;
		for (int i = 0; i < Gpu_list.count; i++) {
			const GpuCmd *cmd = &Gpu_list.cmds[i];
			found += cmd->src == pic->_picture && cmd->a == 2 && cmd->d == 2 && cmd->tx == 10 && cmd->ty == 20;
		}
		fails += found != (pass == 0 || pass == 7 || pass == 8);
		fails += (half->_drawn == DisplayObject_layerFrame) != (pass == 6);
	}
	// Zoom between the distant overview and the original tiles. Two half-size pages replace eight.
	pic->halfTiles = true;
	half->resting = List_new();
	BitmapData *left = BitmapData_new(256, 256, true, 0xFF669966u);
	BitmapData *right = BitmapData_new(256, 256, true, 0xFF7755AAu);
	List_push(half->resting, any_obj(left));
	List_push(half->resting, any_obj(right));
	for (int k = 0; k < 3; k++) {
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = k == 2 ? NULL : stage;
		Gpu_shownScale = 0.4;
		Matrix m = {1, 0, k ? 0.1 : 0, 1, 10, 20};
		Gpu_recording = true;
		SwfShape_renderContent(s, stage, &m, NULL);
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		int pages = 0;
		for (int i = 0; i < Gpu_list.count; i++) {
			const GpuCmd *cmd = &Gpu_list.cmds[i];
			if (cmd->a == 2 && cmd->d == 2 && cmd->ty == 20 &&
				((cmd->src == left && cmd->tx == 10) || (cmd->src == right && cmd->tx == 522))) {
				pages++;
			}
		}
		fails += pages != (k == 2 ? 0 : 2);
	}
	/* Off-screen surfaces are sampled in their own pixels. The screen's
	   half-scale transform must not be applied to these a second time. */
	BitmapData *layer = BitmapData_new(600, 320, true, 0);
	for (int pass = 0; pass < 5; pass++) {
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = stage;
		Gpu_shownScale = 0.5;
		layer->gpuSurface = pass != 2;
		Gpu_recording = true;
		DisplayObject_asMask = pass == 3;
		Matrix m = {pass == 1 ? 0.8 : 0.25, 0, pass == 4 ? 0.35 : 0, 0.25, 10, 20};
		pic->_drawn = -1;
		SwfShape_renderContent(s, layer, &m, NULL);
		fails += (pic->_drawn == DisplayObject_layerFrame) != (pass == 0);
		DisplayObject_asMask = false;
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		layer->gpuSurface = false;
	}
	Gpu_shownScale = scale;
	if (fails) {
		printf("%d wrong tile selections\n", fails);
		return 1;
	}
	printf("ok\n");
	return 0;
}
