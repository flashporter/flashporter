/* A lit surface drawn once with its shadow (S3D_VPROG_SH1PASS), with the GPU's shadow unit and without it: the unit is texture
   unit 0, so the map's place goes to coordinate 0, its distance to the third part of it, and the picture moves to unit 1. */
#include "stage3d3ds.h"

/* the register of the vertex program that feeds an input of the rasterizer (pica.h, pica_write); -1: none does */
static int fed(const DVLB_s *p, DVLE_outputAttribute_t type)
{
	const u32 *file = p->code - 13, *dvle = file + file[2] / 4, *out = dvle + dvle[10] / 4;
	for (u32 i = 0; i < dvle[11]; i++) {
		if ((out[i * 2] & 0xFFFF) == (u32)type) {
			return (int)(out[i * 2] >> 16);
		}
	}
	return -1;
}

int main(void)
{
	int wrong = 0;
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE); /* the picture's place */
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 1, "xyzw", VA(2), NONE); /* the map's, and the distance from the light */
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 2, "xyzw", VA(3), NONE); /* the normal */
	for (int unit = 0; unit < 2; unit++) {
		s3dGpuShadow = unit != 0;
		memset(s3dVProgs, 0, sizeof s3dVProgs), memset(s3dVProgMap, 0, sizeof s3dVProgMap);
		PicaUnit u = {.v = {{0, 0, 0.5f, 1}, {0.25f, 0.5f, 0, 1}, {0.75f, 0.125f, 0.375f, 1}, {0, 0, 1, 0}}};
		S3DVProg *program = run_vertex(&p, &u, 0, S3D_VPROG_SH1PASS | S3D_VPROG_SHADOW | 1u << 12 | S3D_VPROG_LIGHTENV | 2u << 17);
		if (program == NULL || !program->hasSh1Pass || u.fault[0] != 0) {
			printf("unit %d: not compiled for one pass %s\n", unit, u.fault);
			return 1;
		}
		const int first = fed(program->prog.dvlb, RESULT_TEXCOORD0), second = fed(program->prog.dvlb, RESULT_TEXCOORD1),
			distance = fed(program->prog.dvlb, unit ? RESULT_TEXCOORD0W : RESULT_COLOR);
		const int picture = unit ? second : first, map = unit ? first : second;
		if (picture < 0 || map < 0 || distance < 0 || u.o[picture][0] != 0.25f || u.o[picture][1] != 0.5f || u.o[map][0] != 0.75f ||
			u.o[map][1] != 0.875f || u.o[distance][0] != 0.375f) {
			printf("unit %d: picture o%d, map o%d, distance o%d\n", unit, picture, map, distance);
			wrong++;
		}
	}
	return wrong != 0;
}
