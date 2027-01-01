/* The runtime.log's line on Stage3D: what was drawn, with how long a program, and what was made for it; then it begins at 0. */
#include "stage3d3ds.h"

int main(void)
{
	static const float fc[28][4];
	static const uint32_t colour[2] = {0xFF112233u, 0xFF445566u};
	int wrong = 0;
	char line[400];
	Gpu3ds_stage3dReport(line, sizeof line, 2);
	if (line[0] != '\0') {
		printf("nothing drawn: %s\n", line);
		wrong++;
	}
	Agal p;
	agal_begin(&p, true), agal_tex(&p, 0, 0, 0), agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), NONE);
	whole_draw(&p, fc, colour); /* one triangle, one picture of one colour, three vertices of five floats, three indices */
	s3d_cmd_at(0)->blendDst = 1;
	replay(-1);
	Stage3D_cpuDraws = 2;
	const float program = (float)draws[0].program->codeSize;
	S3DCounts kept = s3dCounts;
	if (kept.draws != 2 || kept.mixed != 1 || kept.lit != 0 || kept.triangles != 2 || kept.work != (uint64_t)(2 * program) || kept.textures != 1 ||
		kept.textureBytes != 256 || kept.buffers != 2 || kept.bufferBytes != 3 * 5 * 4 + 3 * 2) {
		printf("draws %u, mixed %u, lit %u, triangles %u, work %u of %.0f, textures %u (%u), buffers %u (%u)\n", kept.draws, kept.mixed, kept.lit, kept.triangles,
			(unsigned)kept.work, 2 * program, kept.textures, kept.textureBytes, kept.buffers, kept.bufferBytes);
		wrong++;
	}
	/* the snow of audit/plans/STAGE3D.md: 132,000 triangles three times, measured 91.1 ms (its program is not in the notes: 40 instructions here) */
	const S3DCounts snow = {.draws = 3, .triangles = 396000, .work = 396000 * 40};
	if (S3DCounts_ms(&snow) < 70 || S3DCounts_ms(&snow) > 110) {
		printf("the snow: %.1f ms\n", S3DCounts_ms(&snow));
		wrong++;
	}
	Gpu3ds_stage3dReport(line, sizeof line, 2);
	if (strncmp(line, "draws 1.0 (mixed 0.5, lit for each pixel 0.0, left to the CPU 1.0), triangles 1 with ", 82) != 0) {
		printf("%s\n", line);
		wrong++;
	}
	Gpu3ds_stage3dReport(line, sizeof line, 2);
	if (line[0] != '\0') {
		printf("it does not begin again: %s\n", line);
		wrong++;
	}
	return wrong != 0;
}
