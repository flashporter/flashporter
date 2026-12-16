/* The web runner of a translated game (platform/flash): the program built with Emscripten to WebAssembly and run in a
 * browser page (tools/port.py web). The browser calls frame() at each screen refresh (requestAnimationFrame); it runs
 * the game frames that are due on the real clock and shows the stage picture on the page's canvas.
 *
 *   build/translated/web/index.html  the page (platform/web/shell.html), with the program (.js, .wasm) and the game's
 *                                    assets/ packed next to it (.data, read as the folder /assets)
 *
 * The picture is the stage at its own size (what the Flash Player shows), drawn as on the PC: the GPU path with its
 * commands played on the CPU (Flash_gpuReference), copied to the canvas each frame that ran. A game that draws its own
 * lower screen (port_hooks.h PortHooks_drawBottom: what the 3DS shows on its second screen, such as the buttons it took
 * off the stage) has that picture on a second canvas under the stage, and a click or a touch there is the stylus's.
 *
 * The saves are kept in the browser's storage (platform/web/web_saves.c).
 *
 * The sound is the page's Web Audio (platform/web/web_audio.c), told by platform/host/media.c what to play.
 *
 * The keyboard and the mouse are the page's (Flash_hostKeys, Flash_hostPointer): the keys by their key codes, which
 * are Flash's (flash.ui.Keyboard), and the mouse, or a finger on a touch screen, over the canvas in stage pixels. Each
 * press also brings the character it types (Flash_hostChar: Shift and the keyboard's layout, the key's repeats while it
 * is held), so an input TextField takes text as in the Flash Player. A touch screen has no keys: a tap on an input
 * TextField asks for its text in the browser's own text box (NativeKeyboard_openHook, as the 3DS shows its keyboard).
 * The game's English is its own (Flash_consoleWording false): "Press X or C" where the 3DS shows "Press A or B".
 *
 * With ?stats in the page's address (Module.webStats), the page shows how long the game frames take (stats_add).
 *
 * The memory collector (as3/as3gc.c) finds what a function holds by reading the C stack. WebAssembly keeps a function's
 * locals outside the memory the collector reads; the build spills them to the C stack before every call
 * (tools/port.py web: Binaryen's spill-pointers pass), so a collection inside a frame sees them as on the PC. */
#include "../flash/flash_port.h"
#include "../../as3/as3rt.h"
#include <emscripten.h>
#include <emscripten/html5.h> /* emscripten_date_now */
#include <emscripten/heap.h> /* emscripten_get_heap_size */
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

/* A canvas: the stage picture (which 0: Module.canvas) or the game's own lower screen (which 1: Module.bottomCanvas, shown
   only while there is one; w = 0 hides it), as RGBA bytes (a canvas's ImageData), put on the page by script */
EM_JS(void, web_present, (int which, const uint8_t *rgba, int w, int h), {
	var canvas = Module[which ? 'bottomCanvas' : 'canvas'];
	if (!canvas) {
		return;
	}
	var shown = w > 0;
	if (which && (canvas.style.display != 'none') != shown) {
		canvas.style.display = shown ? 'block' : 'none';
		if (Module['onCanvasSize']) {
			Module['onCanvasSize']();
		}
	}
	if (!shown) {
		return;
	}
	if (canvas.width != w || canvas.height != h) {
		canvas.width = w;
		canvas.height = h;
		if (Module['onCanvasSize']) {
			Module['onCanvasSize']();
		}
	}
	var key = which ? 'webBottomContext' : 'webContext';
	if (!Module[key]) {
		Module[key] = canvas.getContext('2d');
	}
	Module[key].putImageData(new ImageData(new Uint8ClampedArray(HEAPU8.buffer, rgba, w * h * 4), w, h), 0, 0);
});

/* plain malloc memory: bytes only, nothing the collector must see */
static struct Rgba {
	uint8_t *bytes;
	size_t size;
} stageRgba, bottomRgba;

static void present(int which, struct Rgba *to, BitmapData *picture)
{
	if (picture == NULL) {
		if (which) {
			web_present(which, NULL, 0, 0);
		}
		return;
	}
	BITMAP_PIXELS(picture);
	const size_t n = (size_t)picture->width * (size_t)picture->height;
	if (n * 4 > to->size) {
		uint8_t *bigger = realloc(to->bytes, n * 4);
		if (bigger == NULL) {
			return;
		}
		to->bytes = bigger, to->size = n * 4;
	}
	/* 0xAARRGGBB (the pictures are opaque) -> R, G, B, 255 */
	uint8_t *rgba = to->bytes;
	for (size_t i = 0; i < n; i++) {
		const uint32_t p = picture->pixels[i];
		rgba[i * 4] = (uint8_t)(p >> 16);
		rgba[i * 4 + 1] = (uint8_t)(p >> 8);
		rgba[i * 4 + 2] = (uint8_t)p;
		rgba[i * 4 + 3] = 255;
	}
	web_present(which, rgba, picture->width, picture->height);
}

/* the stage, and the game's own lower screen while it draws one (a tall stage holds its lower screen: none) */
static void present_all(void)
{
	present(0, &stageRgba, Flash_stagePicture());
	present(1, &bottomRgba, Flash_game.tall ? NULL : Flash_bottom());
}

/* ---- the keyboard and the mouse: the page's events (web_listen) set these; each game frame passes them on. A key
   or a click that went down and up between two game frames still counts as down for one frame. */
static uint8_t keyDown[256], keyPulse[256];
static bool mouseInside, mouseDown, mousePulse;
static double mouseX, mouseY;
/* the lower screen's canvas: the stylus, in its pixels (320 x 240) */
static bool touchDown, touchPulse;
static int touchX, touchY, pulseX, pulseY;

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

EMSCRIPTEN_KEEPALIVE void web_touch(int down, int x, int y)
{
	touchDown = down != 0, touchX = x, touchY = y;
	if (down && !touchPulse) {
		touchPulse = true, pulseX = x, pulseY = y;
	}
}

/* a press of a key (or its repeat) and the character it types, 0 = none of its own (Flash_hostChar) */
EMSCRIPTEN_KEEPALIVE void web_char(int code, int ch)
{
	if (code > 0 && code < 256) {
		Flash_hostChar((uint32_t)code, ch > 0 ? (uint32_t)ch : 0);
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

/* the stylus on the lower screen: a tap that went down and up between two game frames is down for one frame, where it
   went down */
static void stylus(bool *down, int *x, int *y)
{
	*down = touchDown || touchPulse;
	*x = touchDown ? touchX : pulseX;
	*y = touchDown ? touchY : pulseY;
	touchPulse = false;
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
	/* the character a press types: one code point (e.key), else none ("Enter", "Shift", ...) */
	var typed = function(e) {
		var k = e.key;
		if (typeof k != 'string' || k.length == 0) {
			return 0;
		}
		var cp = k.codePointAt(0);
		return String.fromCodePoint(cp) == k ? cp : 0;
	};
	var key = function(e, down) {
		var c = flashCode(e);
		/* AltGr (Ctrl + Alt on Windows) types characters: not a shortcut */
		var altGr = e.getModifierState && e.getModifierState('AltGraph');
		var ch = typed(e);
		if ((e.ctrlKey || e.metaKey || e.altKey) && !altGr && c != 17 && c != 18) {
			if (down) {
				return;
			}
		} else if (gameKey(c) || (down && ch != 0)) {
			e.preventDefault(); /* (a typed / or ' would start Firefox's find bar) */
		}
		_web_key(c, down ? 1 : 0);
		if (down) {
			_web_char(c, ch);
		}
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
		Module['webTouched'] = false;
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
		Module['webTouched'] = true; /* (web_prompt) */
		down = now;
		at(t.clientX, t.clientY);
		e.preventDefault();
	};
	canvas.addEventListener('touchstart', function(e) { touch(e, true); }, {passive: false});
	canvas.addEventListener('touchmove', function(e) { touch(e, true); }, {passive: false});
	canvas.addEventListener('touchend', function(e) { touch(e, false); }, {passive: false});
	canvas.addEventListener('touchcancel', function(e) { touch(e, false); }, {passive: false});
	/* the game's own lower screen: the mouse button or a finger there is the stylus, in the canvas's pixels */
	var bottom = Module['bottomCanvas'];
	if (!bottom) {
		return;
	}
	var stylus = false;
	var on = function(x, y) {
		var r = bottom.getBoundingClientRect();
		var bx = r.width > 0 ? Math.floor((x - r.left) * bottom.width / r.width) : 0;
		var by = r.height > 0 ? Math.floor((y - r.top) * bottom.height / r.height) : 0;
		bx = Math.max(0, Math.min(bottom.width - 1, bx));
		by = Math.max(0, Math.min(bottom.height - 1, by));
		_web_touch(stylus ? 1 : 0, bx, by);
	};
	bottom.addEventListener('mousedown', function(e) {
		if (e.button != 0) {
			return;
		}
		Module['webTouched'] = false;
		stylus = true;
		on(e.clientX, e.clientY);
		e.preventDefault();
	});
	window.addEventListener('mousemove', function(e) {
		if (stylus) {
			on(e.clientX, e.clientY);
		}
	});
	window.addEventListener('mouseup', function(e) {
		if (e.button != 0 || !stylus) {
			return;
		}
		stylus = false;
		on(e.clientX, e.clientY);
	});
	var finger = function(e, now) {
		var t = e.changedTouches[0];
		if (!t) {
			return;
		}
		Module['webTouched'] = true;
		stylus = now;
		on(t.clientX, t.clientY);
		e.preventDefault();
	};
	bottom.addEventListener('touchstart', function(e) { finger(e, true); }, {passive: false});
	bottom.addEventListener('touchmove', function(e) { finger(e, true); }, {passive: false});
	bottom.addEventListener('touchend', function(e) { finger(e, false); }, {passive: false});
	bottom.addEventListener('touchcancel', function(e) { finger(e, false); }, {passive: false});
});

/* An input TextField was tapped (NativeKeyboard_openHook): after a touch, the browser's text box with the field's text, as
   the 3DS shows its keyboard; the whole text comes back, or NULL (cancelled). After a click with the mouse: NULL, the
   keyboard types into the field. */
EM_JS_DEPS(web_prompt_deps, "$stringToUTF8");
EM_JS(int, web_prompt, (const char *title, const char *initial, char *out, int size), {
	if (!Module['webTouched'] || typeof window.prompt != 'function') {
		return 0;
	}
	var text = window.prompt(UTF8ToString(title), UTF8ToString(initial));
	if (text === null) {
		return 0;
	}
	stringToUTF8(text, out, size);
	return 1;
});

static const char *web_keyboard(const char *initial, int32_t maxChars, const char *restrictChars)
{
	(void)maxChars, (void)restrictChars; /* TextField applies them as it takes each character */
	static char text[4096]; /* (a longer text is cut, between characters) */
	if (!web_prompt(Flash_game.title != NULL ? Flash_game.title : "", initial != NULL ? initial : "", text, (int)sizeof text)) {
		return NULL;
	}
	return as3_strdup(text);
}

/* the clock: getTimer() is the time since the start, read once a game frame (as on the 3DS) */
static double startMs, dueMs;

/* ?stats (shell.html Module.webStats): what the frames cost, shown on the page and in its console every 2 seconds */
EM_JS(int, web_stats_on, (void), {
	return Module['webStats'] ? 1 : 0;
});

EM_JS_DEPS(web_stats_deps, "$UTF8ToString");
EM_JS(void, web_stats_show, (const char *text), {
	var line = UTF8ToString(text);
	if (Module['showStats']) {
		Module['showStats'](line);
	} else {
		console.log(line);
	}
});

#define STATS_MS 2000.0

static struct {
	bool on;
	double since; /* the window's start (ms since the start) */
	int frames, refreshes, draws, behind;
	double frameMs, mostMs, drawMs; /* drawMs: putting the pictures on the page, once a refresh that ran a frame */
} stats;

static void stats_add(double frameMs, double drawMs, int frames, bool behind, double now)
{
	stats.draws += frames > 0 ? 1 : 0;
	stats.frames += frames;
	stats.frameMs += frameMs;
	stats.drawMs += drawMs;
	stats.refreshes++;
	stats.behind += behind ? 1 : 0;
	if (now - stats.since < STATS_MS) {
		return;
	}
	const double seconds = (now - stats.since) / 1000.0;
	char line[200];
	snprintf(line, sizeof line, "%.1f game frames/s (%.0f asked), a frame %.2f ms (most %.2f), drawing %.2f ms, "
	         "%d times behind, %d refreshes/s, memory %.1f MB",
	         stats.frames / seconds, (double)Flash_frameRate(), stats.frames ? stats.frameMs / stats.frames : 0.0, stats.mostMs,
	         stats.draws ? stats.drawMs / stats.draws : 0.0, stats.behind, (int)(stats.refreshes / seconds + 0.5),
	         emscripten_get_heap_size() / 1048576.0);
	web_stats_show(line);
	stats.since = now;
	stats.frames = stats.refreshes = stats.draws = stats.behind = 0;
	stats.frameMs = stats.mostMs = stats.drawMs = 0;
}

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
	const bool behind = now - dueMs > MOST_FRAMES * period;
	if (behind) {
		dueMs = now - period; /* behind: catch up at most two frames */
	}
	bool ran = false;
	int frames = 0;
	double frameMs = 0;
	for (int i = 0; i < MOST_FRAMES && now >= dueMs; i++) {
		const double t0 = stats.on ? emscripten_get_now() : 0;
		dueMs += period;
		As3_fixedClockMs = (int32_t)now;
		host_input();
		bool down;
		int x, y;
		stylus(&down, &x, &y);
		Flash_input(0, down, x, y);
		Flash_frame();
		as3_gc_safe_point(); /* the last list was played: nothing refers to its bitmaps any more */
		BitmapData_packIdle();
		Flash_commandFrame++;
		ran = true;
		if (stats.on) {
			const double ms = emscripten_get_now() - t0;
			frameMs += ms;
			stats.mostMs = ms > stats.mostMs ? ms : stats.mostMs;
			frames++;
		}
	}
	const double t1 = stats.on ? emscripten_get_now() : 0;
	if (ran) {
		present_all();
		WebSaves_frame();
	}
	if (stats.on) {
		stats_add(frameMs, emscripten_get_now() - t1, frames, behind, now);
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
	stats.on = web_stats_on();
	stats.since = 0;
	present_all();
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
	NativeKeyboard_openHook = web_keyboard;
	Flash_consoleWording = false; /* the game's own texts: they name the keys and the mouse the page has */
	WebAudio_init();
	WebSaves_load(start); /* the game starts once its saves have been read; main returns and the page goes on */
	return 0;
}
