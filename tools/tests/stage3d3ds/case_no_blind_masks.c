/* A shadow's mask multiplies the picture, so its draw reads what lies under it, though the opaque draws before it do not. */
#include "stage3d3ds.h"

int main(void)
{
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
	static C3D_RenderTarget map;
	s3dRtts[0].used = s3dRtts[0].shadow = true;
	s3dRtts[0].rt = &map;
	S3DCmd c = *one_draw(program);
	static C3D_Tex picture;
	c.tex = &picture;
	c.fplan.hasTex = c.fplan.litShadowMap = true;
	c.shadowRtt = 0;
	c.vprogShadow2 = program;
	for (int i = 0; i < 3; i++) {
		*s3d_cmd_at(i) = c;
	}
	s3dCmdCount = 3;
	replay(-1);
	int masks = 0, wrong = 0;
	for (int i = 0; i < drawCount; i++) {
		masks += draws[i].mixes;
		if (draws[i].noRead != (!draws[i].mixes && i > 0)) {
			printf("draw %d of %d, %s: %s\n", i, drawCount, draws[i].mixes ? "a mask" : "opaque", draws[i].noRead ? "does not read" : "reads");
			wrong++;
		}
	}
	if (masks != 3 || drawCount != 6) {
		printf("%d draws, %d of them masks\n", drawCount, masks);
		wrong++;
	}
	return wrong != 0;
}
