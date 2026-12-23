/* THE WORK THAT IS SLOW ON THE CONSOLE, COUNTED ON THE PC (included by flash.c; FLASH_WORK=1; tools/speed_check.py reads it).

   A frame of 1 ms on the PC can be 300 ms on a 3DS, and the PC's profile does not say which: other processor, other memory. But
   the engine takes the same way on both: what the CPU draws instead of the GPU, which packed picture is made again, how much is
   allocated. So that is counted here, not timed, a line for every WORK_FRAMES frames. The counts are the same in every run. */
#define WORK_FRAMES 30

bool Flash_workOn;
int Flash_workKind = -1; /* FLASH_PROF_*: the drawing call that runs */

static struct {
	uint64_t pixels[FLASH_PROF_KINDS + 1]; /* written by the CPU into bitmaps, by the kind of call */
	uint64_t canvasPixels;                 /* ... of them into one that went back from the GPU to the CPU */
	uint32_t unpacked, unpackedAgain;      /* packed pictures made again; ... soon after they were packed */
	uint64_t unpackedPixels;
	uint32_t toCpu;                        /* canvases that went back to the CPU */
	int toCpuKind;
	int32_t toCpuW, toCpuH;
	uint64_t made;
	uint32_t collections;
	uint32_t frames;
} work;

static void work_wrote(const BitmapData *bd, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > bd->width ? bd->width : x1, y1 = y1 > bd->height ? bd->height : y1;
	if (!Gpu_recording || x1 <= x0 || y1 <= y0) { /* (not recording: the PC's own player of the GPU's commands) */
		return;
	}
	uint64_t n = (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0);
	work.pixels[Flash_workKind >= 0 && Flash_workKind < FLASH_PROF_KINDS ? Flash_workKind : FLASH_PROF_KINDS] += n;
	if (bd->gpuNoAuto) {
		work.canvasPixels += n;
	}
}

static void work_unpacked(const BitmapData *bd, bool again)
{
	if (Gpu_recording) {
		work.unpacked++;
		work.unpackedAgain += again;
		work.unpackedPixels += (uint64_t)bd->width * (uint64_t)bd->height;
	}
}

void Flash_workToCpu(const BitmapData *bd)
{
	work.toCpu++;
	work.toCpuKind = Flash_workKind;
	work.toCpuW = bd->width, work.toCpuH = bd->height;
}

static uint64_t work_made(void)
{
	uint64_t made = 0;
	for (int i = 0; i < 6; i++) {
		made += as3_gc_madeBytes[i];
	}
	return made;
}

/* what the PC's own player of the GPU's commands makes is not the console's: taken off */
static uint64_t workPlayer;
void Flash_workPlayer(bool begins)
{
	workPlayer = begins ? workPlayer - work_made() : workPlayer + work_made();
}

/* before each frame */
void Flash_workFrame(void)
{
	static int asked = -1;
	static uint64_t madeBefore;
	static uint32_t runsBefore, frame;
	if (asked < 0) {
		asked = getenv("FLASH_WORK") != NULL;
		Flash_workOn = asked != 0;
		if (getenv("FLASH_NO_PIXEL_FILLS") != NULL) { /* to compare: as before Gpu_setPixel */
			Gpu_pixelsRecorded = 0;
		}
	}
	if (!Flash_workOn) {
		return;
	}
	frame++;
	if (++work.frames < WORK_FRAMES) {
		return;
	}
	uint64_t made = work_made() - workPlayer;
	/* fill copy draw colour filter noise shape other: thousands of pixels a frame */
	printf("WORK %lu", (unsigned long)frame);
	for (int k = 0; k <= FLASH_PROF_KINDS; k++) {
		printf(" %.1f", (double)work.pixels[k] / 1000.0 / work.frames);
	}
	printf(" canvas %.1f unpacked %lu again %lu pixels %.1f tocpu %lu kind %d size %dx%d made %.1f collections %lu\n",
		(double)work.canvasPixels / 1000.0 / work.frames, (unsigned long)work.unpacked, (unsigned long)work.unpackedAgain,
		(double)work.unpackedPixels / 1000.0 / work.frames, (unsigned long)work.toCpu, work.toCpuKind, (int)work.toCpuW, (int)work.toCpuH,
		(double)(made - madeBefore) / 1024.0 / work.frames, (unsigned long)(as3_gc_runs - runsBefore));
	memset(&work, 0, sizeof work);
	madeBefore = made;
	runsBefore = as3_gc_runs;
}
