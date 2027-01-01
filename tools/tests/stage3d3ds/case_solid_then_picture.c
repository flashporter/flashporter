/* A texture that had one colour when it was first drawn (8 x 8 texels are enough for that) and gets a picture afterwards: all of the
   picture's pixels are there, also when both are drawn in one frame. */
#include "stage3d3ds.h"

uint32_t *BitmapData_pixelsNow(const BitmapData *b) { return b->pixels; }

int main(void)
{
	static uint32_t pixels[64 * 64];
	int wrong = 0;
	for (int i = 0; i < 64 * 64; i++) {
		pixels[i] = (uint32_t)i * 2654435761u;
	}
	for (int sameFrame = 0; sameFrame < 2; sameFrame++) {
		BitmapData picture = {.width = 64, .height = 64, .transparent = true, .solid = true, .solidColor = 0x80112233, .serial = 10u + (uint32_t)sameFrame};
		renderFrame += 5;
		const C3D_Tex *one = s3d_get_tex2d(&picture, true, 0, 0);
		const u32 first = ((const u32 *)one->data)[0];
		picture.solid = false, picture.pixels = pixels, picture.gen++;
		renderFrame += sameFrame ? 0 : 1;
		const C3D_Tex *now = s3d_get_tex2d(&picture, true, 0, 0);
		if (now == NULL || now->width != 64 || now->height != 64) {
			printf("the picture of 64 x 64 is in a texture of %d x %d\n", now == NULL ? 0 : now->width, now == NULL ? 0 : now->height);
			wrong++;
			continue;
		}
		if (sameFrame && (now == one || ((const u32 *)one->data)[0] != first)) {
			printf("the colour that waits to be drawn is gone\n");
			wrong++;
		}
		u32 sum = 0, want = 0;
		for (int i = 0; i < 64 * 64; i++) {
			sum += ((const u32 *)now->data)[i], want += pixels[i] << 8 | pixels[i] >> 24;
		}
		if (sum != want) {
			printf("other pixels than the picture's\n");
			wrong++;
		}
		if (s3d_get_tex2d(&picture, true, 0, 0) != now) {
			printf("made again without a change\n");
			wrong++;
		}
	}
	return wrong != 0;
}
