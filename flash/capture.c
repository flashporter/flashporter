/* The machine's cameras and microphone for flash.media.Camera and Microphone (tools/as2c/lib_native/flash/media/NativeCapture.as): the
   console's own (cam:u and mic:u, through libctru). Nothing waits: the library asks once a frame whether a picture or samples came.
   On the PC and in a web page there are none. NativeCapture_test gives the tests a made-up pair of cameras and a microphone. */
#include "flash.h"

#include <stdlib.h>
#include <string.h>

/* ADAPTATION: off unless the game's port.json says "capture": true: there is no camera and no microphone then. Flash asks the player
   before a program sees or hears them; nothing asks here */
bool NativeCapture_allowed;
static bool tested;       /* NativeCapture_test */
static uint32_t testTime; /* its pictures and samples so far */

typedef struct { int16_t w, h; } CaptureSize;
/* the sizes the console's cameras make, in the order of libctru's CAMU_Size */
static const CaptureSize sizes[] = {{640, 480}, {320, 240}, {160, 120}, {352, 288}, {176, 144}, {256, 192}, {512, 384}, {400, 240}};
#define SIZES ((int)(sizeof sizes / sizeof sizes[0]))

#if defined(__3DS__)
#include <3ds.h>
#include <malloc.h>

static struct {
	bool on;
	u16 *picture; /* the camera writes here */
	u32 bytes, unit;
	Handle came, error;
} cam;

static bool cam_receive(void)
{
	return R_SUCCEEDED(CAMU_SetReceiving(&cam.came, cam.picture, PORT_CAM1, cam.bytes, (s16)cam.unit));
}

static void cam_close(void)
{
	if (!cam.on) {
		return;
	}
	CAMU_StopCapture(PORT_CAM1);
	bool busy = true;
	for (int i = 0; i < 100 && busy && R_SUCCEEDED(CAMU_IsBusy(&busy, PORT_CAM1)) && busy; i++) {
		svcSleepThread(1000000);
	}
	CAMU_ClearBuffer(PORT_CAM1);
	CAMU_Activate(SELECT_NONE);
	if (cam.came != 0) {
		svcCloseHandle(cam.came);
	}
	if (cam.error != 0) {
		svcCloseHandle(cam.error);
	}
	camExit();
	free(cam.picture);
	memset(&cam, 0, sizeof cam);
}

static bool cam_open(int32_t which, int size, int32_t fps)
{
	u32 select = which == 1 ? SELECT_IN1 : SELECT_OUT1;
	CAMU_FrameRate rate = fps >= 25 ? FRAME_RATE_30 : fps >= 18 ? FRAME_RATE_20 : fps >= 13 ? FRAME_RATE_15 : fps >= 8 ? FRAME_RATE_10 : FRAME_RATE_5;
	s16 w = sizes[size].w, h = sizes[size].h;
	cam_close();
	if (R_FAILED(camInit())) {
		as3_report("the camera is not there");
		return false;
	}
	cam.on = true;
	cam.bytes = (u32)w * (u32)h * 2;
	cam.picture = memalign(0x1000, cam.bytes);
	if (cam.picture != NULL && R_SUCCEEDED(CAMU_SetSize(select, (CAMU_Size)size, CONTEXT_A)) &&
		R_SUCCEEDED(CAMU_SetOutputFormat(select, OUTPUT_RGB_565, CONTEXT_A)) && R_SUCCEEDED(CAMU_SetFrameRate(select, rate)) &&
		R_SUCCEEDED(CAMU_SetNoiseFilter(select, true)) && R_SUCCEEDED(CAMU_SetAutoExposure(select, true)) &&
		R_SUCCEEDED(CAMU_SetAutoWhiteBalance(select, true)) && R_SUCCEEDED(CAMU_Activate(select)) &&
		R_SUCCEEDED(CAMU_GetBufferErrorInterruptEvent(&cam.error, PORT_CAM1)) && R_SUCCEEDED(CAMU_SetTrimming(PORT_CAM1, false)) &&
		R_SUCCEEDED(CAMU_GetMaxBytes(&cam.unit, w, h)) && R_SUCCEEDED(CAMU_SetTransferBytes(PORT_CAM1, cam.unit, w, h)) &&
		R_SUCCEEDED(CAMU_ClearBuffer(PORT_CAM1)) && cam_receive() && R_SUCCEEDED(CAMU_StartCapture(PORT_CAM1))) {
		return true;
	}
	as3_report("the camera does not start");
	cam_close();
	return false;
}

/* RGB565, NULL: no new picture yet. cam_taken: it has been read, the next one may come */
static const uint16_t *cam_picture(void)
{
	if (!cam.on) {
		return NULL;
	}
	if (svcWaitSynchronization(cam.error, 0) == 0) {
		/* a picture came while the last one was not taken yet: the capture stops then and is begun again */
		if (cam.came != 0) {
			svcCloseHandle(cam.came);
			cam.came = 0;
		}
		if (R_FAILED(CAMU_ClearBuffer(PORT_CAM1)) || !cam_receive() || R_FAILED(CAMU_StartCapture(PORT_CAM1))) {
			cam_close();
		}
		return NULL;
	}
	return cam.came != 0 && svcWaitSynchronization(cam.came, 0) == 0 ? cam.picture : NULL;
}

static void cam_taken(void)
{
	svcCloseHandle(cam.came);
	cam.came = 0;
	if (!cam_receive()) {
		cam_close();
	}
}

static int cam_count(void)
{
	return 2; /* outside (the right one of the two) and inside */
}

#define MIC_ROOM 0x30000 /* a second and a half at the highest rate */
static struct {
	u8 *room;
	u32 read, rate;
} mic;

static void mic_close(void)
{
	if (mic.room != NULL) {
		MICU_StopSampling();
		MICU_SetPower(false);
		micExit();
		free(mic.room);
		mic.room = NULL;
	}
}

static int32_t mic_open(int32_t rate, int32_t gain)
{
	mic_close();
	mic.room = memalign(0x1000, MIC_ROOM);
	if (mic.room == NULL) {
		return 0;
	}
	if (R_FAILED(micInit(mic.room, MIC_ROOM))) {
		as3_report("the microphone is not there");
		free(mic.room);
		mic.room = NULL;
		return 0;
	}
	MICU_SampleRate r = rate > 16360 ? MICU_SAMPLE_RATE_32730 : rate > 10910 ? MICU_SAMPLE_RATE_16360 : rate > 8180 ? MICU_SAMPLE_RATE_10910 : MICU_SAMPLE_RATE_8180;
	mic.rate = rate > 16360 ? 32728 : rate > 10910 ? 16364 : rate > 8180 ? 10909 : 8182;
	mic.read = 0;
	if (R_FAILED(MICU_SetPower(true)) || R_FAILED(MICU_SetGain((u8)(gain * 119 / 100))) ||
		R_FAILED(MICU_StartSampling(MICU_ENCODING_PCM16_SIGNED, r, 0, micGetSampleDataSize(), true))) {
		as3_report("the microphone does not start");
		mic_close();
		return 0;
	}
	return (int32_t)mic.rate;
}

/* up to n samples that came since the last call */
static uint32_t mic_read(int16_t *into, uint32_t n)
{
	if (mic.room == NULL) {
		return 0;
	}
	u32 size = micGetSampleDataSize() & ~1u, to = micGetLastSampleOffset() & ~1u;
	uint32_t got = 0;
	while (got < n && mic.read != to) {
		into[got++] = *(const s16 *)(const void *)(mic.room + mic.read);
		mic.read += 2;
		if (mic.read >= size) {
			mic.read = 0;
		}
	}
	return got;
}

static void mic_gain(int32_t gain)
{
	if (mic.room != NULL) {
		MICU_SetGain((u8)(gain * 119 / 100));
	}
}

#else

static void cam_close(void) {}
static bool cam_open(int32_t which, int size, int32_t fps) { (void)which, (void)size, (void)fps; return false; }
static const uint16_t *cam_picture(void) { return NULL; }
static void cam_taken(void) {}
static int cam_count(void) { return 0; }
static void mic_close(void) {}
static int32_t mic_open(int32_t rate, int32_t gain) { (void)rate, (void)gain; return 0; }
static uint32_t mic_read(int16_t *into, uint32_t n) { (void)into, (void)n; return 0; }
static void mic_gain(int32_t gain) { (void)gain; }

#endif

static int cameraSize = -1; /* of the one that is open */

void NativeCapture_test(bool on)
{
	tested = on;
	testTime = 0;
}

int32_t NativeCapture_cameras(void)
{
	return tested ? 2 : NativeCapture_allowed ? cam_count() : 0;
}

bool NativeCapture_hasMicrophone(void)
{
#if defined(__3DS__)
	return tested || NativeCapture_allowed;
#else
	return tested;
#endif
}

/* the size of the camera's that is nearest to w x h: no smaller one when there is a larger, width * 65536 + height */
int32_t NativeCapture_nearest(int32_t w, int32_t h)
{
	int best = -1;
	for (int i = 0; i < SIZES; i++) {
		bool holds = sizes[i].w >= w && sizes[i].h >= h;
		if (best < 0) {
			best = i;
			continue;
		}
		bool had = sizes[best].w >= w && sizes[best].h >= h;
		int32_t area = sizes[i].w * sizes[i].h, was = sizes[best].w * sizes[best].h;
		if (holds != had ? holds : holds ? area < was : area > was) {
			best = i;
		}
	}
	return sizes[best].w * 65536 + sizes[best].h;
}

/* w x h: one of NativeCapture_nearest's. One camera is open at a time */
bool NativeCapture_openCamera(int32_t which, int32_t w, int32_t h, int32_t fps)
{
	static bool ends;
	cameraSize = -1;
	for (int i = 0; i < SIZES; i++) {
		if (sizes[i].w == w && sizes[i].h == h) {
			cameraSize = i;
		}
	}
	if (cameraSize < 0 || which < 0 || which >= NativeCapture_cameras()) {
		return false;
	}
	if (!ends) {
		ends = true;
		atexit(cam_close);
	}
	return tested || cam_open(which, cameraSize, fps);
}

void NativeCapture_closeCamera(void)
{
	cameraSize = -1;
	cam_close();
}

/* a new picture is written into `into` (of the camera's size); false: none has come */
bool NativeCapture_picture(BitmapData *into)
{
	if (cameraSize < 0 || into == NULL || into->width != sizes[cameraSize].w || into->height != sizes[cameraSize].h) {
		return false;
	}
	const uint16_t *from = NULL;
	if (!tested) {
		from = cam_picture();
		if (from == NULL) {
			return false;
		}
	}
	BITMAP_SETTLE(into);
	BITMAP_WRITTEN(into);
	into->solid = false;
	int32_t n = into->width * into->height;
	uint32_t *to = into->pixels;
	if (tested) { /* every picture one red more */
		testTime++;
		for (int32_t i = 0; i < n; i++) {
			to[i] = 0xFF000000u | (testTime & 255) << 16 | (uint32_t)(i / into->width & 255) << 8 | (uint32_t)(i % into->width & 255);
		}
		return true;
	}
	for (int32_t i = 0; i < n; i++) {
		uint32_t p = from[i], r = p >> 11, g = p >> 5 & 63, b = p & 31;
		to[i] = 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
	}
	cam_taken();
	return true;
}

/* the rate it really takes samples at, 0: it does not. gain: 0 to 100 */
int32_t NativeCapture_openMicrophone(int32_t rate, int32_t gain)
{
	static bool ends;
	if (!ends) {
		ends = true;
		atexit(mic_close);
	}
	return tested ? rate : NativeCapture_allowed ? mic_open(rate, gain) : 0;
}

void NativeCapture_closeMicrophone(void)
{
	mic_close();
}

void NativeCapture_setGain(int32_t gain)
{
	mic_gain(gain);
}

/* the samples that came since the last call are put at the end of `into`, 16 bits each in its byte order's low one first; how many */
int32_t NativeCapture_samples(As3Bytes *into)
{
	int16_t part[1024];
	int32_t all = 0;
	if (into == NULL) {
		return 0;
	}
	for (uint32_t got; (got = tested ? (all == 0 ? 800 : 0) : mic_read(part, 1024)) > 0 && all < 1 << 17; all += (int32_t)got) {
		uint8_t bytes[2048];
		for (uint32_t i = 0; i < got; i++) {
			int16_t s = tested ? (int16_t)(testTime++ % 200 * 100) : part[i]; /* (the tests: a saw) */
			bytes[i * 2] = (uint8_t)s;
			bytes[i * 2 + 1] = (uint8_t)((uint16_t)s >> 8);
		}
		uint32_t at = into->length;
		As3Bytes_set_length(into, at + got * 2);
		As3Bytes_copyIn(into, at, bytes, got * 2);
	}
	return all;
}
