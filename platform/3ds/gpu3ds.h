/* GPU player of the display list (see gpu.c in this folder). Used only by platform/flash/main_3ds.c. */
#ifndef FLASHPORTER_GPU3DS_H
#define FLASHPORTER_GPU3DS_H
#include <citro3d.h>
#include "../common/gpuview.h"

/* once, after C2D_Init. false = no video memory: the program falls back to CPU drawing */
bool Gpu3ds_init(void);
/* every frame BEFORE C3D_FrameBegin: makes the scene textures fit the game picture (Port_sceneW/H) */
void Gpu3ds_prepare(void);
void Gpu3ds_prefetch(void);
extern uint32_t Gpu3ds_prepared, Gpu3ds_taken, Gpu3ds_discarded;
extern bool Gpu3ds_wantLower; /* before Gpu3ds_prepare: something is drawn into the lower screen's own picture */
bool Gpu3ds_vramRoom(size_t bytes);
void Gpu3ds_vramAtEnd(size_t bytes, void *hold[2]);
void *Gpu3ds_vramSteer(size_t bytes);
/* inside C3D_FrameBegin/End: plays the list recorded by the last Port_frame.
   game = true: into the scene textures (left eye, and right eye when Port_stereo).
   bottomView != NULL: the commands of that view (Port_bottom) into the lower screen's picture. */
void Gpu3ds_render(const GpuList *list, bool game, const BitmapData *bottomView);
/* diagnosis (autotest "gpu_dump N"): the lower screen shows every GPU surface instead (Gpu3ds_present with
   mirror false), side by side, each scaled to fit its cell */
extern bool Gpu3ds_showSurfaces;

/* ---- Stage3D on the PICA: the AGAL mapping plan (gpu.c) ------------------------------------
 * The CPU reference (flash/stage3d_render.c) executes every AGAL opcode and stays the
 * fallback.  The PICA200 runs VERTEX (and geometry) shaders; its fragment stage is
 * fixed-function (3dbrew; libctru has no shaderProgramSetFsh).  There is no shader toolchain
 * yet, so this is the first slice: for each AGAL opcode, how it would run on the vertex unit -
 * one ALU instruction, a short sequence, a branch - or why it cannot (the CPU draws it). */
typedef enum {
	GpuPicaAlu = 0,  /* one ALU instruction (source modifiers and swizzle included) */
	GpuPicaSequence, /* two or more ALU instructions */
	GpuPicaBranch,   /* control flow */
	GpuPicaSampler,  /* the texture unit, with its setup */
	GpuPicaCpu       /* no faithful PICA form: the CPU reference draws it */
} GpuPicaKind;
GpuPicaKind GpuPica_plan(uint32_t agal);
const char *GpuPica_planNote(uint32_t agal);
void GpuPica_report(void); /* once, at init: the counts (runtime.log) */
void GpuPica_reportDvlb(const void *data, uint32_t size); /* a DVLB's shape */

/* shows the scene on the top screen and, on the lower screen, either the lower screen's own
   picture or (mirror = true, PORT_BOTTOM_MIRROR) the scene again.
   Can be called without Gpu3ds_render: the last pictures stay (pause). */
void Gpu3ds_present(C3D_RenderTarget *top, C3D_RenderTarget *topRight, C3D_RenderTarget *bottom, bool stretch, bool mirror);
extern uint32_t Gpu3ds_uploadedBytes;
extern uint32_t Gpu3ds_sceneKept; /* frames whose scene was the last one's: both eyes' pictures stayed (Gpu_sceneAgain) */
extern uint32_t Gpu3ds_lowerKept; /* frames whose lower screen was the last one's: not drawn again (runtime.log) */
/* linear memory (textures, sounds) with room made for it (gpu.c linear_give): NULL only when nothing idle is left */
void *Gpu3ds_linearAlloc(size_t bytes);
extern uint32_t Gpu3ds_gaveTextures, Gpu3ds_gaveSounds, Gpu3ds_compactions; /* given back for that so far; textures put together (runtime.log) */
extern uint32_t Gpu3ds_parks, Gpu3ds_unparks; /* surfaces moved to linear memory and back (gpu.c surfaces_prepare) */
#ifdef PORT_GPU_COST
double Gpu3ds_costLeft(void); /* ms that the console's GPU would still need [estimated] (gpu.c) */
#endif
extern uint32_t Gpu3ds_sinks, Gpu3ds_sinksFreed, Gpu3ds_coarse; /* textures moved to video memory, and given up there (gpu.c textures_sink) */
/* automatic surfaces refused by Gpu_surfaceRoom (gpu.c surface_room): no two slots open, no video memory; runtime.log */
extern uint32_t Gpu3ds_refusedSlots, Gpu3ds_refusedVram;
void Gpu3ds_surfaceReport(char *out, size_t size); /* the surfaces in video memory: KB, texture size, frames since their last use */
int Gpu3ds_openSlots(void); /* surface slots without an owner */
/* the largest block of video memory that can be had now, in either bank and in each (gpu.c, platform/common/memprobe.h):
   with vramSpaceFree, whether the free memory is in one piece. Runs on the main thread only (VRAM is taken there) */
void Gpu3ds_vramLargest(size_t *any, size_t *bankA, size_t *bankB);
/* media.c: the memory of one sound (or stream buffer) that is not playing given back; false: none left */
bool Media3ds_giveOne(void);
/* media.c, once a frame: the short sounds not played yet are read one after the other, by the reader thread */
void Media3ds_frame(void);
/* before each frame of the program. on: it is made ahead of the screen (framelead.h), what the program does with a sound is heard when
   that frame is shown; and this frame is on the screen now (any thread) */
void Media3ds_lead(bool on, uint32_t frame);
void Media3ds_shown(uint32_t frame);
bool Media3ds_cueRoom(void); /* for one more frame */
extern uint32_t Media3ds_roomWaits; /* ms that the program waited for a sound to end on the screen, since the log cleared it */
bool Media3ds_goesOn(uint32_t frame); /* a sound from before this frame */
void Media3ds_settle(void); /* the reader thread reads nothing ahead any more (the end) */
void Gpu3ds_textureReport(char *out, size_t size); /* the live textures (linear memory) by size, the 8 largest */
void Gpu3ds_uploadReport(char *out, size_t size, uint32_t frames); /* the pictures that were uploaded most since the last call */
#ifndef GPU3DS_MAX_OBJECTS /* PORT_CFLAGS=-DGPU3DS_MAX_OBJECTS=3000: frames ended in the middle (gpu.c restart_queue), to test that */
#define GPU3DS_MAX_OBJECTS 6144 /* C2D_Init: quads a frame (128 bytes of linear memory each, and 12 of indices) */
#endif
extern int Gpu3ds_targetSwitches; /* render target switches */
extern uint32_t Gpu3ds_notDrawn; /* pictures left out of a frame: no memory */
extern char Gpu3ds_fullText[];   /* what stood there at the first time */
extern uint32_t Gpu_trianglesNoRoom; /* pictures of triangles left out: no room for their texture */
extern int Gpu3ds_frameRestarts; /* GPU frames ended in the middle (vertex or command buffer nearly full) */
extern u64 Gpu3ds_restartWaitTicks; /* CPU ticks spent waiting for the GPU in those restarts (runtime.log) */
extern uint32_t Gpu3ds_diag[4];
/* the player's CPU time per frame since the last call, by eye and kind of work ("slot ms/commands"), then
   starts counting again (runtime.log). Measured only while Gpu3ds_profiling (autotest "gpu_prof 1"): it
   costs about 1 ms a frame */
extern bool Gpu3ds_profiling;
void Gpu3ds_profReport(char *out, size_t size);
void Gpu3ds_stage3dReport(char *out, size_t size, uint32_t frames); /* what Stage3D gave the GPU since the last call; "" for nothing */

#endif
