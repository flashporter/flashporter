/* A lit surface drawn once with the GPU's shadow unit: the light, what the unit compared and the colour meet in the first
   combiner stage, and the next two only hand on what it made. Of two draws after each other each has its own colour there. */
#include "stage3d3ds.h"

/* a source that is neither of the stages before nor a constant */
static bool outside(int source)
{
	return source != GPU_PREVIOUS && source != GPU_PREVIOUS_BUFFER && source != GPU_CONSTANT;
}

int main(void)
{
	static C3D_Tex picture;
	static C3D_RenderTarget map;
	int wrong = 0;
	s3dGpuShadow = true;
	s3dRtts[0].used = s3dRtts[0].shadow = true, s3dRtts[0].rt = &map, s3dRtts[0].texW = s3dRtts[0].texH = 64;
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
	S3DCmd *c = one_draw(s3d_get_vprog(agal_bytes(&p), 0, 0));
	c->tex = &picture, c->fplan.hasTex = c->litEnv = c->sh1Pass = true, c->shadowRtt = 0, c->litDiffScale = 2;
	c->fconst0[0] = 1, c->fconst0[3] = 1;
	S3DCmd *second = s3d_cmd_at(1);
	*second = *c, s3dCmdCount = 2;
	second->fconst0[0] = 0, second->fconst0[1] = 1;
	replay(-1);
	if (drawCount != 2) {
		printf("%d draws\n", drawCount);
		return 1;
	}
	for (int i = 0; i < 2; i++) {
		const C3D_TexEnv *e = draws[i].env;
		const uint32_t colour = i ? 0xFF00FF00u : 0xFF0000FFu;
		if (e[0].srcRgb[0] != GPU_FRAGMENT_PRIMARY_COLOR || e[0].srcRgb[1] != GPU_TEXTURE0 || e[0].srcRgb[2] != GPU_CONSTANT ||
			e[0].funcRgb != GPU_MULTIPLY_ADD || e[0].scaleRgb != GPU_TEVSCALE_2 || e[0].srcAlpha[0] != GPU_TEXTURE1) {
			printf("draw %d: the first stage has %d %d %d, function %d\n", i, e[0].srcRgb[0], e[0].srcRgb[1], e[0].srcRgb[2], e[0].funcRgb);
			wrong++;
		}
		if (e[0].color != colour) {
			printf("draw %d: the first stage's colour is %08x\n", i, (unsigned)e[0].color);
			wrong++;
		}
		for (int s = 1; s < 3; s++) {
			if (outside(e[s].srcRgb[0]) || outside(e[s].srcAlpha[0]) || e[s].funcRgb != GPU_REPLACE || e[s].scaleRgb != GPU_TEVSCALE_1) {
				printf("draw %d: stage %d does not hand on\n", i, s);
				wrong++;
			}
		}
	}
	return wrong != 0;
}
