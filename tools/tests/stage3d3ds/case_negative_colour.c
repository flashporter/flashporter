/* The PICA takes the absolute value of a vertex colour: one below 0 has to leave the program as 0. */
#include "stage3d3ds.h"

int main(void)
{
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 1, "xyzw", VA(2), NONE);
	static const struct { uint32_t flags; int output; const char *what; } ways[] = {
		{S3D_VPROG_COLOR | 1u << 8, 3, "colour"}, {S3D_VPROG_ZFADE, 3, "fade"}, {S3D_VPROG_SHADOW | 1u << 12, 3, "light's depth"}};
	int wrong = 0;
	for (int i = 0; i < 3; i++) {
		for (int below = 0; below < 2; below++) {
			const float x = below ? -0.75f : 0.75f;
			PicaUnit u = {.v = {{0, 0, 0, 1}, {0.5f, 0.5f, x, 1}, {0.25f, x, x, 1}}};
			if (run_vertex(&p, &u, 0, ways[i].flags) == NULL || u.fault[0]) {
				printf("%s: not compiled: %s\n", ways[i].what, u.fault);
				return 1;
			}
			const float shown = fminf(fabsf(u.o[ways[i].output][2]), 1), want = below ? 0 : 0.75f;
			if (shown != want) {
				printf("%s %g is drawn as %g\n", ways[i].what, x, shown);
				wrong++;
			}
		}
	}
	return wrong != 0;
}
