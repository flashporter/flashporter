/* the kinds of a draw: copies, tints, blend modes, turned and scaled pictures, colour offsets, the colour matrix, the filters */
#include "tools/tests/gpu_pictures/gpu_pictures.h"

static BitmapData *tiles, *soft, *large, *smoothOne;
static const char *mode;
static ColorTransform colour;
static Matrix place;
static bool smooth;

static void ground(void)
{
	for (int i = 0; i < 16; i++) {
		BitmapData_fillRect(stage, Rectangle_new(i * 25, 0, 25, HEIGHT), 0xFF000000u | (uint32_t)(i * 17) << 16 | (uint32_t)(255 - i * 17) << 8 | (uint32_t)(i * 40 & 255));
	}
}

static void copies(void)
{
	ground();
	for (int i = 0; i < 5; i++) {
		BitmapData_copyPixels(stage, tiles, Rectangle_new(i * 8, 0, 8, 16), Point_new(10 + i * 30, 20), true);
		BitmapData_copyPixels(stage, soft, Rectangle_new(i * 8, 0, 8, 32), Point_new(10 + i * 30, 60), true);
	}
	BitmapData_copyPixels(stage, large, Rectangle_new(3, 5, 260, 120), Point_new(100, 110), true);
}

/* one picture many times, each with a colour of its own: written straight behind each other into citro2d's corners (quad_again) */
static void coloured(void)
{
	ground();
	for (int i = 0; i < 24; i++) {
		const Matrix m = {1, 0, 0, 1, 10 + i % 8 * 45, 20 + i / 8 * 40};
		const ColorTransform c = ColorTransform_new((i % 5) / 4.0, (i % 3) / 2.0, (i % 7) / 6.0, 1 - i / 40.0, 0, 0, 0, 0);
		BitmapData_draw(stage, tiles, &m, &c, NULL, NULL, false);
	}
}

static void drawn(void)
{
	ground();
	for (int i = 0; i < 3; i++) {
		Matrix m = place;
		m.tx += i * 110, m.ty += i * 20;
		BitmapData_draw(stage, smooth ? smoothOne : i == 0 ? tiles : i == 1 ? soft : large, &m, &colour, mode, NULL, smooth);
	}
}

static void grey(void)
{
	static const Number matrix[20] = {0.3, 0.59, 0.11, 0, 0, 0.3, 0.59, 0.11, 0, 10, 0.2, 0.3, 0.5, 0, -20, 0, 0, 0, 1, 0};
	copies();
	Gpu_colorMatrix(stage, Rectangle_new(0, 0, WIDTH, HEIGHT), matrix);
}

/* a surface of the GPU, and `soft` drawn into it with a mode that takes something away */
static void masked(void)
{
	const Rectangle all = Rectangle_new(0, 0, 80, 60);
	const Matrix at = {1, 0, 0, 1, 20, 14};
	ground();
	BitmapData *layer = Gpu_filterLayer(stage, 80, 60);
	Gpu_fillRect(layer, all, 0xFF3060C0u);
	BitmapData_draw(layer, soft, &at, NULL, mode, NULL, false);
	BitmapData_copyPixels(stage, layer, all, Point_new(150, 90), true);
}

static struct { bool shadow, inner, knockout, hide; Number x, y, strength; int quality; } filter;
static void filtered(void)
{
	const Rectangle all = Rectangle_new(0, 0, 80, 60);
	const Point origin = Point_new(0, 0);
	ground();
	BitmapData *layer = Gpu_filterLayer(stage, 80, 60), *s1 = Gpu_filterLayer(stage, 80, 60), *s2 = Gpu_filterLayer(stage, 80, 60);
	if (layer == NULL || s1 == NULL || s2 == NULL || !Gpu_filterAttach(layer, s1, s2)) {
		printf("no surface for a filter\n");
		faults++;
		return;
	}
	BitmapData_copyPixels(layer, soft, Rectangle_new(0, 0, 40, 32), Point_new(20, 14), false);
	if (filter.shadow) {
		FilterNative_shadow(layer, layer, all, origin, 0x3060C0, 0.8, filter.x, filter.y, filter.strength, filter.quality, 3, 2, filter.inner, filter.knockout, filter.hide);
	} else {
		FilterNative_blur(layer, layer, all, origin, filter.x, filter.y, filter.quality);
	}
	BitmapData_copyPixels(stage, layer, all, Point_new(150, 90), true);
	Gpu_filterDone(layer);
}

int main(void)
{
	open_gpu();
	tiles = BitmapData_new(40, 16, true, 0), soft = BitmapData_new(40, 32, true, 0), large = BitmapData_new(300, 130, true, 0);
	for (int y = 0; y < 130; y++) {
		for (int x = 0; x < 300; x++) {
			const uint32_t c = (uint32_t)(x * 6 & 255) << 16 | (uint32_t)(y * 15 & 255) << 8 | (uint32_t)((x ^ y) & 255);
			BitmapData_setPixel32(tiles, x, y, 0xFF000000u | c);
			BitmapData_setPixel32(soft, x, y, (uint32_t)(x * 7 & 255) << 24 | c);
			BitmapData_setPixel32(large, x, y, ((x / 10 + y / 10) % 3 == 0 ? 0 : 0xFF000000u) | c);
		}
	}
	smoothOne = BitmapData_new(60, 40, true, 0);
	for (int y = 0; y < 40; y++) {
		for (int x = 0; x < 60; x++) {
			BitmapData_setPixel32(smoothOne, x, y, 0xFF000000u | (uint32_t)(x * 4) << 16 | (uint32_t)(y * 6) << 8 | (uint32_t)(x + y));
		}
	}
	compare("copies", copies, 1, 0);
	BitmapData_setPixel32(tiles, 3, 3, 0xFFFFFFFFu); /* a picture that changes between two frames */
	compare("copies again", copies, 1, 0);
	compare("coloured", coloured, 2, 0);
	/* (darken and lighten of what is half transparent, and difference, are near and not equal: flash/gpu.h) */
	static const char *const modes[] = {NULL, "multiply", "screen", "add", "subtract", "invert", "overlay", "hardlight"};
	const ColorTransform plain = ColorTransform_new(1, 1, 1, 1, 0, 0, 0, 0);
	place = (Matrix){1, 0, 0, 1, 20, 30}, colour = plain;
	for (int i = 0; i < (int)(sizeof modes / sizeof modes[0]); i++) {
		mode = modes[i];
		compare(mode == NULL ? "normal" : mode, drawn, 2, 0);
	}
	mode = NULL;
	static const struct { const char *name; ColorTransform c; } colours[] = {
		{"half", {0.5, 0.5, 0.5, 1, 0, 0, 0, 0}}, {"clear", {1, 1, 1, 0.5, 0, 0, 0, 0}}, {"red", {1, 0.2, 0, 0.7, 0, 0, 0, 0}},
		{"brighter", {1, 1, 1, 1, 60, 30, 90, 0}}, {"darker", {1, 1, 1, 1, -60, -30, -90, 0}}, {"mixed", {0.5, 1, 0.8, 0.6, 60, -30, 20, 0}},
		{"one colour", {0, 0, 0, 1, 200, 100, 50, 0}}, {"negative", {-1, -1, -1, 1, 255, 255, 255, 0}}};
	for (int i = 0; i < (int)(sizeof colours / sizeof colours[0]); i++) {
		colour = colours[i].c;
		compare(colours[i].name, drawn, 2, 0);
	}
	colour = plain;
	static const struct { const char *name; Matrix m; bool smooth; } places[] = {
		{"twice", {2, 0, 0, 2, 10, 20}, false}, {"half size", {0.5, 0, 0, 0.5, 10.2, 20.2}, false}, {"large soft", {1.7, 0, 0, 1.3, 10.3, 20.6}, true},
		{"mirrored", {-1, 0, 0, 1, 90, 20}, false}, {"turned", {0.8, 0.6, -0.6, 0.8, 60, 20}, false}, {"turned soft", {0.8, 0.6, -0.6, 0.8, 60, 20}, true},
		{"skewed", {1, 0, 0.5, 1, 20, 20}, false}, {"skewed and turned", {1, 0.4, -0.2, 1.3, 50, 20}, false}, {"between pixels", {1, 0, 0, 1, 10.3, 20.7}, false}};
	/* (no place where a pixel's middle lies exactly on the edge of a texel: there the console takes either) */
	for (int i = 0; i < (int)(sizeof places / sizeof places[0]); i++) {
		place = places[i].m, smooth = places[i].smooth;
		compare(places[i].name, drawn, 3, places[i].m.b != 0 ? 600 : 0); /* (turned: the pixels of its edges) */
	}
	smooth = false;
	mode = "alpha";
	compare("alpha", masked, 2, 0);
	mode = "erase";
	compare("erase", masked, 2, 0);
	compare("colour matrix", grey, 3, 0);
	filter.x = filter.y = 4, filter.quality = 1;
	compare("blur", filtered, 4, 0);
	filter.x = 9, filter.y = 5, filter.quality = 3;
	compare("blur three times", filtered, 7, 0);
	filter.shadow = true, filter.strength = 1.5, filter.x = filter.y = 6, filter.quality = 1;
	compare("shadow", filtered, 8, 0);
	filter.inner = true;
	compare("inner shadow", filtered, 8, 0);
	filter.knockout = true;
	compare("inner shadow, knocked out", filtered, 8, 0);
	filter.inner = filter.knockout = false, filter.hide = true;
	compare("shadow alone", filtered, 8, 0);
	return faults;
}
