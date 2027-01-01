/* What this GPU knows that an emulator may not: a corner's colour is cut to 8 bits, and a stage after the first reads two colours
   from outside. The draw is written by hand, without the renderer. */
#include "pica_pictures.h"

static float corners[3][8] = {{-1, -1, -0.5f, 1, 255, 255, 255, 255}, {3, -1, -0.5f, 1, 255, 255, 255, 255}, {-1, 3, -0.5f, 1, 255, 255, 255, 255}};
static const u16 indices[3] = {0, 1, 2};
static u32 file[512];

int main(void)
{
	int wrong = 0;
	PicaShader s;
	Pica_shaderInit(&s);
	const PicaOp place = {0, PICA_DST_OUTPUT(0), 0xF, PICA_SRC_VERTEX_ATTR(0), PICA_SWIZZLE(0, 1, 2, 3), false, 0, 0, false, 0};
	const PicaOp shade = {3, PICA_DST_OUTPUT(1), 0xF, PICA_SRC_CONSTANT(0), PICA_SWIZZLE(3, 3, 3, 3), false, PICA_SRC_VERTEX_ATTR(1), PICA_SWIZZLE(0, 1, 2, 3), false, 0};
	Pica_programAdd(&s.program, &place), Pica_programAdd(&s.program, &shade), Pica_programEnd(&s.program);
	s.outputs[0] = (PicaOutput){0, 0, 0xF}, s.outputs[1] = (PicaOutput){2, 1, 0xF}, s.outputCount = 2, s.inputMask = 3;
	Pica_writeShader(&s, file, sizeof file);
	Drawn d;
	memset(&d, 0, sizeof d);
	d.program = DVLB_ParseFile(file, sizeof file);
	AttrInfo_AddLoader(&d.attr, 0, GPU_FLOAT, 4), AttrInfo_AddLoader(&d.attr, 1, GPU_FLOAT, 4);
	BufInfo_Add(&d.buf, corners, 32, 2, 0x10);
	d.count = 3, d.indices = indices;
	d.viewport[2] = d.viewport[3] = SIDE;
	d.depthFunc = GPU_ALWAYS, d.writes = GPU_WRITE_ALL, d.alphaFunc = GPU_ALWAYS;
	d.blend[2] = d.blend[4] = GPU_ONE;
	d.c[0][3] = 0.9998f / 255; /* 254.95: cut to 254, an emulator that rounds has 255 */
	for (int i = 0; i < 6; i++) {
		C3D_TexEnvInit(&d.env[i]);
	}
	d.env[0].srcRgb[0] = d.env[0].srcAlpha[0] = GPU_PRIMARY_COLOR;
	draws[0] = d, drawCount = 1;
	paint_all(0);
	if (pixel(20, 20) != 0xFEFEFEFEu) {
		printf("a corner's colour of 254.95: %08x, a console has 254\n", (unsigned)pixel(20, 20));
		wrong++;
	}
	/* mix(stage 0's black, white, white) is a colour from outside three times: the console takes stage 0's in place of the third */
	draws[0].c[0][3] = 1.001f / 255;
	draws[0].env[0].srcRgb[0] = GPU_CONSTANT, draws[0].env[0].color = 0xFF000000u;
	C3D_TexEnvSrc(&draws[0].env[1], C3D_RGB, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
	C3D_TexEnvFunc(&draws[0].env[1], C3D_RGB, GPU_ADD_MULTIPLY);
	paint_all(0);
	if (pixel(20, 20) != 0x000000FFu) {
		printf("three colours from outside: %08x, a console has 000000ff\n", (unsigned)pixel(20, 20));
		wrong++;
	}
	return wrong != 0;
}
