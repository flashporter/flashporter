#include <stdlib.h>
#include <string.h>
/* flash.display.BitmapData.perlinNoise / applyFilter, flash.filters
 * (ColorMatrixFilter, DisplacementMapFilter), Matrix.createGradientBox. */
#include "filters.h"
#include "gpu.h"

/* ---- Matrix.createGradientBox ------------------------------------------- */

void Matrix_createGradientBox(Matrix *m, Number width, Number height, Number rotation, Number tx, Number ty)
{
	/* The gradient square spans -819.2..819.2 twips-units in gradient space. */
	Number c = cos(rotation), s = sin(rotation);
	m->a = c * width / 1638.4;
	m->b = s * height / 1638.4;
	m->c = -s * width / 1638.4;
	m->d = c * height / 1638.4;
	m->tx = tx + width / 2;
	m->ty = ty + height / 2;
}

/* ---- perlinNoise -----------------------------------------------------------
   Flash's perlinNoise follows the SVG 1.1 feTurbulence reference algorithm
   (same seed generator, lattice and gradients); this is that reference code.
   stitch=true adjusts the base frequencies to whole tile periods and wraps the
   lattice at each octave's period, as the SVG reference's stitchTiles does.
   ADAPTATION: offsets are applied before the base frequency, one offset per
   octave, matching documented behaviour; no Flash reference image has been
   compared yet. */

#define BSize 0x100
#define BM 0xff
#define PerlinN 0x1000
#define RAND_m 2147483647
#define RAND_a 16807
#define RAND_q 127773
#define RAND_r 2836

typedef struct Turbulence {
	int32_t latticeSelector[BSize + BSize + 2];
	double gradient[4][BSize + BSize + 2][2];
} Turbulence;

static int32_t turb_setup_seed(int32_t seed)
{
	if (seed <= 0) {
		seed = -(seed % (RAND_m - 1)) + 1;
	}
	if (seed > RAND_m - 1) {
		seed = RAND_m - 1;
	}
	return seed;
}

static int32_t turb_random(int32_t seed)
{
	int32_t result = RAND_a * (seed % RAND_q) - RAND_r * (seed / RAND_q);
	if (result <= 0) {
		result += RAND_m;
	}
	return result;
}

static void turb_init(Turbulence *t, int32_t seed)
{
	int i, j, k;
	seed = turb_setup_seed(seed);
	for (k = 0; k < 4; k++) {
		for (i = 0; i < BSize; i++) {
			t->latticeSelector[i] = i;
			for (j = 0; j < 2; j++)
				t->gradient[k][i][j] = (double)(((seed = turb_random(seed)) % (BSize + BSize)) - BSize) / BSize;
			double s = sqrt(t->gradient[k][i][0] * t->gradient[k][i][0] + t->gradient[k][i][1] * t->gradient[k][i][1]);
			if (s != 0) {
				t->gradient[k][i][0] /= s;
				t->gradient[k][i][1] /= s;
			}
		}
	}
	while (--i) {
		k = t->latticeSelector[i];
		t->latticeSelector[i] = t->latticeSelector[j = (seed = turb_random(seed)) % BSize];
		t->latticeSelector[j] = k;
	}
	for (i = 0; i < BSize + 2; i++) {
		t->latticeSelector[BSize + i] = t->latticeSelector[i];
		for (k = 0; k < 4; k++)
			for (j = 0; j < 2; j++)
				t->gradient[k][BSize + i][j] = t->gradient[k][i][j];
	}
}

#define s_curve(t) ((t) * (t) * (3. - 2. * (t)))
#define lerp(t, a, b) ((a) + (t) * ((b) - (a)))

/* feTurbulence's noise2 in two parts: what depends on the column (or the row) alone is worked out once for it, the
   same doubles in the same order. Done for every pixel it was 3.9 ms for KingdomGen's 296x44 ripple map (every
   fourth column), ten times a second, on the 3DS (Azahar, 2026-12-03) */
typedef struct TurbAxis {
	int b0, b1; /* the column: its two lattice entries; the row: its two lattice rows */
	double r0, r1, s;
} TurbAxis;

static TurbAxis turb_axis(const Turbulence *T, double v, bool column)
{
	TurbAxis a;
	double t = v + PerlinN;
	if (!isfinite(t)) {
		t = 0;
	}
	t = fmod(t, (double)(BM + 1)); /* keep huge/NaN inputs inside int range; 256 is the lattice period */
	if (t < 0) {
		t += (double)(BM + 1);
	}
	int ti = (int)t;
	a.b0 = ti & BM, a.b1 = (a.b0 + 1) & BM;
	a.r0 = t - ti, a.r1 = a.r0 - 1.0;
	a.s = s_curve(a.r0);
	if (column) {
		a.b0 = T->latticeSelector[a.b0], a.b1 = T->latticeSelector[a.b1];
	}
	return a;
}

/* turb_axis for a stitched tile: the raw lattice indices are wrapped at this octave's tile period (span lattice
   cells, wrap = PerlinN + span) before the same face lattice lookup, making the tile's opposite edges continuous */
static TurbAxis turb_axis_stitch(const Turbulence *T, double v, bool column, int64_t wrap, int64_t span)
{
	TurbAxis a;
	double t = v + PerlinN;
	if (!isfinite(t) || t > 4e18 || t < -4e18) {
		t = 0;
	}
	int64_t ti = (int64_t)t;
	double r0 = t - (double)ti;
	int64_t b0 = ti, b1 = ti + 1;
	if (b0 >= wrap) {
		b0 -= span;
	}
	if (b1 >= wrap) {
		b1 -= span;
	}
	int i0 = (int)((uint64_t)b0 & 0xffu), i1 = (int)((uint64_t)b1 & 0xffu);
	a.b0 = i0, a.b1 = i1;
	a.r0 = r0, a.r1 = r0 - 1.0;
	a.s = s_curve(r0);
	if (column) {
		a.b0 = T->latticeSelector[a.b0], a.b1 = T->latticeSelector[a.b1];
	}
	return a;
}

static inline double turb_noise2(const Turbulence *T, int channel, const TurbAxis *cx, const TurbAxis *cy)
{
	int b00 = T->latticeSelector[cx->b0 + cy->b0], b10 = T->latticeSelector[cx->b1 + cy->b0];
	int b01 = T->latticeSelector[cx->b0 + cy->b1], b11 = T->latticeSelector[cx->b1 + cy->b1];
	const double *q;
	double u, v, a, b;
	q = T->gradient[channel][b00]; u = cx->r0 * q[0] + cy->r0 * q[1];
	q = T->gradient[channel][b10]; v = cx->r1 * q[0] + cy->r0 * q[1];
	a = lerp(cx->s, u, v);
	q = T->gradient[channel][b01]; u = cx->r0 * q[0] + cy->r1 * q[1];
	q = T->gradient[channel][b11]; v = cx->r1 * q[0] + cy->r1 * q[1];
	b = lerp(cx->s, u, v);
	return lerp(cy->s, a, b);
}

void BitmapData_perlinNoise(BitmapData *self, Number baseX, Number baseY, uint32_t numOctaves, int32_t randomSeed,
	bool stitch, bool fractalNoise, uint32_t channelOptions, bool grayScale, const Point *offsets, uint32_t offsetCount)
{
	FLASH_PROF(FLASH_PROF_NOISE, self, NULL);
	BITMAP_SETTLE(self);
	BITMAP_WRITTEN(self);
	self->solid = false;
	static Turbulence T;
	static int32_t T_seed;
	static bool T_ready;
	if (!T_ready) {
		as3_gc_skip_root(&T, sizeof T); /* numbers: no block */
	}
	if (!T_ready || T_seed != randomSeed) {
		turb_init(&T, randomSeed);
		T_seed = randomSeed;
		T_ready = true;
	}
	double fx = baseX != 0 ? 1.0 / baseX : 0, fy = baseY != 0 ? 1.0 / baseY : 0;
	if (stitch) {
		/* SVG feTurbulence tile stitching: tie the tile's width and height to whole lattice periods at the nearer
		   of the floor and ceil frequencies, then wrap each octave's lattice indices at its doubled period */
		if (fx != 0 && self->width > 0) {
			double lo = floor(self->width * fx) / self->width, hi = ceil(self->width * fx) / self->width;
			fx = fx / lo < hi / fx ? lo : hi;
		}
		if (fy != 0 && self->height > 0) {
			double lo = floor(self->height * fy) / self->height, hi = ceil(self->height * fy) / self->height;
			fy = fy / lo < hi / fy ? lo : hi;
		}
	}
	int64_t tileW = 0, tileH = 0;
	if (stitch && fx > 0 && self->width > 0 && isfinite(self->width * fx) && self->width * fx < 1e12) {
		tileW = (int64_t)(self->width * fx + 0.5);
		if (tileW > (1LL << 30)) {
			tileW = 0;
		}
	}
	if (stitch && fy > 0 && self->height > 0 && isfinite(self->height * fy) && self->height * fy < 1e12) {
		tileH = (int64_t)(self->height * fy + 0.5);
		if (tileH > (1LL << 30)) {
			tileH = 0;
		}
	}
	int channels[4] = {(channelOptions & 1) != 0, (channelOptions & 2) != 0, (channelOptions & 4) != 0, (channelOptions & 8) != 0};
	/* GPU adapter: a ripple map read by the GPU strips needs every (Gpu_waterSeg / 2)-th column */
	int32_t step = Gpu_recording && self->gpuSparse >= 0 ? Gpu_waterSeg / 2 : 1, first = 0;
	if (numOctaves > 32) { /* further ones add less than the last bit */
		numOctaves = 32;
	}
	size_t columns = (size_t)((self->width - first + step - 1) / step);
	TurbAxis *cols = malloc(sizeof(TurbAxis) * (columns * numOctaves + 1)), rows[32];
	if (cols == NULL) {
		return;
	}
	for (uint32_t o = 0; o < numOctaves; o++) {
		Number ox = o < offsetCount ? offsets[o].x : 0;
		int64_t span = tileW * ((int64_t)1 << o);
		size_t k = 0;
		for (int32_t x = first; x < self->width; x += step) {
			double v = (x + ox) * fx * (double)(1ull << o);
			cols[k++ * numOctaves + o] = stitch && tileW > 0 ? turb_axis_stitch(&T, v, true, PerlinN + span, span)
				: turb_axis(&T, v, true);
		}
	}
	for (int32_t y = 0; y < self->height; y++) {
		for (uint32_t o = 0; o < numOctaves; o++) {
			double v = (y + (o < offsetCount ? offsets[o].y : 0)) * fy * (double)(1ull << o);
			int64_t span = tileH * ((int64_t)1 << o);
			rows[o] = stitch && tileH > 0 ? turb_axis_stitch(&T, v, false, PerlinN + span, span) : turb_axis(&T, v, false);
		}
		const TurbAxis *col = cols;
		/* A one-octave grey map without an alpha channel has one result per sample.
		   Preserve the dense path's double arithmetic and truncation. */
		if (numOctaves == 1 && grayScale && !fractalNoise && !channels[3] && step > 1) {
			uint32_t *out = self->pixels + (size_t)y * self->width;
			for (int32_t x = first; x < self->width; x += step, col++) {
				double value = fabs(turb_noise2(&T, 0, col, rows)) * 255;
				uint32_t grey = value > 255 ? 255 : (uint32_t)(value + 0.5);
				out[x] = 0xFF000000u | (grey * 0x010101u);
			}
			continue;
		}
		for (int32_t x = first; x < self->width; x += step, col += numOctaves) {
			uint32_t value[4] = {0, 0, 0, 255};
			if (grayScale) {
				double sum = 0, part = 1;
				for (uint32_t o = 0; o < numOctaves; o++) {
					double n = turb_noise2(&T, 0, &col[o], &rows[o]);
					sum += (fractalNoise ? n : fabs(n)) * part;
					part *= 0.5;
				}
				double v = fractalNoise ? (sum * 255 + 255) / 2 : sum * 255;
				uint32_t grey = v < 0 ? 0 : v > 255 ? 255 : (uint32_t)(v + 0.5);
				value[0] = value[1] = value[2] = grey;
				if (channels[3]) {
					sum = 0, part = 1;
					for (uint32_t o = 0; o < numOctaves; o++) {
						double n = turb_noise2(&T, 1, &col[o], &rows[o]);
						sum += (fractalNoise ? n : fabs(n)) * part;
						part *= 0.5;
					}
					v = fractalNoise ? (sum * 255 + 255) / 2 : sum * 255;
					value[3] = v < 0 ? 0 : v > 255 ? 255 : (uint32_t)(v + 0.5);
				}
			} else {
				/* Flash numbers the noise channels in the order the selected channels are visited: a bitmap with
				   only green selected uses channel 0's gradients, not channel 1's */
				int chan = 0;
				for (int c = 0; c < 4; c++) {
					if (!channels[c]) {
						continue;
					}
					double sum = 0, part = 1;
					for (uint32_t o = 0; o < numOctaves; o++) {
						double n = turb_noise2(&T, chan, &col[o], &rows[o]);
						sum += (fractalNoise ? n : fabs(n)) * part;
						part *= 0.5;
					}
					double v = fractalNoise ? (sum * 255 + 255) / 2 : sum * 255;
					value[c] = v < 0 ? 0 : v > 255 ? 255 : (uint32_t)(v + 0.5);
					chan++;
				}
			}
			if (!self->transparent || !channels[3]) {
				value[3] = 255;
			}
			self->pixels[y * self->width + x] = value[3] << 24 | value[0] << 16 | value[1] << 8 | value[2];
		}
	}
	free(cols);
}

/* ---- DisplacementMapFilter ------------------------------------------------ */

static uint32_t channel_of(uint32_t argb, uint32_t component)
{
	switch (component) {
	case 1: return (argb >> 16) & 255; /* BitmapDataChannel.RED */
	case 2: return (argb >> 8) & 255; /* GREEN */
	case 4: return argb & 255; /* BLUE */
	case 8: return argb >> 24; /* ALPHA */
	default: return 128;
	}
}

void BitmapData_applyDisplacementFilter(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, const NativeDisplacementMapFilter *f)
{
	FLASH_PROF(FLASH_PROF_FILTER, self, source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(self);
	BITMAP_SETTLE(f->mapBitmap);
	if (Gpu_skipDisplacement(self, f->mapBitmap, f->mapPoint, f->componentX, f->componentY, f->scaleX, f->scaleY)) {
		if (as3_streq(f->mode, "color")) {
			Gpu_rippleOutside(self, ((uint32_t)(f->alpha * 255 + 0.5) << 24) | (f->color & 0x00FFFFFFu));
		}
		return;
	}
	BITMAP_WRITTEN(self);
	self->solid = false;
	BitmapData *src = BitmapData_clone(source);
	int32_t x0 = (int32_t)as3_floor(sourceRect.x), y0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)sourceRect.width, h = (int32_t)sourceRect.height;
	uint32_t outside = ((uint32_t)(f->alpha * 255 + 0.5) << 24) | (f->color & 0x00FFFFFFu);
	for (int32_t j = 0; j < h; j++)
		for (int32_t i = 0; i < w; i++) {
			int32_t dx = (int32_t)as3_floor(destPoint.x) + i, dy = (int32_t)as3_floor(destPoint.y) + j;
			if (dx < 0 || dy < 0 || dx >= self->width || dy >= self->height) {
				continue;
			}
			int32_t mx = i - (int32_t)f->mapPoint.x, my = j - (int32_t)f->mapPoint.y;
			uint32_t m = BitmapData_getPixel32(f->mapBitmap, mx, my);
			if (!f->mapBitmap->transparent) {
				m |= 0xFF000000u;
			}
			/* ADAPTATION: nearest-pixel sampling of the displaced position. */
			Number ox = ((Number)channel_of(m, f->componentX) - 128) * f->scaleX / 256;
			Number oy = ((Number)channel_of(m, f->componentY) - 128) * f->scaleY / 256;
			int32_t sx = x0 + i + (int32_t)as3_floor(ox), sy = y0 + j + (int32_t)as3_floor(oy);
			/* a place outside the source: "wrap" (Flash's default) takes it from the other side, "clamp" from the
			   nearest edge. Both gave a transparent pixel (code scan KS-56); "ignore" and "color" below */
			if (as3_streq(f->mode, "wrap") && src->width > 0 && src->height > 0) {
				sx = ((sx % src->width) + src->width) % src->width;
				sy = ((sy % src->height) + src->height) % src->height;
			} else if (as3_streq(f->mode, "clamp") && src->width > 0 && src->height > 0) {
				sx = sx < 0 ? 0 : sx >= src->width ? src->width - 1 : sx;
				sy = sy < 0 ? 0 : sy >= src->height ? src->height - 1 : sy;
			}
			uint32_t c;
			if (sx < 0 || sy < 0 || sx >= src->width || sy >= src->height) {
				c = as3_streq(f->mode, "color") ? outside : (as3_streq(f->mode, "ignore") ? BitmapData_getPixel32(src, x0 + i, y0 + j) : 0);
			} else {
				c = src->pixels[sy * src->width + sx];
			}
			if (!self->transparent) {
				c |= 0xFF000000u;
			}
			self->pixels[dy * self->width + dx] = c;
		}
	BitmapData_dispose(src);
}

/* ---- ColorMatrixFilter -------------------------------------------------- */


/* rows [j0, j1) of a colour-matrix pass; independent per row, so the
   platform may split them across cores (FlashParallel_split) */
typedef struct {
	BitmapData *self;
	const BitmapData *source;
	int32_t x0, y0, w, dxo, dyo;
	const float *fm;
} ColorMatrixRows;

static float prod[16][256];

static void color_matrix_rows(void *ctx, int32_t j0, int32_t j1)
{
	ColorMatrixRows *c = ctx;
	BitmapData *self = c->self;
	const BitmapData *source = c->source;
	const float *fm = c->fm;
	for (int32_t j = j0; j < j1; j++) {
		int32_t sy = c->y0 + j, dy = c->dyo + j;
		if (sy < 0 || sy >= source->height || dy < 0 || dy >= self->height) {
			continue;
		}
		for (int32_t i = 0; i < c->w; i++) {
			int32_t sx = c->x0 + i, dx = c->dxo + i;
			if (sx < 0 || sx >= source->width || dx < 0 || dx >= self->width) {
				continue;
			}
			uint32_t p = source->pixels[sy * source->width + sx];
			uint32_t c0 = (p >> 16) & 255, c1 = (p >> 8) & 255, c2 = p & 255, c3 = p >> 24;
			uint32_t out[4];
			for (int r = 0; r < 4; r++) {
				const float *t = prod[r * 4];
				float v = t[c0] + t[256 + c1] + t[512 + c2] + t[768 + c3] + fm[r * 5 + 4];
				out[r] = v <= 0 ? 0 : v >= 255 ? 255 : (uint32_t)(v + 0.5f);
			}
			if (!self->transparent) {
				out[3] = 255;
			}
			self->pixels[dy * self->width + dx] = out[3] << 24 | out[0] << 16 | out[1] << 8 | out[2];
		}
	}
}

void (*FlashParallel_split)(void (*fn)(void *ctx, int32_t y0, int32_t y1), void *ctx, int32_t rows);

static void BitmapData_applyColorMatrixFilter_impl(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, const Number matrix[20])
{
	BITMAP_PIXELS(self);
	BITMAP_PIXELS(source);
	BITMAP_WRITTEN(self);
	self->solid = false;
	int32_t x0 = (int32_t)as3_floor(sourceRect.x), y0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)sourceRect.width, h = (int32_t)sourceRect.height;
	/* the filter applied from a bitmap onto itself at another place: the rows (split between threads too)
	   read pixels already written; from a copy (audit GFX-01, 2026-11-25) */
	bool cloned = false;
	if (source == self && ((int32_t)as3_floor(destPoint.x) != x0 || (int32_t)as3_floor(destPoint.y) != y0)) {
		source = BitmapData_clone(source);
		cloned = true;
	}
	/* ADAPTATION: single precision is enough for 8-bit channels */
	float fm[20];
	for (int k = 0; k < 20; k++)
		fm[k] = (float)matrix[k];
	/* products m*c for every 8-bit input, per matrix entry: the per-pixel
	   sums below then use exactly the same float values and order as the
	   direct formula (fm[r*5+k] * in[k]). */
	static float lastM[20];
	static bool prodValid;
	if (!prodValid) {
		as3_gc_skip_root(prod, sizeof prod); /* numbers: no block (as3/as3gc.c) */
	}
	if (!prodValid || memcmp(lastM, fm, sizeof fm) != 0) {
		for (int r = 0; r < 4; r++)
			for (int k = 0; k < 4; k++)
				for (int c = 0; c < 256; c++)
					prod[r * 4 + k][c] = fm[r * 5 + k] * (float)c;
		memcpy(lastM, fm, sizeof fm);
		prodValid = true;
	}
	ColorMatrixRows job = {self, source, x0, y0, w, (int32_t)as3_floor(destPoint.x), (int32_t)as3_floor(destPoint.y), fm};
	if (FlashParallel_split != NULL && h >= 32) {
		FlashParallel_split(color_matrix_rows, &job, h);
	} else {
		color_matrix_rows(&job, 0, h);
	}
	if (cloned) {
		BitmapData_dispose((BitmapData *)source);
	}
}

void BitmapData_applyColorMatrixFilter(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, const Number matrix[20])
{
	FLASH_PROF(FLASH_PROF_FILTER, self, source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(self);
	/* a camera picture filtered in place (Kingdom's night colour): a GPU command */
	if (source == self && sourceRect.x == destPoint.x && sourceRect.y == destPoint.y && Gpu_colorMatrix(self, sourceRect, matrix)) {
		return;
	}
	if (self == Gpu_screen && Gpu_screenFilter(self)) {
		return;
	}
	BitmapData_applyColorMatrixFilter_impl(self, source, sourceRect, destPoint, matrix);
	/* stereo mirror (see flash.c): a full-buffer in-place filter on the left
	   eye is applied to the right eye as well */
	if (self == Stereo_left && source == Stereo_left && Stereo_right) {
		BitmapData_applyColorMatrixFilter_impl(Stereo_right, Stereo_right, sourceRect, destPoint, matrix);
	}
}

/* ---- BitmapData.applyFilter ---------------------------------------------- */

void BitmapData_applyFilter(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint, Any filter)
{
	FLASH_PROF(FLASH_PROF_FILTER, self, source);
	/* The filter applies itself: applyTo (tools/as2c/lib/flash/filters/), the very call that
	   as2c writes when it knows the filter's type at once (emit.py applyFilter -> filter.applyTo).
	   A filter without one changes nothing, as filters on display objects are not drawn (ADAPTATION). */
	if (!dyn_has(filter, any_str("applyTo"))) {
		return;
	}
	dyn_callv(filter, "applyTo", 4,
		(Any[]){any_obj(self), any_obj(source), any_rect(&sourceRect), any_point(&destPoint)});
}

/* ---- the AS3 library's filters (tools/as2c/lib/flash/filters/ColorMatrixFilter.as, DisplacementMapFilter.as) ---- */
#include "../as3/as3rt.h"

void FilterNative_colorMatrix(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	struct As3List *matrix)
{
	Number m[20];
	for (int32_t i = 0; i < 20; i++)
		m[i] = matrix != NULL && (uint32_t)i < matrix->length ? any_to_num(List_get(matrix, i)) : 0;
	BitmapData_applyColorMatrixFilter(target, source, sourceRect, destPoint, m);
}

void FilterNative_displacement(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	BitmapData *mapBitmap, Point mapPoint, uint32_t componentX, uint32_t componentY, Number scaleX, Number scaleY,
	const char *mode, uint32_t color, Number alpha)
{
	NativeDisplacementMapFilter f = {mapBitmap, mapPoint, componentX, componentY, scaleX, scaleY, mode, color, alpha};
	BitmapData_applyDisplacementFilter(target, source, sourceRect, destPoint, &f);
}

static inline uint32_t filter_over(uint32_t src, uint32_t dst)
{
	uint32_t sa = src >> 24, da = dst >> 24;
	if (sa == 0) {
		return dst;
	}
	if (sa == 255 || da == 0) {
		return src;
	}
	uint32_t inv = 255 - sa;
	uint32_t oa255 = sa * 255 + da * inv;
	if (oa255 == 0) {
		return 0;
	}
	uint32_t oa = (oa255 + 127) / 255;
	uint32_t r = (((src >> 16) & 255) * sa * 255 + ((dst >> 16) & 255) * da * inv + (oa255 >> 1)) / oa255;
	uint32_t g = (((src >> 8) & 255) * sa * 255 + ((dst >> 8) & 255) * da * inv + (oa255 >> 1)) / oa255;
	uint32_t b = ((src & 255) * sa * 255 + (dst & 255) * da * inv + (oa255 >> 1)) / oa255;
	return (oa << 24) | (r << 16) | (g << 8) | b;
}

static void box_blur_u8_h(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h, int32_t r)
{
	int32_t div = 2 * r + 1;
	for (int32_t y = 0; y < h; y++) {
		const uint8_t *row = src + (size_t)y * (size_t)w;
		uint8_t *out = dst + (size_t)y * (size_t)w;
		int32_t sum = 0;
		for (int32_t k = -r; k <= r; k++) {
			int32_t x = k < 0 ? 0 : (k >= w ? w - 1 : k);
			sum += row[x];
		}
		for (int32_t x = 0; x < w; x++) {
			out[x] = (uint8_t)(sum / div);
			int32_t o = x - r;
			int32_t i = x + r + 1;
			if (o < 0) {
				o = 0;
			}
			if (i >= w) {
				i = w - 1;
			}
			sum += (int32_t)row[i] - (int32_t)row[o];
		}
	}
}

static void box_blur_u8_v(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h, int32_t r)
{
	int32_t div = 2 * r + 1;
	for (int32_t x = 0; x < w; x++) {
		int32_t sum = 0;
		for (int32_t k = -r; k <= r; k++) {
			int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
			sum += src[(size_t)y * (size_t)w + (size_t)x];
		}
		for (int32_t y = 0; y < h; y++) {
			dst[(size_t)y * (size_t)w + (size_t)x] = (uint8_t)(sum / div);
			int32_t o = y - r;
			int32_t i = y + r + 1;
			if (o < 0) {
				o = 0;
			}
			if (i >= h) {
				i = h - 1;
			}
			sum += (int32_t)src[(size_t)i * (size_t)w + (size_t)x] - (int32_t)src[(size_t)o * (size_t)w + (size_t)x];
		}
	}
}

static void box_blur_argb_h(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, int32_t r)
{
	int32_t div = 2 * r + 1;
	for (int32_t y = 0; y < h; y++) {
		const uint32_t *row = src + (size_t)y * (size_t)w;
		uint32_t *out = dst + (size_t)y * (size_t)w;
		uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
		for (int32_t k = -r; k <= r; k++) {
			int32_t x = k < 0 ? 0 : (k >= w ? w - 1 : k);
			uint32_t c = row[x];
			sa += c >> 24;
			sr += (c >> 16) & 255;
			sg += (c >> 8) & 255;
			sb += c & 255;
		}
		for (int32_t x = 0; x < w; x++) {
			out[x] = ((sa / (uint32_t)div) << 24) | ((sr / (uint32_t)div) << 16) |
				((sg / (uint32_t)div) << 8) | (sb / (uint32_t)div);
			int32_t o = x - r;
			int32_t i = x + r + 1;
			if (o < 0) {
				o = 0;
			}
			if (i >= w) {
				i = w - 1;
			}
			uint32_t oc = row[o], ic = row[i];
			sa += (ic >> 24) - (oc >> 24);
			sr += ((ic >> 16) & 255) - ((oc >> 16) & 255);
			sg += ((ic >> 8) & 255) - ((oc >> 8) & 255);
			sb += (ic & 255) - (oc & 255);
		}
	}
}

static void box_blur_argb_v(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, int32_t r)
{
	int32_t div = 2 * r + 1;
	for (int32_t x = 0; x < w; x++) {
		uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
		for (int32_t k = -r; k <= r; k++) {
			int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
			uint32_t c = src[(size_t)y * (size_t)w + (size_t)x];
			sa += c >> 24;
			sr += (c >> 16) & 255;
			sg += (c >> 8) & 255;
			sb += c & 255;
		}
		for (int32_t y = 0; y < h; y++) {
			dst[(size_t)y * (size_t)w + (size_t)x] = ((sa / (uint32_t)div) << 24) | ((sr / (uint32_t)div) << 16) |
				((sg / (uint32_t)div) << 8) | (sb / (uint32_t)div);
			int32_t o = y - r;
			int32_t i = y + r + 1;
			if (o < 0) {
				o = 0;
			}
			if (i >= h) {
				i = h - 1;
			}
			uint32_t oc = src[(size_t)o * (size_t)w + (size_t)x];
			uint32_t ic = src[(size_t)i * (size_t)w + (size_t)x];
			sa += (ic >> 24) - (oc >> 24);
			sr += ((ic >> 16) & 255) - ((oc >> 16) & 255);
			sg += ((ic >> 8) & 255) - ((oc >> 8) & 255);
			sb += (ic & 255) - (oc & 255);
		}
	}
}

void FilterNative_blur(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	Number blurX, Number blurY, int32_t quality)
{
	if (target == NULL || source == NULL) {
		return;
	}
	FLASH_PROF(FLASH_PROF_FILTER, target, source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(target);
	BITMAP_PIXELS(source);
	BITMAP_PIXELS(target);
	BITMAP_WRITTEN(target);
	target->solid = false;
	if (target != Gpu_screen) {
		target->gpuNoAuto = true;
	}
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)sourceRect.width, h = (int32_t)sourceRect.height;
	int32_t dx0 = (int32_t)as3_floor(destPoint.x), dy0 = (int32_t)as3_floor(destPoint.y);
	if (w <= 0 || h <= 0) {
		return;
	}
	size_t n = (size_t)w * (size_t)h;
	uint32_t *a = malloc(n * sizeof(uint32_t));
	uint32_t *b = malloc(n * sizeof(uint32_t));
	if (a == NULL || b == NULL) {
		free(a);
		free(b);
		return;
	}
	/* Read and premultiply RGB by alpha so transparent pixels do not bleed black halos. */
	for (int32_t y = 0; y < h; y++) {
		int32_t sy = sy0 + y;
		uint32_t *dstRow = a + (size_t)y * (size_t)w;
		if (sy < 0 || sy >= source->height) {
			memset(dstRow, 0, (size_t)w * sizeof(uint32_t));
			continue;
		}
		const uint32_t *srcRow = source->pixels + (size_t)sy * (size_t)source->width;
		for (int32_t x = 0; x < w; x++) {
			int32_t sx = sx0 + x;
			if (sx < 0 || sx >= source->width) {
				dstRow[x] = 0;
			} else {
				uint32_t c = srcRow[sx];
				uint32_t al = c >> 24;
				if (al == 0) {
					dstRow[x] = 0;
				} else if (al == 255) {
					dstRow[x] = c;
				} else {
					uint32_t r = (((c >> 16) & 255) * al + 127) / 255;
					uint32_t g = (((c >> 8) & 255) * al + 127) / 255;
					uint32_t bl = ((c & 255) * al + 127) / 255;
					dstRow[x] = (al << 24) | (r << 16) | (g << 8) | bl;
				}
			}
		}
	}
	int32_t rx = blurX > 0 ? (int32_t)(blurX * 0.5) : 0;
	int32_t ry = blurY > 0 ? (int32_t)(blurY * 0.5) : 0;
	int32_t passes = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
	uint32_t *cur = a, *tmp = b;
	for (int32_t p = 0; p < passes; p++) {
		if (rx > 0) {
			box_blur_argb_h(tmp, cur, w, h, rx);
			uint32_t *sw = cur;
			cur = tmp;
			tmp = sw;
		}
		if (ry > 0) {
			box_blur_argb_v(tmp, cur, w, h, ry);
			uint32_t *sw = cur;
			cur = tmp;
			tmp = sw;
		}
	}
	/* Unpremultiply and write to target. */
	for (int32_t y = 0; y < h; y++) {
		int32_t dy = dy0 + y;
		if (dy < 0 || dy >= target->height) {
			continue;
		}
		const uint32_t *inRow = cur + (size_t)y * (size_t)w;
		uint32_t *outRow = target->pixels + (size_t)dy * (size_t)target->width;
		for (int32_t x = 0; x < w; x++) {
			int32_t dx = dx0 + x;
			if (dx < 0 || dx >= target->width) {
				continue;
			}
			uint32_t c = inRow[x];
			uint32_t al = c >> 24;
			if (al == 0) {
				outRow[dx] = target->transparent ? 0 : 0xFF000000u;
			} else if (al == 255) {
				outRow[dx] = c;
			} else {
				uint32_t r = (((c >> 16) & 255) * 255 + (al >> 1)) / al;
				uint32_t g = (((c >> 8) & 255) * 255 + (al >> 1)) / al;
				uint32_t bl = ((c & 255) * 255 + (al >> 1)) / al;
				if (r > 255) {
					r = 255;
				}
				if (g > 255) {
					g = 255;
				}
				if (bl > 255) {
					bl = 255;
				}
				outRow[dx] = (target->transparent ? (al << 24) : 0xFF000000u) | (r << 16) | (g << 8) | bl;
			}
		}
	}
	free(a);
	free(b);
}

void FilterNative_shadow(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	uint32_t color, Number alpha, Number blurX, Number blurY, Number strength, int32_t quality,
	Number dx, Number dy, bool inner, bool knockout, bool hideObject)
{
	if (target == NULL || source == NULL) {
		return;
	}
	FLASH_PROF(FLASH_PROF_FILTER, target, source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(target);
	BITMAP_PIXELS(source);
	BITMAP_PIXELS(target);
	BITMAP_WRITTEN(target);
	target->solid = false;
	if (target != Gpu_screen) {
		target->gpuNoAuto = true;
	}
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)sourceRect.width, h = (int32_t)sourceRect.height;
	int32_t dx0 = (int32_t)as3_floor(destPoint.x), dy0 = (int32_t)as3_floor(destPoint.y);
	if (w <= 0 || h <= 0) {
		return;
	}
	size_t n = (size_t)w * (size_t)h;
	uint32_t *src = malloc(n * sizeof(uint32_t));
	uint8_t *shA = malloc(n);
	uint8_t *shB = malloc(n);
	if (src == NULL || shA == NULL || shB == NULL) {
		free(src);
		free(shA);
		free(shB);
		return;
	}
	for (int32_t y = 0; y < h; y++) {
		int32_t sy = sy0 + y;
		uint32_t *dstRow = src + (size_t)y * (size_t)w;
		if (sy < 0 || sy >= source->height) {
			memset(dstRow, 0, (size_t)w * sizeof(uint32_t));
			continue;
		}
		const uint32_t *srcRow = source->pixels + (size_t)sy * (size_t)source->width;
		for (int32_t x = 0; x < w; x++) {
			int32_t sx = sx0 + x;
			dstRow[x] = (sx >= 0 && sx < source->width) ? srcRow[sx] : 0;
		}
	}
	int32_t ox = (int32_t)as3_floor(dx + 0.5), oy = (int32_t)as3_floor(dy + 0.5);
	for (int32_t y = 0; y < h; y++) {
		int32_t py = y - oy;
		uint8_t *shRow = shA + (size_t)y * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			int32_t px = x - ox;
			uint8_t a = (px >= 0 && py >= 0 && px < w && py < h) ? (uint8_t)(src[(size_t)py * (size_t)w + (size_t)px] >> 24) : 0;
			shRow[x] = inner ? (uint8_t)(255 - a) : a;
		}
	}
	int32_t rx = blurX > 0 ? (int32_t)(blurX * 0.5) : 0;
	int32_t ry = blurY > 0 ? (int32_t)(blurY * 0.5) : 0;
	int32_t passes = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
	uint8_t *cur = shA, *tmp = shB;
	for (int32_t p = 0; p < passes; p++) {
		if (rx > 0) {
			box_blur_u8_h(tmp, cur, w, h, rx);
			uint8_t *sw = cur;
			cur = tmp;
			tmp = sw;
		}
		if (ry > 0) {
			box_blur_u8_v(tmp, cur, w, h, ry);
			uint8_t *sw = cur;
			cur = tmp;
			tmp = sw;
		}
	}
	uint32_t rgb = color & 0xFFFFFFu;
	float scale = (float)(strength * alpha);
	if (scale < 0.0f) {
		scale = 0.0f;
	}
	for (int32_t y = 0; y < h; y++) {
		int32_t ty = dy0 + y;
		if (ty < 0 || ty >= target->height) {
			continue;
		}
		uint32_t *outRow = target->pixels + (size_t)ty * (size_t)target->width;
		const uint32_t *srcRow = src + (size_t)y * (size_t)w;
		const uint8_t *shRow = cur + (size_t)y * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			int32_t tx = dx0 + x;
			if (tx < 0 || tx >= target->width) {
				continue;
			}
			float sf = (float)shRow[x] * scale;
			uint32_t sa = sf >= 255.0f ? 255u : (uint32_t)sf;
			uint32_t s = srcRow[x];
			uint32_t res;
			if (inner) {
				uint32_t ia = (sa * (s >> 24)) / 255u;
				uint32_t inside = (ia << 24) | rgb;
				res = knockout ? inside : filter_over(inside, s);
			} else if (knockout) {
				uint32_t sAlpha = s >> 24;
				uint32_t ka = sa > sAlpha ? sa - sAlpha : 0u;
				res = (ka << 24) | rgb;
			} else if (hideObject) {
				res = (sa << 24) | rgb;
			} else {
				res = filter_over(s, (sa << 24) | rgb);
			}
			if (!target->transparent) {
				res |= 0xFF000000u;
			}
			outRow[tx] = res;
		}
	}
	free(src);
	free(shA);
	free(shB);
}
