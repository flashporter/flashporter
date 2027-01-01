/* The GPU reads the depths only for a draw that tests or writes them, writes them only for one that does, and has both wherever a
   stencil is at work, which lies in the same memory. Every draw in this order, twice. */
#include "stage3d3ds.h"

int main(void)
{
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
	enum { N = 7 };
	/* the first after a new target has citro3d's setting; then: neither, tested, neither, stencil, neither, written */
	static const struct { int compare; bool writes, stencil, read, written; const char *what; } want[N] = {
		{AGAL_CMP_ALWAYS, false, false, true, true, "the first"},
		{AGAL_CMP_ALWAYS, false, false, false, false, "no test"},
		{AGAL_CMP_LESS_EQUAL, false, false, true, false, "a test"},
		{AGAL_CMP_ALWAYS, false, false, false, false, "no test again"},
		{AGAL_CMP_ALWAYS, false, true, true, true, "a stencil"},
		{AGAL_CMP_ALWAYS, false, false, false, false, "no test after the stencil"},
		{AGAL_CMP_LESS_EQUAL, true, false, true, true, "test and write"},
	};
	int wrong = 0;
	static char depths[64];
	static C3D_FrameBuf screen;
	screen.depthBuf = depths, screen.depthMask = 3;
	for (int frame = 0; frame < 2; frame++) {
		for (int i = 0; i < N; i++) {
			S3DCmd c = *one_draw(program);
			c.depthCompare = want[i].compare, c.depthMask = want[i].writes;
			if (want[i].stencil) {
				c.stencilFrontPass = c.stencilBackPass = AGAL_STENCIL_SET;
				c.stencilRef = 1, c.stencilReadMask = c.stencilWriteMask = 255;
			}
			*s3d_cmd_at(i) = c;
		}
		s3dCmdCount = N;
		drawCount = clearCount = 0;
		s3d_fog_init();
		s3d_replay_target(&screen, 64, 64, -1, 0, 0, NULL, -1);
		for (int i = 0; i < N; i++) {
			if (drawCount != N || draws[i].noDepthRead == want[i].read || draws[i].noDepthWrite == want[i].written) {
				printf("frame %d, %s (draw %d of %d): depths %s, %s\n", frame, want[i].what, i, drawCount,
					draws[i].noDepthRead ? "not read" : "read", draws[i].noDepthWrite ? "not written" : "written");
				wrong++;
			}
		}
		if (now.noRead || now.noWrite || now.noDepthRead || now.noDepthWrite) {
			printf("what is drawn after has not everything\n");
			wrong++;
		}
	}
	return wrong != 0;
}
