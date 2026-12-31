/* The two effects on a finished picture (stage3d_look.inc). A scene made by hand, its colour and its depth: two walls that meet in a
   corner across the picture, each with an outer edge, and a post in front. The corner gets darker; the walls, the outer edges and
   the wall beside the post do not, near the camera or far from it. A bright square shines on what is beside it, a grey one does not. */
#include "pica_pictures.h"

#define WIDE 512
#define HIGH 256
#define SEEN_W 400
#define SEEN_H 240
static u32 colour[WIDE * HIGH] __attribute__((aligned(128))), depths[WIDE * HIGH] __attribute__((aligned(128)));

static u32 *at(u32 *memory, int x, int y) /* y from the top, as on the screen */
{
	const u32 row = (u32)(HIGH - SEEN_H + y), n = (row / 8 * (WIDE / 8) + (u32)x / 8) * 64;
	return &memory[n + mortonX[x & 7] + 2u * mortonX[row & 7]];
}

/* the corner's distance in near planes. A flat surface is straight in 1 / distance */
static void room(float wall, bool postsCorner) /* postsCorner: the corner is in the post, and the wall behind it is flat */
{
	for (int i = 0; i < WIDE * HIGH; i++) {
		colour[i] = 0, depths[i] = 0xFFFFFF;
	}
	for (int y = 0; y < SEEN_H; y++) {
		for (int x = 0; x < SEEN_W; x++) {
			const int up = abs(y - 150) < 60 ? abs(y - 150) : 60;
			const double near1 = (x >= 180 && x < 220 && y < 180 ? (postsCorner ? 1.7 * (1 + 0.005 * up) : 1.7) : postsCorner ? 1 : 1 + 0.005 * up) / wall, last = 1 / (200.0 * wall);
			*at(depths, x, y) = (u32)((1 - near1) / (1 - last) * 0xFFFFFF);
			*at(colour, x, y) = 0xC8C8C8FF;
		}
	}
}

static int wrong;

static void run_look(float corners, float glow, float wall)
{
	wantedLook = (Stage3DLook){corners, glow, 0.7f};
	static C3D_Tex tex;
	static C3D_RenderTarget target;
	tex.width = WIDE, tex.height = HIGH, tex.fmt = GPU_RGBA8, tex.size = sizeof colour / 2, tex.data = colour;
	target.frameBuf.colorBuf = colour, target.frameBuf.depthBuf = depths, target.frameBuf.width = WIDE, target.frameBuf.height = HIGH;
	target.frameBuf.depthFmt = GPU_RB_DEPTH24_STENCIL8;
	S3DCmd *c = one_draw(NULL); /* an object at that distance, so that the depths there are looked at */
	c->vconstCount = 4, c->vconst[15] = wall, c->vconst[11] = (wall - 1) * 200 * wall / (200 * wall - 1);
	drawCount = 0;
	s3d_look(&target.frameBuf, &tex, SEEN_W, SEEN_H);
	nextAddress = 0x18000000u;
	chip_open();
	for (int i = 0; i < drawCount; i++) {
		const C3D_FrameBuf *fb = draws[i].target;
		paintWide = fb->width, paintHigh = fb->height;
		paint(&draws[i], mapped(fb->colorBuf, (size_t)fb->width * fb->height * 4), mapped(depths, sizeof depths));
	}
	if (chip_wrong()[0] != 0) {
		printf("the GPU: %s\n", chip_wrong());
		wrong++;
	}
}

static int red(int x, int y) { return (int)(*at(colour, x, y) >> 24); }

static void between(const char *name, float wall, int x, int y, int least, int most)
{
	if (red(x, y) < least || red(x, y) > most) {
		printf("%s, the wall at %.0f: %d, wanted %d to %d\n", name, (double)wall, red(x, y), least, most);
		wrong++;
	}
}

int main(void)
{
	static const float walls[] = {12, 40, 100, 250, 600};
	for (size_t i = 0; i < sizeof walls / sizeof walls[0]; i++) {
		room(walls[i], true);
		run_look(0.8f, 0, walls[i] / 1.7f);
		between("a corner in the post", walls[i], 200, 150, 100, 196);
		between("the wall behind it", walls[i], 177, 150, 198, 200);
		between("the wall behind it", walls[i], 222, 150, 198, 200);
		room(walls[i], false);
		run_look(0.8f, 0, walls[i]);
		between("the corner", walls[i], 60, 150, 100, 192);
		between("the post in front of the corner", walls[i], 186, 150, 198, 200); /* (its edge gets a little: the blur) */
		between("the corner beside it", walls[i], 172, 150, 100, 194);
		int spots = 0;
		for (int y = 0; y < SEEN_H; y++) {
			for (int x = 0; x < SEEN_W; x++) {
				spots += abs(y - 150) > 14 && red(x, y) < 196; /* (the outer edges and the post's too) */
			}
		}
		if (spots != 0) {
			printf("the wall at %.0f: %d dark pixels away from the corner\n", (double)walls[i], spots);
			wrong++;
		}
	}
	for (int i = 0; i < WIDE * HIGH; i++) {
		colour[i] = 0x202020FF;
	}
	for (int y = 60; y < 100; y++) {
		for (int x = 60; x < 100; x++) {
			*at(colour, x, y) = 0xFFFFFFFF, *at(colour, x + 200, y) = 0x909090FF;
		}
	}
	run_look(0, 0.6f, 100);
	between("beside the bright square", 0, 108, 80, 45, 200);
	between("beside the grey square", 0, 308, 80, 30, 34);
	between("far from both", 0, 200, 200, 30, 34);
	wantedLook = (Stage3DLook){0, 0, 0};
	drawCount = 0;
	s3d_look(NULL, NULL, 0, 0);
	if (drawCount != 0) {
		printf("draws that nobody asked for\n");
		wrong++;
	}
	return wrong != 0;
}
