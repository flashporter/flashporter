/* Short fragment programs as games write them: what the combiners make of a pixel against what the program says. */
#include "stage3d3ds.h"

static int wrong;
static const float fc[28][4] = {{0.5f, 0.25f, 0.75f, 0.9f}, {0.1f, 0.2f, 0.3f, 0.4f}, {1.5f, 2, 0.5f, 1}, {0.05f, 0.15f, 0.0f, 0.2f}};
static const uint32_t colour[2] = {0xC0408020u, 0x80FF4000u};
static void show(const char *name, const Agal *p, const float want[4])
{
	float got[4];
	if (!whole_draw(p, fc, colour) || drawCount == 0) {
		printf("%s: not drawn (%s)\n", name, lastNote);
		wrong++;
		return;
	}
	tev_pixel(&draws[0], colour, got);
	bool right = true;
	for (int k = 0; k < 4; k++) {
		right = right && fabsf(got[k] - fminf(1, fmaxf(0, want[k]))) < 0.012f;
	}
	if (!right) {
		printf("%s: %.2f %.2f %.2f %.2f, wanted %.2f %.2f %.2f %.2f\n", name, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
		wrong++;
	}
}

#define P(name, want0, want1, want2, want3, ...) do { Agal prog_; agal_begin(&prog_, true); Agal *p = &prog_; __VA_ARGS__; show(name, p, (const float[]){want0, want1, want2, want3}); } while (0)
#define OC AGAL_REG_OUTPUT, 0, "xyzw"
#define T(n) AGAL_REG_TEMP, n, "xyzw"
#define FC(n) SRC(AGAL_REG_CONSTANT, n, "xyzw")
#define FS(n, s) SRC(AGAL_REG_CONSTANT, n, s)

int main(void)
{
	float a[4] = {0x40 / 255.0f, 0x80 / 255.0f, 0x20 / 255.0f, 0xC0 / 255.0f}, b[4] = {1, 0x40 / 255.0f, 0, 0x80 / 255.0f};
	P("tex, mov oc", a[0], a[1], a[2], a[3], agal_tex(p, 0, 0, 0); agal(p, AGAL_MOV, OC, VT(0), NONE));
	P("tex, mul oc fc0", a[0]*.5f, a[1]*.25f, a[2]*.75f, a[3]*.9f, agal_tex(p, 0, 0, 0); agal(p, AGAL_MUL, OC, VT(0), FC(0)));
	P("tex, mul oc fc2 (2)", a[0]*1.5f, a[1]*2, a[2]*.5f, a[3], agal_tex(p, 0, 0, 0); agal(p, AGAL_MUL, OC, VT(0), FC(2)));
	P("tex, mul oc fc0.w", a[0]*.9f, a[1]*.9f, a[2]*.9f, a[3]*.9f, agal_tex(p, 0, 0, 0); agal(p, AGAL_MUL, OC, VT(0), FS(0, "wwww")));
	P("tex, mul.xyz fc0, mov", a[0]*.5f, a[1]*.25f, a[2]*.75f, a[3], agal_tex(p, 0, 0, 0); agal(p, AGAL_MUL, AGAL_REG_TEMP, 0, "xyz", VT(0), FC(0)); agal(p, AGAL_MOV, OC, VT(0), NONE));
	P("tex, mul.w fc0.w, mov", a[0], a[1], a[2], a[3]*.9f, agal_tex(p, 0, 0, 0); agal(p, AGAL_MUL, AGAL_REG_TEMP, 0, "w", VT(0), FC(0)); agal(p, AGAL_MOV, OC, VT(0), NONE));
	P("tex, add oc fc1", a[0]+.1f, a[1]+.2f, a[2]+.3f, a[3]+.4f, agal_tex(p, 0, 0, 0); agal(p, AGAL_ADD, OC, VT(0), FC(1)));
	P("tex, sub oc fc1", a[0]-.1f, a[1]-.2f, a[2]-.3f, a[3]-.4f, agal_tex(p, 0, 0, 0); agal(p, AGAL_SUB, OC, VT(0), FC(1)));
	P("mov oc fc0", .5f, .25f, .75f, .9f, agal(p, AGAL_MOV, OC, FC(0), NONE));
	P("mov ft0 fc0, mov oc", .5f, .25f, .75f, .9f, agal(p, AGAL_MOV, T(0), FC(0), NONE); agal(p, AGAL_MOV, OC, VT(0), NONE));
	P("tex tex mul oc", a[0]*b[0], a[1]*b[1], a[2]*b[2], a[3]*b[3], agal_tex(p, 0, 0, 0); agal_tex(p, 1, 0, 1); agal(p, AGAL_MUL, OC, VT(0), VT(1)));
	P("tex tex add oc", a[0]+b[0], a[1]+b[1], a[2]+b[2], a[3]+b[3], agal_tex(p, 0, 0, 0); agal_tex(p, 1, 0, 1); agal(p, AGAL_ADD, OC, VT(0), VT(1)));
	P("tex tex mul, mov", a[0]*b[0], a[1]*b[1], a[2]*b[2], a[3]*b[3], agal_tex(p, 0, 0, 0); agal_tex(p, 1, 0, 1); agal(p, AGAL_MUL, T(0), VT(0), VT(1)); agal(p, AGAL_MOV, OC, VT(0), NONE));
	P("tex tex sub oc", a[0]-b[0], a[1]-b[1], a[2]-b[2], a[3]-b[3], agal_tex(p, 0, 0, 0); agal_tex(p, 1, 0, 1); agal(p, AGAL_SUB, OC, VT(0), VT(1)));
	P("tex tex mul(.w) oc", a[0]*b[3], a[1]*b[3], a[2]*b[3], a[3]*b[3], agal_tex(p, 0, 0, 0); agal_tex(p, 1, 0, 1); agal(p, AGAL_MUL, OC, VT(0), SRC(AGAL_REG_TEMP, 1, "wwww")));
	P("tex tex mul, mul fc0", a[0]*b[0]*.5f, a[1]*b[1]*.25f, a[2]*b[2]*.75f, a[3]*b[3]*.9f, agal_tex(p, 0, 0, 0); agal_tex(p, 1, 0, 1); agal(p, AGAL_MUL, T(0), VT(0), VT(1)); agal(p, AGAL_MUL, OC, VT(0), FC(0)));
	P("tex, mul ft0, mul oc", a[0]*.05f, a[1]*.05f, a[2]*.225f, a[3]*.36f, agal_tex(p, 0, 0, 0); agal(p, AGAL_MUL, T(0), VT(0), FC(0)); agal(p, AGAL_MUL, OC, VT(0), FC(1)));
	P("tex, mul ft0 fc0, add oc fc1", a[0]*.5f+.1f, a[1]*.25f+.2f, a[2]*.75f+.3f, a[3]*.9f+.4f, agal_tex(p, 0, 0, 0); agal(p, AGAL_MUL, T(0), VT(0), FC(0)); agal(p, AGAL_ADD, OC, VT(0), FC(1)));
	P("tex, sub ft1 fc0 ft0, mov", .5f-a[0], .25f-a[1], .75f-a[2], .9f-a[3], agal_tex(p, 0, 0, 0); agal(p, AGAL_SUB, T(1), FC(0), VT(0)); agal(p, AGAL_MOV, OC, VT(1), NONE));
	P("tex, mul.xyz ft0.w, mov", a[0]*a[3], a[1]*a[3], a[2]*a[3], a[3], agal_tex(p, 0, 0, 0); agal(p, AGAL_MUL, AGAL_REG_TEMP, 0, "xyz", VT(0), SRC(AGAL_REG_TEMP, 0, "wwww")); agal(p, AGAL_MOV, OC, VT(0), NONE));
	P("tex, mov oc.wwww", a[3], a[3], a[3], a[3], agal_tex(p, 0, 0, 0); agal(p, AGAL_MOV, OC, SRC(AGAL_REG_TEMP, 0, "wwww"), NONE));
	P("tex, mov ft0.w fc1.x, mov", a[0], a[1], a[2], .1f, agal_tex(p, 0, 0, 0); agal(p, AGAL_MOV, AGAL_REG_TEMP, 0, "w", FS(1, "xxxx"), NONE); agal(p, AGAL_MOV, OC, VT(0), NONE));
	return wrong != 0;
}
