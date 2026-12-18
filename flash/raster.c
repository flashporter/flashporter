/* The polygon fill of the AS3 library's flash.display.Graphics (tools/as2c/lib/flash/display/Graphics.as)
 * in C: the same scan lines, colours and blending as the AS3 code it replaces (fillPolygon, fillColor,
 * argb, plot), only without a dynamic value per pixel. Gradients go through a 256-entry colour ramp
 * like the Flash Player's (the AS3 code computed every pixel's exact ratio: a colour may differ by one
 * step of the ramp). Kingdom draws a full-screen gradient this way
 * every frame (Utils.gradientOverlay): in AS3 that was 84% of the frame time.
 *
 *   pts  [x0, y0, x1, y1, ...] in target pixels, NaN NaN between subpaths (each subpath closed)
 *   fill ["solid", rgb, alpha] | ["linear" / "radial", colors, alphas, ratios, matrix] |
 *        ["bitmap", bitmapData, matrix, repeat]      (matrix: [a, b, c, d, tx, ty])
 *   m    shape space -> target;  ct  [redMul, greenMul, blueMul, alphaMul, redOff, greenOff, blueOff, alphaOff]
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../as3/as3rt.h"
#include "flash.h"
#include "filters.h"
#include "gpu.h" /* Gpu_gradientStrip */

static Number num_at(const As3List *l, int32_t i)
{
	return any_to_num(List_get(l, i));
}

/* m (a, b, c, d, tx, ty) inverted by geom.c Matrix_invert: one formula for the CPU drawing and Matrix.invert()
   (a determinant of 0 gives 0, 0, 0, 0, -tx, -ty there too) */
static void invert(const Number m[6], Number out[6])
{
	Matrix r = {m[0], m[1], m[2], m[3], m[4], m[5]};
	Matrix_invert(&r);
	out[0] = r.a, out[1] = r.b, out[2] = r.c, out[3] = r.d, out[4] = r.tx, out[5] = r.ty;
}

static void matrix_of(const As3List *l, Number m[6])
{
	for (int i = 0; i < 6; i++)
		m[i] = num_at(l, i);
}

/* AS3 Math.round */
static Number round_as3(Number v)
{
	/* as3_floor(v + 0.5): colour channels and alphas (0..255 and so), well inside the int32 range */
	return (Number)Flash_ifloor(v + 0.5);
}

/* Graphics.argb: the colour through the colour transform; int() of a Number cuts toward zero */
static uint32_t argb(uint32_t rgb, Number alpha, const Number ct[8])
{
	int32_t r = (int32_t)flash_clamp255(((rgb >> 16) & 255) * ct[0] + ct[4]);
	int32_t g = (int32_t)flash_clamp255(((rgb >> 8) & 255) * ct[1] + ct[5]);
	int32_t b = (int32_t)flash_clamp255((rgb & 255) * ct[2] + ct[6]);
	int32_t a = (int32_t)flash_clamp255(round_as3(alpha * 255) * ct[3] + ct[7]);
	return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* Graphics.plot: c over the target pixel */
static void plot(BitmapData *target, int32_t x, int32_t y, uint32_t c)
{
	if (x < 0 || y < 0 || x >= target->width || y >= target->height) {
		return;
	}
	uint32_t a = c >> 24;
	if (a == 0) {
		return;
	}
	if (a == 255) {
		BitmapData_setPixel32(target, x, y, c);
		return;
	}
	uint32_t d = BitmapData_getPixel32(target, x, y);
	Number sa = a / 255.0, da = (d >> 24) / 255.0;
	Number oa = sa + da * (1 - sa);
	uint32_t r = (uint32_t)round_as3((((c >> 16) & 255) * sa + ((d >> 16) & 255) * da * (1 - sa)) / oa);
	uint32_t g = (uint32_t)round_as3((((c >> 8) & 255) * sa + ((d >> 8) & 255) * da * (1 - sa)) / oa);
	uint32_t b = (uint32_t)round_as3(((c & 255) * sa + (d & 255) * da * (1 - sa)) / oa);
	BitmapData_setPixel32(target, x, y, ((uint32_t)round_as3(oa * 255) << 24) | (r << 16) | (g << 8) | b);
}

enum { FILL_SOLID, FILL_LINEAR, FILL_RADIAL, FILL_BITMAP };

typedef struct Fill {
	int kind;
	bool repeat; /* a bitmap fill: false = outside the bitmap is transparent (beginBitmapFill's repeat) */
	uint32_t rgb;
	Number alpha;
	const BitmapData *bitmap;
	int32_t stops;
	uint32_t *colors;
	Number *alphas, *ratios;
	Number fi[6]; /* shape space -> bitmap / gradient box */
} Fill;

/* Graphics.fillColor: the colour of the fill at target point (px, py); inv: target -> shape space */
/* t in 0..1; NaN (a gradient matrix of NaN or infinities) is 0. (t < 0 ? 0 : t > 1 ? 1 : t) kept NaN, and
   (int32_t)NaN read the ramp far outside its 256 entries (code scan KS-54) */
static inline Number unit01(Number t)
{
	return t > 0 ? (t < 1 ? t : 1) : 0;
}

static uint32_t fill_color(const Fill *f, Number px, Number py, const Number inv[6], const Number ct[8])
{
	if (f->kind == FILL_SOLID) {
		return argb(f->rgb, f->alpha, ct);
	}
	Number sx = inv[0] * px + inv[2] * py + inv[4];
	Number sy = inv[1] * px + inv[3] * py + inv[5];
	const Number *bi = f->fi;
	if (f->kind == FILL_BITMAP) {
		const BitmapData *bd = f->bitmap;
		if (bd == NULL || bd->width <= 0 || bd->height <= 0) {
			return 0;
		}
		int32_t bx = (int32_t)as3_floor(bi[0] * sx + bi[2] * sy + bi[4]);
		int32_t by = (int32_t)as3_floor(bi[1] * sx + bi[3] * sy + bi[5]);
		if (f->repeat) {
			bx = ((bx % bd->width) + bd->width) % bd->width;
			by = ((by % bd->height) + bd->height) % bd->height;
		} else if (bx < 0 || by < 0 || bx >= bd->width || by >= bd->height) {
			return 0; /* outside the bitmap: no fill (beginBitmapFill(bitmap, matrix, false)) */
		}
		uint32_t c = BitmapData_getPixel32(bd, bx, by);
		return argb(c & 0xFFFFFF, (c >> 24) / 255.0, ct);
	}
	if (f->stops <= 0) {
		return 0;
	}
	Number gx = bi[0] * sx + bi[2] * sy + bi[4];
	Number gy = bi[1] * sx + bi[3] * sy + bi[5];
	Number t = f->kind == FILL_RADIAL ? sqrt(gx * gx + gy * gy) / 819.2 : (gx + 819.2) / 1638.4;
	Number ratio = unit01(t) * 255;
	if (ratio <= f->ratios[0]) {
		return argb(f->colors[0], f->alphas[0], ct);
	}
	for (int32_t i = 1; i < f->stops; i++)
		if (ratio <= f->ratios[i]) {
			Number span = f->ratios[i] - f->ratios[i - 1];
			Number k = (ratio - f->ratios[i - 1]) / (span > 1e-9 ? span : 1e-9);
			uint32_t c0 = f->colors[i - 1], c1 = f->colors[i];
			uint32_t r = (uint32_t)round_as3(((c0 >> 16) & 255) * (1 - k) + ((c1 >> 16) & 255) * k);
			uint32_t g = (uint32_t)round_as3(((c0 >> 8) & 255) * (1 - k) + ((c1 >> 8) & 255) * k);
			uint32_t b = (uint32_t)round_as3((c0 & 255) * (1 - k) + (c1 & 255) * k);
			return argb((r << 16) | (g << 8) | b, f->alphas[i - 1] * (1 - k) + f->alphas[i] * k, ct);
		}
	return argb(f->colors[f->stops - 1], f->alphas[f->stops - 1], ct);
}

/* a gradient through a 256-entry colour ramp, as the Flash Player renders gradients: entry i is the
   colour at ratio i (the same stop interpolation as fill_color). Each entry is computed when it is first
   used (ramp_at): a vertical gradient over 160 rows reads at most 160 of them, one over 11 rows 11. All 256
   for every fill, twice when the CPU drew it, were ~0.6 ms a fill on the 3DS (Kingdom's Sky, Haze and
   Water: ~2.5 fills a frame, runtime.log 2026-11-27). */
typedef struct Ramp {
	const Fill *f;
	const Number *ct;
	uint32_t c[256];
	uint8_t have[256];
} Ramp;

static void ramp_init(Ramp *r, const Fill *f, const Number ct[8])
{
	r->f = f;
	r->ct = ct;
	memset(r->have, 0, sizeof r->have);
}

/* The ramps of the last gradients, kept: a game draws the same one again and again (Kingdom's water shade is a Shape
   made anew each frame: its 44 colours were ~3 % of the frame, Azahar, 2026-12-17). The same stops and colour transform,
   bit by bit, give the same entries. `own` is used when the gradient has more stops than are kept. */
enum { RAMPS_KEPT = 8, RAMP_STOPS = 8 };
static struct RampKept {
	int32_t stops;
	uint32_t colors[RAMP_STOPS];
	Number alphas[RAMP_STOPS], ratios[RAMP_STOPS], ct[8];
	uint32_t used;
	Ramp ramp;
} rampsKept[RAMPS_KEPT];
static uint32_t rampUses;

static Ramp *ramp_of(Ramp *own, const Fill *f, const Number ct[8])
{
	if (f->stops < 1 || f->stops > RAMP_STOPS) {
		ramp_init(own, f, ct);
		return own;
	}
	AS3_SKIP_ROOT_ONCE(rampsKept); /* numbers, and pointers to a drawing that is over */
	size_t n = (size_t)f->stops;
	struct RampKept *oldest = &rampsKept[0];
	for (int i = 0; i < RAMPS_KEPT; i++) {
		struct RampKept *k = &rampsKept[i];
		if (k->stops == f->stops && memcmp(k->colors, f->colors, n * sizeof(uint32_t)) == 0 && memcmp(k->alphas, f->alphas, n * sizeof(Number)) == 0 &&
			memcmp(k->ratios, f->ratios, n * sizeof(Number)) == 0 && memcmp(k->ct, ct, sizeof k->ct) == 0) {
			k->used = ++rampUses;
			k->ramp.f = f, k->ramp.ct = ct;
			return &k->ramp;
		}
		oldest = k->used < oldest->used ? k : oldest;
	}
	oldest->stops = f->stops;
	memcpy(oldest->colors, f->colors, n * sizeof(uint32_t)), memcpy(oldest->alphas, f->alphas, n * sizeof(Number));
	memcpy(oldest->ratios, f->ratios, n * sizeof(Number)), memcpy(oldest->ct, ct, sizeof oldest->ct);
	oldest->used = ++rampUses;
	ramp_init(&oldest->ramp, f, ct);
	return &oldest->ramp;
}

static uint32_t ramp_entry(const Fill *f, const Number ct[8], int i)
{
	{
		Number ratio = i;
		uint32_t c = argb(f->colors[f->stops - 1], f->alphas[f->stops - 1], ct);
		if (ratio <= f->ratios[0]) {
			c = argb(f->colors[0], f->alphas[0], ct);
		} else {
			for (int32_t s = 1; s < f->stops; s++)
				if (ratio <= f->ratios[s]) {
					Number span = f->ratios[s] - f->ratios[s - 1];
					Number k = (ratio - f->ratios[s - 1]) / (span > 1e-9 ? span : 1e-9);
					uint32_t c0 = f->colors[s - 1], c1 = f->colors[s];
					uint32_t r = (uint32_t)round_as3(((c0 >> 16) & 255) * (1 - k) + ((c1 >> 16) & 255) * k);
					uint32_t g = (uint32_t)round_as3(((c0 >> 8) & 255) * (1 - k) + ((c1 >> 8) & 255) * k);
					uint32_t b = (uint32_t)round_as3((c0 & 255) * (1 - k) + (c1 & 255) * k);
					c = argb((r << 16) | (g << 8) | b, f->alphas[s - 1] * (1 - k) + f->alphas[s] * k, ct);
					break;
				}
		}
		return c;
	}
}

static inline uint32_t ramp_at(Ramp *r, int32_t i)
{
	if (!r->have[i]) {
		r->c[i] = ramp_entry(r->f, r->ct, i);
		r->have[i] = 1;
	}
	return r->c[i];
}

/* plot() for a run of pixels of one row: the colour of the run comes from the ramp; the blend of a
   colour over a destination pixel is computed once for a run of equal pairs (a gradient over a
   flat background repeats them across the row) */
static void gradient_span(BitmapData *target, int32_t y, int32_t xa, int32_t xb, const Fill *f, const Number inv[6],
	Ramp *ramp)
{
	const Number *bi = f->fi;
	Number px = xa + 0.5, py = y + 0.5;
	Number sx = inv[0] * px + inv[2] * py + inv[4], sy = inv[1] * px + inv[3] * py + inv[5];
	Number gx = bi[0] * sx + bi[2] * sy + bi[4], gy = bi[1] * sx + bi[3] * sy + bi[5];
	Number dgx = bi[0] * inv[0] + bi[2] * inv[1], dgy = bi[1] * inv[0] + bi[3] * inv[1];
	/* before the row is taken: a copy-on-write view gets its own pixels here, and a GPU snapshot of this frame
	   is taken of the pixels before the change. The row of the shared block was written, then
	   BITMAP_WRITTEN copied it: the source and its views saw the new pixels (code scan KS-51) */
	BITMAP_WRITTEN(target);
	uint32_t *row = &target->pixels[y * target->width];
	uint32_t lastC = 0, lastD = 0, lastR = 0;
	bool have = false;
	if (f->kind == FILL_LINEAR) {
		/* the ramp index of a linear gradient is monotonic along the row: the same index at both ends is
		   one colour for the whole span (a vertical gradient: every row). The same pixels without a
		   division per pixel: Kingdom's Sky and Haze (Utils.gradientOverlay, 288x160 every second frame)
		   took 11.5 ms a frame on the 3DS here. */
		Number t0 = (gx + 819.2) / 1638.4, t1 = (gx + dgx * (xb - xa) + 819.2) / 1638.4;
		int32_t i0 = (int32_t)(unit01(t0) * 255 + 0.5);
		int32_t i1 = (int32_t)(unit01(t1) * 255 + 0.5);
		if (i0 == i1) {
			uint32_t c = ramp_at(ramp, i0);
			if ((c >> 24) == 0) {
				return;
			}
			if ((c >> 24) == 255) { /* plot of an opaque colour is the colour itself (setPixel32) */
				for (int32_t x = xa; x <= xb; x++)
					row[x] = c;
				BITMAP_WRITTEN(target);
				target->solid = false;
				return;
			}
			for (int32_t x = xa; x <= xb; x++) {
				uint32_t d = row[x];
				if (have && d == lastD) {
					row[x] = lastR;
					continue;
				}
				plot(target, x, y, c);
				lastD = d, lastR = row[x], have = true;
			}
			return;
		}
	}
	for (int32_t x = xa; x <= xb; x++, gx += dgx, gy += dgy) {
		Number t = f->kind == FILL_RADIAL ? sqrt(gx * gx + gy * gy) / 819.2 : (gx + 819.2) / 1638.4;
		int32_t idx = (int32_t)(unit01(t) * 255 + 0.5);
		uint32_t c = ramp_at(ramp, idx);
		uint32_t a = c >> 24;
		if (a == 0) {
			continue;
		}
		uint32_t d = row[x];
		if (have && c == lastC && d == lastD) {
			row[x] = lastR;
			continue;
		}
		plot(target, x, y, c);
		lastC = c, lastD = d, lastR = row[x], have = true;
	}
}

/* The path is one axis-aligned rectangle (drawRect: 4 corners, maybe the first again): the scan lines
   below give exactly rows yT <= y + 0.5 < yB, columns ceil(xL - 0.5) .. ceil(xR - 0.5) - 1 (left/top
   edges inclusive, right/bottom exclusive: two shapes sharing an edge paint its pixels once). Filled here
   without them, the same pixels: an opaque colour as ONE fillRect (one GPU command when the target is
   recorded) instead of one per row, a bitmap fill that is only moved (no scale, no rotation, no colour
   transform) read straight from the bitmap instead of through fill_color's two matrices per pixel.
   LevelUp draws a 320x240 background and a 172x69 bitmap fill every frame: 27 ms a frame on the 3DS
   (runtime.log "shape", 2026-11-21). Anything else: false, the scan lines do it. */
static bool rect_fill(BitmapData *target, const Number *pts, uint32_t count, const Fill *f, const Number inv[6],
	const Number ct[8])
{
	uint32_t n = count / 2;
	if (count % 2 != 0 || (n != 4 && n != 5) || target->pixels == NULL) {
		return false;
	}
	for (uint32_t i = 0; i < count; i++)
		if (isnan(pts[i])) {
			return false;
		}
	if (n == 5 && (pts[8] != pts[0] || pts[9] != pts[1])) {
		return false;
	}
	for (uint32_t k = 0; k < 4; k++) {
		uint32_t j = (k + 1) % 4;
		bool sameX = pts[k * 2] == pts[j * 2], sameY = pts[k * 2 + 1] == pts[j * 2 + 1];
		if (sameX == sameY) { /* each side moves along exactly one axis */
			return false;
		}
	}
	Number xL = pts[0], xR = pts[0], yT = pts[1], yB = pts[1];
	for (uint32_t k = 1; k < 4; k++) {
		xL = pts[k * 2] < xL ? pts[k * 2] : xL, xR = pts[k * 2] > xR ? pts[k * 2] : xR;
		yT = pts[k * 2 + 1] < yT ? pts[k * 2 + 1] : yT, yB = pts[k * 2 + 1] > yB ? pts[k * 2 + 1] : yB;
	}
	bool plain = ct[0] == 1 && ct[1] == 1 && ct[2] == 1 && ct[3] == 1 && ct[4] == 0 && ct[5] == 0 && ct[6] == 0 && ct[7] == 0;
	const Number *bi = f->fi;
	/* no rotation or shear (any scale): the source column depends on x only, the row on y only */
	bool aligned = inv[1] == 0 && inv[2] == 0 && bi[1] == 0 && bi[2] == 0 && isfinite(inv[0]) && isfinite(inv[3]) &&
		isfinite(inv[4]) && isfinite(inv[5]) && isfinite(bi[0]) && isfinite(bi[3]) && isfinite(bi[4]) && isfinite(bi[5]);
	uint32_t solid = f->kind == FILL_SOLID ? argb(f->rgb, f->alpha, ct) : 0;
	if (!(f->kind == FILL_SOLID && (solid >> 24) == 255) &&
		!(f->kind == FILL_BITMAP && aligned && f->bitmap != NULL && f->bitmap->width > 0 && f->bitmap->height > 0)) {
		return false;
	}
	int32_t y0 = (int32_t)ceil(yT - 0.5), y1 = (int32_t)ceil(yB - 0.5) - 1;
	int32_t xa = (int32_t)ceil(xL - 0.5), xb = (int32_t)ceil(xR - 0.5) - 1;
	if (y0 < 0) { y0 = 0; }
	if (y1 > target->height - 1) { y1 = target->height - 1; }
	if (xa < 0) { xa = 0; }
	if (xb > target->width - 1) { xb = target->width - 1; }
	if (y0 > y1 || xa > xb) {
		return true; /* covers no pixel */
	}
	if (f->kind == FILL_SOLID) {
		BitmapData_fillRect(target, Rectangle_new(xa, y0, xb - xa + 1, y1 - y0 + 1), solid);
		return true;
	}
	const BitmapData *bd = f->bitmap;
	/* fill_color's arithmetic for each pixel, with the terms that are 0 here left out (adding a zero
	   product changes no double): the source column of every x once, the row once per row. Scaled
	   and faded bitmap fills come here too: Level Up!'s splash wipes 36 bitmap-filled 32x32 squares,
	   scaled to the 3DS screen and fading, 280 ms a frame through the scan lines (2026-11-21). */
	BITMAP_SETTLE(bd);
	if (bd->pixels == NULL) {
		return false;
	}
	int32_t span = xb - xa + 1;
	int32_t *cols = malloc(sizeof(int32_t) * (size_t)span);
	if (cols == NULL) {
		return false;
	}
	for (int32_t x = xa; x <= xb; x++) {
		Number sx = inv[0] * (x + 0.5) + inv[4];
		int32_t bx = (int32_t)as3_floor(bi[0] * sx + bi[4]);
		if (f->repeat) {
			bx = ((bx % bd->width) + bd->width) % bd->width;
		} else if (bx < 0 || bx >= bd->width) {
			bx = -1; /* outside the bitmap */
		}
		cols[x - xa] = bx;
	}
	bool direct = false;
	uint32_t lastS = 0, lastC = 0, lastRc = 0, lastD = 0, lastR = 0;
	bool haveC = false, haveR = false;
	BITMAP_WRITTEN(target); /* before the rows are taken (as gradient_span: code scan KS-51) */
	for (int32_t y = y0; y <= y1; y++) {
		Number sy = inv[3] * (y + 0.5) + inv[5];
		int32_t by = (int32_t)as3_floor(bi[3] * sy + bi[5]);
		if (f->repeat) {
			by = ((by % bd->height) + bd->height) % bd->height;
		} else if (by < 0 || by >= bd->height) {
			continue; /* nothing of this row is in the bitmap */
		}
		const uint32_t *srcRow = &bd->pixels[by * bd->width];
		uint32_t *row = &target->pixels[y * target->width];
		for (int32_t x = xa; x <= xb; x++) {
			int32_t col = cols[x - xa];
			if (col < 0) {
				continue; /* outside the bitmap */
			}
			uint32_t s0 = srcRow[col];
			if (bd->transparent && (s0 >> 24) == 0) {
				s0 = 0; /* as getPixel32 reads it */
			}
			uint32_t c;
			if (plain) {
				c = s0;
			} else {
				if (!haveC || s0 != lastS) { /* runs of one source colour: argb once */
					lastS = s0, lastC = argb(s0 & 0xFFFFFF, (s0 >> 24) / 255.0, ct), haveC = true;
				}
				c = lastC;
			}
			uint32_t a = c >> 24;
			if (a == 0) {
				continue;
			}
			if (a == 255) {
				row[x] = target->transparent ? c : c | 0xFF000000u;
				direct = true;
				continue;
			}
			uint32_t d = row[x];
			if (haveR && c == lastRc && d == lastD && !plain) {
				row[x] = lastR;
				direct = true;
				continue;
			}
			plot(target, x, y, c);
			if (!plain) {
				lastRc = c, lastD = d, lastR = row[x], haveR = true;
			}
		}
	}
	free(cols);
	if (direct) {
		BITMAP_WRITTEN(target);
		target->solid = false;
	}
	return true;
}

/* A bitmap fill on the scan lines (a textured triangle: Papervision3D draws every one as beginBitmapFill, moveTo, lineTo x2,
   endFill; a 3D scene is hundreds of them a frame). fill_color and plot took, for each pixel, two matrix products, a floor,
   a modulo, getPixel32, an argb with a division and setPixel32: 272 ms a frame of "shape" for Big Pixel Racing's title
   scene in Azahar (2026-12-18). Here the two matrices are one, stepped along the row, and the pixels are read and
   written directly (as rect_fill). The arithmetic is fill_color's with the products added up in another order. */
typedef struct BitmapRun {
	bool ok, repeat, plain;
	const BitmapData *bd;
	Number m[6]; /* target pixel -> bitmap pixel: bx = m0 * px + m2 * py + m4, by = m1 * px + m3 * py + m5 */
	uint32_t lastS, lastC;
	bool haveC, direct;
} BitmapRun;

static void bitmap_run_init(BitmapRun *r, BitmapData *target, const Fill *f, const Number inv[6], const Number ct[8])
{
	memset(r, 0, sizeof *r);
	if (f->kind != FILL_BITMAP || f->bitmap == NULL || f->bitmap->width <= 0 || f->bitmap->height <= 0 || target->pixels == NULL) {
		return;
	}
	const Number *bi = f->fi;
	for (int i = 0; i < 6; i++)
		if (!isfinite(inv[i]) || !isfinite(bi[i])) {
			return;
		}
	BITMAP_SETTLE(f->bitmap);
	if (f->bitmap->pixels == NULL || f->bitmap == target) {
		return;
	}
	r->bd = f->bitmap;
	r->repeat = f->repeat;
	r->plain = ct[0] == 1 && ct[1] == 1 && ct[2] == 1 && ct[3] == 1 && ct[4] == 0 && ct[5] == 0 && ct[6] == 0 && ct[7] == 0;
	r->m[0] = bi[0] * inv[0] + bi[2] * inv[1];
	r->m[2] = bi[0] * inv[2] + bi[2] * inv[3];
	r->m[4] = bi[0] * inv[4] + bi[2] * inv[5] + bi[4];
	r->m[1] = bi[1] * inv[0] + bi[3] * inv[1];
	r->m[3] = bi[1] * inv[2] + bi[3] * inv[3];
	r->m[5] = bi[1] * inv[4] + bi[3] * inv[5] + bi[5];
	r->ok = true;
	BITMAP_WRITTEN(target); /* before the rows are taken (as rect_fill) */
}

static void bitmap_run_span(BitmapRun *r, BitmapData *target, int32_t y, int32_t xa, int32_t xb, const Number ct[8])
{
	const BitmapData *bd = r->bd;
	const int32_t bw = bd->width, bh = bd->height;
	Number fx = r->m[0] * (xa + 0.5) + r->m[2] * (y + 0.5) + r->m[4];
	Number fy = r->m[1] * (xa + 0.5) + r->m[3] * (y + 0.5) + r->m[5];
	const Number dx = r->m[0], dy = r->m[1];
	uint32_t *row = &target->pixels[(size_t)y * (size_t)target->width];
	/* the run's coordinates as 32.32 fixed point: two 64-bit adds and a shift a pixel instead of a double add, two
	   compares and two conversions (the VFP11 of the 3DS). A step is exact for the usual matrices (powers of two) and
	   off by 2^-32 otherwise: after 640 pixels 2^-23 of a texel. A run of larger coordinates stays in doubles. */
	const Number span = (Number)(xb - xa);
	const bool fixed = fabs(fx) < 1e8 && fabs(fy) < 1e8 && fabs(fx + dx * span) < 1e8 && fabs(fy + dy * span) < 1e8;
	int64_t FX = fixed ? (int64_t)as3_floor(fx * 4294967296.0) : 0, FY = fixed ? (int64_t)as3_floor(fy * 4294967296.0) : 0;
	const int64_t DX = fixed ? (int64_t)as3_floor(dx * 4294967296.0 + 0.5) : 0, DY = fixed ? (int64_t)as3_floor(dy * 4294967296.0 + 0.5) : 0;
	const Number fx0 = fx, fy0 = fy;
	for (int32_t x = xa; x <= xb; x++, FX += DX, FY += DY) {
		int32_t bx, by;
		if (fixed) {
			bx = (int32_t)(FX >> 32), by = (int32_t)(FY >> 32); /* floor */
		} else {
			fx = fx0 + dx * (x - xa), fy = fy0 + dy * (x - xa);
			if (!(fx > -1e9 && fx < 1e9 && fy > -1e9 && fy < 1e9)) {
				continue;
			}
			bx = (int32_t)fx, by = (int32_t)fy;
			bx -= fx < (Number)bx, by -= fy < (Number)by; /* floor */
		}
		if (r->repeat) {
			if ((uint32_t)bx >= (uint32_t)bw) {
				bx = ((bx % bw) + bw) % bw;
			}
			if ((uint32_t)by >= (uint32_t)bh) {
				by = ((by % bh) + bh) % bh;
			}
		} else if ((uint32_t)bx >= (uint32_t)bw || (uint32_t)by >= (uint32_t)bh) {
			continue; /* outside the bitmap: no fill */
		}
		uint32_t s0 = bd->pixels[(size_t)by * (size_t)bw + (size_t)bx];
		if (bd->transparent && (s0 >> 24) == 0) {
			s0 = 0; /* as getPixel32 reads it */
		}
		uint32_t c = s0;
		if (!r->plain) {
			if (!r->haveC || s0 != r->lastS) { /* runs of one source colour: argb once */
				r->lastS = s0, r->lastC = argb(s0 & 0xFFFFFF, (s0 >> 24) / 255.0, ct), r->haveC = true;
			}
			c = r->lastC;
		}
		uint32_t a = c >> 24;
		if (a == 0) {
			continue;
		}
		if (a == 255) {
			row[x] = target->transparent ? c : c | 0xFF000000u;
			r->direct = true;
			continue;
		}
		plot(target, x, y, c);
	}
}

static bool is_rect(const Number *pts, uint32_t count);

/* A linear gradient over one axis-aligned rectangle whose colour changes along one axis of the target only
   (the gradient box not turned against it: Utils.gradientOverlay's vertical one). The same pixels as the scan
   lines: rows yT <= y + 0.5 < yB, columns ceil(xL - 0.5) .. ceil(xR - 0.5) - 1, the colour of each row (or
   column) from the ramp at its first pixel's centre, as gradient_span takes it. Returns false when it is not
   such a fill; else the clipped rectangle (*rx..) and the colour along the axis in colors (malloc'd). */
static bool gradient_rect(const BitmapData *target, const Number *pts, uint32_t count, const Fill *f, const Number inv[6],
	const Number ct[8], int32_t *rx, int32_t *ry, int32_t *rw, int32_t *rh, bool *vertical, uint32_t **colors)
{
	if (f->kind != FILL_LINEAR || f->stops <= 0 || !is_rect(pts, count)) {
		return false;
	}
	Number xL = pts[0], xR = pts[0], yT = pts[1], yB = pts[1];
	for (uint32_t k = 1; k < 4; k++) {
		xL = pts[k * 2] < xL ? pts[k * 2] : xL, xR = pts[k * 2] > xR ? pts[k * 2] : xR;
		yT = pts[k * 2 + 1] < yT ? pts[k * 2 + 1] : yT, yB = pts[k * 2 + 1] > yB ? pts[k * 2 + 1] : yB;
	}
	/* gradient x at the target pixel centre (px, py) = g0 + gxx * px + gxy * py */
	const Number *bi = f->fi;
	Number gxx = bi[0] * inv[0] + bi[2] * inv[1], gxy = bi[0] * inv[2] + bi[2] * inv[3];
	Number g0 = bi[0] * inv[4] + bi[2] * inv[5] + bi[4];
	if (!isfinite(gxx) || !isfinite(gxy) || !isfinite(g0)) {
		return false;
	}
	/* along one axis: across the rectangle the other one moves the gradient by far less than a ramp step
	   (1638.4 / 255 units). A box turned by 90 degrees is not exact: cos(pi/2) is 6e-17 in doubles */
	Number tiny = 1638.4 / 255 * 1e-6;
	bool vert = fabs(gxx) * (xR - xL) < tiny, horiz = fabs(gxy) * (yB - yT) < tiny;
	if (!vert && !horiz) {
		return false;
	}
	int32_t y0 = (int32_t)ceil(yT - 0.5), y1 = (int32_t)ceil(yB - 0.5) - 1;
	int32_t xa = (int32_t)ceil(xL - 0.5), xb = (int32_t)ceil(xR - 0.5) - 1;
	if (y0 < 0) { y0 = 0; }
	if (y1 > target->height - 1) { y1 = target->height - 1; }
	if (xa < 0) { xa = 0; }
	if (xb > target->width - 1) { xb = target->width - 1; }
	*rx = xa, *ry = y0, *rw = xb - xa + 1, *rh = y1 - y0 + 1, *vertical = vert;
	*colors = NULL;
	if (*rw <= 0 || *rh <= 0) {
		return true; /* covers no pixel */
	}
	int32_t len = vert ? *rh : *rw;
	uint32_t *out = malloc(sizeof(uint32_t) * (size_t)len);
	if (out == NULL) {
		return false;
	}
	Ramp own, *ramp = ramp_of(&own, f, ct);
	for (int32_t i = 0; i < len; i++) {
		Number px = (vert ? xa : xa + i) + 0.5, py = (vert ? y0 + i : y0) + 0.5;
		/* in gradient_span's order of operations: the same doubles, the same ramp index */
		Number sx = inv[0] * px + inv[2] * py + inv[4], sy = inv[1] * px + inv[3] * py + inv[5];
		Number t = (bi[0] * sx + bi[2] * sy + bi[4] + 819.2) / 1638.4;
		out[i] = ramp_at(ramp, (int32_t)(unit01(t) * 255 + 0.5));
	}
	*colors = out;
	return true;
}

/* a gradient that changes from row to row only (gradient_rect, vertical), on the CPU: the pixels gradient_span makes,
   the colour of each row once and the blend once for a run of equal pixels (once a row where the target's rows are
   known to be one colour: flash.h BitmapData_rowsUniform) */
static void gradient_rows(BitmapData *target, int32_t xa, int32_t y0, int32_t w, int32_t h, const uint32_t *colors)
{
	bool whole = xa == 0 && w == target->width, rows = BitmapData_rowsUniform(target), wrote = false;
	BITMAP_WRITTEN(target);
	for (int32_t i = 0; i < h; i++) {
		uint32_t c = colors[i], a = c >> 24;
		if (a == 0) {
			continue;
		}
		uint32_t *row = &target->pixels[(y0 + i) * target->width + xa];
		wrote = true;
		if (a == 255) {
			BitmapData_fillSpan(row, c, w); /* (as gradient_span: a ramp colour of alpha 255 fits an opaque target too) */
			continue;
		}
		uint32_t lastD = row[0];
		plot(target, xa, y0 + i, c);
		uint32_t lastR = row[0];
		if (rows) {
			BitmapData_fillSpan(row + 1, lastR, w - 1);
			continue;
		}
		for (int32_t x = 1; x < w; x++) {
			uint32_t d = row[x];
			if (d != lastD) {
				plot(target, xa + x, y0 + i, c);
				lastD = d, lastR = row[x];
			} else {
				row[x] = lastR;
			}
		}
	}
	if (wrote) {
		target->solid = false;
		if (rows && whole) {
			target->rowsGen = target->gen + 1;
		}
	} else if (rows) {
		target->rowsGen = target->gen + 1; /* nothing changed */
	}
}

static int by_number(const void *a, const void *b)
{
	Number x = *(const Number *)a, y = *(const Number *)b;
	return x < y ? -1 : x > y;
}

/* the path's points, fill, matrix and colour transform of Graphics.fillPolygon, read once (both functions below).
   False: nothing to fill (no memory). free_path gives back what it took. */
typedef struct Path {
	Number *pts;
	uint32_t count;
	Number minY, maxY;
	Fill f;
	Number m[6], inv[6], ct[8];
} Path;

static bool read_path(Path *p, As3List *ptsList, As3List *fillList, As3List *mList, As3List *ctList)
{
	memset(p, 0, sizeof *p);
	uint32_t count = ptsList->length;
	p->pts = malloc(sizeof(Number) * (count + 1));
	if (p->pts == NULL) {
		return false;
	}
	p->count = count;
	Number *pts = p->pts;
	for (uint32_t i = 0; i < count; i++)
		pts[i] = num_at(ptsList, (int32_t)i);
	p->minY = INFINITY, p->maxY = -INFINITY;
	for (uint32_t i = 1; i < count; i += 2)
		if (!isnan(pts[i])) {
			if (pts[i] < p->minY) { p->minY = pts[i]; }
			if (pts[i] > p->maxY) { p->maxY = pts[i]; }
		}
	Fill *f = &p->f;
	const char *kind = any_to_str(List_get(fillList, 0));
	if (kind == NULL || !strcmp(kind, "solid")) {
		f->kind = FILL_SOLID;
		f->rgb = (uint32_t)any_to_num(List_get(fillList, 1));
		f->alpha = num_at(fillList, 2);
	} else if (!strcmp(kind, "bitmap")) {
		f->kind = FILL_BITMAP;
		Any b = List_get(fillList, 1);
		f->bitmap = (b.tag == ANY_T_RAW || b.tag == ANY_T_OBJ) ? (const BitmapData *)b.u.p : NULL;
		Any rep = List_get(fillList, 3);
		f->repeat = rep.tag == ANY_T_UNDEF ? true : any_to_bool(rep); /* beginBitmapFill's default: true */
		Number fm[6];
		matrix_of(any_to_obj(List_get(fillList, 2)), fm);
		invert(fm, f->fi);
	} else {
		f->kind = !strcmp(kind, "radial") ? FILL_RADIAL : FILL_LINEAR;
		const As3List *colors = any_to_obj(List_get(fillList, 1)), *alphas = any_to_obj(List_get(fillList, 2)),
			*ratios = any_to_obj(List_get(fillList, 3));
		f->stops = ratios != NULL ? (int32_t)ratios->length : 0;
		f->colors = malloc(sizeof(uint32_t) * (size_t)(f->stops + 1));
		f->alphas = malloc(sizeof(Number) * (size_t)(f->stops + 1));
		f->ratios = malloc(sizeof(Number) * (size_t)(f->stops + 1));
		if (f->colors == NULL || f->alphas == NULL || f->ratios == NULL) {
			f->stops = 0;
		}
		for (int32_t i = 0; i < f->stops; i++) {
			f->colors[i] = (uint32_t)any_to_num(List_get(colors, i));
			f->alphas[i] = num_at(alphas, i);
			f->ratios[i] = num_at(ratios, i);
		}
		Number fm[6];
		matrix_of(any_to_obj(List_get(fillList, 4)), fm);
		invert(fm, f->fi);
	}
	matrix_of(mList, p->m);
	invert(p->m, p->inv);
	for (int i = 0; i < 8; i++)
		p->ct[i] = num_at(ctList, i);
	return true;
}

static void free_path(Path *p)
{
	free(p->f.colors);
	free(p->f.alphas);
	free(p->f.ratios);
	free(p->pts);
}

/* the path is one axis-aligned rectangle (drawRect: 4 corners, maybe the first again) */
static bool is_rect(const Number *pts, uint32_t count)
{
	uint32_t n = count / 2;
	if (count % 2 != 0 || (n != 4 && n != 5)) {
		return false;
	}
	for (uint32_t i = 0; i < count; i++)
		if (!isfinite(pts[i])) {
			return false;
		}
	if (n == 5 && (pts[8] != pts[0] || pts[9] != pts[1])) {
		return false;
	}
	for (uint32_t k = 0; k < 4; k++) {
		uint32_t j = (k + 1) % 4;
		bool sameX = pts[k * 2] == pts[j * 2], sameY = pts[k * 2 + 1] == pts[j * 2 + 1];
		if (sameX == sameY) {
			return false;
		}
	}
	return true;
}

BitmapData *GraphicsRaster_maskLayer(BitmapData *target, int32_t w, int32_t h)
{
	return Gpu_maskLayer(target, w, h);
}

void GraphicsRaster_stageBitmap(BitmapData *bd)
{
	Gpu_stageBitmap(bd);
}

static uint32_t crossings(const Number *pts, uint32_t count, Number cy, Number *xs)
{
	uint32_t nx = 0;
	/* the edges of every subpath, each closed */
	uint32_t s = 0;
	while (s < count) {
		uint32_t e = s;
		while (e < count && !isnan(pts[e]))
			e += 2;
		uint32_t n = (e - s) / 2;
		for (uint32_t k = 0; k < n; k++) {
			Number ax = pts[s + k * 2], ay = pts[s + k * 2 + 1];
			uint32_t j = (k + 1) % n;
			Number bx = pts[s + j * 2], by = pts[s + j * 2 + 1];
			if ((ay <= cy && by > cy) || (by <= cy && ay > cy)) {
				xs[nx++] = ax + (cy - ay) / (by - ay) * (bx - ax);
			}
		}
		s = e + 2;
	}
	qsort(xs, nx, sizeof *xs, by_number);
	return nx;
}

/* Coalesce equal runs of a translucent solid into blended GPU rectangles.
   Bound both work and command count. Validate the entire shape before
   recording anything so a complex path can still use the CPU layer. */
static bool blended_runs(BitmapData *target, const Path *path, bool draw)
{
	if (path->f.kind != FILL_SOLID || path->count < 6 || path->count > 192 ||
		(path->count & 1) || !Gpu_records(target) || target->height > 1024) {
		return false;
	}
	uint32_t color = argb(path->f.rgb, path->f.alpha, path->ct);
	if ((color >> 24) == 255 || is_rect(path->pts, path->count)) {
		return false;
	}
	for (uint32_t i = 0; i < path->count; i++) {
		if (!isfinite(path->pts[i]) || fabs(path->pts[i]) > 1e7) {
			return false;
		}
	}
	struct Span { int x, y, w, h; } runs[48];
	Number xs[98];
	int nr = 0;
	int y0 = (int)ceil(path->minY - 0.5), y1 = (int)as3_floor(path->maxY - 0.5);
	if (y0 < 0) { y0 = 0; }
	if (y1 >= target->height) { y1 = target->height - 1; }
	for (int y = y0; y <= y1; y++) {
		uint32_t nx = crossings(path->pts, path->count, y + 0.5, xs);
		for (uint32_t i = 0; i + 1 < nx; i += 2) {
			int a = (int)ceil(xs[i] - 0.5), b = (int)ceil(xs[i + 1] - 0.5) - 1;
			if (a < 0) { a = 0; }
			if (b >= target->width) { b = target->width - 1; }
			if (a > b) { continue; }
			int w = b - a + 1;
			if (nr && runs[nr - 1].x == a && runs[nr - 1].w == w && runs[nr - 1].y + runs[nr - 1].h == y) {
				runs[nr - 1].h++;
			} else {
				if (nr == 48) { return false; }
				runs[nr++] = (struct Span){a, y, w, 1};
			}
		}
	}
	if (draw) {
		for (int i = 0; i < nr; i++) {
			struct Span r = runs[i];
			Gpu_fillBlend(target, Rectangle_new(r.x, r.y, r.w, r.h), color);
		}
	}
	return true;
}

/* A TEXTURED TRIANGLE ON THE GPU. Papervision3D draws every face as beginBitmapFill, moveTo, lineTo, lineTo, endFill; a scene
   is hundreds of them a frame, and written pixel by pixel on the 3DS they were 90 ms of Big Pixel Racing's 107 (Azahar,
   2026-12-18, the CPU's scan lines cannot do 640x450 pixels a frame at 27 fps). With a recorded target the triangle is one GPU
   command (Gpu_triangle) and the target's own pixels are not written. The corners are the path's points (target pixels);
   the bitmap is read through the fill's matrix, from the corners' target -> bitmap coordinates. draw false: only asks. */
static bool bitmap_triangle(BitmapData *target, const Path *p, bool draw)
{
	const Fill *f = &p->f;
	if (f->kind != FILL_BITMAP || f->bitmap == NULL || (p->count != 6 && p->count != 8) || !Gpu_records(target)) {
		if (draw) {
			Gpu_trianglesRefused[5 + (f->kind == FILL_BITMAP ? (p->count == 6 || p->count == 8 ? 1 : 2) : 0)]++;
		}
		return false;
	}
	if (p->count == 8 && (p->pts[6] != p->pts[0] || p->pts[7] != p->pts[1])) {
		return false; /* moveTo, lineTo, lineTo, lineTo back to the start: the same triangle */
	}
	for (int i = 0; i < 6; i++)
		if (!isfinite(p->pts[i])) {
			return false;
		}
	if (p->ct[4] != 0 || p->ct[5] != 0 || p->ct[6] != 0 || p->ct[7] != 0) {
		return false; /* offsets are not a tint */
	}
	/* target pixel -> bitmap pixel, as bitmap_run_init builds it */
	const Number *bi = f->fi, *inv = p->inv;
	Number to[6] = {bi[0] * inv[0] + bi[2] * inv[1], bi[1] * inv[0] + bi[3] * inv[1], bi[0] * inv[2] + bi[2] * inv[3],
		bi[1] * inv[2] + bi[3] * inv[3], bi[0] * inv[4] + bi[2] * inv[5] + bi[4], bi[1] * inv[4] + bi[3] * inv[5] + bi[5]};
	for (int i = 0; i < 6; i++)
		if (!isfinite(to[i])) {
			return false;
		}
	if (!(fabs(to[0] * to[3] - to[1] * to[2]) > 1e-12)) {
		return false; /* flat: the bitmap is not a picture of the target */
	}
	Number m[6];
	invert(to, m);
	return Gpu_triangle(target, f->bitmap, p->pts, m, p->ct, !f->repeat, draw);
}

/* the scan lines of a path that is a bitmap fill, a solid colour or a gradient (GraphicsRaster_fillPolygon, after the cases the
   GPU or rect_fill take) */
static void scan_fill(BitmapData *target, const Path *path)
{
	Number *pts = path->pts;
	uint32_t count = path->count;
	Number minY = path->minY, maxY = path->maxY;
	Fill f = path->f;
	const Number *inv = path->inv, *ct = path->ct;
	int32_t y0 = (int32_t)ceil(minY - 0.5), y1 = (int32_t)as3_floor(maxY - 0.5);
	if (y0 < 0) { y0 = 0; }
	if (y1 > target->height - 1) { y1 = target->height - 1; }
	Number *xs = malloc(sizeof(Number) * (count / 2 + 2));
	uint32_t solid = f.kind == FILL_SOLID ? argb(f.rgb, f.alpha, ct) : 0;
	Ramp own, *ramp = ramp_of(&own, &f, ct);
	BitmapRun run;
	bitmap_run_init(&run, target, &f, inv, ct);
	for (int32_t y = y0; xs != NULL && y <= y1; y++) {
		Number cy = y + 0.5;
		uint32_t nx = crossings(pts, count, cy, xs);
		for (uint32_t q = 0; q + 1 < nx; q += 2) {
			int32_t xa = (int32_t)ceil(xs[q] - 0.5), xb = (int32_t)ceil(xs[q + 1] - 0.5) - 1;
			if (xa < 0) { xa = 0; }
			if (xb > target->width - 1) { xb = target->width - 1; }
			if (f.kind == FILL_SOLID) {
				if ((solid >> 24) == 255 && xb >= xa) {
					BitmapData_fillRect(target, Rectangle_new(xa, y, xb - xa + 1, 1), solid);
					continue;
				}
				for (int32_t x = xa; x <= xb; x++)
					plot(target, x, y, solid);
			} else if (f.kind != FILL_BITMAP && f.stops > 0) {
				if (xa <= xb) {
					gradient_span(target, y, xa, xb, &f, inv, ramp);
				}
			} else if (run.ok) {
				if (xa <= xb) {
					bitmap_run_span(&run, target, y, xa, xb, ct);
				}
			} else {
				for (int32_t x = xa; x <= xb; x++)
					plot(target, x, y, fill_color(&f, x + 0.5, cy, inv, ct));
			}
		}
	}
	if (run.ok && run.direct) {
		BITMAP_WRITTEN(target);
		target->solid = false;
	}
	free(xs);
}

/* the triangle of a GPUCMD_TRI on the CPU (the reference player of the PC, flash/gpu.c play_one): corners v in dst's pixels, src
   pixel -> dst pixel by m, colour multipliers mul. The scan lines of GraphicsRaster_fillPolygon, a bitmap fill that does not
   repeat */
void GraphicsRaster_triangle(BitmapData *dst, const Number v[6], const BitmapData *src, const Number m[6], const Number mul[4])
{
	Path path;
	memset(&path, 0, sizeof path);
	Number pts[6];
	memcpy(pts, v, sizeof pts);
	path.pts = pts, path.count = 6;
	path.minY = fmin(pts[1], fmin(pts[3], pts[5])), path.maxY = fmax(pts[1], fmax(pts[3], pts[5]));
	path.f.kind = FILL_BITMAP, path.f.bitmap = src, path.f.repeat = false;
	invert(m, path.f.fi); /* the path's own matrix is the identity: target pixel -> bitmap pixel */
	path.m[0] = path.m[3] = path.inv[0] = path.inv[3] = 1;
	path.ct[0] = mul[0], path.ct[1] = mul[1], path.ct[2] = mul[2], path.ct[3] = mul[3];
	BITMAP_PIXELS(dst);
	BITMAP_SETTLE(dst);
	scan_fill(dst, &path);
}

/* GraphicsRaster.recordable (tools/as2c/lib_native): is target recorded for the GPU and is this fill one the GPU
   draws by itself (an opaque colour or a gradient along one axis, over one axis-aligned rectangle)? Then the
   library fills it straight into target (DisplayObject.drawContent) instead of into a layer bitmap of its own
   on the CPU, uploaded every time. Kingdom's Utils.gradientOverlay makes a new Shape at every call: its cache
   layer (288x160) was new, rasterized and uploaded twice a frame while the weather changed (2026-11-27). */
bool GraphicsRaster_recordable(BitmapData *target, As3List *ptsList, As3List *fillList, As3List *mList, As3List *ctList)
{
	if (target == NULL || ptsList == NULL || fillList == NULL || mList == NULL || ctList == NULL || !Gpu_records(target)) {
		return false;
	}
	Path p;
	if (!read_path(&p, ptsList, fillList, mList, ctList)) {
		return false;
	}
	bool ok = blended_runs(target, &p, false) || bitmap_triangle(target, &p, false);
	if (is_rect(p.pts, p.count)) {
		if (p.f.kind == FILL_SOLID) {
			ok = (argb(p.f.rgb, p.f.alpha, p.ct) >> 24) == 255; /* rect_fill: one fillRect */
		} else if (p.f.kind == FILL_LINEAR && Gpu_gradientStripRoom()) {
			int32_t x, y, w, h;
			bool vertical;
			uint32_t *colors = NULL;
			ok = gradient_rect(target, p.pts, p.count, &p.f, p.inv, p.ct, &x, &y, &w, &h, &vertical, &colors);
			free(colors);
		}
	}
	free_path(&p);
	return ok;
}

/* GraphicsRaster.strokeLine (tools/as2c/lib_native): an opaque 1 px segment in a recorded frame. The pixels of
   a Bresenham line repeat after dx/g, dy/g steps (g their greatest common divisor), so one white piece of whole
   periods is made once and drawn along the line in its colour: a few commands. As fillRect runs a slanted line
   was a command every 2 px; Naya's Quest's background grid was 1632 of them a frame, 5 ms of the 17
   (T: @gfx_stroke_tiles). False: not taken (the caller draws the runs) */
#define STROKE_PIECE 128 /* the longer side of a piece: a 128x64 texture for a slope of 1/2 */
#define STROKE_PIECES 8

bool GraphicsRaster_strokeLine(BitmapData *target, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color)
{
	static struct {
		int32_t tx, ty; /* the piece goes from one corner this far */
		BitmapData *white;
	} pieces[STROKE_PIECES];
	static int next;
	if (target == NULL || (color >> 24) != 255 || !Gpu_records(target)) {
		return false;
	}
	int32_t dx = abs(x1 - x0), dy = abs(y1 - y0);
	if (dx < 4 || dy < 4) {
		return false; /* upright, level or nearly so: a few runs */
	}
	int32_t g = dx, rest = dy;
	while (rest != 0) {
		int32_t t = g % rest;
		g = rest, rest = t;
	}
	int32_t px = dx / g, py = dy / g, longer = px > py ? px : py;
	if (longer >= STROKE_PIECE) {
		return false;
	}
	int32_t periods = (STROKE_PIECE - 1) / longer;
	periods = periods > g ? g : periods;
	int32_t sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
	int32_t tx = sx * px * periods, ty = sy * py * periods;
	int32_t w = abs(tx) + 1, h = abs(ty) + 1;
	int32_t ax = tx < 0 ? -tx : 0, ay = ty < 0 ? -ty : 0; /* the piece's first pixel */
	BitmapData *white = NULL;
	for (int i = 0; i < STROKE_PIECES; i++) {
		if (pieces[i].white != NULL && pieces[i].tx == tx && pieces[i].ty == ty) {
			white = pieces[i].white;
		}
	}
	if (white == NULL) {
		white = BitmapData_new(w, h, true, 0);
		BITMAP_PIXELS(white);
		int32_t x = ax, y = ay, ex = abs(tx), ey = -abs(ty), err = ex + ey;
		while (true) { /* the loop of the library's strokeRuns */
			white->pixels[y * w + x] = 0xFFFFFFFFu;
			if (x == ax + tx && y == ay + ty) {
				break;
			}
			int32_t e2 = 2 * err;
			if (e2 >= ey) {
				err += ey, x += sx;
			}
			if (e2 <= ex) {
				err += ex, y += sy;
			}
		}
		white->solid = false;
		pieces[next].tx = tx, pieces[next].ty = ty, pieces[next].white = white;
		next = (next + 1) % STROKE_PIECES;
	}
	BITMAP_PIXELS(white); /* packed while idle: the command needs the pixels */
	float tint[4] = {1, (float)(((color >> 16) & 255) / 255.0), (float)(((color >> 8) & 255) / 255.0), (float)((color & 255) / 255.0)};
	for (int32_t done = 0; done < g; done += periods) {
		int32_t n = g - done < periods ? g - done : periods; /* the last piece: a part of it */
		int32_t endX = ax + sx * px * n, endY = ay + sy * py * n;
		int32_t cx = ax < endX ? ax : endX, cy = ay < endY ? ay : endY;
		int32_t cw = abs(endX - ax) + 1, ch = abs(endY - ay) + 1;
		int32_t atX = x0 + sx * px * done - ax + cx, atY = y0 + sy * py * done - ay + cy;
		if (atX >= target->width || atY >= target->height || atX + cw <= 0 || atY + ch <= 0) {
			continue; /* outside the picture */
		}
		int first = Gpu_list.count;
		if (!Gpu_copyPixels(target, white, Rectangle_new(cx, cy, cw, ch), Point_new(atX, atY), true)) {
			return false;
		}
		Gpu_tintFrom(first, white, tint);
	}
	return true;
}

void GraphicsRaster_fillPolygon(BitmapData *target, As3List *ptsList, As3List *fillList, As3List *mList, As3List *ctList)
{
	FLASH_PROF(FLASH_PROF_SHAPE, target, NULL);
	if (target == NULL || ptsList == NULL || fillList == NULL || mList == NULL || ctList == NULL) {
		return;
	}
	Path path;
	if (!read_path(&path, ptsList, fillList, mList, ctList)) {
		return;
	}
	if (blended_runs(target, &path, true) || bitmap_triangle(target, &path, true)) {
		free_path(&path);
		return;
	}
	Number *pts = path.pts;
	uint32_t count = path.count;
	Number minY = path.minY, maxY = path.maxY;
	Fill f = path.f;
	Number *inv = path.inv, *ct = path.ct;
	/* a gradient rectangle along one axis: on the GPU when the target is recorded (a GPU surface: its CPU pixels
	   are not the picture, so nothing is settled for it); else on the CPU below, counted as a write the GPU can
	   record (recGen), so that a bitmap painted so every frame can become a GPU surface (flash/gpu.c shown) */
	int32_t grx = 0, gry = 0, grw = 0, grh = 0;
	bool grVert = false, grRect = false;
	uint32_t *grColors = NULL;
	if (minY <= maxY && gradient_rect(target, pts, count, &f, inv, ct, &grx, &gry, &grw, &grh, &grVert, &grColors)) {
		grRect = true;
		if (grw <= 0 || grh <= 0 || Gpu_gradientStrip(target, grx, gry, grw, grh, grColors, grVert)) {
			minY = INFINITY; /* done (or covers no pixel) */
		}
	}
	if (minY <= maxY) { /* the CPU fills it: its pixels (a GPU surface without CPU pixels gets none for nothing) */
		BITMAP_SETTLE(target);
	}
	uint32_t gen0 = target->gen;
	if (minY <= maxY && rect_fill(target, pts, count, &f, inv, ct)) {
		minY = INFINITY; /* done: skip the scan lines */
	}
	if (minY <= maxY && grRect && grVert && grColors != NULL && target->pixels != NULL) {
		gradient_rows(target, grx, gry, grw, grh, grColors);
		minY = INFINITY;
	}
	if (minY <= maxY) {
		scan_fill(target, &path);
	}
	if (grRect) {
		target->recGen += target->gen - gen0;
	}
	free(grColors);
	free_path(&path);
}
