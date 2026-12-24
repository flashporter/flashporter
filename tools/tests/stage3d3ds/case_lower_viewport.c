/* The PICA200's window positions have ten bits: what a viewport draws at 1024 and past it lands from 0 on again, over the
   picture. The part of the stage on the lower screen makes the viewport as large as the whole stage would be there. */
#include "stage3d3ds.h"

int main(void)
{
	int wrong = 0;
	static C3D_RenderTarget screen, eye;
	screen.frameBuf.width = eye.frameBuf.width = 512, screen.frameBuf.height = eye.frameBuf.height = 256;
	lower.target = &screen, s3dTarget[0] = &eye;
	s3dBackW = 800, s3dBackH = 480;
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
	for (int w = 160; w <= 800; w += 40) { /* the part's width: 800 is the whole stage */
		one_draw(program);
		drawCount = 0;
		Port_lowerStageW = (float)w, Port_lowerStageH = (float)w * 0.75f;
		Port_lowerStageX = Port_lowerStageY = 0;
		s3d_replay_lower();
		if (s3dLowerDrawn != (drawCount > 0) || s3dLowerFromEye == s3dLowerDrawn) { /* one of the two shows the part */
			printf("part %d: %d draws, drawn %d, from the finished picture %d\n", w, drawCount, s3dLowerDrawn, s3dLowerFromEye);
			wrong++;
		}
		const u32 *v = draws[0].viewport;
		if (drawCount > 0 && (v[0] + v[2] > 1024 || v[1] + v[3] > 1024)) {
			printf("part %d: viewport %u,%u %ux%u\n", w, (unsigned)v[0], (unsigned)v[1], (unsigned)v[2], (unsigned)v[3]);
			wrong++;
		}
		if (drawCount == 0 && w >= 250) {
			printf("part %d: not drawn, though it fits\n", w);
			wrong++;
		}
	}
	return wrong != 0;
}
