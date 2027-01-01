/* The video memory is two banks that work at the same time. Colour and depth of what is drawn into lie in different ones: both
   eyes, a picture of the scene, a shadow map and the six faces of a cube, in whatever order they are made. */
#include "stage3d3ds.h"

static int bank(const void *at)
{
	return (const char *)at >= hostVideo + sizeof hostVideo / 2;
}

static int together(const char *what, int order, const C3D_FrameBuf *fb)
{
	if (fb->colorBuf != NULL && fb->depthBuf != NULL && bank(fb->colorBuf) != bank(fb->depthBuf)) {
		return 0;
	}
	printf("order %d, %s: colour and depth are in the same bank\n", order, what);
	return 1;
}

static void start(void)
{
	memset(videoBlocks, 0, sizeof videoBlocks);
	memset(s3dRtts, 0, sizeof s3dRtts), memset(s3dCubeRtts, 0, sizeof s3dCubeRtts);
	memset(s3dTarget, 0, sizeof s3dTarget), memset(s3dTargetTex, 0, sizeof s3dTargetTex);
	memset(s3dTargetFailed, 0, sizeof s3dTargetFailed);
	cubeMade = NULL;
}

int main(void)
{
	int wrong = 0;
	twoBanks = true;
	for (int order = 0; order < 4; order++) { /* before the right eye: nothing, a shadow map, a scene's picture, both */
		start();
		if (!s3d_ensure_target_eye(0, 400, 240)) {
			printf("no target\n");
			return 1;
		}
		for (int r = 0; r < 2; r++) {
			if (order >> r & 1) {
				s3dRtts[r].used = true, s3dRtts[r].shadow = r == 0, s3dRtts[r].w = s3dRtts[r].h = r == 0 ? 512 : 256;
				if (!s3d_ensure_rtt_vram(r) || !s3d_rtt_enable_depth(r)) {
					printf("no picture %d\n", r);
					return 1;
				}
				wrong += together(r == 0 ? "the shadow map" : "the scene's picture", order, &s3dRtts[r].rt->frameBuf);
			}
		}
		if (!s3d_ensure_target_eye(1, 400, 240)) {
			printf("no right eye\n");
			return 1;
		}
		wrong += together("the left eye", order, &s3dTarget[0]->frameBuf);
		wrong += together("the right eye", order, &s3dTarget[1]->frameBuf);
	}
	/* a cube in an empty memory and next to the eyes; taken away it leaves nothing behind */
	for (int order = 0; order < 2; order++) {
		start();
		if (order == 1 && !s3d_ensure_target_eye(0, 400, 240)) {
			return 1;
		}
		const size_t before = video_used(0) + video_used(1);
		const int8_t slots[6] = {0, 1, 2, 3, 4, 5};
		const int cube = s3d_cube_rtt_for(slots, 128);
		if (cube < 0) {
			printf("no cube\n");
			return 1;
		}
		for (int f = 0; f < 6; f++) {
			char name[24];
			snprintf(name, sizeof name, "face %d of the cube", f);
			wrong += together(name, order, &s3dCubeRtts[cube].faceFb[f]);
		}
		for (int f = 0; f < 6; f++) {
			vramFree(cubeMade->data[f]);
		}
		s3d_cube_depth_free(&s3dCubeRtts[cube]);
		if (video_used(0) + video_used(1) != before) {
			printf("the cube's depth is still there\n");
			wrong++;
		}
	}
	/* no room in the other bank: the picture stays where it is */
	start();
	char *depth = vramAllocAt(1 << 20, VRAM_ALLOC_A);
	C3D_Tex full = {.data = vramAllocAt(1 << 20, VRAM_ALLOC_A), .size = 1 << 20};
	void *at = full.data;
	(void)vramAllocAt((2 << 20) + 128, VRAM_ALLOC_B);
	s3d_bank_apart(&full, depth);
	if (full.data != at) {
		printf("moved without room\n");
		wrong++;
	}
	return wrong != 0;
}
