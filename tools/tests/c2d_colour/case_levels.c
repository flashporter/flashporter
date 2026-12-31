/* platform/3ds/colour_level.h: every level of a corner's colour after citro2d's vertex program (render2d.v.pica: "mul oColor,
   clrdiv, iColor", clrdiv = 1/255) and the PICA200's cut to 8 bits. Its numbers here: a sign, 7 bits of exponent, 16 of fraction,
   a product cut to them (3dbrew, "GPU/Shader Instruction Set"). */
#include <math.h>
#include <stdio.h>
#include "platform/3ds/colour_level.h"

static double number(uint32_t f24)
{
	return ldexp(1 + (f24 & 0xFFFFu) / 65536.0, (int)(f24 >> 16 & 0x7F) - 63);
}

static double cut(double v)
{
	int e;
	double m = frexp(v, &e);
	return v == 0 ? 0 : ldexp(floor(ldexp(m, 17)), e - 17);
}

/* how many of the 256 levels change; whole: the corner's colour is rounded instead (an emulator) */
static int lost(uint32_t f24, bool whole)
{
	int n = 0;
	for (int level = 0; level < 256; level++) {
		double v = fmin(cut(level * number(f24)), 1) * 255;
		n += (int)(whole ? floor(v + 0.5) : floor(v)) != level;
	}
	return n;
}

int main(void)
{
	/* .constf common_const(0.0, 1.0, 0.5, 0.003921568393707275390625), as shaderInstanceInit packs it */
	uint32_t c[3] = {COLOUR_LEVEL_CUT << 8 | 0x3E, 0x00003F00, 0x00000000}, before[3] = {c[0], c[1], c[2]};
	int wrong = 0;
	if (number(COLOUR_LEVEL_CUT) != 0.003921568393707275390625 || lost(c[0] >> 8, false) != 255 || lost(c[0] >> 8, true) != 0) {
		printf("citro2d's constant is not the one this is about: %d levels lost\n", lost(c[0] >> 8, false));
		wrong++;
	}
	if (!ColourLevel_raise(c) || c[1] != before[1] || c[2] != before[2] || (c[0] & 0xFF) != (before[0] & 0xFF)) {
		printf("not raised, or another number of the constant changed: %08x %08x %08x\n", (unsigned)c[0], (unsigned)c[1], (unsigned)c[2]);
		wrong++;
	}
	if (lost(c[0] >> 8, false) != 0 || lost(c[0] >> 8, true) != 0) {
		printf("%d of 256 levels lost when cut, %d when rounded\n", lost(c[0] >> 8, false), lost(c[0] >> 8, true));
		wrong++;
	}
	if (ColourLevel_raise(c)) { /* (twice would be a step further each time) */
		printf("raised again\n");
		wrong++;
	}
	return wrong != 0;
}
