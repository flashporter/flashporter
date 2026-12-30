/* More textures in one frame than the cache had places (64): the draws wait in a queue until the frame's end, and the GPU reads
   the last frame's while the next is made. None of either may lose its picture to a new one. */
#include "stage3d3ds.h"

enum { TEXTURES = 100 };
static BitmapData pictures[2][TEXTURES];
static C3D_Tex *queued[2][TEXTURES];
static C3D_Tex reads[TEXTURES]; /* what the GPU was told of the first frame's textures */

static bool shows(const C3D_Tex *t, uint32_t color)
{
	uint32_t rgba = color << 8 | 0x80;
	return t->data != NULL && *(const uint32_t *)t->data == rgba && ((const uint32_t *)t->data)[63] == rgba;
}

int main(void)
{
	int lost[3] = {0};
	for (int frame = 0; frame < 2; frame++) {
		renderFrame++;
		for (int i = 0; i < TEXTURES; i++) {
			BitmapData *bd = &pictures[frame][i];
			bd->width = bd->height = 8;
			bd->solid = bd->transparent = true; /* (an opaque one has 16 bits a pixel) */
			bd->serial = (uint32_t)(frame * 1000 + i + 1);
			bd->solidColor = 0x80000000u | bd->serial;
			queued[frame][i] = s3d_get_tex2d(bd, true, 0, 0);
		}
		for (int i = 0; i < TEXTURES; i++) {
			lost[frame] += queued[frame][i] == NULL || !shows(queued[frame][i], pictures[frame][i].solidColor);
			if (frame == 0) {
				reads[i] = queued[0][i] != NULL ? *queued[0][i] : (C3D_Tex){0};
			}
		}
	}
	for (int i = 0; i < TEXTURES; i++) {
		lost[2] += !shows(&reads[i], pictures[0][i].solidColor);
	}
	if (lost[0] + lost[1] + lost[2] == 0) { /* and what nobody draws any more makes room */
		for (int i = 0; i < 20; i++) {
			renderFrame += 2;
			s3d_free_retired();
			for (int k = 0; k < TEXTURES; k++) {
				pictures[1][k].serial = (uint32_t)(5000 + i * 1000 + k);
				pictures[1][k].solidColor = 0x80000000u | pictures[1][k].serial;
				if (s3d_get_tex2d(&pictures[1][k], true, 0, 0) == NULL) {
					printf("round %d: no place for texture %d\n", i, k);
					return 1;
				}
			}
		}
		return 0;
	}
	printf("of %d textures the queue lost %d in the first frame and %d in the second, the GPU %d of the first\n", TEXTURES, lost[0], lost[1], lost[2]);
	return 1;
}
