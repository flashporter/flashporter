/* platform/3ds/pica.h Pica_programIf, Els, Eif: the comparison has to be the vertex unit's CMP (opcode 2E and 2F), and one of the
   two parts runs. */
#include "stage3d3ds.h"

int main(void)
{
	static const char *const names[6] = {"eq", "ne", "lt", "le", "gt", "ge"};
	int wrong = 0;
	for (int op = 0; op < 6; op++) {
		for (int second = 1; second < 4; second++) { /* 2 against 1, 2 and 3 */
			PicaProgram p;
			PicaOp then, other;
			Pica_programInit(&p);
			memset(&then, 0, sizeof then);
			then.dst = PICA_DST_TEMP(0), then.dstMask = 0xF, then.src1 = PICA_SRC_CONSTANT(2), then.src1Swz = 0x1B;
			other = then, other.src1 = PICA_SRC_CONSTANT(3);
			if (!Pica_programIf(&p, op, PICA_SRC_CONSTANT(0), PICA_SRC_TEMP(1), 0x1B, 0x1B) || !Pica_programAdd(&p, &then) || !Pica_programEls(&p) ||
				!Pica_programAdd(&p, &other) || !Pica_programEif(&p) || !Pica_programEnd(&p)) {
				printf("not built\n");
				return 1;
			}
			u32 desc[2 * PICA_MAX_DESC] = {0};
			for (int i = 0; i < p.descCount; i++) {
				desc[2 * i] = p.desc[i];
			}
			PicaUnit u = {.c = {{2, 2, 2, 2}, {0}, {10}, {20}}, .r = {{0}, {(float)second, (float)second}}};
			pica_block(&u, p.code, (u32)p.codeCount, desc, 0, (u32)p.codeCount);
			const bool holds = op == 0 ? 2 == second : op == 1 ? 2 != second : op == 2 ? 2 < second : op == 3 ? 2 <= second : op == 4 ? 2 > second : 2 >= second;
			if (u.fault[0] || u.r[0][0] != (holds ? 10 : 20)) {
				printf("2 %s %d: %s %g\n", names[op], second, u.fault, u.r[0][0]);
				wrong++;
			}
		}
	}
	return wrong != 0 || Pica_selfCheck() != 0;
}
