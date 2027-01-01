/* THE 2D PLAYER OF THE 3DS (platform/3ds/gpu.c) ON THIS COMPUTER: as it stands, with the real citro3d and citro2d, a stand-in for
   the console under them (console.c) and a PICA200 in software (tools/tests/pica_host). A case records a frame as a game does, and
   compares what the GPU painted with the PC's player (flash/gpu.c Gpu_playSoftwareView), which is the reference. */
#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flash/flash.h"
#include "flash/gpu.h"
#include "flash/filters.h"
#include "platform/3ds/gpu3ds.h"
#include "tools/tests/gpu_pictures/console.h"

/* what platform/flash/flash_port.c sets: one view, the stage, on the upper screen 1:1 */
PortView Port_views[PORT_MAX_VIEWS];
int Port_viewCount = 1, Port_sceneW = 400, Port_sceneH = 240;
float Port_sceneScale = 1.0f, Port_sceneOffX, Port_sceneOffY;
bool Port_stereo, Port_windowed, Port_tall;
int Port_windowX, Port_windowY, Port_windowW, Port_windowH;
float Port_mirrorScale, Port_mirrorX, Port_mirrorY;
float Port_lowerStageX, Port_lowerStageY, Port_lowerStageW, Port_lowerStageH;
uint32_t Port_lowerStageColor = 0xFF000000u;
bool Port_lowerStageSkip3d;
const StereoField *Port_stage3dShape(void) { return NULL; }
Stage3DLook Port_stage3dLook(void) { return (Stage3DLook){0, 0, 0}; }
void Port_note(const char *text) { if (getenv("NOTES") != NULL) { printf("%s\n", text); } }
bool Media3ds_giveOne(void) { return false; }
/* what a game's generated code gives the engine */
const As3Class *const As3_classTable[1];

#define WIDTH 400
#define HEIGHT 240
static C3D_RenderTarget *top, *bottom;
static BitmapData *stage;

static void open_gpu(void)
{
	Console_open();
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2u);
	C2D_Init(GPU3DS_MAX_OBJECTS);
	C2D_Prepare();
	top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
	bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
	if (!Gpu3ds_init()) {
		printf("the player did not start\n");
		exit(1);
	}
	Gpu_autoSurfaces = Gpu_surfaceFilters = Gpu_maskLayers = true; /* (flash_port.c, Flash_gpu) */
	Port_views[0] = (PortView){NULL, 0, 0, 1, WIDTH, HEIGHT, {1, 1, 1, 1}};
	stage = BitmapData_new(WIDTH, HEIGHT, false, 0xFF000000u);
}

/* a frame: scene() draws on `stage` (recorded), the GPU paints it */
static void frame(void (*scene)(void))
{
	Gpu_beginFrame(stage);
	Gpu_recording = true;
	scene();
	Gpu_recording = false;
	Gpu3ds_prepare();
	C3D_FrameBegin(0);
	Gpu3ds_render(&Gpu_list, true, NULL);
	Gpu3ds_present(top, top, bottom, false, false);
	C3D_FrameEnd(0);
	Console_finish();
}

/* a pixel of the upper screen, 0xRRGGBB (its picture lies on its side, from the bottom up) */
static uint32_t shown(int x, int y)
{
	const uint8_t *p = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL) + (x * 240 + 239 - y) * 3;
	return (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}
static void dump(const char *path)
{
	FILE *f = fopen(path, "wb");
	fprintf(f, "P6 %d %d 255\n", WIDTH, HEIGHT);
	for (int i = 0; i < WIDTH * HEIGHT; i++) {
		uint32_t v = shown(i % WIDTH, i / WIDTH);
		fputc(v >> 16, f), fputc(v >> 8, f), fputc(v, f);
	}
	fclose(f);
}

/* scene() as the GPU paints it, against the PC's player: at most `wanted` levels of 255 apart in any colour of any pixel. A case
   says for each scene what the chip's 8-bit steps cost it; more is a fault. edge: pixels that may be of another place of a
   picture (the edge of something turned: the chip counts in 1/16 of a pixel) */
static int faults;
static void compare(const char *name, void (*scene)(void), int wanted, int edge)
{
	frame(scene);
	BitmapData *want = BitmapData_new(WIDTH, HEIGHT, false, 0xFF000000u);
	Gpu_playSoftwareView(&Gpu_list, want, NULL, false, true);
	int far = 0, most = 0, differ = 0, atX = -1, atY = -1;
	for (int y = 0; y < HEIGHT; y++) {
		for (int x = 0; x < WIDTH; x++) {
			const uint32_t a = shown(x, y), b = BitmapData_getPixel(want, x, y) & 0xFFFFFF;
			int d = 0;
			for (int s = 0; s < 24; s += 8) {
				const int e = abs((int)(a >> s & 255) - (int)(b >> s & 255));
				d = e > d ? e : d;
			}
			differ += d > 0, far += d > wanted;
			if (d > most) {
				most = d, atX = x, atY = y;
			}
		}
	}
	const bool wrong = far > edge || chip_wrong()[0] != 0;
	if (wrong || getenv("SHOW") != NULL) {
		printf("%s: %d pixels differ, %d by more than %d; most %d at %d,%d (%06x for %06x); %d commands; %s\n", name, differ, far, wanted, most, atX, atY,
			atX < 0 ? 0 : (unsigned)shown(atX, atY), atX < 0 ? 0 : (unsigned)BitmapData_getPixel(want, atX, atY) & 0xFFFFFF, Gpu_list.count, chip_wrong());
	}
	if (getenv("PICTURES") != NULL) {
		char path[300];
		snprintf(path, sizeof path, "%s/%s.ppm", getenv("PICTURES"), name);
		dump(path);
	}
	faults += wrong;
}
