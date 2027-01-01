/* The short programs of stage3d3ds/case_fragment_programs.c, drawn: what stands on the screen, with every rule of the chip's
   combiners, against what the program says; and nothing beside the triangle. */
#include "pica_pictures.h"

static void picture_pixel(const Drawn *d, const uint32_t colour[2], float out[4])
{
	(void)d, (void)colour;
	paint_all(0x01020304u);
	/* the triangle has the lower left half of the screen's upper right quarter */
	const u32 in = pixel(40, 40), beside = pixel(10, 10) != 0x01020304u ? pixel(10, 10) : pixel(60, 60);
	for (int k = 0; k < 4; k++) {
		out[k] = beside == 0x01020304u ? (float)(in >> (24 - 8 * k) & 255) / 255 : -1;
	}
}

#define tev_pixel picture_pixel
#include "tools/tests/stage3d3ds/case_fragment_programs.c"
