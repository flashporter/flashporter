/* The polygon fill of the AS3 library's flash.display.Graphics (tools/as2c/lib/flash/display/Graphics.as)
 * in C: the same scan lines, colours and blending as the AS3 code it replaces (fillPolygon, fillColor,
 * argb, plot), only without a dynamic value per pixel. Gradients go through a 256-entry colour ramp
 * like the Flash Player's (the AS3 code computed every pixel's exact ratio: a colour may differ by one
 * step of the ramp). Kingdom draws a full-screen gradient this way
 * every frame (Utils.gradientOverlay): in AS3 that was 84% of the frame time.
 *
 *   pts  [x0, y0, x1, y1, ...] in target pixels, NaN NaN between subpaths (each subpath closed)
 *   fill ["solid", rgb, alpha] | ["linear" / "radial", colors, alphas, ratios, matrix, spread, focal, linearRGB] |
 *        ["bitmap", bitmapData, matrix, repeat, smooth]      (matrix: [a, b, c, d, tx, ty])
 *   m    shape space -> target;  ct  [redMul, greenMul, blueMul, alphaMul, redOff, greenOff, blueOff, alphaOff]
 * NaN NaN in front of the first point: filled with the non-zero rule (drawPath's winding), else even-odd.
 */
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "../as3/as3rt.h"
#include "../as3/as3rt_internal.h" /* list_reserve_to */
#include "flash.h"
#include "filters.h"
#include "gpu.h" /* Gpu_gradientStrip */

static Number num_at(const As3List *l, int32_t i)
{
	return List_getNum(l, i);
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
	bool smooth; /* ... beginBitmapFill's smooth */
	uint32_t rgb;
	Number alpha;
	const BitmapData *bitmap;
	int32_t stops;
	uint32_t *colors;
	Number *alphas, *ratios;
	int spread;      /* a gradient beyond its box: 0 pad (its last colour), 1 reflect, 2 repeat */
	bool linearRGB;  /* its colours are mixed as light (interpolationMethod "linearRGB"), not as the 0..255 values */
	Number focal;    /* a radial one: where its centre is, -1..1 of the radius along its x axis */
	Number fi[6]; /* shape space -> bitmap / gradient box */
	bool tilted;     /* a bitmap fill of a face of a 3D scene (Stereo_face) ... */
	Number plane[3]; /* ... its right-eye shift at x, y of the shape */
} Fill;

/* Graphics.fillColor: the colour of the fill at target point (px, py); inv: target -> shape space */
/* t in 0..1; NaN (a gradient matrix of NaN or infinities) is 0. (t < 0 ? 0 : t > 1 ? 1 : t) kept NaN, and
   (int32_t)NaN read the ramp far outside its 256 entries (code scan KS-54) */
static inline Number unit01(Number t)
{
	return t > 0 ? (t < 1 ? t : 1) : 0;
}

static bool fill_plane(const As3List *fill, Number plane[3]);

/* where the point (gx, gy) of the gradient box (-819.2 .. 819.2) is between the gradient's two ends, 0..1 */
static inline Number gradient_at(const Fill *f, Number gx, Number gy)
{
	Number t;
	if (f->kind != FILL_RADIAL) {
		t = (gx + 819.2) / 1638.4;
	} else if (f->focal == 0) {
		t = sqrt(gx * gx + gy * gy) / 819.2;
	} else {
		/* the way from the focal point to the point, in parts of the way on to the circle */
		Number x = gx / 819.2 - f->focal, y = gy / 819.2, dd = x * x + y * y, fd = f->focal * x;
		Number on = sqrt(fd * fd + dd * (1 - f->focal * f->focal)) - fd;
		t = on > 1e-12 ? dd / on : dd > 0 ? 1 : 0;
	}
	if (f->spread != 0 && isfinite(t)) {
		if (f->spread == 1) {
			t = fabs(t - 2 * as3_floor(t / 2 + 0.5)); /* there and back */
		} else {
			t -= as3_floor(t);
		}
	}
	return unit01(t);
}

/* the colour k (0..1) of the way from c0 to c1, without alpha */
static uint32_t mix_channel(uint32_t c0, uint32_t c1, Number k, bool light)
{
	if (light) {
		Number a = pow(c0 / 255.0, 2.2), b = pow(c1 / 255.0, 2.2);
		return (uint32_t)round_as3(pow(a * (1 - k) + b * k, 1 / 2.2) * 255);
	}
	return (uint32_t)round_as3(c0 * (1 - k) + c1 * k);
}
static uint32_t mix_rgb(uint32_t c0, uint32_t c1, Number k, bool light)
{
	return (mix_channel((c0 >> 16) & 255, (c1 >> 16) & 255, k, light) << 16) | (mix_channel((c0 >> 8) & 255, (c1 >> 8) & 255, k, light) << 8) |
		mix_channel(c0 & 255, c1 & 255, k, light);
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
	Number ratio = gradient_at(f, gx, gy) * 255;
	if (ratio <= f->ratios[0]) {
		return argb(f->colors[0], f->alphas[0], ct);
	}
	for (int32_t i = 1; i < f->stops; i++)
		if (ratio <= f->ratios[i]) {
			Number span = f->ratios[i] - f->ratios[i - 1];
			Number k = (ratio - f->ratios[i - 1]) / (span > 1e-9 ? span : 1e-9);
			return argb(mix_rgb(f->colors[i - 1], f->colors[i], k, f->linearRGB), f->alphas[i - 1] * (1 - k) + f->alphas[i] * k, ct);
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
	bool linearRGB;
	uint32_t used, made; /* made: another number each time the entry is another gradient */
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
		if (k->stops == f->stops && k->linearRGB == f->linearRGB && memcmp(k->colors, f->colors, n * sizeof(uint32_t)) == 0 && memcmp(k->alphas, f->alphas, n * sizeof(Number)) == 0 &&
			memcmp(k->ratios, f->ratios, n * sizeof(Number)) == 0 && memcmp(k->ct, ct, sizeof k->ct) == 0) {
			k->used = ++rampUses;
			k->ramp.f = f, k->ramp.ct = ct;
			return &k->ramp;
		}
		oldest = k->used < oldest->used ? k : oldest;
	}
	oldest->stops = f->stops, oldest->linearRGB = f->linearRGB;
	memcpy(oldest->colors, f->colors, n * sizeof(uint32_t)), memcpy(oldest->alphas, f->alphas, n * sizeof(Number));
	memcpy(oldest->ratios, f->ratios, n * sizeof(Number)), memcpy(oldest->ct, ct, sizeof oldest->ct);
	oldest->used = ++rampUses, oldest->made = rampUses;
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
					c = argb(mix_rgb(f->colors[s - 1], f->colors[s], k, f->linearRGB), f->alphas[s - 1] * (1 - k) + f->alphas[s] * k, ct);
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

/* a translucent colour over a run of pixels: plot's result is worked out again only where the pixel below is another one than the
   last (a layer is empty nearly everywhere). The target's pixels are there and its own (BITMAP_WRITTEN) */
static void blend_span(BitmapData *target, int32_t y, int32_t xa, int32_t xb, uint32_t c)
{
	uint32_t *row = &target->pixels[(size_t)y * (size_t)target->width];
	uint32_t lastD = 0, lastR = 0;
	bool have = false;
	for (int32_t x = xa; x <= xb; x++) {
		const uint32_t d = row[x];
		if (have && d == lastD) {
			row[x] = lastR;
			continue;
		}
		plot(target, x, y, c);
		lastD = d, lastR = row[x], have = true;
	}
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
	if (f->kind == FILL_LINEAR && f->spread == 0) {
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
			blend_span(target, y, xa, xb, c);
			return;
		}
	}
	for (int32_t x = xa; x <= xb; x++, gx += dgx, gy += dgy) {
		int32_t idx = (int32_t)(gradient_at(f, gx, gy) * 255 + 0.5);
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
	bool packed; /* read from its packed block (from): not unpacked whole for a few triangles (Big Pixel Racing's track) */
	PackedPixels from;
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
	r->packed = f->bitmap->pixels == NULL && f->bitmap->packed != NULL && !f->bitmap->ctPending;
	if (r->packed) {
		r->from = Packed_open(f->bitmap->packed, f->bitmap->width);
	} else {
		BITMAP_SETTLE(f->bitmap);
	}
	if ((f->bitmap->pixels == NULL && !r->packed) || f->bitmap == target) {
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
		uint32_t s0 = r->packed ? Packed_at(&r->from, bx, by) : bd->pixels[(size_t)by * (size_t)bw + (size_t)bx];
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
		out[i] = ramp_at(ramp, (int32_t)(gradient_at(f, bi[0] * sx + bi[2] * sy + bi[4], 0) * 255 + 0.5));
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
	Number few[12]; /* pts of a short path: no malloc */
} Path;

static bool read_path(Path *p, As3List *ptsList, As3List *fillList, As3List *mList, As3List *ctList)
{
	memset(p, 0, offsetof(Path, few));
	uint32_t count = ptsList->length;
	p->pts = count <= sizeof p->few / sizeof p->few[0] ? p->few : malloc(sizeof(Number) * (count + 1));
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
		f->smooth = (fillList->length == 5 || fillList->length == 8) && any_to_bool(List_get(fillList, 4));
		Number fm[6];
		matrix_of(any_to_obj(List_get(fillList, 2)), fm);
		f->bitmap = BitmapData_smallFill(f->bitmap, fm);
		invert(fm, f->fi);
		f->tilted = fill_plane(fillList, f->plane);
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
		if (fillList->length >= 8) {
			f->spread = (int)num_at(fillList, 5);
			f->focal = num_at(fillList, 6);
			f->linearRGB = any_to_bool(List_get(fillList, 7));
		}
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
	if (p->pts != p->few) {
		free(p->pts);
	}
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

Number GraphicsRaster_shownScale(void)
{
	return Gpu_shownScale;
}

void GraphicsRaster_maskDone(BitmapData *layer)
{
	Gpu_maskDone(layer);
}

BitmapData *GraphicsRaster_filterLayer(BitmapData *target, int32_t w, int32_t h)
{
	return Gpu_filterLayer(target, w, h);
}

bool GraphicsRaster_filterAttach(BitmapData *owner, BitmapData *s1, BitmapData *s2)
{
	return Gpu_filterAttach(owner, s1, s2);
}

void GraphicsRaster_filterStep(int32_t step)
{
	Gpu_filterStep = step;
}

void GraphicsRaster_filterDone(BitmapData *owner)
{
	Gpu_filterDone(owner);
}

void GraphicsRaster_filterFree(BitmapData *bd)
{
	Gpu_filterFree(bd);
}

void GraphicsRaster_filterSource(BitmapData *bd)
{
	Gpu_filterSource(bd);
}

BitmapData *GraphicsRaster_smallOf(BitmapData *target)
{
	return BitmapData_smallOf(target);
}

void GraphicsRaster_smallDrawn(BitmapData *target)
{
	target->gen++;
}

static int32_t sheetX, sheetY; /* where the last sheetPart is */
bool GraphicsRaster_sheets(BitmapData *target)
{
	return BitmapData_inParts(target);
}

BitmapData *GraphicsRaster_sheetPart(BitmapData *target, Number l, Number t, Number r, Number b)
{
	return BitmapData_sheetPart(target, l, t, r, b, &sheetX, &sheetY);
}

int32_t GraphicsRaster_sheetX(void)
{
	return sheetX;
}

int32_t GraphicsRaster_sheetY(void)
{
	return sheetY;
}

bool GraphicsRaster_sheetBack(BitmapData *target, BitmapData *part, int32_t x, int32_t y)
{
	return BitmapData_sheetBack(target, part, x, y, true);
}

bool GraphicsRaster_sheetStrip(BitmapData *target, BitmapData *part, int32_t x, int32_t y)
{
	return BitmapData_sheetBack(target, part, x, y, false);
}

void GraphicsRaster_measured(BitmapData *bd)
{
	if (bd != NULL) {
		bd->measured = true;
	}
}

void GraphicsRaster_stageBitmap(BitmapData *bd)
{
	Gpu_stageBitmap(bd);
}

/* FLASH_NO_HITBOX=1: another number each time, so nothing measured is kept (to compare) */
uint32_t GraphicsRaster_displayStamp(void)
{
#if !defined(__3DS__)
	static int off = -1;
	if (off < 0) {
		off = getenv("FLASH_NO_HITBOX") != NULL;
	}
	if (off) {
		as3_shown(NULL);
	}
#endif
	as3_shownRead = as3_displayStamp;
	return as3_displayStamp;
}

As3Object *GraphicsRaster_shownAt(uint32_t stamp)
{
	return (As3Object *)(~as3_shownLog[stamp % AS3_SHOWN_LOG] & ~(uintptr_t)1);
}

uint32_t GraphicsRaster_shownKept(void)
{
	return AS3_SHOWN_LOG;
}

int32_t GraphicsRaster_shownKind(uint32_t stamp)
{
	const uintptr_t p = ~as3_shownLog[stamp % AS3_SHOWN_LOG];
	return p == 0 ? 0 : p == AS3_SHOWN_GONE ? 3 : (p & 1) != 0 ? 2 : 1;
}

void GraphicsRaster_shownChildren(const void *container)
{
	as3_shown_in(container);
}

/* THE OUTLINE OF A CONTAINER'S CONTENT (DisplayObjectContainer.addBounds): corners of everything in it, in its own space, x and y in turn
   in a list of plain Numbers. The box of a set of points through any matrix is the box of the points at its rim, so with many of them only
   their convex hull is kept: the answer is the same one, whatever turns or scales the container */
As3List *GraphicsRaster_pointsNew(void)
{
	As3List *l = List_newNums();
	l->compact = 2; /* doubles from the start: the functions here write the items themselves */
	return l;
}

void GraphicsRaster_pointsClear(As3List *points)
{
	points->length = 0;
}

static Number *points_more(As3List *to, uint32_t numbers)
{
	const uint32_t at = to->length;
	list_reserve_to(to, at + numbers, false);
	to->length = at + numbers;
	return (Number *)(void *)to->items + at;
}

void GraphicsRaster_pointsAdd(As3List *to, const As3List *from, Number a, Number b, Number c, Number d, Number tx, Number ty)
{
	const uint32_t n = from->length;
	Number *out = points_more(to, n);
	const Number *in = (const Number *)(const void *)from->items;
	for (uint32_t i = 0; i + 1 < n; i += 2) {
		out[i] = a * in[i] + c * in[i + 1] + tx;
		out[i + 1] = b * in[i] + d * in[i + 1] + ty;
	}
}

void GraphicsRaster_pointsCorners(As3List *to, Number l, Number t, Number r, Number bo, Number a, Number b, Number c, Number d, Number tx, Number ty)
{
	Number *p = points_more(to, 8);
	p[0] = a * l + c * t + tx, p[1] = b * l + d * t + ty;
	p[2] = a * r + c * t + tx, p[3] = b * r + d * t + ty;
	p[4] = a * l + c * bo + tx, p[5] = b * l + d * bo + ty;
	p[6] = a * r + c * bo + tx, p[7] = b * r + d * bo + ty;
}

typedef struct { Number x, y; } HullPoint;
static int hull_order(const void *a, const void *b)
{
	const HullPoint *p = a, *q = b;
	return p->x != q->x ? (p->x < q->x ? -1 : 1) : p->y != q->y ? (p->y < q->y ? -1 : 1) : 0;
}

static bool hull_turns(const HullPoint *o, const HullPoint *a, const HullPoint *b)
{
	return (a->x - o->x) * (b->y - o->y) - (a->y - o->y) * (b->x - o->x) > 0;
}

/* MOST POINTS LIE FAR INSIDE and are left out before the rest is put in order: those within the polygon of the outermost points in eight
   directions. One look at each, instead of ten comparisons through a function: Alter asks for the boxes of its 19 sections of up to
   1085 points in every frame, something moves in each, and ordering them was a third of the frame (Azahar, 2026-12-24; check @few_points).
   Returns how many are left, in their order. One on the rim or nearly on it stays */
static uint32_t hull_inner(HullPoint *p, uint32_t n)
{
	enum { WAYS = 8 };
	static const Number way[WAYS][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}}; /* one turn */
	HullPoint far[WAYS], rim[WAYS];
	Number most[4], least[4];
	uint32_t mostAt[4] = {0}, leastAt[4] = {0};
	for (int k = 0; k < 4; k++) {
		most[k] = least[k] = p[0].x * way[k][0] + p[0].y * way[k][1];
	}
	for (uint32_t i = 1; i < n; i++) {
		const Number v[4] = {p[i].x, p[i].x + p[i].y, p[i].y, p[i].y - p[i].x};
		for (int k = 0; k < 4; k++) {
			if (v[k] > most[k]) {
				most[k] = v[k], mostAt[k] = i;
			} else if (v[k] < least[k]) {
				least[k] = v[k], leastAt[k] = i;
			}
		}
	}
	int sides = 0;
	for (int k = 0; k < WAYS; k++) {
		far[k] = p[k < 4 ? mostAt[k] : leastAt[k - 4]];
		if (sides == 0 || far[k].x != rim[sides - 1].x || far[k].y != rim[sides - 1].y) {
			rim[sides++] = far[k];
		}
	}
	while (sides > 1 && rim[sides - 1].x == rim[0].x && rim[sides - 1].y == rim[0].y) {
		sides--;
	}
	if (sides < 3) {
		return n;
	}
	const Number across = (most[0] - least[0]) + (most[2] - least[2]), near = across * across * 1e-9; /* (what rounding may do) */
	Number ex[WAYS], ey[WAYS], e0[WAYS]; /* ex * y - ey * x > e0: inside of this side */
	for (int k = 0; k < sides; k++) {
		const HullPoint *a = &rim[k], *b = &rim[k + 1 < sides ? k + 1 : 0];
		ex[k] = b->x - a->x, ey[k] = b->y - a->y;
		e0[k] = ex[k] * a->y - ey[k] * a->x + near;
	}
	uint32_t left = 0;
	for (uint32_t i = 0; i < n; i++) {
		int k = 0;
		while (k < sides && ex[k] * p[i].y - ey[k] * p[i].x > e0[k]) {
			k++;
		}
		if (k < sides) {
			p[left++] = p[i];
		}
	}
	return left;
}

void GraphicsRaster_pointsFew(As3List *points)
{
	enum { FEW = 24 }; /* so many are kept as they are */
	uint32_t n = points->length / 2;
	if (n <= FEW) {
		return;
	}
	HullPoint *p = (HullPoint *)(void *)points->items;
	for (uint32_t i = 0; i < n; i++) {
		if (!isfinite(p[i].x) || !isfinite(p[i].y)) {
			return; /* (nothing can be said about it: all are kept) */
		}
	}
	n = hull_inner(p, n);
	points->length = 2 * n;
	if (n <= FEW) {
		return;
	}
	HullPoint *h = malloc(sizeof *h * (2 * (size_t)n + 1));
	if (h == NULL) {
		return;
	}
	qsort(p, n, sizeof *p, hull_order);
	uint32_t k = 0;
	for (uint32_t i = 0; i < n; i++) { /* the lower rim */
		while (k >= 2 && !hull_turns(&h[k - 2], &h[k - 1], &p[i])) {
			k--;
		}
		h[k++] = p[i];
	}
	const uint32_t low = k + 1;
	for (uint32_t i = n - 1; i-- > 0;) { /* the upper one */
		while (k >= low && !hull_turns(&h[k - 2], &h[k - 1], &p[i])) {
			k--;
		}
		h[k++] = p[i];
	}
	k = k > 1 ? k - 1 : k; /* (its last point is the first) */
	memcpy(p, h, sizeof *p * k);
	points->length = 2 * k;
	free(h);
}

static Number pointsBox[4];
bool GraphicsRaster_pointsBox(const As3List *points, Number a, Number b, Number c, Number d, Number tx, Number ty)
{
	const uint32_t n = points->length;
	if (n < 2) {
		return false;
	}
	const Number *in = (const Number *)(const void *)points->items;
	Number l = a * in[0] + c * in[1] + tx, t = b * in[0] + d * in[1] + ty, r = l, bo = t;
	bool none = l != l || t != t;
	for (uint32_t i = 2; i + 1 < n; i += 2) {
		const Number x = a * in[i] + c * in[i + 1] + tx, y = b * in[i] + d * in[i + 1] + ty;
		l = x < l ? x : l, r = x > r ? x : r;
		t = y < t ? y : t, bo = y > bo ? y : bo;
		none |= x != x || y != y;
	}
	if (none) { /* a place that is no number: Math.min and Math.max as DisplayObject.accPoint has them */
		l = r = a * in[0] + c * in[1] + tx, t = bo = b * in[0] + d * in[1] + ty;
		for (uint32_t i = 2; i + 1 < n; i += 2) {
			const Number x = a * in[i] + c * in[i + 1] + tx, y = b * in[i] + d * in[i + 1] + ty;
			l = Math_min(l, x), r = Math_max(r, x), t = Math_min(t, y), bo = Math_max(bo, y);
		}
	}
	pointsBox[0] = l, pointsBox[1] = t, pointsBox[2] = r, pointsBox[3] = bo;
	return true;
}

Number GraphicsRaster_boxL(void) { return pointsBox[0]; }
Number GraphicsRaster_boxT(void) { return pointsBox[1]; }
Number GraphicsRaster_boxR(void) { return pointsBox[2]; }
Number GraphicsRaster_boxB(void) { return pointsBox[3]; }

/* WHERE A FILLED PATH'S EDGES CROSS THE MIDDLES OF ITS ROWS, one row after the other. Each row went through every edge of the
   path and sorted what it found: 500 corners over 400 rows were 200,000 looks for a few crossings a row. Now an edge is looked
   at in its own rows alone, and the edges of a row stay in the order that they had in the row above. The numbers are worked out
   as before, so the pixels are the same (test @scan_edges). The idea, not the code, is that of FreeType's smooth rasterizer,
   which sammycage/plutovg fills its paths with: each edge brings its cells to the rows, no row asks the edges. */
typedef struct WalkEdge {
	Number ax, ay, bx, by;
	int32_t last, next; /* its last row; the next edge that begins in the same row (-1: none) */
} WalkEdge;
typedef struct WalkHere { /* an edge in the row of now */
	Number x;
	int32_t edge;
} WalkHere;
typedef struct Walk {
	WalkEdge *edge;
	WalkHere *here;
	int32_t *begin; /* a row's first edge, from row y0 on */
	Number *xs;     /* the row's crossings, in pairs */
	int32_t y0, y1, n;
	bool nonZero;
} Walk;

/* rows y0 to y1 of a path (a NaN pair in front: the non-zero rule). False: no memory; walk_end in any case */
static bool walk_begin(Walk *w, const Number *pts, uint32_t count, int32_t y0, int32_t y1)
{
	memset(w, 0, sizeof *w);
	w->y0 = y0, w->y1 = y1;
	w->nonZero = count > 0 && isnan(pts[0]);
	if (y1 < y0) {
		return true;
	}
	const size_t rows = (size_t)(y1 - y0) + 1, most = count / 2 + 1;
	w->edge = malloc(most * (sizeof *w->edge + sizeof *w->here + sizeof *w->xs) + 2 * sizeof *w->xs + rows * sizeof *w->begin);
	if (w->edge == NULL) {
		return false;
	}
	w->here = (WalkHere *)(w->edge + most);
	w->xs = (Number *)(w->here + most);
	w->begin = (int32_t *)(w->xs + most + 2);
	for (size_t i = 0; i < rows; i++) {
		w->begin[i] = -1;
	}
	int32_t made = 0;
	/* the edges of every subpath, each closed */
	for (uint32_t s = 0, e; s + 1 < count; s = e + 2) {
		for (e = s; e + 1 < count && !isnan(pts[e]);) {
			e += 2;
		}
		for (uint32_t k = s; k < e; k += 2) {
			const uint32_t j = k + 2 < e ? k + 2 : s;
			const Number ay = pts[k + 1], by = pts[j + 1];
			if (!(ay < by || by < ay)) {
				continue; /* level (or no number) */
			}
			/* the rows whose middle is at the upper end or below it, and above the lower end */
			const Number from = fmax(ceil((ay < by ? ay : by) - 0.5), y0), to = fmin(ceil((ay < by ? by : ay) - 0.5) - 1, y1);
			if (!(from <= to)) {
				continue;
			}
			const int32_t row = (int32_t)from - y0;
			w->edge[made] = (WalkEdge){pts[k], ay, pts[j], by, (int32_t)to, w->begin[row]};
			w->begin[row] = made++;
		}
	}
	return true;
}

/* the next row's crossings from left to right (call it for every row from y0 on): xs in pairs, the pixels between two are inside */
static uint32_t walk_row(Walk *w, int32_t y)
{
	const Number cy = y + 0.5;
	int32_t n = 0;
	for (int32_t i = 0; i < w->n; i++) {
		if (w->edge[w->here[i].edge].last >= y) {
			w->here[n++].edge = w->here[i].edge;
		}
	}
	for (int32_t e = w->begin[y - w->y0]; e >= 0; e = w->edge[e].next) {
		w->here[n++].edge = e;
	}
	w->n = n;
	for (int32_t i = 0; i < n; i++) {
		const int32_t at = w->here[i].edge;
		const WalkEdge *e = &w->edge[at];
		const Number x = e->ax + (cy - e->ay) / (e->by - e->ay) * (e->bx - e->ax);
		int32_t k = i;
		while (k > 0 && w->here[k - 1].x > x) {
			w->here[k] = w->here[k - 1], k--;
		}
		w->here[k].x = x, w->here[k].edge = at;
	}
	uint32_t nx = 0;
	int round = 0;
	for (int32_t i = 0; i < n; i++) {
		if (w->nonZero) { /* the ends of what some subpath goes round more often one way than the other */
			const WalkEdge *e = &w->edge[w->here[i].edge];
			const int was = round;
			round += e->by > e->ay ? 1 : -1;
			if ((was == 0) == (round == 0)) {
				continue;
			}
		}
		w->xs[nx++] = w->here[i].x;
	}
	return nx;
}

static void walk_end(Walk *w)
{
	free(w->edge);
}

/* The runs of equal rows of a filled path. REMEMBERED: each translucent shape is asked about (GraphicsRaster_recordable)
   and then drawn, and many stand where they stood in the last frame: working the rows out each time was the largest single
   piece of Super Mario 63's frame (6 %, Azahar 2026-12-22). The key is all that the runs come from: the points in target
   pixels and the target's size. More than RUNS_MOST rectangles: not drawn this way (n = -1), remembered too */
#define RUNS_MOST 48
#define RUNS_POINTS 192
typedef struct ShapeRuns {
	int32_t width, height;
	uint32_t count, hash;
	int n;
	struct Span { int x, y, w, h; } at[RUNS_MOST];
	Number pts[RUNS_POINTS];
} ShapeRuns;
uint32_t GraphicsRaster_runsWorked; /* how many times they were worked out (@gfx_stroke_tiles) */

static void runs_work(ShapeRuns *r, const Path *path)
{
	Walk walk;
	GraphicsRaster_runsWorked++;
	r->n = 0;
	int y0 = (int)ceil(path->minY - 0.5), y1 = (int)as3_floor(path->maxY - 0.5);
	if (y0 < 0) { y0 = 0; }
	if (y1 >= r->height) { y1 = r->height - 1; }
	if (!walk_begin(&walk, path->pts, path->count, y0, y1)) {
		r->n = -1;
	}
	const Number *xs = walk.xs;
	for (int y = y0; r->n >= 0 && y <= y1; y++) {
		uint32_t nx = walk_row(&walk, y);
		for (uint32_t i = 0; i + 1 < nx; i += 2) {
			int a = (int)ceil(xs[i] - 0.5), b = (int)ceil(xs[i + 1] - 0.5) - 1;
			if (a < 0) { a = 0; }
			if (b >= r->width) { b = r->width - 1; }
			if (a > b) { continue; }
			int w = b - a + 1;
			struct Span *last = r->n ? &r->at[r->n - 1] : NULL;
			if (last != NULL && last->x == a && last->w == w && last->y + last->h == y) {
				last->h++;
			} else {
				if (r->n == RUNS_MOST) {
					r->n = -1;
					break;
				}
				r->at[r->n++] = (struct Span){a, y, w, 1};
			}
		}
	}
	walk_end(&walk);
}

static const ShapeRuns *runs_of(const BitmapData *target, const Path *path)
{
	static AS3_PLAIN ShapeRuns kept[16];
	static uint32_t next;
	size_t bytes = path->count * sizeof *path->pts;
	uint32_t hash = 2166136261u;
	const uint32_t *words = (const uint32_t *)path->pts;
	for (size_t i = 0; i < bytes / 4; i++) {
		hash = (hash ^ words[i]) * 16777619u;
	}
	for (int i = 0; i < 16; i++) {
		ShapeRuns *r = &kept[i];
		if (r->hash == hash && r->count == path->count && r->width == target->width && r->height == target->height &&
			memcmp(r->pts, path->pts, bytes) == 0) {
			return r;
		}
	}
	ShapeRuns *r = &kept[next++ % 16];
	r->hash = hash, r->count = path->count, r->width = target->width, r->height = target->height;
	memcpy(r->pts, path->pts, bytes);
	runs_work(r, path);
	return r;
}

/* Coalesce equal runs of a translucent solid into blended GPU rectangles.
   Bound both work and command count. Validate the entire shape before
   recording anything so a complex path can still use the CPU layer. */
static bool blended_runs(BitmapData *target, const Path *path, bool draw)
{
	if (path->f.kind != FILL_SOLID || path->count < 6 || path->count > RUNS_POINTS ||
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
	const ShapeRuns *runs = runs_of(target, path);
	if (runs->n < 0) {
		return false;
	}
	if (draw) {
		for (int i = 0; i < runs->n; i++) {
			struct Span r = runs->at[i];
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
static bool triangle_map(const Number bi[6], const Number inv[6], Number m[6]);

/* Graphics.beginBitmapFill: the plane of shifts of the face that is drawn now goes behind the fill's parts (flash.h Stereo_face) */
void GraphicsRaster_face(As3List *fill)
{
	float plane[3];
	if (Stereo_faceNow(plane)) {
		for (int i = 0; i < 3; i++) {
			List_push(fill, any_num(plane[i]));
		}
	}
}
static bool fill_plane(const As3List *fill, Number plane[3])
{
	if (fill->length < 7) {
		return false;
	}
	for (int i = 0; i < 3; i++) {
		plane[i] = List_getNum(fill, (int32_t)fill->length - 3 + i);
	}
	return true;
}
/* the plane in the target's pixels (inv: target -> shape) */
static void plane_to_target(const Number p[3], const Number inv[6], float tilt[3])
{
	tilt[0] = (float)(p[0] * inv[0] + p[1] * inv[1]), tilt[1] = (float)(p[0] * inv[2] + p[1] * inv[3]);
	tilt[2] = (float)(p[0] * inv[4] + p[1] * inv[5] + p[2]);
	if (!isfinite(tilt[0]) || !isfinite(tilt[1]) || !isfinite(tilt[2])) {
		tilt[0] = tilt[1] = tilt[2] = 0;
	}
}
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
	Number m[6];
	if (!triangle_map(f->fi, p->inv, m)) {
		return false;
	}
	float tilt[3];
	if (f->tilted) {
		plane_to_target(f->plane, p->inv, tilt);
	}
	return Gpu_triangle(target, f->bitmap, p->pts, m, p->ct, !f->repeat, f->tilted ? tilt : NULL, draw);
}

/* bitmap pixel -> target pixel (m) of a bitmap fill: bi: shape -> bitmap, inv: target -> shape. False: not usable */
static bool triangle_map(const Number bi[6], const Number inv[6], Number m[6])
{
	/* target pixel -> bitmap pixel, as bitmap_run_init builds it */
	Number to[6] = {bi[0] * inv[0] + bi[2] * inv[1], bi[1] * inv[0] + bi[3] * inv[1], bi[0] * inv[2] + bi[2] * inv[3],
		bi[1] * inv[2] + bi[3] * inv[3], bi[0] * inv[4] + bi[2] * inv[5] + bi[4], bi[1] * inv[4] + bi[3] * inv[5] + bi[5]};
	for (int i = 0; i < 6; i++)
		if (!isfinite(to[i])) {
			return false;
		}
	if (!(fabs(to[0] * to[3] - to[1] * to[2]) > 1e-12)) {
		return false; /* flat: the bitmap is not a picture of the target */
	}
	invert(to, m);
	return true;
}

#define RECT_NEAR 1e-3
/* A RECTANGLE FILLED WITH A BITMAP, upright and with nothing of it beyond the bitmap when the fill repeats: one picture
   (BitmapData.draw with a clip), not pixels. Time 4 Cat composes its frame in a 640x480 bitmap and shows it with
   beginBitmapFill, drawRect: every pixel of it was written by the CPU at every frame, and the bitmap itself stayed on the
   CPU as well, for nothing the GPU knew showed it (219 ms a frame in Azahar, 2026-12-23; T: @gfx_bitmap_rect). m: where the
   bitmap's picture is that the rectangle shows; mirrored ones have a negative m[0] or m[3] */
static bool bitmap_rect_map(const BitmapData *target, const Path *p, Number m[6])
{
	const Fill *f = &p->f;
	if (f->kind != FILL_BITMAP || f->bitmap == NULL || f->tilted || f->bitmap == target || !is_rect(p->pts, p->count)) {
		return false;
	}
	if (p->ct[4] != 0 || p->ct[5] != 0 || p->ct[6] != 0 || p->ct[7] != 0) {
		return false; /* (as the triangles) */
	}
	if (!triangle_map(f->fi, p->inv, m) || fabs(m[1]) > 1e-9 || fabs(m[2]) > 1e-9 || fabs(m[0]) < 1e-9 || fabs(m[3]) < 1e-9) {
		return false;
	}
	if (!f->repeat) {
		return true;
	}
	/* the copy that the rectangle's first corner lies in; all of the rectangle must */
	for (int a = 0; a < 2; a++) {
		const Number from = fmin(p->pts[a], p->pts[4 + a]), to = fmax(p->pts[a], p->pts[4 + a]);
		const Number k = m[a * 3], size = fabs(k) * (a == 0 ? f->bitmap->width : f->bitmap->height);
		Number first = k > 0 ? m[4 + a] : m[4 + a] - size;
		first += floor((from - first + RECT_NEAR) / size) * size;
		if (to > first + size + RECT_NEAR) {
			return false; /* more than one is seen */
		}
		m[4 + a] = k > 0 ? first : first + size;
	}
	return true;
}

/* draw false: only asks */
static bool bitmap_rect(BitmapData *target, const Path *p, bool draw)
{
	const Fill *f = &p->f;
	Number m[6];
	if (!Gpu_records(target) || !bitmap_rect_map(target, p, m)) {
		return false;
	}
	if (!draw) {
		return true;
	}
	Number x0 = fmin(p->pts[0], p->pts[4]), x1 = fmax(p->pts[0], p->pts[4]);
	Number y0 = fmin(p->pts[1], p->pts[5]), y1 = fmax(p->pts[1], p->pts[5]);
	/* the bitmap's own rectangle in the target */
	const Number ex = m[4] + m[0] * f->bitmap->width, ey = m[5] + m[3] * f->bitmap->height;
	const Number bx0 = fmin(m[4], ex), by0 = fmin(m[5], ey), bx1 = fmax(m[4], ex), by1 = fmax(m[5], ey), near = RECT_NEAR;
	Matrix to = {m[0], 0, 0, m[3], m[4], m[5]};
	ColorTransform tint = {.redMultiplier = p->ct[0], .greenMultiplier = p->ct[1], .blueMultiplier = p->ct[2], .alphaMultiplier = p->ct[3]};
	bool plain = p->ct[0] == 1 && p->ct[1] == 1 && p->ct[2] == 1 && p->ct[3] == 1;
	/* the pixels whose middle is inside, as the scan lines count them */
	Number cx0 = ceil(x0 - 0.5), cy0 = ceil(y0 - 0.5);
	Rectangle clip = Rectangle_new(cx0, cy0, ceil(x1 - 0.5) - cx0, ceil(y1 - 0.5) - cy0);
	bool whole = x0 <= bx0 + near && y0 <= by0 + near && x1 >= bx1 - near && y1 >= by1 - near;
	if (whole || (clip.width > 0 && clip.height > 0)) {
		BitmapData_draw(target, (BitmapData *)f->bitmap, &to, plain ? NULL : &tint, NULL, whole ? NULL : &clip, f->smooth);
	}
	return true;
}

/* A translucent rectangle of one colour: one blended command. Time 4 Cat's fade between two screens is a white rectangle over the
   stage with another alpha at every frame: a layer of 640x480 filled on the CPU and uploaded each time, 270 to 530 ms
   (Azahar, 2026-12-23; T: @gfx_bitmap_rect). draw false: only asks. */
static bool blended_rect(BitmapData *target, const Path *p, bool draw)
{
	if (p->f.kind != FILL_SOLID || !Gpu_records(target) || !is_rect(p->pts, p->count)) {
		return false;
	}
	uint32_t color = argb(p->f.rgb, p->f.alpha, p->ct);
	if ((color >> 24) == 255) {
		return false; /* rect_fill: a fillRect */
	}
	/* the pixels whose middle is inside, as the scan lines count them, on the target */
	Number x0 = fmax(ceil(fmin(p->pts[0], p->pts[4]) - 0.5), 0), x1 = fmin(ceil(fmax(p->pts[0], p->pts[4]) - 0.5), target->width);
	Number y0 = fmax(ceil(fmin(p->pts[1], p->pts[5]) - 0.5), 0), y1 = fmin(ceil(fmax(p->pts[1], p->pts[5]) - 0.5), target->height);
	if (draw && (color >> 24) != 0 && x1 > x0 && y1 > y0) {
		Gpu_fillBlend(target, Rectangle_new(x0, y0, x1 - x0, y1 - y0), color);
	}
	return true;
}

/* GraphicsRaster.triangles (tools/as2c/lib_native): A WHOLE SCENE OF TEXTURED TRIANGLES. When every path of a Graphics is a
   triangle of a bitmap fill that the GPU takes (bitmap_triangle), all of them are recorded here and the answer is true;
   else nothing is drawn. Asked path by path and then drawn path by path in AS3, each time with its lists read and its
   numbers worked out again, Big Pixel Racing's title (1000 faces) took 129 ms a frame and a race 9 of the 24 (Azahar,
   2026-12-22). The numbers are the same ones in the same order: the picture is the same (@gfx_triangle_scene) */
bool GraphicsRaster_triangles(BitmapData *target, As3List *paths, As3List *mList, As3List *ctList)
{
	static GpuTriangle *scene; /* kept: grown to the largest scene */
	static uint32_t room;
	if (target == NULL || paths == NULL || mList == NULL || ctList == NULL || paths->length == 0 || !Gpu_records(target)) {
		return false;
	}
	Number m[6], inv[6], ct[8];
	matrix_of(mList, m);
	invert(m, inv);
	for (int i = 0; i < 8; i++) {
		ct[i] = List_getNum(ctList, i);
	}
	if (!isfinite(ct[0]) || !isfinite(ct[1]) || !isfinite(ct[2]) || !isfinite(ct[3]) || ct[4] != 0 || ct[5] != 0 || ct[6] != 0 || ct[7] != 0) {
		return false; /* offsets are not a tint */
	}
	uint32_t made = 0;
	for (uint32_t p = 0; p < paths->length; p++) {
		const As3List *path = any_to_obj(List_get(paths, (int32_t)p));
		if (path == NULL || !any_is_null(List_get(path, 1))) {
			return false;
		}
		const As3List *fill = any_to_obj(List_get(path, 0)), *at = any_to_obj(List_get(path, 2));
		if (fill == NULL) {
			continue; /* neither filled nor stroked: draws nothing */
		}
		if (at == NULL || (at->length != 6 && at->length != 8)) {
			return false;
		}
		const char *kind = any_to_str(List_get(fill, 0));
		if (kind == NULL || strcmp(kind, "bitmap") != 0) {
			return false;
		}
		Number v[8];
		for (uint32_t i = 0; i + 1 < at->length; i += 2) {
			Number x = List_getNum(at, (int32_t)i), y = List_getNum(at, (int32_t)i + 1);
			v[i] = m[0] * x + m[2] * y + m[4], v[i + 1] = m[1] * x + m[3] * y + m[5];
		}
		if (at->length == 8 && (v[6] != v[0] || v[7] != v[1])) {
			return false;
		}
		Any b = List_get(fill, 1), rep = List_get(fill, 3);
		const BitmapData *bitmap = (b.tag == ANY_T_RAW || b.tag == ANY_T_OBJ) ? (const BitmapData *)b.u.p : NULL;
		const As3List *fmList = any_to_obj(List_get(fill, 2));
		bool repeat = rep.tag == ANY_T_UNDEF ? true : any_to_bool(rep);
		Number fm[6], fi[6], map[6];
		if (bitmap == NULL || fmList == NULL) {
			return false;
		}
		matrix_of(fmList, fm);
		bitmap = BitmapData_smallFill(bitmap, fm);
		invert(fm, fi);
		if (made == room) {
			uint32_t more = room == 0 ? 128 : room * 2;
			GpuTriangle *grown = realloc(scene, more * sizeof *grown);
			if (grown == NULL) {
				return false;
			}
			scene = grown, room = more;
		}
		if (!triangle_map(fi, inv, map) || !Gpu_triangleAsk(target, bitmap, v, map, !repeat, &scene[made])) {
			return false;
		}
		Number plane[3];
		if (fill_plane(fill, plane)) {
			plane_to_target(plane, inv, scene[made].tilt);
		}
		made++;
	}
	for (uint32_t i = 0; i < made; i++) {
		Gpu_triangleDraw(target, &scene[i], ct);
	}
	return true;
}

#include "raster_polygons.h"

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
	Walk walk;
	const bool walks = walk_begin(&walk, pts, count, y0, y1);
	const Number *xs = walk.xs;
	uint32_t solid = f.kind == FILL_SOLID ? argb(f.rgb, f.alpha, ct) : 0;
	Ramp own, *ramp = ramp_of(&own, &f, ct);
	BitmapRun run;
	bitmap_run_init(&run, target, &f, inv, ct);
	/* (a recorded target may take a single pixel as a command: plot alone) */
	const bool spans = f.kind == FILL_SOLID && (solid >> 24) != 0 && (solid >> 24) != 255 && target->pixels != NULL && !Gpu_records(target);
	if (spans && minY <= maxY) {
		const uint32_t before = target->gen;
		BITMAP_WRITTEN(target);
		target->solid = false;
		BitmapData_changedIn(target, before, 0, 0, 0, 0); /* (no pixel yet: GraphicsRaster_fillPolygon tells the whole path's box) */
	}
	for (int32_t y = y0; walks && y <= y1; y++) {
		Number cy = y + 0.5;
		uint32_t nx = walk_row(&walk, y);
		for (uint32_t q = 0; q + 1 < nx; q += 2) {
			int32_t xa = (int32_t)ceil(xs[q] - 0.5), xb = (int32_t)ceil(xs[q + 1] - 0.5) - 1;
			if (xa < 0) { xa = 0; }
			if (xb > target->width - 1) { xb = target->width - 1; }
			if (f.kind == FILL_SOLID) {
				if ((solid >> 24) == 255 && xb >= xa) {
					BitmapData_fillRect(target, Rectangle_new(xa, y, xb - xa + 1, 1), solid);
					continue;
				}
				if (spans && xa <= xb) {
					blend_span(target, y, xa, xb, solid);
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
	walk_end(&walk);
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
	bool ok = blended_runs(target, &p, false) || bitmap_triangle(target, &p, false) || bitmap_rect(target, &p, false) || blended_rect(target, &p, false);
	if (is_rect(p.pts, p.count)) {
		if (p.f.kind == FILL_SOLID) {
			ok = true; /* an opaque one: rect_fill, one fillRect */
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

static void polygon_paint(BitmapData *target, Path *path)
{
	Number filled[6];
	const bool picture = bitmap_rect_map(target, path, filled);
	if (picture) {
		(void)Gpu_canvasFirst(target); /* (the first thing drawn into a canvas may be a fill) */
	}
	if (blended_runs(target, path, true) || bitmap_triangle(target, path, true) || bitmap_rect(target, path, true) ||
		blended_rect(target, path, true)) {
		return;
	}
	Number *pts = path->pts;
	uint32_t count = path->count;
	Number minY = path->minY, maxY = path->maxY;
	Fill f = path->f;
	Number *inv = path->inv, *ct = path->ct;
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
		scan_fill(target, path);
	}
	if (grRect || picture) { /* (a canvas that is not on the GPU yet: this is no reason to keep it from it) */
		target->recGen += target->gen - gen0;
	}
	if (target->gen != gen0 && path->minY <= path->maxY) {
		Number x0 = INFINITY, x1 = -INFINITY;
		for (uint32_t i = 0; i + 1 < count; i += 2) {
			x0 = pts[i] < x0 ? pts[i] : x0, x1 = pts[i] > x1 ? pts[i] : x1;
		}
		const Number w = target->width, h = target->height;
		if (x0 <= x1) {
			BitmapData_changedIn(target, gen0, (int32_t)fmax(0, fmin(x0 - 1, w)), (int32_t)fmax(0, fmin(path->minY - 1, h)),
				(int32_t)fmax(0, fmin(x1 + 2, w)), (int32_t)fmax(0, fmin(path->maxY + 2, h)));
		}
	}
	free(grColors);
}

/* A SHAPE AS NUMBERS, for the recipe of a picture that nobody has looked at (flash/bitmap_recipe.h): all of a Path but the picture it is filled with */
enum { SHAPE_HEAD = 37, SHAPE_MOST = 600 };
static bool shape_keep(BitmapData *target, const Path *p)
{
	static AS3_PLAIN Number v[SHAPE_MOST];
	const Fill *f = &p->f;
	const size_t count = SHAPE_HEAD + p->count + 3u * (size_t)f->stops;
	if (count > SHAPE_MOST || f->tilted || (f->kind == FILL_BITMAP && f->bitmap == NULL) || !BitmapData_recipeReady(target)) {
		return false;
	}
	const Number head[11] = {f->kind, f->repeat, f->smooth, f->rgb, f->alpha, f->stops, f->spread, f->linearRGB, f->focal, p->minY, p->maxY};
	Number *to = v;
	memcpy(to, head, sizeof head), to += 11;
	memcpy(to, f->fi, sizeof f->fi), to += 6;
	memcpy(to, p->inv, sizeof p->inv), to += 6;
	memcpy(to, p->m, sizeof p->m), to += 6;
	memcpy(to, p->ct, sizeof p->ct), to += 8;
	memcpy(to, p->pts, p->count * sizeof *to), to += p->count;
	for (int32_t i = 0; i < f->stops; i++) {
		*to++ = f->colors[i], *to++ = f->alphas[i], *to++ = f->ratios[i];
	}
	return BitmapData_recipeShape(target, (BitmapData *)f->bitmap, v, (int)count);
}

/* flash.h */
void GraphicsRaster_paintShape(BitmapData *target, BitmapData *picture, const Number *v, int count)
{
	Path p;
	memset(&p, 0, sizeof p);
	Fill *f = &p.f;
	f->kind = (int)v[0], f->repeat = v[1] != 0, f->smooth = v[2] != 0, f->rgb = (uint32_t)v[3], f->alpha = v[4], f->stops = (int32_t)v[5], f->spread = (int)v[6];
	f->linearRGB = v[7] != 0, f->focal = v[8], p.minY = v[9], p.maxY = v[10];
	f->bitmap = picture;
	memcpy(f->fi, v + 11, sizeof f->fi), memcpy(p.inv, v + 17, sizeof p.inv), memcpy(p.m, v + 23, sizeof p.m), memcpy(p.ct, v + 29, sizeof p.ct);
	p.count = (uint32_t)(count - SHAPE_HEAD - 3 * f->stops);
	const size_t stops = (size_t)f->stops + 1;
	Number *own = malloc((p.count + 2 * stops) * sizeof *own + stops * sizeof(uint32_t)); /* (the painting may write into its points) */
	if (own == NULL) {
		return;
	}
	p.pts = own, f->alphas = own + p.count, f->ratios = f->alphas + stops, f->colors = (uint32_t *)(f->ratios + stops);
	memcpy(own, v + SHAPE_HEAD, p.count * sizeof *own);
	const Number *stop = v + SHAPE_HEAD + p.count;
	for (int32_t i = 0; i < f->stops; i++, stop += 3) {
		f->colors[i] = (uint32_t)stop[0], f->alphas[i] = stop[1], f->ratios[i] = stop[2];
	}
	polygon_paint(target, &p);
	free(own);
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
	if (!shape_keep(target, &path)) {
		polygon_paint(target, &path);
	}
	free_path(&path);
}
