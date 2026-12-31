/* Context3DVertexBufferFormat.BYTES_4: four bytes that a program reads as 0..1 (flash/stage3d_render.c divides by 255).
   The PICA200 reads them as 0..255 and can only scale them in the program. */
#include "stage3d3ds.h"

#ifndef S3D_VPROG_BYTES /* (a renderer without it) */
#define S3D_VPROG_BYTES(slot) 0
#endif

/* the PICA200's numbers have 16 bits of fraction: what is below is cut off (3dbrew, "GPU/Shader Instruction Set") */
static double cut(double v)
{
	int e;
	double m = frexp(v, &e);
	return v == 0 ? 0 : ldexp(floor(ldexp(m, 17)), e - 17);
}

/* a colour of bytes that a program hands on as it is: the chip cuts it to 8 bits at each corner */
static int levels_lost(double scale)
{
	int lost = 0;
	for (int level = 0; level < 256; level++) {
		lost += (int)floor(fmin(cut(level * cut(scale)), 1) * 255) != level;
	}
	return lost;
}

int main(void)
{
	int wrong = 0;
	struct { float position[3]; uint8_t color[4]; } vertices[2] = {{{1, 2, 3}, {255, 0, 128, 51}}, {{4, 5, 6}, {0, 255, 64, 255}}};
	for (int way = 0; way < 3; way++) {
		Agal p;
		agal_begin(&p, false);
		agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
		if (way == 0) {
			agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
		} else if (way == 1) {
			agal(&p, AGAL_MUL, AGAL_REG_VARYING, 0, "xyzw", VA(1), VC(0));
		} else { /* every temporary register is taken but one */
			for (int t = 0; t < 11; t++) {
				agal(&p, AGAL_MOV, AGAL_REG_TEMP, t, "xyzw", VA(0), NONE);
			}
			agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
		}
		S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, S3D_VPROG_BYTES(1));
		if (program == NULL) {
			printf("way %d: not compiled\n", way);
			wrong++;
			continue;
		}
		S3DCmd *c = one_draw(program);
		c->vconstCount = program->maxConst;
		c->vconst[0] = c->vconst[1] = c->vconst[2] = c->vconst[3] = 1;
		c->vbo[0] = c->vbo[1] = vertices;
		c->attrFmt[0] = 3, c->attrFmt[1] = 5, c->attrOff[1] = 3;
		c->attrStride[0] = c->attrStride[1] = sizeof vertices[0] / 4;
		replay(-1);
		if (levels_lost(draws[0].c[92][2]) != 0) {
			printf("way %d: %d of 256 levels of a colour change on the chip\n", way, levels_lost(draws[0].c[92][2]));
			wrong++;
		}
		for (int v = 0; v < 2; v++) {
			PicaUnit u;
			pica_vertex(&u, &draws[0], v);
			for (int k = 0; k < 4; k++) {
				if (u.fault[0] || fabsf(u.r[15][k] - (float)vertices[v].color[k] / 255.0f) > 0.0001f) {
					printf("way %d vertex %d: %s component %d is %g for %d\n", way, v, u.fault, k, u.r[15][k], vertices[v].color[k]);
					wrong++;
				}
			}
			if (u.o[0][0] != vertices[v].position[0] || u.o[0][1] != vertices[v].position[1]) {
				printf("way %d vertex %d: position %g %g\n", way, v, u.o[0][0], u.o[0][1]);
				wrong++;
			}
		}
	}
	return wrong != 0;
}
