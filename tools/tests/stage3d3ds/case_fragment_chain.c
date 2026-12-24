/* Fragment programs that are a chain of simple instructions become combiner stages. What a pixel gets has to be what the
   program says, components and masks included. */
#include "stage3d3ds.h"

static const float fc[28][4] = {{0.5f, 0.25f, 0.75f, 0.9f}, {0.1f, 0.2f, 0.3f, 0.4f}, {1, 0, 0.6f, 0.8f}, {0.05f, 0.15f, 0.0f, 0.2f}, {1.5f, 2, 0.5f, 1}, {-0.1f, -0.2f, 0, 0}, {3, 3.5f, 4, 0.5f}};

typedef struct { uint32_t op; const char *mask; int from; const char *swizzle; bool swapped; } Step; /* ft0 = ft0 op from; from: 0..3 fc, -2 ft1 */

static bool chain(const char *name, const Step *steps, int n, bool two)
{
	static const uint32_t colour[2] = {0xC0408020u, 0x80FF4000u};
	Agal p;
	agal_begin(&p, true);
	float want[4], second[4];
	for (int k = 0; k < 4; k++) {
		want[k] = (float)(colour[0] >> (k == 3 ? 24 : 16 - 8 * k) & 255) / 255.0f;
		second[k] = (float)(colour[1] >> (k == 3 ? 24 : 16 - 8 * k) & 255) / 255.0f;
	}
	agal_tex(&p, 0, 0, 0);
	if (two) {
		agal_tex(&p, 1, 0, 1);
	}
	for (int i = 0; i < n; i++) {
		const Step *s = &steps[i];
		const float *from = s->from < 0 ? second : fc[s->from];
		AgalSource leaf = SRC(s->from < 0 ? AGAL_REG_TEMP : AGAL_REG_CONSTANT, s->from < 0 ? 1 : s->from, s->swizzle);
		agal(&p, s->op, AGAL_REG_TEMP, 0, s->mask, s->swapped ? leaf : VT(0), s->swapped ? VT(0) : leaf);
		for (const char *c = s->mask; *c; c++) {
			const int k = agal_component(*c);
			const float b = from[agal_component(s->swizzle[k])];
			const float v = s->op == AGAL_MUL ? want[k] * b : s->op == AGAL_ADD ? want[k] + b : s->swapped ? b - want[k] : want[k] - b;
			want[k] = v < 0 ? 0 : v > 1 ? 1 : v;
		}
	}
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), NONE);
	float got[4];
	if (!whole_draw(&p, fc, colour)) {
		printf("%s: left to the CPU (%s)\n", name, lastNote);
		return false;
	}
	tev_pixel(&draws[0], colour, got);
	for (int k = 0; k < 4; k++) {
		if (!(fabsf(got[k] - want[k]) < 0.012f)) {
			printf("%s: %.2f %.2f %.2f %.2f, wanted %.2f %.2f %.2f %.2f\n", name, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
			return false;
		}
	}
	return true;
}

#define CHAIN(name, two, ...) wrong += !chain(name, (const Step[]){__VA_ARGS__}, (int)(sizeof((const Step[]){__VA_ARGS__}) / sizeof(Step)), two)
int main(void)
{
	int wrong = 0;
	CHAIN("mul fc0, add fc1", false, {AGAL_MUL, "xyzw", 0, "xyzw"}, {AGAL_ADD, "xyzw", 1, "xyzw"});
	CHAIN("mul fc0.x, add fc1.w", false, {AGAL_MUL, "xyzw", 0, "xxxx"}, {AGAL_ADD, "xyzw", 1, "wwww"});
	CHAIN("mul fc0.zyxw, sub fc3", false, {AGAL_MUL, "xyzw", 0, "zyxw"}, {AGAL_SUB, "xyzw", 3, "xyzw"});
	CHAIN("mul.xyz fc0, add.xyz fc1", false, {AGAL_MUL, "xyz", 0, "xyzw"}, {AGAL_ADD, "xyz", 1, "xyzw"});
	CHAIN("mul.xyz fc0.y, add fc3", false, {AGAL_MUL, "xyz", 0, "yyyy"}, {AGAL_ADD, "xyzw", 3, "xyzw"});
	CHAIN("fc2 - t, mul.xyz fc0", false, {AGAL_SUB, "xyzw", 2, "xyzw", true}, {AGAL_MUL, "xyz", 0, "xyzw"});
	CHAIN("add ft1, mul fc0", true, {AGAL_ADD, "xyzw", -2, "xyzw"}, {AGAL_MUL, "xyzw", 0, "xyzw"});
	CHAIN("mul ft1.w, add.xyz fc1", true, {AGAL_MUL, "xyzw", -2, "wwww"}, {AGAL_ADD, "xyz", 1, "xyzw"});
	CHAIN("mul ft1.x, add fc3", true, {AGAL_MUL, "xyzw", -2, "xxxx"}, {AGAL_ADD, "xyzw", 3, "xyzw"});
	CHAIN("mul.xyz ft1.y, add fc3", true, {AGAL_MUL, "xyz", -2, "yyyy"}, {AGAL_ADD, "xyzw", 3, "xyzw"});
	CHAIN("mul fc4 (up to 2), add fc1", false, {AGAL_MUL, "xyzw", 4, "xyzw"}, {AGAL_ADD, "xyzw", 1, "xyzw"});
	CHAIN("mul.xyz fc6 (up to 4), add fc3", false, {AGAL_MUL, "xyz", 6, "xyzw"}, {AGAL_ADD, "xyzw", 3, "xyzw"});
	CHAIN("add fc5 (negative), mul fc0", false, {AGAL_ADD, "xyzw", 5, "xyzw"}, {AGAL_MUL, "xyzw", 0, "xyzw"});
	CHAIN("sub fc5 (negative), mul fc0", false, {AGAL_SUB, "xyzw", 5, "xyzw"}, {AGAL_MUL, "xyzw", 0, "xyzw"});
	return wrong != 0;
}
