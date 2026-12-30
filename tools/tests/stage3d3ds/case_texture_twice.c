/* A texture that gets new pixels in the middle of a frame: the draws before it wait in the queue and show what it held then. */
#include "stage3d3ds.h"

uint32_t *BitmapData_pixelsNow(const BitmapData *b) { return b->pixels; }

static uint32_t texel(const C3D_Tex *t) { return t != NULL && t->data != NULL ? *(const uint32_t *)t->data >> 8 : 0xDEAD; }

int main(void)
{
	static uint32_t pixels[64];
	static BitmapData bd;
	bd.width = bd.height = 8, bd.pixels = pixels, bd.serial = 1, bd.gen = 1;
	bd.transparent = true; /* (an opaque one has 16 bits a pixel) */
	int wrong = 0;
	for (int frame = 0; frame < 40; frame++) {
		renderFrame++;
		C3D_Tex *shown[3];
		for (int i = 0; i < 3; i++) {
			for (int k = 0; k < 64; k++) {
				pixels[k] = 0x80000000u | (uint32_t)(frame * 3 + i + 1);
			}
			bd.gen++;
			shown[i] = s3d_get_tex2d(&bd, true, 0, 0);
			if (s3d_get_tex2d(&bd, true, 0, 0) != shown[i]) {
				printf("frame %d: the same pixels in two textures\n", frame);
				return 1;
			}
		}
		for (int i = 0; i < 3; i++) {
			wrong += texel(shown[i]) != (uint32_t)(frame * 3 + i + 1);
		}
	}
	int used = 0;
	for (int i = 0; i < S3D_MAX_TEX; i++) {
		used += s3dTexCache[i].used;
	}
	if (wrong != 0 || used > 9) {
		printf("%d of 120 draws show pixels that came after them; %d textures kept for one\n", wrong, used);
		return 1;
	}
	return 0;
}
