/* `sub ft1.w, ft0.w, fc0.x; kil ft1.w` takes a pixel out when alpha - k is below 0: alpha k itself stays. The PICA200 has an
   alpha test against a byte for it. */
#include "stage3d3ds.h"

int main(void)
{
	static const float limits[] = {0, 0.001f, 0.1f, 0.25f, 0.5f, 128 / 255.0f, 200 / 255.0f, 0.999f, 1, 1.5f, -1};
	int wrong = 0;
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
	for (size_t i = 0; i < sizeof limits / sizeof limits[0]; i++) {
		S3DCmd *c = one_draw(program);
		c->fplan.hasKil = c->fplan.hasKilConst = true;
		c->kilThreshold = limits[i];
		replay(-1);
		for (int alpha = 0; alpha < 256; alpha++) {
			int ref = draws[0].alphaRef;
			bool stays = !draws[0].alphaTest || (draws[0].alphaFunc == GPU_GREATER ? alpha > ref : draws[0].alphaFunc == GPU_GEQUAL ? alpha >= ref :
				draws[0].alphaFunc == GPU_ALWAYS);
			if (stays != ((float)alpha / 255.0f - limits[i] >= 0)) {
				printf("limit %g: alpha %d %s\n", limits[i], alpha, stays ? "stays" : "goes");
				wrong++;
			}
		}
	}
	return wrong != 0;
}
