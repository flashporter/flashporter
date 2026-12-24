/* A picture laid over the screen (a mirror, water): it has to lie straight on the screen inside a triangle that goes into the
   depth, also when a corner is behind the eye. */
#include "stage3d3ds.h"

int main(void)
{
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
	static const float corners[2][3][4] = {{{-1, -1, 0, 1}, {8, -8, 0, 8}, {0, 6, 0, 8}}, {{-1, -1, 0, 1}, {8, -8, 0, 8}, {0, -2, 0, -1}}};
	int wrong = 0;
	for (int k = 0; k < 2; k++) {
		PicaUnit u[3];
		bool unitDivides = false;
		for (int i = 0; i < 3; i++) {
			memset(&u[i], 0, sizeof u[i]);
			memcpy(u[i].v[0], corners[k][i], sizeof u[i].v[0]);
			S3DVProg *program = run_vertex(&p, &u[i], 0, S3D_VPROG_PROJTEX);
			if (program == NULL || u[i].fault[0]) {
				printf("not compiled: %s\n", u[i].fault);
				return 1;
			}
			static C3D_Tex picture; /* as a flat draw left it */
			S3DCmd *c = one_draw(program);
			c->tex = &picture, c->fplan.hasTex = true, c->fplan.projTex = true;
			replay(-1);
			unitDivides = draws[0].tex[0] == &picture && (picture.param >> 28 & 7) == 3; /* GPU_TEX_PROJECTION */
		}
		for (int i = 0; i < 36; i++) { /* places in the triangle: shares of the corners before the division, as the rasterizer has them */
			const float a = (float)(i % 6 + 1) / 14, b = (float)(i / 6 + 1) / 14, share[3] = {1 - a - b, a, b};
			float at[4] = {0}, uv[2] = {0}, w = 0;
			for (int n = 0; n < 3; n++) {
				for (int m = 0; m < 4; m++) {
					at[m] += share[n] * u[n].o[0][m];
				}
				uv[0] += share[n] * u[n].o[1][0], uv[1] += share[n] * u[n].o[1][1], w += share[n] * u[n].o[2][0];
			}
			if (at[3] < 0.1f) {
				continue; /* behind the eye: cut off */
			}
			const float divide = unitDivides ? w : 1;
			wrong += fabsf(uv[0] / divide - (at[0] / at[3] + 1) / 2) > 1e-3f || fabsf(uv[1] / divide - (at[1] / at[3] + 1) / 2) > 1e-3f;
		}
	}
	/* and the same texture flat again */
	PicaUnit u = {.v = {{0, 0, 0, 1}}};
	static C3D_Tex picture = {.param = 3u << 28}, cube = {.param = 1u << 28};
	S3DVProg *flat = run_vertex(&p, &u, 0, 0);
	S3DCmd *c = one_draw(flat);
	c->tex = &picture, c->fplan.hasTex = true;
	replay(-1);
	c->tex = &cube;
	replay(-1);
	if (wrong != 0 || picture.param != 0 || cube.param != 1u << 28) {
		printf("%d places show another part of the picture; flat again: %x, a cube: %x\n", wrong, picture.param, cube.param);
		return 1;
	}
	return 0;
}
