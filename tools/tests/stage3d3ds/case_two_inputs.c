/* An instruction of the PICA200 reads one input register at most: with two different ones a console computes nonsense
   (picasso's manual and its error for `add r0, v1, v2`); an emulator may not show it. AGAL allows va0 and va1 in one. */
#include "stage3d3ds.h"

static const struct { const char *name; uint32_t opcode; float result[4]; } ops[] = {
	{"add", AGAL_ADD, {1 + 5, 2 - 6, 3 + 7, 4 + 8}},
	{"sub", AGAL_SUB, {1 - 5, 2 + 6, 3 - 7, 4 - 8}},
	{"mul", AGAL_MUL, {5, -12, 21, 32}},
	{"min", AGAL_MIN, {1, -6, 3, 4}},
	{"max", AGAL_MAX, {5, 2, 7, 8}},
	{"dp3", AGAL_DP3, {14, 14, 14, 14}},
	{"dp4", AGAL_DP4, {46, 46, 46, 46}},
	{"sge", AGAL_SGE, {0, 1, 0, 0}},
	{"slt", AGAL_SLT, {1, 0, 1, 1}},
	{"seq", AGAL_SEQ, {0, 0, 0, 0}},
	{"sne", AGAL_SNE, {1, 1, 1, 1}},
};

int main(void)
{
	int wrong = 0;
	for (size_t i = 0; i < sizeof ops / sizeof ops[0]; i++) {
		Agal p;
		agal_begin(&p, false);
		agal(&p, ops[i].opcode, AGAL_REG_TEMP, 3, "xyzw", VA(0), VA(1));
		agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(3), NONE);
		PicaUnit u = {.v = {{1, 2, 3, 4}, {5, -6, 7, 8}}};
		S3DVProg *program = run_vertex(&p, &u, 0, 0);
		if (program == NULL || u.fault[0] || memcmp(u.r[3], ops[i].result, sizeof u.r[3]) != 0) {
			printf("%s vt3, va0, va1: %s, %g %g %g %g\n", ops[i].name, program == NULL ? "not compiled" : u.fault, u.r[3][0], u.r[3][1],
				u.r[3][2], u.r[3][3]);
			wrong++;
		}
	}
	return wrong != 0;
}
