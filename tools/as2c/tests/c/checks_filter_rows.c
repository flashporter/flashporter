/* A 256x186 filter fits the free rows even if a square texture does not.
   All three surfaces of the stack must be distinct and reusable. */
static bool short_filter_room(int w, int h, bool opaque)
{
	return !opaque && w <= 256 && h <= 192;
}

static int check_filter_rows(int argc, char **argv)
{
	(void)argc, (void)argv;
	bool old = Gpu_surfaceFilters, recording = Gpu_recording;
	bool (*room)(int, int, bool) = Gpu_surfaceRoom;
	Gpu_surfaceFilters = true;
	Gpu_surfaceRoom = short_filter_room;
	BitmapData *screen = BitmapData_new(720, 480, false, 0);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	BitmapData *a = Gpu_filterLayer(screen, 185, 186), *b = Gpu_filterLayer(screen, 185, 186), *c = Gpu_filterLayer(screen, 185, 186);
	int bad = !a || !b || !c || a == b || a == c || b == c || a->height < 186 || a->height > 192;
	Gpu_filterFree(a);
	BitmapData *d = Gpu_filterLayer(screen, 186, 185);
	bad += d != a || Gpu_filterLayer(screen, 185, 193) != NULL;
	Gpu_filterFree(d);
	Gpu_filterFree(b);
	Gpu_filterFree(c);
	Gpu_recording = recording;
	Gpu_surfaceRoom = room;
	Gpu_surfaceFilters = old;
	if (bad) {
		printf("%d scratch surface failures\n", bad);
		return 1;
	}
	printf("ok\n");
	return 0;
}
