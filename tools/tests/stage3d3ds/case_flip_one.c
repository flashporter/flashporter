/* A texture that was drawn into has its rows from the bottom, one that was uploaded from the top: with one of each in a draw
   only the drawn one's v is turned over. */
#include "stage3d3ds.h"

int main(void)
{
	int wrong = 0;
	for (int drawn = 0; drawn < 4; drawn++) { /* bit 0: the first texture was drawn into, bit 1: the second */
		Agal p;
		agal_begin(&p, false);
		agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
		agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
		PicaUnit u = {.v = {{0, 0, 0, 1}, {0.25f, 0.125f, 0, 1}}};
		uint32_t flags = S3D_VPROG_TEX1 | s3d_flip_flags(drawn & 1 ? 0 : -1, drawn & 2 ? 0 : -1, true);
		if (run_vertex(&p, &u, 0, flags) == NULL || u.fault[0]) {
			printf("not compiled: %s\n", u.fault);
			return 1;
		}
		float first = drawn & 1 ? 0.875f : 0.125f, second = drawn & 2 ? 0.875f : 0.125f;
		if (u.o[1][0] != 0.25f || u.o[2][0] != 0.25f || u.o[1][1] != first || u.o[2][1] != second) {
			printf("drawn into: %s%s: v %g and %g\n", drawn & 1 ? "first " : "", drawn & 2 ? "second " : "", u.o[1][1], u.o[2][1]);
			wrong++;
		}
	}
	return wrong != 0;
}
