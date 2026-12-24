/* vc[va1.x + n]: every operation reads the register the index gives, or the program is left to the CPU reference. The
   matrix operations read the registers from the index register's own number instead (m44 vt0, va0, vc[va1.x+8] began at
   vc1, for va1), and div, frc, abs, sat... the register n without the index. */
#include "stage3d3ds.h"

int main(void)
{
	static const struct { const char *name; uint32_t opcode; int second; float result[4]; } ops[] = {
		/* second: the constant is the second source, with va0 = (1, 2, 3, 4) as the first */
		{"m44", AGAL_M44, 1, {20 * 1 + 2, 21 * 2 + 3, 22 * 3 + 4, 23 * 4 + 1}},
		{"m34", AGAL_M34, 1, {20 * 1 + 2, 21 * 2 + 3, 22 * 3 + 4, 0}},
		{"m33", AGAL_M33, 1, {20 * 1 + 2, 21 * 2 + 3, 22 * 3 + 0, 0}},
		{"mov", AGAL_MOV, 0, {20, 1, 0, 0}},
		{"add", AGAL_ADD, 1, {21, 3, 3, 4}},
		{"sub", AGAL_SUB, 1, {-19, 1, 3, 4}},
		{"div", AGAL_DIV, 0, {20, 0.5f, 0, 0}},
		{"abs", AGAL_ABS, 0, {20, 1, 0, 0}},
		{"frc", AGAL_FRC, 0, {0, 0, 0, 0}},
		{"sat", AGAL_SAT, 0, {1, 1, 0, 0}},
		{"seq", AGAL_SEQ, 1, {0, 0, 0, 0}},
		{"crs", AGAL_CRS, 1, {2 * 0 - 3 * 1, 3 * 20 - 1 * 0, 1 * 1 - 2 * 20, 0}},
	};
	int wrong = 0;
	for (size_t i = 0; i < sizeof ops / sizeof ops[0]; i++) {
		bool matrix = ops[i].opcode == AGAL_M44 || ops[i].opcode == AGAL_M34 || ops[i].opcode == AGAL_M33;
		const char *mask = ops[i].opcode == AGAL_M44 || !matrix ? ops[i].opcode == AGAL_CRS ? "xyz" : "xyzw" : "xyz";
		AgalSource constant = VC_AT(1, 'x', 8), one = VA(0);
		Agal p;
		agal_begin(&p, false);
		if (ops[i].opcode == AGAL_SEQ || ops[i].opcode == AGAL_DIV) { /* (this unit has infinities where the constant has zeros) */
			mask = "xy";
		}
		agal(&p, ops[i].opcode, AGAL_REG_TEMP, 3, mask, ops[i].second ? one : constant, ops[i].second ? constant : one);
		agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(3), NONE);
		/* va1.x = 12: the matrix is in vc20..vc23; row r is 20 + r at r and 1 after it */
		PicaUnit u = {.v = {{1, 2, 3, 4}, {12, 0, 0, 1}}};
		for (int c = 0; c < 90; c++) {
			u.c[c][0] = u.c[c][1] = u.c[c][2] = u.c[c][3] = (float)(100 + c);
		}
		for (int r = 0; r < 4; r++) {
			for (int k = 0; k < 4; k++) {
				u.c[20 + r][k] = k == r ? (float)(20 + r) : k == ((r + 1) & 3) ? 1.0f : 0.0f;
			}
		}
		if (run_vertex(&p, &u, 0, 0) == NULL) {
			if (matrix || ops[i].opcode <= AGAL_SUB) {
				printf("%s: not compiled\n", ops[i].name);
				wrong++;
			}
			continue; /* the CPU draws it */
		}
		int parts = (int)strlen(mask);
		if (u.fault[0] || memcmp(u.r[3], ops[i].result, sizeof(float) * (size_t)parts) != 0) {
			printf("%s: %s %g %g %g %g\n", ops[i].name, u.fault, u.r[3][0], u.r[3][1], u.r[3][2], u.r[3][3]);
			wrong++;
		}
	}
	/* an index past the last constant stays in the table, the whole matrix with it */
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC_AT(1, 'x', 8));
	PicaUnit u = {.v = {{1, 1, 1, 1}, {500, 0, 0, 1}}};
	if (run_vertex(&p, &u, 0, 0) != NULL && u.a0[0] + 8 + 3 > 94) {
		printf("index 500: the matrix begins at c%d\n", u.a0[0] + 8);
		wrong++;
	}
	return wrong != 0;
}
