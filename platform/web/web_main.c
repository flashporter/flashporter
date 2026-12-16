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
 * The saves are kept in the browser's storage (platform/web/web_saves.c).
 *
 * The sound is the page's Web Audio (platform/web/web_audio.c), told by platform/host/media.c what to play.
 *
 * The keyboard and the mouse are the page's (Flash_hostKeys, Flash_hostPointer): the keys by their key codes, which
 * are Flash's (flash.ui.Keyboard), and the mouse, or a finger on a touch screen, over the canvas in stage pixels.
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
#include <string.h>

void host_gc_roots(void); /* platform/host/gcroots.c: the global variables */
void WebAudio_init(void); /* platform/web/web_audio.c: the sounds aloud */
void WebSaves_load(void (*then)(void)); /* platform/web/web_saves.c: the saves in the browser's storage */
void WebSaves_frame(void);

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

/* ---- the keyboard and the mouse: the page's events (web_listen) set these; each game frame passes them on. A key
   or a click that went down and up between two game frames still counts as down for one frame. */
static uint8_t keyDown[256], keyPulse[256];
static bool mouseInside, mouseDown, mousePulse;
static double mouseX, mouseY;

EMSCRIPTEN_KEEPALIVE void web_key(int code, int down)
{
	if (code <= 0 || code >= 256) {
		return;
	}
	keyDown[code] = down != 0;
	if (down) {
		keyPulse[code] = 1;
	}
}

/* the page lost the keyboard (another window): no key stays down */
EMSCRIPTEN_KEEPALIVE void web_keys_up(void)
{
	memset(keyDown, 0, sizeof keyDown);
}

EMSCRIPTEN_KEEPALIVE void web_mouse(int inside, int down, double x, double y)
{
	mouseInside = inside != 0, mouseDown = down != 0, mouseX = x, mouseY = y;
	if (down) {
		mousePulse = true;
	}
}

/* the page lost the keyboard or got it back: Event.DEACTIVATE / ACTIVATE, as the Flash Player sends them */
EMSCRIPTEN_KEEPALIVE void web_active(int on)
{
	static bool active = true;
	if ((on != 0) != active) {
		active = on != 0;
		Flash_active(active);
	}
}

static void host_input(void)
{
	uint32_t codes[FLASH_MAX_KEYS];
	int n = 0;
	for (int c = 1; c < 256; c++) {
		if ((keyDown[c] || keyPulse[c]) && n < FLASH_MAX_KEYS) {
			codes[n++] = (uint32_t)c;
		}
		keyPulse[c] = 0;
	}
	Flash_hostKeys(codes, n);
	Flash_hostPointer(mouseInside, mouseDown || mousePulse, mouseX, mouseY);
	mousePulse = false;
}

/* The page's events. The keys a game plays with (arrows, space, tab, backspace, page up and down, home, end) do not
   scroll or leave the page. A browser gives a few keys other codes than Flash: Firefox's ; = - */
EM_JS(void, web_listen, (void), {
	var canvas = Module['canvas'];
	var flashCode = function(e) {
		var c = e.keyCode;
		if (c == 59) {
			return 186;
		}
		if (c == 61) {
			return 187;
		}
		if (c == 173) {
			return 189;
		}
		return c;
	};
	var gameKey = function(c) {
		return c == 8 || c == 9 || (c >= 32 && c <= 40);
	};
	var key = function(e, down) {
		var c = flashCode(e);
		if (e.ctrlKey || e.metaKey || e.altKey) {
			if (down) {
				return;
			}
		} else if (gameKey(c)) {
			e.preventDefault();
		}
		_web_key(c, down ? 1 : 0);
	};
	window.addEventListener('keydown', function(e) { key(e, true); });
	window.addEventListener('keyup', function(e) { key(e, false); });
	window.addEventListener('blur', function() {
		_web_keys_up();
		_web_active(0);
	});
	window.addEventListener('focus', function() { _web_active(1); });
	if (!canvas) {
		return;
	}
	var down = false;
	var at = function(x, y) {
		var r = canvas.getBoundingClientRect();
		var inside = x >= r.left && x < r.right && y >= r.top && y < r.bottom;
		var sx = r.width > 0 ? (x - r.left) * canvas.width / r.width : 0;
		var sy = r.height > 0 ? (y - r.top) * canvas.height / r.height : 0;
		_web_mouse(inside ? 1 : 0, down ? 1 : 0, sx, sy);
	};
	canvas.addEventListener('mousedown', function(e) {
		if (e.button != 0) {
			return;
		}
		canvas.focus();
		down = true;
		at(e.clientX, e.clientY);
		e.preventDefault();
	});
	window.addEventListener('mouseup', function(e) {
		if (e.button != 0) {
			return;
		}
		down = false;
		at(e.clientX, e.clientY);
	});
	window.addEventListener('mousemove', function(e) { at(e.clientX, e.clientY); });
	document.addEventListener('mouseleave', function() {
		var r = canvas.getBoundingClientRect();
		at(r.left - 1, r.top - 1);
	});
	/* a touch screen: one finger is the mouse, its button down while it touches */
	var touch = function(e, now) {
		var t = e.changedTouches[0];
		if (!t) {
			return;
		}
		down = now;
		at(t.clientX, t.clientY);
		e.preventDefault();
	};
	canvas.addEventListener('touchstart', function(e) { touch(e, true); }, {passive: false});
	canvas.addEventListener('touchmove', function(e) { touch(e, true); }, {passive: false});
	canvas.addEventListener('touchend', function(e) { touch(e, false); }, {passive: false});
	canvas.addEventListener('touchcancel', function(e) { touch(e, false); }, {passive: false});
});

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
		host_input();
		Flash_input(0, false, 0, 0);
		Flash_frame();
		as3_gc_safe_point(); /* the last list was played: nothing refers to its bitmaps any more */
		BitmapData_packIdle();
		Flash_commandFrame++;
		ran = true;
	}
	if (ran) {
		present(Flash_stagePicture());
		WebSaves_frame();
	}
}

/* the game, once its saves are there (WebSaves_load) */
static void start(void)
{
	Math_random_seed((uint32_t)emscripten_get_now() ^ (uint32_t)emscripten_date_now());
	As3_dateStart = (int64_t)emscripten_date_now();
	As3_fixedClockMs = 0;
	if (!Flash_init(Flash_game.document, Flash_game.width, Flash_game.height, Flash_game.color, Flash_game.frameRate)) {
		fprintf(stderr, "could not start %s\n", Flash_game.document);
		return;
	}
	startMs = emscripten_get_now();
	dueMs = 0;
	present(Flash_stagePicture());
	web_listen();
	emscripten_set_main_loop(frame, 0, false); /* at each screen refresh */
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
	As3_dataRoot = "/save"; /* SharedObject files: kept in the browser's storage (web_saves.c) */
	Flash_gpu = Flash_gpuReference = true;
	WebAudio_init();
	WebSaves_load(start); /* the game starts once its saves have been read; main returns and the page goes on */
	return 0;
}
