/* The web runner of a translated game (platform/flash): the program built with Emscripten to WebAssembly and run in a
 * browser page (tools/port.py web). The browser calls frame() at each screen refresh (requestAnimationFrame); it runs
 * the game frames that are due on the real clock and shows the stage picture on the page's canvas.
 *
 *   build/translated/web/index.html  the page (platform/web/shell.html), with the program (.js, .wasm) and the game's
 *                                    assets/ packed next to it (.data, read as the folder /assets)
 *
 * The picture is the stage at its own size (what the Flash Player shows), drawn as on the PC: the GPU path with its
 * commands played on the CPU (Flash_gpuReference), copied to the canvas each frame that ran.
 *
 * The memory collector (as3/as3gc.c) finds what a function holds by reading the C stack. WebAssembly keeps a function's
 * locals outside the memory the collector reads; the build spills them to the C stack before every call
 * (tools/port.py web: Binaryen's spill-pointers pass), so a collection inside a frame sees them as on the PC. */
#include "../flash/flash_port.h"
#include "../../as3/as3rt.h"
#include <emscripten.h>
#include <emscripten/html5.h> /* emscripten_date_now */
#include <emscripten/stack.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

void host_gc_roots(void); /* platform/host/gcroots.c: the global variables */

static uint64_t web_now_us(void)
{
	return (uint64_t)(emscripten_get_now() * 1000.0);
}

/* the canvas: the stage picture as RGBA bytes (a canvas's ImageData), put on the page by script */
EM_JS(void, web_present, (const uint8_t *rgba, int w, int h), {
	var canvas = Module['canvas'];
	if (!canvas) {
		return;
	}
	if (canvas.width != w || canvas.height != h) {
		canvas.width = w;
		canvas.height = h;
		if (Module['onCanvasSize']) {
			Module['onCanvasSize']();
		}
	}
	if (!Module['webContext']) {
		Module['webContext'] = canvas.getContext('2d');
	}
	Module['webContext'].putImageData(new ImageData(new Uint8ClampedArray(HEAPU8.buffer, rgba, w * h * 4), w, h), 0, 0);
});

static uint8_t *rgba; /* plain malloc memory: bytes only, nothing the collector must see */
static size_t rgbaBytes;

static void present(BitmapData *picture)
{
	if (picture == NULL) {
		return;
	}
	BITMAP_PIXELS(picture);
	const size_t n = (size_t)picture->width * (size_t)picture->height;
	if (n * 4 > rgbaBytes) {
		uint8_t *bigger = realloc(rgba, n * 4);
		if (bigger == NULL) {
			return;
		}
		rgba = bigger, rgbaBytes = n * 4;
	}
	/* 0xAARRGGBB (the stage picture is opaque) -> R, G, B, 255 */
	for (size_t i = 0; i < n; i++) {
		const uint32_t p = picture->pixels[i];
		rgba[i * 4] = (uint8_t)(p >> 16);
		rgba[i * 4 + 1] = (uint8_t)(p >> 8);
		rgba[i * 4 + 2] = (uint8_t)p;
		rgba[i * 4 + 3] = 255;
	}
	web_present(rgba, picture->width, picture->height);
}

/* the clock: getTimer() is the time since the start, read once a game frame (as on the 3DS) */
static double startMs, dueMs;

/* the most game frames one screen refresh runs: a page that was hidden (no refreshes) does not run the time it missed */
#define MOST_FRAMES 4

static void frame(void)
{
	const double now = emscripten_get_now() - startMs;
	Number rate = Flash_frameRate();
	if (rate <= 0) {
		rate = 30;
	}
	const double period = 1000.0 / rate;
	if (now - dueMs > MOST_FRAMES * period) {
		dueMs = now - period; /* behind: start again from now */
	}
	bool ran = false;
	for (int i = 0; i < MOST_FRAMES && now >= dueMs; i++) {
		dueMs += period;
		As3_fixedClockMs = (int32_t)now;
		Flash_input(0, false, 0, 0);
		Flash_frame();
		as3_gc_safe_point(); /* the last list was played: nothing refers to its bitmaps any more */
		BitmapData_packIdle();
		Flash_commandFrame++;
		ran = true;
	}
	if (ran) {
		present(Flash_stagePicture());
	}
}

int main(void)
{
	as3_gc_set_stack_base((const void *)emscripten_stack_get_base());
	host_gc_roots();
	as3_gc_now_us = web_now_us;
	/* the PC's defaults (host_main.c) */
	BitmapData_lazyPixels = true;
	BitmapData_packing = true;
	as3_gc_incremental = true;
	as3_gc_nursery = true;
	Embed_root = "/assets"; /* the packed assets/ (tools/port.py web --preload-file) */
	static char fontRoot[64];
	snprintf(fontRoot, sizeof fontRoot, "%s/fonts", Embed_root);
	TextField_fontRoot = fontRoot;
	As3_dataRoot = "/save"; /* SharedObject files: the page's memory (they are gone when the page is left) */
	mkdir(As3_dataRoot, 0755);
	Flash_gpu = Flash_gpuReference = true;
	Math_random_seed((uint32_t)emscripten_get_now() ^ (uint32_t)emscripten_date_now());
	As3_dateStart = (int64_t)emscripten_date_now();
	As3_fixedClockMs = 0;
	if (!Flash_init(Flash_game.document, Flash_game.width, Flash_game.height, Flash_game.color, Flash_game.frameRate)) {
		fprintf(stderr, "could not start %s\n", Flash_game.document);
		return 1;
	}
	startMs = emscripten_get_now();
	dueMs = 0;
	present(Flash_stagePicture());
	emscripten_set_main_loop(frame, 0, false); /* at each screen refresh; main returns and the page goes on */
	return 0;
}
