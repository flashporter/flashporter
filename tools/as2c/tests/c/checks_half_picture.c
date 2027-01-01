/* @half_first: of a picture and its copy at half the size the one that the screen will show is read first: the copy on a stage that is seen at half its size or
   less. The large one was "certain" and the copy "likely" everywhere, so littleFoot's backdrops of 346 KB were read ahead of the 86 KB that are drawn (2027-01-01) */
static int check_half_first(int argc, char **argv)
{
	(void)argc, (void)argv;
	const Number scale = Gpu_shownScale;
	const bool packing = BitmapData_packing;
	BitmapData_packing = true;
	int fails = 0;
	for (int small = 0; small < 2; small++) {
		SwfCharacter *pic = SwfCharacter_new();
		pic->id = 9100 + small;
		pic->kind = 1;
		pic->width = 420, pic->height = 320, pic->scale = 1;
		pic->halfSize = true;
		Gpu_shownScale = small ? 0.5 : 1;
		SwfCharacter_announce(pic, false, false);
		for (int half = 0; half < 2; half++) {
			uint32_t *data = malloc(12);
			data[0] = data[1] = 1;
			data[2] = 0xFF000001u + (uint32_t)(small * 16 + half);
			if (!Embed_accept(half ? AS3_CAT(SwfCharacter_files(pic), "_h") : SwfCharacter_files(pic), data, 12)) {
				free(data);
				printf("%s: the %s was not asked for\n", small ? "seen at half" : "seen as it is", half ? "copy" : "picture");
				fails++;
			}
		}
		BitmapData view;
		const uint32_t first = Embed_pending(small, &view) ? view.pixels[0] : 0; /* (the first turn's one is before it) */
		if (first != (small ? 0xFF000012u : 0xFF000001u)) {
			printf("%s: first %08X\n", small ? "seen at half" : "seen as it is", (unsigned)first);
			fails++;
		}
	}
	as3_gc_squeeze_hook();
	Gpu_shownScale = scale;
	BitmapData_packing = packing;
	if (!fails) {
		printf("ok\n");
	}
	return fails;
}

/* @picture_gone: a picture that was shown and has neither pixels nor a texture any more is asked for again before its frame, as a new one. The character still held it, so
   the timeline took it to be there, and the game's thread read it from the card when it was drawn: 1500 pictures in three films (2027-01-01) */
static int check_picture_gone(int argc, char **argv)
{
	(void)argc, (void)argv;
	const bool packing = BitmapData_packing;
	BitmapData_packing = true;
	int fails = 0;
	for (int kind = 0; kind < 3; kind++) { /* it is there; its pixels went, its texture is there; both went */
		SwfCharacter *pic = SwfCharacter_new();
		pic->id = 9200 + kind;
		pic->kind = 1;
		pic->width = 64, pic->height = 64, pic->scale = 1;
		pic->_picture = BitmapData_new(64, 64, true, 0xFF82A1E0u);
		pic->_picture->away = kind > 0;
		static int texture;
		pic->_picture->gpu = kind == 1 ? (void *)&texture : NULL;
		SwfCharacter_announce(pic, false, false);
		uint32_t *data = malloc(12);
		data[0] = data[1] = 1;
		data[2] = 0xFF000001u;
		const bool asked = Embed_accept(SwfCharacter_files(pic), data, 12);
		if (!asked) {
			free(data);
		}
		if (asked != (kind == 2)) {
			printf("kind %d: %s\n", kind, asked ? "asked for" : "not asked for");
			fails++;
		}
		pic->_picture->gpu = NULL;
		pic->_picture->away = false;
	}
	as3_gc_squeeze_hook = as3_gc_squeeze_hook;
	BitmapData_packing = packing;
	if (!fails) {
		printf("ok\n");
	}
	return fails;
}

/* A prefiltered image may only replace an opaque-transform stage draw.
   Shear, zoom and readback must still use the original picture. */
static int check_half_picture(int argc, char **argv)
{
	(void)argc, (void)argv;
	Number scale = Gpu_shownScale;
	SwfCharacter *pic = SwfCharacter_new(), *half = SwfCharacter_new();
	pic->kind = 1;
	pic->width = 420;
	pic->height = 320;
	pic->scale = 1;
	pic->_picture = BitmapData_new(420, 320, true, 0xFF82A1E0u);
	half->_picture = BitmapData_new(210, 160, true, 0xFF82A1E0u);
	pic->_half = half;
	SwfShape *s = SwfShape_new(pic);
	BitmapData *stage = BitmapData_new(720, 480, false, 0);
	int fails = 0;
	for (int pass = 0; pass < 7; pass++) {
		Gpu_beginFrame(stage);
		DisplayObject_layersBegin();
		DisplayObject_layerTarget = pass == 2 ? NULL : stage;
		Gpu_shownScale = pass == 1 ? 1 : 0.5;
		pic->halfSize = pass != 4;
		Matrix m = {1, 0, pass == 3 ? 0.3 : 0, 1, pass == 5 ? 750 : 10, 20};
		ColorTransform ct = {1, 1, 1, 1, 0, 0, 0, 20};
		pic->_drawn = half->_drawn = -1;
		Gpu_recording = true;
		SwfShape_renderContent(s, stage, &m, pass == 6 ? &ct : NULL);
		Gpu_recording = false;
		DisplayObject_layerTarget = NULL;
		int found = 0, original = 0;
		for (int i = 0; i < Gpu_list.count; i++) {
			const GpuCmd *cmd = &Gpu_list.cmds[i];
			found += cmd->src == half->_picture && cmd->a == 2 && cmd->d == 2 && cmd->tx == 10 && cmd->ty == 20;
			original += cmd->src == pic->_picture;
		}
		// An alpha offset can bake a new source before recording the command.
		if (found != (pass == 0) || (pass != 6 && original != (pass != 0 && pass != 5)) ||
				(pic->_drawn == DisplayObject_layerFrame) != (pass != 0 && pass != 5) ||
				(half->_drawn == DisplayObject_layerFrame) != (pass == 0)) {
			printf("pass %d half %d full %d commands %d\n", pass, found, original, Gpu_list.count);
			fails++;
		}
	}
	Gpu_shownScale = scale;
	if (fails) {
		printf("%d wrong half selections\n", fails);
		return 1;
	}
	printf("ok\n");
	return 0;
}
