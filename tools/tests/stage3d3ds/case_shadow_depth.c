/* A material with a shadow map is drawn twice: lit, then its shadow multiplied in. The second drawing lies exactly on the
   first: a program that asks for LESS (Context3D's own setting) must not lose it to the depth the first one wrote. */
#include "stage3d3ds.h"

static bool passes(int function, int against) /* against: -1 the pixel is nearer than the buffer, 0 as near, 1 farther */
{
	return function == GPU_ALWAYS || (function == GPU_EQUAL && against == 0) || (function == GPU_LESS && against < 0) || (function == GPU_LEQUAL && against <= 0) ||
		(function == GPU_GREATER && against > 0) || (function == GPU_GEQUAL && against >= 0) || (function == GPU_NOTEQUAL && against != 0);
}

int main(void)
{
	static const struct { const char *name; int compare; } ways[] = {{"less", AGAL_CMP_LESS}, {"lessEqual", AGAL_CMP_LESS_EQUAL}, {"greater", AGAL_CMP_GREATER}, {"always", AGAL_CMP_ALWAYS}};
	int wrong = 0;
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	static C3D_RenderTarget map;
	C3D_Tex albedo = {0};
	s3dRtts[0].used = s3dRtts[0].shadow = true, s3dRtts[0].rt = &map;
	S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
	for (size_t i = 0; i < sizeof ways / sizeof ways[0]; i++) {
		for (int writes = 0; writes < 2; writes++) {
			S3DCmd *c = one_draw(program);
			c->tex = &albedo, c->fplan.hasTex = c->fplan.litShadowMap = true, c->shadowRtt = 0;
			c->vprogShadow2 = program;
			c->depthMask = writes, c->depthCompare = ways[i].compare;
			replay(-1);
			if (drawCount != 2 || draws[0].depthFunc != (int)s3d_cmp(ways[i].compare)) {
				printf("%s: %d draws\n", ways[i].name, drawCount);
				wrong++;
			} else if (writes ? !passes(draws[1].depthFunc, 0) || passes(draws[1].depthFunc, 1) : draws[1].depthFunc != draws[0].depthFunc) {
				printf("%s%s: the shadow is drawn with %d\n", ways[i].name, writes ? ", the depth written" : "", draws[1].depthFunc);
				wrong++;
			}
		}
	}
	return wrong != 0;
}
