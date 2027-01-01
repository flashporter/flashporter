/* the edges of a stage of 550x400 with "smooth" (platform/common/smoothscene.h): a fan of faces and a turned picture, as the upper
   screen shows them, against the share of each pixel that they cover (16 x 16 points) */
#include "tools/tests/gpu_pictures/gpu_pictures.h"

enum { STAGE_W = 550, STAGE_H = 400, SHOWN_W = 330, LEFT = 35, FACES = 9 };
static BitmapData *paper;

static void corners(int i, Number v[6])
{
	const Number a = i * 0.61 + 0.13, b = a + 0.31;
	v[0] = 275, v[1] = 200, v[2] = 275 + 190 * cos(a), v[3] = 200 + 190 * sin(a), v[4] = 275 + 190 * cos(b), v[5] = 200 + 190 * sin(b);
}

static void fan(void)
{
	static const Number plain[8] = {1, 1, 1, 1, 0, 0, 0, 0}, m[6] = {STAGE_W / 32.0, 0, 0, STAGE_H / 32.0, 0, 0};
	BitmapData_fillRect(stage, Rectangle_new(0, 0, STAGE_W, STAGE_H), 0xFF000000u);
	for (int i = 0; i < FACES; i++) {
		Number v[6];
		corners(i, v);
		if (!Gpu_triangle(stage, paper, v, m, plain, true, NULL, true)) {
			printf("a face was not taken\n");
			faults++;
		}
	}
}

static int covered(int x, int y) /* 0..255 */
{
	static short kept[HEIGHT][WIDTH]; /* (+ 1) */
	if (kept[y][x] != 0) {
		return kept[y][x] - 1;
	}
	int in = 0;
	for (int s = 0; s < 256; s++) {
		const Number px = (x - LEFT + (s % 16 + 0.5) / 16) / 0.6, py = (y + (s / 16 + 0.5) / 16) / 0.6;
		for (int i = 0; i < FACES; i++) {
			Number v[6];
			corners(i, v);
			bool inside = true;
			for (int k = 0; k < 6; k += 2) {
				const int n = (k + 2) % 6;
				inside = inside && (v[n] - v[k]) * (py - v[k + 1]) - (v[n + 1] - v[k + 1]) * (px - v[k]) >= 0;
			}
			if (inside) {
				in++;
				break;
			}
		}
	}
	kept[y][x] = (short)(in * 255 / 256 + 1);
	return kept[y][x] - 1;
}

/* the mean distance from that share, over the pixels that an edge goes through */
static double away(const char *name)
{
	frame(fan);
	long sum = 0, edges = 0;
	for (int y = 0; y < HEIGHT; y++) {
		for (int x = LEFT; x < LEFT + SHOWN_W; x++) {
			const int want = covered(x, y), got = (int)(shown(x, y) & 255);
			if (want > 0 && want < 255) {
				sum += abs(want - got), edges++;
			} else if (abs(want - got) > 2) {
				printf("%s: %d at %d,%d and no edge there (%d)\n", name, got, x, y, want);
				faults++;
				return 0;
			}
		}
	}
	if (getenv("PICTURES") != NULL) {
		char path[300];
		snprintf(path, sizeof path, "%s/%s.ppm", getenv("PICTURES"), name);
		dump(path);
	}
	if (getenv("SHOW") != NULL) {
		printf("%s: %.1f of 255 over %ld pixels; video memory free %u KB\n", name, edges ? (double)sum / edges : 0.0, edges, (unsigned)vramSpaceFree() / 1024);
	}
	return edges ? (double)sum / edges : 0;
}

int main(void)
{
	open_gpu();
	stage = BitmapData_new(STAGE_W, STAGE_H, false, 0xFF000000u);
	paper = BitmapData_new(32, 32, false, 0xFFFFFFFFu);
	BitmapData_setPixel32(paper, 0, 0, 0xFFFEFEFEu);
	Port_sceneW = SHOWN_W, Port_sceneH = HEIGHT, Port_sceneScale = 0.6f;
	Port_views[0] = (PortView){NULL, 0, 0, 0.6f, SHOWN_W, HEIGHT, {1, 1, 1, 1}};
	const double plain = away("steps");
	Gpu3ds_smooth = true;
	const double smooth = away("smooth");
	Port_stereo = true; /* two eyes: the plain scene */
	const double eyes = away("two_eyes");
	Port_stereo = false;
	const double again = away("smooth_again");
	const unsigned room = (unsigned)vramSpaceFree();
	/* a canvas of the game finds no room beside it: the scene is the plain one from then on, and the canvas has its place */
	void *taken = vramMemAlignAt(2100 * 1024, 0x80, VRAM_ALLOC_A);
	taken = taken != NULL ? taken : vramMemAlignAt(2100 * 1024, 0x80, VRAM_ALLOC_B);
	bool asked = false;
	for (int i = 0; i < 4 && !asked; i++) {
		asked = Gpu_surfaceRoom(640, 480, false);
		(void)away("short");
	}
	const double after = away("gave_up");
	if (!(smooth < plain * 0.6) || eyes != plain || again != smooth || taken == NULL || !asked || after != plain || chip_wrong()[0] != 0) {
		printf("edges: %.1f plain, %.1f smooth, %.1f with two eyes, %.1f again, %.1f after (%u KB were free, canvas %d) %s\n", plain, smooth, eyes, again, after, room / 1024, asked, chip_wrong());
		faults++;
	}
	return faults;
}
