/* What the 3DS GPU player (platform/3ds/gpu.c) reads after a frame was recorded (flash/gpu.h).
 * Set by platform/flash/flash_port.c (one view: the stage).
 *
 *   Port_views[0..Port_viewCount)  where each view's commands go in the picture
 *   Port_sceneW, Port_sceneH       size of the picture (the scene texture)
 *   Port_stereo                    the right eye is wanted (commands carry their shift in GpuCmd.dx)
 *   Port_windowed/X/Y/W/H          show a 1:1 window of the picture at that offset (Flash_game.focus, PortHooks_view)
 *   Port_tall                      the picture goes over both screens 1:1, its last 240 rows on the lower one (Flash_game.tall)
 *   Port_mirror...                 where the picture goes on the lower screen (when mirrored)
 */
#ifndef PORT_GPUVIEW_H
#define PORT_GPUVIEW_H
#include "../../flash/gpu.h"

#define PORT_MAX_VIEWS 16
typedef struct PortView {
	const BitmapData *buffer; /* the camera buffer (GpuCmd.view); NULL = the commands into Gpu_screen */
	float x, y;               /* top-left corner in the picture */
	float scale;              /* camera zoom relative to the game's default zoom */
	float w, h;               /* size in the picture (the clip rectangle) */
	float tint[4];            /* camera colour and alpha multipliers (r, g, b, a) */
} PortView;

extern PortView Port_views[PORT_MAX_VIEWS];
extern int Port_viewCount, Port_sceneW, Port_sceneH;
/* stage pixels -> scene pixels: scene = (stage - off) * scale (zero offsets and scale 1 for the whole stage) */
extern float Port_sceneScale, Port_sceneOffX, Port_sceneOffY;
extern bool Port_stereo, Port_windowed, Port_tall;
extern int Port_windowX, Port_windowY, Port_windowW, Port_windowH;
extern float Port_mirrorScale, Port_mirrorX, Port_mirrorY;
/* the part of the stage (its picture's pixels) the lower screen shows under the game's own lower-screen picture
   (port_hooks.h PortHooks_bottomStage): drawn from the stage's commands again, at the lower screen's size. W = 0: none */
extern float Port_lowerStageX, Port_lowerStageY, Port_lowerStageW, Port_lowerStageH;
/* what is around the stage there when that part goes past its edges: the stage's colour (0xAARRGGBB) */
extern uint32_t Port_lowerStageColor;
/* when true, PortHooks_bottomStage2d skips replaying Stage3D onto the lower screen and shows only the 2D display list */
extern bool Port_lowerStageSkip3d;
/* a line in the start-up log (3DS: runtime.log, PC: the console) */
void Port_note(const char *text);
#endif
