/* More vertex programs than the cache holds: one that a queued draw still needs stays, the one not used for longest goes,
   and nothing of it is left behind. */
#include "stage3d3ds.h"

static As3Bytes *numbered(int n)
{
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_ADD, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(n & 63));
	if (n >= 64) {
		agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(0), NONE);
	}
	return agal_bytes(&p);
}

int main(void)
{
	int wrong = 0;
	/* a frame with a draw for each program, as many as the cache holds, then one more */
	S3DVProg *of[S3D_MAX_PROGS + 1];
	for (int i = 0; i < S3D_MAX_PROGS; i++) {
		of[i] = s3d_get_vprog(numbered(i), 0, 0);
		S3DCmd *c = one_draw(of[i]);
		if (i > 0) {
			*s3d_cmd_at(i) = *c;
			*s3d_cmd_at(0) = *s3d_cmd_at(1);
			s3d_cmd_at(0)->vprog = of[0];
		}
		s3dCmdCount = i + 1;
	}
	const DVLB_s *first = of[0]->prog.dvlb;
	uint32_t firstWord = first->code[0];
	S3DVProg *more = s3d_get_vprog(numbered(S3D_MAX_PROGS), 0, 0);
	for (int i = 0; i < S3D_MAX_PROGS; i++) {
		if (more != NULL && more == of[i]) {
			printf("the program of queued draw %d was given away\n", i);
			wrong++;
		}
	}
	if (of[0]->prog.dvlb != first || first->code[0] != firstWord) {
		wrong++;
	}
	/* the next frame: draws of all but program 5, and then a new one */
	s3dCmdCount = 0;
	renderFrame++;
	for (int i = 0; i < S3D_MAX_PROGS; i++) {
		if (i != 5) {
			s3d_get_vprog(numbered(i), 0, 0);
		}
	}
	int live = programsLive;
	more = s3d_get_vprog(numbered(S3D_MAX_PROGS), 0, 0);
	if (more != of[5]) {
		printf("the new program took the place of %d, not of the one unused\n", more == NULL ? -1 : (int)(more - s3dVProgs));
		wrong++;
	}
	if (programsLive != live) {
		printf("%d programs live after it, %d before\n", programsLive, live);
		wrong++;
	}
	return wrong != 0;
}
