/* The GPU reads the picture under a draw only where the draw needs it: not for an opaque one, but for one that is mixed or that
   writes some of the components; and a new target begins with citro3d's setting. */
#include "stage3d3ds.h"

int main(void)
{
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
	/* opaque, opaque, mixed, opaque, only red, opaque: the first after a new target may read */
	static const int mixed[6] = {0, 0, 5, 0, 0, 0}, mask[6] = {15, 15, 15, 15, 1, 15}, reads[6] = {1, 0, 1, 0, 1, 0};
	int wrong = 0;
	for (int i = 0; i < 6; i++) {
		*s3d_cmd_at(i) = *one_draw(program);
	}
	for (int i = 0; i < 6; i++) {
		S3DCmd *c = s3d_cmd_at(i);
		c->blendSrc = mixed[i] != 0 ? 4 : 1, c->blendDst = mixed[i], c->colorMask = mask[i];
		c->depthMask = false; /* (they stay in this order) */
	}
	for (int frame = 0; frame < 2; frame++) {
		s3dCmdCount = 6;
		replay(-1);
		for (int i = 0; i < 6; i++) {
			if (drawCount != 6 || draws[i].noRead != (reads[i] == 0)) {
				printf("frame %d, draw %d of %d: %s\n", frame, i, drawCount, draws[i].noRead ? "does not read" : "reads");
				wrong++;
			}
		}
		if (now.noRead) {
			printf("what is drawn after does not read\n");
			wrong++;
		}
	}
	return wrong != 0;
}
