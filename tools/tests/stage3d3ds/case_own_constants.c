/* The renderer keeps constants of its own in c93 (sin, cos) and c94 (0, 1, 0.5, -1: sat, seq, sne...). A program that uses
   those registers itself is left to the CPU reference; it was compiled, and one of the two read the other's numbers. */
#include "stage3d3ds.h"

int main(void)
{
	static const struct { const char *name; uint32_t opcode; int constant; float result; } ops[] = {
		{"sat", AGAL_SAT, 10, 1}, {"sat", AGAL_SAT, 93, 1}, {"sat", AGAL_SAT, 94, 1},
		{"sne", AGAL_SNE, 10, 1}, {"sne", AGAL_SNE, 94, 1},
		{"cos", AGAL_COS, 10, 1}, {"cos", AGAL_COS, 93, 1}, {"cos", AGAL_COS, 94, 1},
	};
	int wrong = 0;
	for (size_t i = 0; i < sizeof ops / sizeof ops[0]; i++) {
		Agal p;
		agal_begin(&p, false);
		agal(&p, AGAL_MOV, AGAL_REG_TEMP, 0, "xyzw", VC(ops[i].constant), NONE);
		if (ops[i].opcode == AGAL_COS) {
			agal(&p, AGAL_SUB, AGAL_REG_TEMP, 1, "xyzw", VA(0), VA(0)); /* cos 0 */
		} else {
			agal(&p, AGAL_MOV, AGAL_REG_TEMP, 1, "xyzw", VA(0), NONE);
		}
		agal(&p, ops[i].opcode, AGAL_REG_TEMP, 3, "xyzw", VT(1), ops[i].opcode == AGAL_SNE ? VT(0) : NONE);
		agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(3), NONE);
		agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VT(0), NONE); /* (what nothing reads is not compiled) */
		PicaUnit u = {.v = {{5, 6, 7, 8}}};
		for (int c = 0; c < 95; c++) {
			u.c[c][0] = u.c[c][1] = u.c[c][2] = u.c[c][3] = 0.25f;
		}
		if (run_vertex(&p, &u, 0, 0) == NULL) {
			if (ops[i].constant < 93) {
				printf("%s with vc%d: not compiled\n", ops[i].name, ops[i].constant);
				wrong++;
			}
			continue;
		}
		if (u.fault[0] || u.r[0][0] != 0.25f || fabsf(u.r[3][0] - ops[i].result) > 0.002f) {
			printf("%s with vc%d: %s %g, the constant %g\n", ops[i].name, ops[i].constant, u.fault, u.r[3][0], u.r[0][0]);
			wrong++;
		}
	}
	return wrong != 0;
}
