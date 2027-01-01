/* A picture of 8 x 8 colours over the whole screen: each of its pixels, in its place. */
#include "pica_pictures.h"

uint32_t *BitmapData_pixelsNow(const BitmapData *b) { return b->pixels; }

int main(void)
{
	int wrong = 0;
	static uint32_t pixels[64];
	static BitmapData bd;
	for (int i = 0; i < 64; i++) {
		pixels[i] = 0xFF000000u | (uint32_t)(i * 4) << 16 | (uint32_t)(255 - i * 3) << 8 | (uint32_t)((i * 37) & 255);
	}
	pixels[0] = 0xFE000300u; /* (a picture without a transparent texel has 16 bits a pixel) */
	bd.width = bd.height = 8, bd.pixels = pixels, bd.serial = bd.gen = 1;
	bd.transparent = true;
	if (!quad(&bd, (How){0, 1, 0, AGAL_CMP_ALWAYS, 15, -1, true})) {
		return 1;
	}
	replay(-1);
	paint_all(0x11223344u);
	for (int y = 0; y < SIDE; y++) {
		for (int x = 0; x < SIDE; x++) {
			const uint32_t want = pixels[(SIDE - 1 - y) / 8 * 8 + x / 8];
			if (pixel(x, y) != (want << 8 | want >> 24) && wrong++ < 5) {
				printf("pixel %d %d: %08x, wanted %08x\n", x, y, (unsigned)pixel(x, y), (unsigned)(want << 8 | want >> 24));
			}
		}
	}
	return wrong != 0;
}
