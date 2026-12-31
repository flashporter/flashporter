/* how much of the command list a draw costs: many pictures of one kind, and pictures whose blend mode changes all the time */
#include "tools/tests/gpu_pictures/gpu_pictures.h"

static BitmapData *tile;
static bool modes;
#define PICTURES 600

static void scene(void)
{
	static const char *const mode[] = {NULL, "add", "screen", NULL, "multiply"};
	BitmapData_fillRect(stage, Rectangle_new(0, 0, WIDTH, HEIGHT), 0xFF405060u);
	for (int i = 0; i < PICTURES; i++) {
		const Matrix m = {1, 0, 0, 1, i % 30 * 13, i / 30 * 11};
		const ColorTransform c = ColorTransform_new(1, 1, (i % 9) / 8.0, 0.8, 0, 0, 0, 0);
		BitmapData_draw(stage, tile, &m, &c, modes ? mode[i % 5] : NULL, NULL, false);
	}
}

/* the words of the command list from Gpu3ds_render on */
static u32 words(void)
{
	Gpu_beginFrame(stage);
	Gpu_recording = true;
	scene();
	Gpu_recording = false;
	Gpu_sceneForget();
	Gpu3ds_prepare();
	C3D_FrameBegin(0);
	Gpu3ds_render(&Gpu_list, true, NULL);
	C2D_Flush();
	u32 n = 0;
	GPUCMD_GetBuffer(NULL, NULL, &n);
	C3D_FrameEnd(0);
	Console_finish();
	return n;
}

int main(void)
{
	open_gpu();
	tile = BitmapData_new(9, 9, true, 0);
	for (int i = 0; i < 81; i++) {
		BitmapData_setPixel32(tile, i % 9, i / 9, (uint32_t)(i * 3) << 24 | (uint32_t)(i * 9001));
	}
	compare("one kind", scene, 2, 0);
	const u32 one = words();
	modes = true;
	compare("many modes", scene, 2, 0);
	const u32 many = words();
	if (getenv("SHOW") != NULL) {
		printf("%d pictures: %u words, with %d changes of the mode %u\n", PICTURES, (unsigned)one, PICTURES / 5 * 4, (unsigned)many);
	}
	if (one > 1000 || many - one > PICTURES / 5 * 4 * 42) { /* (a change that wrote citro3d's whole effect: 80) */
		printf("%u words for %d pictures of one kind, %u with many modes\n", (unsigned)one, PICTURES, (unsigned)many);
		faults++;
	}
	return faults;
}
