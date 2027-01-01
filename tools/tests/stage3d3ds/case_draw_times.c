/* PORT_S3D_DRAW_TIMES: every third picture here is drawn one command at a time, each draw with a list of its own, and the log names
   the slowest first. The pictures between are drawn as always. */
#define PORT_S3D_DRAW_TIMES 3
#define GPUREG_FRAMEBUFFER_FLUSH 0x0111
#define GPUCMD_AddWrite(reg, value) ((void)(reg), (void)(value))
float C3D_GetDrawingTime(void);
#include "stage3d3ds.h"

/* the time of a list: 0.1 ms for nothing, and as many ms more as the draws in it have been numbered */
static int drawnBefore;
float C3D_GetDrawingTime(void)
{
	float ms = 0.1f;
	for (; drawnBefore < drawCount; drawnBefore++) {
		ms += (float)(drawnBefore + 1);
	}
	return ms;
}

int main(void)
{
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
	for (int i = 0; i < 4; i++) {
		S3DCmd c = *one_draw(program);
		c.depthMask = false, c.blendDst = i == 2;
		*s3d_cmd_at(i) = c;
	}
	int wrong = 0;
	for (int picture = 1; picture <= 6; picture++) {
		s3dCmdCount = 4;
		drawnBefore = restarts = 0;
		drawCount = 0;
		s3d_times_begin();
		replay(-1);
		const int inside = restarts;
		const int measured = s3dTimes.count;
		s3d_times_end();
		if (inside != (picture % 3 == 0 ? 9 + 3 : 0) || (picture % 3 == 0 && measured != 3) || drawCount != 4) {
			printf("picture %d: %d draws, %d lists, %d measured\n", picture, drawCount, inside, measured);
			wrong++;
		}
	}
	/* the times themselves: the last picture's, read before they were shown */
	S3DTimes *t = calloc(1, sizeof *t);
	(void)S3DTimes_begin(t, 1);
	t->empty = 0.1f;
	for (int i = 0; i < 30; i++) {
		S3DTimes_drawn(t, (S3DTime){.command = (int16_t)i, .target = (int8_t)(i == 7 ? 2 : -1), .kind = i == 3 ? S3DTIMES_MIXED : S3DTIMES_OPAQUE, .triangles = 10});
		S3DTimes_drawn(t, (S3DTime){.command = 99}); /* (the other face of the same) */
		S3DTimes_took(t, 0.1f + (float)((i * 7) % 30));
	}
	char line[256];
	int lines = 0;
	float before = 1e9f;
	while (S3DTimes_line(t, lines, line, sizeof line)) {
		float ms = 0;
		if (lines == 0 && (strstr(line, "opaque 28") == NULL || strstr(line, "mixed 1, 21.00 ms") == NULL || strstr(line, "into textures 1, 19.00 ms") == NULL)) {
			printf("%s\n", line);
			wrong++;
		}
		if (lines > 0 && (sscanf(line, "%f ms", &ms) != 1 || ms >= before || strstr(line, "command 99") != NULL)) {
			printf("line %d: %s\n", lines, line);
			wrong++;
		}
		before = lines > 0 ? ms : before;
		lines++;
	}
	if (lines != 1 + S3DTIMES_SHOWN) {
		printf("%d lines\n", lines);
		wrong++;
	}
	return wrong != 0;
}
