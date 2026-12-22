/* @video (flash/video_decode.c): a SWF's embedded video, its frames in and out of order. The file is 32 x 32, 15 pictures in groups
   (0..4, 5..14): picture n is grey 40 + 10 n, the odd ones white in the left half; frame 10 is missing and shows picture 9
   (made with tools/swftimeline/video.py; 2026-12-22, Lume) */
static const unsigned char videoFile[] = {
	83, 86, 73, 68, 32, 0, 0, 0, 32, 0, 0, 0, 15, 0, 0, 0, 2, 0, 0, 0, 16, 0, 0, 0, 0, 0, 1, 0, 2, 0, 3, 0,
	4, 0, 5, 0, 6, 0, 7, 0, 8, 0, 9, 0, 9, 0, 10, 0, 11, 0, 12, 0, 13, 0, 14, 0, 0, 0, 0, 0, 80, 0, 0, 0,
	5, 0, 0, 0, 40, 1, 0, 0, 15, 0, 0, 0, 193, 2, 0, 0, 0, 0, 1, 179, 2, 0, 32, 19, 255, 255, 224, 24, 0, 0, 1, 184,
	0, 8, 0, 64, 0, 0, 1, 0, 0, 15, 255, 248, 0, 0, 1, 1, 27, 249, 141, 41, 72, 139, 148, 165, 34, 32, 0, 0, 1, 2, 27, 249,
	141, 41, 72, 139, 148, 165, 34, 32, 0, 0, 1, 0, 0, 87, 255, 248, 128, 0, 0, 1, 1, 26, 63, 179, 210, 148, 136, 163, 252, 167, 74, 82,
	34, 0, 0, 1, 2, 26, 63, 179, 210, 148, 136, 163, 252, 167, 74, 82, 34, 0, 0, 1, 0, 0, 151, 255, 248, 128, 0, 0, 1, 1, 26, 63,
	7, 74, 82, 34, 142, 82, 148, 136, 128, 0, 0, 1, 2, 26, 63, 7, 74, 82, 34, 142, 82, 148, 136, 128, 0, 0, 1, 0, 0, 215, 255, 248,
	128, 0, 0, 1, 1, 26, 63, 179, 210, 148, 136, 163, 252, 201, 74, 82, 34, 0, 0, 1, 2, 26, 63, 179, 210, 148, 136, 163, 252, 201, 74, 82,
	34, 0, 0, 1, 0, 1, 23, 255, 248, 128, 0, 0, 1, 1, 26, 63, 41, 74, 82, 34, 142, 82, 148, 136, 128, 0, 0, 1, 2, 26, 63, 41,
	74, 82, 34, 142, 82, 148, 136, 128, 0, 0, 1, 179, 2, 0, 32, 19, 255, 255, 224, 24, 0, 0, 1, 184, 0, 8, 2, 128, 0, 0, 1, 0,
	0, 15, 255, 248, 0, 0, 1, 1, 27, 251, 61, 41, 72, 139, 252, 235, 74, 82, 34, 0, 0, 1, 2, 27, 251, 61, 41, 72, 139, 252, 235, 74,
	82, 34, 0, 0, 1, 0, 0, 87, 255, 248, 128, 0, 0, 1, 1, 26, 62, 45, 41, 72, 138, 57, 74, 82, 34, 0, 0, 1, 2, 26, 62, 45,
	41, 72, 138, 57, 74, 82, 34, 0, 0, 1, 0, 0, 151, 255, 248, 128, 0, 0, 1, 1, 26, 63, 179, 210, 148, 136, 163, 248, 53, 41, 72, 136,
	0, 0, 1, 2, 26, 63, 179, 210, 148, 136, 163, 248, 53, 41, 72, 136, 0, 0, 1, 0, 0, 215, 255, 248, 128, 0, 0, 1, 1, 26, 60, 212,
	165, 34, 40, 229, 41, 72, 136, 0, 0, 1, 2, 26, 60, 212, 165, 34, 40, 229, 41, 72, 136, 0, 0, 1, 0, 1, 23, 255, 248, 128, 0, 0,
	1, 1, 26, 63, 179, 210, 148, 136, 163, 248, 197, 41, 72, 136, 0, 0, 1, 2, 26, 63, 179, 210, 148, 136, 163, 248, 197, 41, 72, 136, 0, 0,
	1, 0, 1, 87, 255, 248, 128, 0, 0, 1, 1, 26, 61, 20, 165, 34, 40, 229, 41, 72, 136, 0, 0, 1, 2, 26, 61, 20, 165, 34, 40, 229,
	41, 72, 136, 0, 0, 1, 0, 1, 151, 255, 248, 128, 0, 0, 1, 1, 26, 63, 179, 210, 148, 136, 163, 249, 77, 41, 72, 136, 0, 0, 1, 2,
	26, 63, 179, 210, 148, 136, 163, 249, 77, 41, 72, 136, 0, 0, 1, 0, 1, 215, 255, 248, 128, 0, 0, 1, 1, 26, 62, 205, 41, 72, 138, 57,
	74, 82, 34, 0, 0, 1, 2, 26, 62, 205, 41, 72, 138, 57, 74, 82, 34, 0, 0, 1, 0, 2, 23, 255, 248, 128, 0, 0, 1, 1, 26, 63,
	179, 210, 148, 136, 163, 249, 213, 41, 72, 136, 0, 0, 1, 2, 26, 63, 179, 210, 148, 136, 163, 249, 213, 41, 72, 136, 0, 0, 1, 0, 2, 87,
	255, 248, 128, 0, 0, 1, 1, 26, 63, 87, 74, 82, 34, 142, 82, 148, 136, 128, 0, 0, 1, 2, 26, 63, 87, 74, 82, 34, 142, 82, 148, 136,
	128,
};

static bool video_frame_right(const BitmapData *bd, int frame)
{
	int n = frame <= 9 ? frame : frame >= 15 ? 14 : frame - 1;
	uint32_t left = BitmapData_getPixel32((BitmapData *)bd, 5, 16), right = BitmapData_getPixel32((BitmapData *)bd, 27, 16);
	int wantLeft = n % 2 ? 250 : 40 + 10 * n, wantRight = 40 + 10 * n;
	bool ok = left >> 24 == 255 && right >> 24 == 255;
	for (int shift = 0; shift < 24; shift += 8) {
		ok = ok && abs((int)(left >> shift & 255) - wantLeft) <= 6 && abs((int)(right >> shift & 255) - wantRight) <= 6;
	}
	if (!ok) {
		printf("frame %d: %08x %08x, wanted grey %d and %d\n", frame, (unsigned)left, (unsigned)right, wantLeft, wantRight);
	}
	return ok;
}

/* the next video of that size takes the pixels of one that nothing shows any more: a new block found no room (Lume at 64 MB) */
static int video_room(const char *path)
{
	char other[620];
	snprintf(other, sizeof other, "%s.vid", path);
	FILE *f = fopen(other, "wb");
	if (f == NULL) {
		return 1;
	}
	fwrite(videoFile, sizeof videoFile, 1, f);
	fclose(f);
	int bad = 0;
	Gpu_frameNo++;
	const BitmapData *a = NativePicture_video("check_video.vid", 2);
	const BitmapData *b = NativePicture_video("check_video.vid.vid", 5); /* both in one frame: two bitmaps */
	bad += a == NULL || b == NULL || a == b || !video_frame_right(a, 2) || !video_frame_right(b, 5);
	Video_drop();
	Gpu_frameNo += 5;
	a = NativePicture_video("check_video.vid", 2);
	Gpu_frameNo += 5;
	b = NativePicture_video("check_video.vid.vid", 5);
	if (a == NULL || a != b || !video_frame_right(b, 5)) {
		printf("the second video did not take the first one's pixels\n");
		bad++;
	}
	/* a video nothing shows for a while keeps its pixels: they were packed (few colours) and 337 KB asked for again at its next
	   picture, with no hole for it (Lume at 64 MB, Azahar, frame 12064, 2026-12-22) */
	bool was = BitmapData_packing;
	BitmapData_packing = true;
	b = NativePicture_video("check_video.vid", 2);
	BitmapData *two[2]; /* (the video of this check is smaller than what is packed: two bitmaps that are not, one marked as a video's) */
	for (int i = 0; i < 2; i++) {
		two[i] = BitmapData_new(128, 96, false, 0);
		two[i]->pack.keep = i == 0 && b != NULL && b->pack.keep;
		BitmapData_setPixel32(two[i], 3, 4, 0xFF123456u);
	}
	for (int i = 0; i < 4000; i++) {
		BitmapData_packIdle();
	}
	if (two[0]->pixels == NULL || two[1]->pixels != NULL) {
		printf("an idle video's pixels were given away (kept %d, the other one packed %d)\n", two[0]->pixels != NULL, two[1]->pixels == NULL);
		bad++;
	}
	BitmapData_packing = was;
	remove(other);
	return bad;
}

/* no hole in the heap for the decoder's pictures: the block kept since the start, else the place of the huge blocks; and with none
   the video is shown as soon as there is room again (Lume at 64 MB: the closing film was missing) */
extern uint32_t Video_noHeap;
static int hugeOut;
static void *huge_test(size_t bytes, size_t back, bool last)
{
	(void)back, (void)last;
	hugeOut++;
	return malloc(bytes);
}
static void huge_test_free(void *p)
{
	hugeOut--;
	free(p);
}
static bool huge_test_has(const void *p)
{
	(void)p;
	return hugeOut > 0;
}

static int video_no_heap(const char *path)
{
	int bad = 0;
	char other[620];
	snprintf(other, sizeof other, "%s.vid", path);
	FILE *f = fopen(other, "wb");
	if (f == NULL) {
		return 1;
	}
	fwrite(videoFile, sizeof videoFile, 1, f);
	fclose(f);
	void *(*alloc)(size_t, size_t, bool) = as3_gc_spare_alloc;
	void (*giveBack)(void *) = as3_gc_spare_free;
	bool (*has)(const void *) = as3_gc_spare_has;
	as3_gc_spare_alloc = NULL;
	Gpu_frameNo += 5;
	Video_noHeap = 1;
	const BitmapData *a = NativePicture_video("check_video.vid", 2);
	if (a != NULL || Video_noHeap != 0) {
		printf("a decoder was made without room (or did not ask for it)\n");
		bad++;
	}
	a = NativePicture_video("check_video.vid", 2);
	bad += a == NULL || !video_frame_right(a, 2);
	Video_drop();
	as3_gc_spare_alloc = huge_test, as3_gc_spare_free = huge_test_free, as3_gc_spare_has = huge_test_has;
	Video_noHeap = 1;
	a = NativePicture_video("check_video.vid", 3);
	if (a == NULL || !video_frame_right(a, 3) || hugeOut != 1) {
		printf("the decoder's pictures did not go to the huge blocks' place\n");
		bad++;
	}
	Video_drop();
	bad += hugeOut != 0;
	as3_gc_spare_alloc = NULL, as3_gc_spare_free = giveBack, as3_gc_spare_has = has;
	NativePicture_videoRoom("check_video.vid");
	Video_noHeap = 1;
	a = NativePicture_video("check_video.vid", 5);
	if (a == NULL || !video_frame_right(a, 5) || Video_noHeap != 1) {
		printf("the room taken at the start was not used\n");
		bad++;
	}
	Gpu_frameNo += 5; /* the next video takes it from the one that is not shown any more */
	a = NativePicture_video("check_video.vid.vid", 6);
	if (a == NULL || !video_frame_right(a, 6) || Video_noHeap != 1) {
		printf("the second video did not take the first one's room\n");
		bad++;
	}
	Video_noHeap = 0;
	Video_drop();
	as3_gc_spare_alloc = alloc;
	return bad;
}

static int check_video(int argc, char **argv)
{
	(void)argc, (void)argv;
	char path[600];
	snprintf(path, sizeof path, "%s/check_video.vid", Embed_root);
	FILE *f = fopen(path, "wb");
	if (f == NULL) {
		printf("cannot write %s\n", path);
		return 1;
	}
	fwrite(videoFile, sizeof videoFile, 1, f);
	fclose(f);
	int bad = 0;
	static const int order[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 3, 3, 12, 11, 6, 0, 99, -4, 14};
	for (unsigned i = 0; i < sizeof order / sizeof *order; i++) {
		Gpu_frameNo++;
		if (i == 18) {
			Video_drop(); /* memory ran out: opened again */
		}
		const BitmapData *bd = NativePicture_video("check_video.vid", order[i]);
		if (bd == NULL || !video_frame_right(bd, order[i] < 0 ? 0 : order[i])) {
			printf("frame %d is wrong\n", order[i]);
			bad++;
		}
	}
	/* two frames of it in one picture: each keeps its pixels */
	Gpu_frameNo++;
	const BitmapData *a = NativePicture_video("check_video.vid", 2), *b = NativePicture_video("check_video.vid", 13);
	if (a == NULL || b == NULL || a == b || !video_frame_right(a, 2) || !video_frame_right(b, 13)) {
		printf("two frames at once\n");
		bad++;
	}
	Video_drop();
	bad += video_no_heap(path);
	bad += video_room(path);
	Video_drop();
	/* cut short and damaged: no picture, no crash */
	for (unsigned cut = 0; cut < sizeof videoFile; cut += 97) {
		f = fopen(path, "wb");
		if (f == NULL) {
			return 1;
		}
		fwrite(videoFile, cut, 1, f);
		fclose(f);
		Gpu_frameNo++;
		(void)NativePicture_video("check_video.vid", 14);
		Video_drop();
	}
	remove(path);
	printf(bad ? "%d wrong\n" : "ok\n", bad);
	return bad != 0;
}
