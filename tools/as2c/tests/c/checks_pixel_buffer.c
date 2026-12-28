/* Waterlollies: a pixel-painted buffer copied to a displayed bitmap, then cleared
   before the display list plays. Promoting just the copy takes a snapshot every frame. */
static int check_pixel_buffer(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	enum { W = 320, H = 240 };
	BitmapData *screen = BitmapData_new(W, H, false, 0xFF000000u);
	BitmapData *a = BitmapData_new(W, H, true, 0), *b = BitmapData_new(W, H, true, 0);
	BitmapData_pixelsNow(screen), BitmapData_pixelsNow(a), BitmapData_pixelsNow(b);
	Gpu_autoSurfaces = true;
	const Rectangle all = Rectangle_new(0, 0, W, H);
	const Matrix one = {1, 0, 0, 1, 0, 0};
	int wrong = 0, copies = 0, wide = 0;
	for (int f = 0; f < 100; f++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		BitmapData_setPixel32(a, f, 21, 0xFF00CCFFu);
		/* An unrelated write to b must disable the shortcut, even outside the dots.
		   An untracked rewrite of a must also copy the entire picture. */
		if (f == 30) {
			BitmapData_setPixel32(b, 215, 199, 0xFFFF0000u);
		}
		if (f == 60) {
			BitmapData_rewrite(a)[199 * W + 215] = 0xFF112233u;
		}
		BitmapData_copyPixels(b, a, all, Point_new(0, 0), false);
		wrong += BitmapData_getPixel32(b, 215, 199) != (f < 60 ? 0u : 0xFF112233u);
		const uint32_t copied = a->gen;
		BitmapData_fillRect(a, Rectangle_new(f, 21, 1, 1), 0);
		int32_t box[4];
		wide += !BitmapData_changedSince(a, copied, box) || box[0] != f || box[2] != f + 1;
		BitmapData_draw(screen, b, &one, NULL, NULL, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		copies += b->gpuSurface && !a->gpuSurface;
		wrong += BitmapData_getPixel32(b, f, 21) != 0xFF00CCFFu;
		wrong += f > 0 && BitmapData_getPixel32(b, f - 1, 21) != 0;
		wrong += BitmapData_getPixel32(a, f, 21) != 0;
	}
	printf("wrong pixels %d, oversized boxes %d, copies on the GPU alone %d\n", wrong, wide, copies);
	if (wrong || wide || copies > 2) {
		return 1;
	}
	/* A pair that ran out of video memory. The source stays on the CPU.
	   Retrying just the destination turns the next clear into a snapshot. */
	a->gpuNoAuto = b->gpuNoAuto = true;
	a->backTimes = b->backTimes = 1;
	b->gpuLostTimes = 3;
	int alone = 0;
	for (int f = 0; f < 95; f++) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
		const Rectangle mark = Rectangle_new(f, 8, 4, 4);
		BitmapData_fillRect(a, mark, 0xFF5533CCu);
		BitmapData_copyPixels(b, a, all, Point_new(0, 0), false);
		BitmapData_fillRect(a, mark, 0);
		BitmapData_draw(screen, b, &one, NULL, NULL, NULL, false);
		Gpu_recording = false;
		Gpu_playSoftwareView(&Gpu_list, screen, NULL, false, true);
		alone += b->gpuSurface && !a->gpuSurface;
		wrong += BitmapData_getPixel32(screen, f, 8) != 0xFF5533CCu;
	}
	printf("after losing surfaces: %d mixed frames, %d wrong pixels\n", alone, wrong);
	if (alone || wrong) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
