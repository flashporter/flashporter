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

/* One channel of a whole row, 0 .. 255 a column: the octaves' noise2 added up. Along a row the columns of a lattice cell share the
   two gradients at each side and the row's place between them, so the rows are mixed once a cell and a pixel is two products and one
   mix. Happy Wheels' menu makes two pictures of 900x500 with ten octaves and two channels: 6.8 s at noise2 for each pixel (Azahar,
   2026-12-23). The same sum in another order of doubles: @noise_same has the same pixels */
static void turb_row(const Turbulence *T, int channel, const TurbAxis *cols, size_t columns, uint32_t octaves, const TurbAxis *rows,
	bool fractal, double *sum, uint8_t *out)
{
	memset(sum, 0, columns * sizeof *sum);
	double part = 1;
	for (uint32_t o = 0; o < octaves; o++, part *= 0.5) {
		const TurbAxis *cx = cols + o, *cy = rows + o;
		int b0 = -1, b1 = -1;
		double left = 0, leftAt = 0, right = 0, rightAt = 0;
		for (size_t k = 0; k < columns; k++, cx += octaves) {
			if (cx->b0 != b0 || cx->b1 != b1) {
				b0 = cx->b0, b1 = cx->b1;
				const double *q0 = T->gradient[channel][T->latticeSelector[b0 + cy->b0]], *q1 = T->gradient[channel][T->latticeSelector[b0 + cy->b1]];
				double a = cy->r0 * q0[1], b = cy->r1 * q1[1];
				left = lerp(cy->s, q0[0], q1[0]), leftAt = lerp(cy->s, a, b);
				q0 = T->gradient[channel][T->latticeSelector[b1 + cy->b0]], q1 = T->gradient[channel][T->latticeSelector[b1 + cy->b1]];
				a = cy->r0 * q0[1], b = cy->r1 * q1[1];
				right = lerp(cy->s, q0[0], q1[0]), rightAt = lerp(cy->s, a, b);
			}
			const double u = cx->r0 * left + leftAt, v = cx->r1 * right + rightAt, n = lerp(cx->s, u, v);
			sum[k] += (fractal ? n : fabs(n)) * part;
		}
	}
	for (size_t k = 0; k < columns; k++) {
		const double v = fractal ? (sum[k] * 255 + 255) / 2 : sum[k] * 255;
		out[k] = v < 0 ? 0 : v > 255 ? 255 : (uint8_t)(v + 0.5);
	}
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
	/* ADAPTATION: Flash adds every octave. The ones after the eighth together change a channel by less than one of its 255 steps, and
	   they are the slow ones (their lattice cells are a few pixels wide): Happy Wheels asks for ten in two pictures of 900x500 */
	if (numOctaves > 8) {
		numOctaves = 8;
	}
	size_t columns = (size_t)((self->width - first + step - 1) / step);
	TurbAxis *cols = malloc(sizeof(TurbAxis) * (columns * numOctaves + 1)), rows[32];
	double *sum = malloc(columns * sizeof *sum + 1);
	uint8_t *line = malloc(columns * 4 + 1); /* a row of each channel */
	if (cols == NULL || sum == NULL || line == NULL) {
		free(cols);
		free(sum);
		free(line);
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
		const uint8_t *made[4] = {NULL, NULL, NULL, NULL};
		/* Flash numbers the noise channels in the order the selected channels are visited: a bitmap with
		   only green selected uses channel 0's gradients, not channel 1's */
		int chan = 0;
		for (int c = 0; c < 4; c++) {
			if (grayScale ? c != 0 && c != 3 : !channels[c]) {
				continue;
			}
			if (c == 3 && (!channels[3] || !self->transparent)) {
				continue;
			}
			turb_row(&T, chan, cols, columns, numOctaves, rows, fractalNoise, sum, line + (size_t)c * columns);
			made[c] = line + (size_t)c * columns;
			chan++;
		}
		if (grayScale) {
			made[1] = made[2] = made[0];
		}
		uint32_t *out = self->pixels + (size_t)y * (size_t)self->width;
		size_t k = 0;
		for (int32_t x = first; x < self->width; x += step, k++) {
			out[x] = (made[3] != NULL ? (uint32_t)made[3][k] << 24 : 0xFF000000u) | (made[0] != NULL ? (uint32_t)made[0][k] << 16 : 0) |
				(made[1] != NULL ? (uint32_t)made[1][k] << 8 : 0) | (made[2] != NULL ? made[2][k] : 0);
		}
	}
	free(sum);
	free(line);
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
	BITMAP_PIXELS(src); /* a clone shares its source's pixels until they are asked for */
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
} ColorMatrixRows;

/* 12-bit fixed point products: the 3DS FPU is slow and the float path spent a multiply and
   conversion per channel per pixel; Q12 is well below one 8-bit step for 8-bit channels */
#define CM_SHIFT 12 /* the most: a matrix with large numbers takes fewer (cm_shift), its sums stay in 32 bits */
static int cm_shift;
static int32_t cm_prod[16][256];
static int32_t cm_offset[4];

static void color_matrix_rows(void *ctx, int32_t j0, int32_t j1)
{
	ColorMatrixRows *c = ctx;
	BitmapData *self = c->self;
	const BitmapData *source = c->source;
	int shift = cm_shift;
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
				int32_t v = cm_prod[r * 4][c0] + cm_prod[r * 4 + 1][c1] + cm_prod[r * 4 + 2][c2] +
					cm_prod[r * 4 + 3][c3] + cm_offset[r];
				v = (v + ((1 << shift) >> 1)) >> shift;
				out[r] = v <= 0 ? 0 : v >= 255 ? 255 : (uint32_t)v;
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
		BITMAP_PIXELS(source); /* a clone shares its source's pixels until they are asked for */
		cloned = true;
	}
	/* ADAPTATION: single precision is enough for 8-bit channels; Q12 integers are used for the
	   per-pixel path (the ARM11 has a slow FPU) */
	float fm[20];
	for (int k = 0; k < 20; k++)
		fm[k] = (float)matrix[k];
	static float lastM[20];
	static bool prodValid;
	if (!prodValid) {
		as3_gc_skip_root(cm_prod, sizeof cm_prod); /* numbers: no block (as3/as3gc.c) */
	}
	if (!prodValid || memcmp(lastM, fm, sizeof fm) != 0) {
		int32_t qm[20];
		float most = 0; /* the largest sum a row can come to */
		for (int r = 0; r < 4; r++) {
			float sum = fabsf(fm[r * 5 + 4]);
			for (int k = 0; k < 4; k++) {
				sum += fabsf(fm[r * 5 + k]) * 255.0f;
			}
			most = sum > most ? sum : most;
		}
		cm_shift = CM_SHIFT;
		while (cm_shift > 0 && !(most * (float)(1 << cm_shift) < 1.0e9f)) {
			cm_shift--;
		}
		float fit = most < 1.0e9f ? 1.0f : isfinite(most) ? 1.0e9f / most : 0.0f; /* larger still: every channel is 0 or 255 all the same */
		for (int k = 0; k < 20; k++) {
			float v = fit == 0.0f ? 0.0f : fm[k] * fit * (float)(1 << cm_shift);
			qm[k] = (int32_t)(v >= 0 ? v + 0.5f : v - 0.5f);
		}
		for (int r = 0; r < 4; r++) {
			for (int k = 0; k < 4; k++) {
				for (int c = 0; c < 256; c++) {
					cm_prod[r * 4 + k][c] = qm[r * 5 + k] * c;
				}
			}
			cm_offset[r] = qm[r * 5 + 4];
		}
		memcpy(lastM, fm, sizeof fm);
		prodValid = true;
	}
	ColorMatrixRows job = {self, source, x0, y0, w, (int32_t)as3_floor(destPoint.x), (int32_t)as3_floor(destPoint.y)};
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

#include "../as3/as3rt.h"

Rectangle BitmapData_generateFilterRect(const BitmapData *self, Rectangle sourceRect, Any filter)
{
	(void)self;
	if (filter.tag == ANY_T_OBJ && filter.u.p != NULL) {
		double bx = 0.0, by = 0.0;
		if (dyn_has(filter, any_str("blurX"))) {
			bx = any_to_num(dyn_get(filter, "blurX"));
		}
		if (dyn_has(filter, any_str("blurY"))) {
			by = any_to_num(dyn_get(filter, "blurY"));
		}
		if (bx > 0.0 || by > 0.0) {
			double mx = bx > 0.0 ? bx * 0.5 : 0.0;
			double my = by > 0.0 ? by * 0.5 : 0.0;
			sourceRect.x -= mx;
			sourceRect.y -= my;
			sourceRect.width += mx * 2.0;
			sourceRect.height += my * 2.0;
		}
	}
	return sourceRect;
}

/* ---- the AS3 library's filters (tools/as2c/lib/flash/filters/ColorMatrixFilter.as, DisplacementMapFilter.as) ---- */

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

static inline uint32_t div_u32(uint32_t n, uint32_t d, uint32_t inv)
{
	uint32_t q = (uint32_t)(((uint64_t)n * inv) >> 32);
	return n - q * d >= d ? q + 1 : q;
}
static uint32_t filt_recip_seed[256];
static bool filt_recip_ready = false;
static inline int filt_bitlen32(uint32_t x)
{
	int b = 0;
	if (x >= 0x10000u) { x >>= 16; b += 16; }
	if (x >= 0x100u) { x >>= 8; b += 8; }
	if (x >= 0x10u) { x >>= 4; b += 4; }
	if (x >= 4u) { x >>= 2; b += 2; }
	if (x >= 2u) { x >>= 1; b += 1; }
	return b;
}
static inline uint32_t filt_recip32(uint32_t d)
{
	if (d <= 1) {
		return 0xFFFFFFFFu;
	}
	if (!filt_recip_ready) {
		for (uint32_t i = 128; i < 256; i++) {
			filt_recip_seed[i] = (uint32_t)(0x80000000ull / ((uint64_t)(i << 8) + 128u));
		}
		filt_recip_ready = true;
	}
	int b = filt_bitlen32(d);
	if (b > 15) {
		return 0xFFFFFFFFu / d;
	}
	int sh = 15 - b;
	uint32_t D = d << sh;
	uint32_t R = filt_recip_seed[D >> 8];
	uint32_t prod = D * R;
	uint32_t R2;
	if (prod <= 0x80000000u) {
		uint32_t c = 0x80000000u - prod;
		R2 = R + (uint32_t)(((uint64_t)R * c) >> 31);
	} else {
		uint32_t c = prod - 0x80000000u;
		uint32_t dec = (uint32_t)(((uint64_t)R * c) >> 31);
		R2 = R > dec ? R - dec : 0;
	}
	R2 = R2 > 4 ? R2 - 4 : 0;
	return R2 << (sh + 1);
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
	uint32_t w = 255 - sa;
	uint32_t oa255 = sa * 255 + da * w;
	if (oa255 == 0) {
		return 0;
	}
	uint32_t oa = (oa255 + 127) / 255;
	uint32_t inv = filt_recip32(oa255);
	uint32_t half = oa255 >> 1;
	uint32_t r = div_u32(((src >> 16) & 255) * sa * 255 + ((dst >> 16) & 255) * da * w + half, oa255, inv);
	uint32_t g = div_u32(((src >> 8) & 255) * sa * 255 + ((dst >> 8) & 255) * da * w + half, oa255, inv);
	uint32_t b = div_u32((src & 255) * sa * 255 + (dst & 255) * da * w + half, oa255, inv);
	return (oa << 24) | (r << 16) | (g << 8) | b;
}

/* division by 2r+1 is the same for every pixel of a pass: a multiply and a shift, as the
   console has no divide instruction (a runtime division in the inner loop was the filter's cost) */
static inline uint64_t div_recip32(int32_t div)
{
	return ((1ULL << 32) + (uint64_t)div - 1) / (uint64_t)div;
}

static inline uint32_t div_by_recip(uint32_t x, uint64_t recip)
{
	return (uint32_t)(((uint64_t)x * recip) >> 32);
}

/* S / div for every S <= 255 * div (div 1..32), built without a division and shared by the
   horizontal and vertical passes. The 3DS has no divide instruction: a table lookup per channel
   replaces the 64-bit reciprocal multiply of the box blur (the hot loop of every blur and shadow). */
#define BLUR_LUT_MAX_DIV 32
static uint8_t blur_div_lut[2][256 * BLUR_LUT_MAX_DIV];
static int blur_div_lut_div[2];
static int blur_div_lut_next = 0;
static const uint8_t *blur_div_table(int32_t div)
{
	AS3_SKIP_ROOT_ONCE(blur_div_lut);
	if (div < 1 || div > BLUR_LUT_MAX_DIV) {
		return NULL;
	}
	if (blur_div_lut_div[0] == div) {
		return blur_div_lut[0];
	}
	if (blur_div_lut_div[1] == div) {
		return blur_div_lut[1];
	}
	int slot = blur_div_lut_next;
	blur_div_lut_next ^= 1;
	uint8_t *p = blur_div_lut[slot];
	for (int32_t q = 0; q < 256; q++) {
		for (int32_t r = 0; r < div; r++) {
			*p++ = (uint8_t)q;
		}
	}
	blur_div_lut_div[slot] = div;
	return blur_div_lut[slot];
}

static void box_blur_u8_h(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h, int32_t r)
{
	int32_t div = 2 * r + 1;
	const uint8_t *lut = blur_div_table(div);
	if (lut != NULL) {
		for (int32_t y = 0; y < h; y++) {
			const uint8_t *row = src + (size_t)y * (size_t)w;
			uint8_t *out = dst + (size_t)y * (size_t)w;
			uint32_t sum = 0;
			for (int32_t k = -r; k <= r; k++) {
				int32_t x = k < 0 ? 0 : (k >= w ? w - 1 : k);
				sum += row[x];
			}
			for (int32_t x = 0; x < w; x++) {
				out[x] = lut[sum];
				int32_t o = x - r;
				int32_t i = x + r + 1;
				if (o < 0) {
					o = 0;
				}
				if (i >= w) {
					i = w - 1;
				}
				sum += (uint32_t)row[i] - (uint32_t)row[o];
			}
		}
		return;
	}
	uint64_t recip = div_recip32(div);
	for (int32_t y = 0; y < h; y++) {
		const uint8_t *row = src + (size_t)y * (size_t)w;
		uint8_t *out = dst + (size_t)y * (size_t)w;
		uint32_t sum = 0;
		for (int32_t k = -r; k <= r; k++) {
			int32_t x = k < 0 ? 0 : (k >= w ? w - 1 : k);
			sum += row[x];
		}
		for (int32_t x = 0; x < w; x++) {
			out[x] = (uint8_t)div_by_recip(sum, recip);
			int32_t o = x - r;
			int32_t i = x + r + 1;
			if (o < 0) {
				o = 0;
			}
			if (i >= w) {
				i = w - 1;
			}
			sum += (uint32_t)row[i] - (uint32_t)row[o];
		}
	}
}

static void box_blur_u8_v(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h, int32_t r)
{
	int32_t div = 2 * r + 1;
	const uint8_t *lut = blur_div_table(div);
	if (lut != NULL) {
		uint32_t *acc = (uint32_t *)malloc((size_t)w * sizeof(uint32_t));
		if (acc == NULL) {
			for (int32_t x = 0; x < w; x++) {
				uint32_t sum = 0;
				for (int32_t k = -r; k <= r; k++) {
					int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
					sum += src[(size_t)y * (size_t)w + (size_t)x];
				}
				for (int32_t y = 0; y < h; y++) {
					dst[(size_t)y * (size_t)w + (size_t)x] = lut[sum];
					int32_t o = y - r;
					int32_t i = y + r + 1;
					if (o < 0) {
						o = 0;
					}
					if (i >= h) {
						i = h - 1;
					}
					sum += (uint32_t)src[(size_t)i * (size_t)w + (size_t)x] - (uint32_t)src[(size_t)o * (size_t)w + (size_t)x];
				}
			}
			return;
		}
		memset(acc, 0, (size_t)w * sizeof(uint32_t));
		for (int32_t k = -r; k <= r; k++) {
			int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
			const uint8_t *row = src + (size_t)y * (size_t)w;
			for (int32_t x = 0; x < w; x++) {
				acc[x] += row[x];
			}
		}
		for (int32_t y = 0; y < h; y++) {
			uint8_t *out = dst + (size_t)y * (size_t)w;
			for (int32_t x = 0; x < w; x++) {
				out[x] = lut[acc[x]];
			}
			int32_t o = y - r;
			int32_t i = y + r + 1;
			if (o < 0) {
				o = 0;
			}
			if (i >= h) {
				i = h - 1;
			}
			const uint8_t *orow = src + (size_t)o * (size_t)w;
			const uint8_t *irow = src + (size_t)i * (size_t)w;
			for (int32_t x = 0; x < w; x++) {
				acc[x] += (uint32_t)irow[x] - (uint32_t)orow[x];
			}
		}
		free(acc);
		return;
	}
	uint64_t recip = div_recip32(div);
	/* rows in order: one running sum per column (striding down a column missed the cache) */
	uint32_t *acc = (uint32_t *)malloc((size_t)w * sizeof(uint32_t));
	if (acc == NULL) {
		for (int32_t x = 0; x < w; x++) {
			uint32_t sum = 0;
			for (int32_t k = -r; k <= r; k++) {
				int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
				sum += src[(size_t)y * (size_t)w + (size_t)x];
			}
			for (int32_t y = 0; y < h; y++) {
				dst[(size_t)y * (size_t)w + (size_t)x] = (uint8_t)div_by_recip(sum, recip);
				int32_t o = y - r;
				int32_t i = y + r + 1;
				if (o < 0) {
					o = 0;
				}
				if (i >= h) {
					i = h - 1;
				}
				sum += (uint32_t)src[(size_t)i * (size_t)w + (size_t)x] - (uint32_t)src[(size_t)o * (size_t)w + (size_t)x];
			}
		}
		return;
	}
	memset(acc, 0, (size_t)w * sizeof(uint32_t));
	for (int32_t k = -r; k <= r; k++) {
		int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
		const uint8_t *row = src + (size_t)y * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			acc[x] += row[x];
		}
	}
	for (int32_t y = 0; y < h; y++) {
		uint8_t *out = dst + (size_t)y * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			out[x] = (uint8_t)div_by_recip(acc[x], recip);
		}
		int32_t o = y - r;
		int32_t i = y + r + 1;
		if (o < 0) {
			o = 0;
		}
		if (i >= h) {
			i = h - 1;
		}
		const uint8_t *orow = src + (size_t)o * (size_t)w;
		const uint8_t *irow = src + (size_t)i * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			acc[x] += (uint32_t)irow[x] - (uint32_t)orow[x];
		}
	}
	free(acc);
}

static void box_blur_argb_h_wide(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, int32_t r)
{
	int32_t div = 2 * r + 1;
	uint64_t recip = div_recip32(div);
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
			out[x] = (div_by_recip(sa, recip) << 24) | (div_by_recip(sr, recip) << 16) |
				(div_by_recip(sg, recip) << 8) | div_by_recip(sb, recip);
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

static void box_blur_argb_v_wide(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, int32_t r)
{
	int32_t div = 2 * r + 1;
	uint64_t recip = div_recip32(div);
	uint32_t *acc = (uint32_t *)malloc((size_t)w * 4 * sizeof(uint32_t));
	if (acc == NULL) {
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
				dst[(size_t)y * (size_t)w + (size_t)x] = (div_by_recip(sa, recip) << 24) |
					(div_by_recip(sr, recip) << 16) | (div_by_recip(sg, recip) << 8) | div_by_recip(sb, recip);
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
		return;
	}
	uint32_t *sa = acc, *sr = acc + w, *sg = acc + 2 * (size_t)w, *sb = acc + 3 * (size_t)w;
	memset(acc, 0, (size_t)w * 4 * sizeof(uint32_t));
	for (int32_t k = -r; k <= r; k++) {
		int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
		const uint32_t *row = src + (size_t)y * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			uint32_t c = row[x];
			sa[x] += c >> 24;
			sr[x] += (c >> 16) & 255;
			sg[x] += (c >> 8) & 255;
			sb[x] += c & 255;
		}
	}
	for (int32_t y = 0; y < h; y++) {
		uint32_t *out = dst + (size_t)y * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			out[x] = (div_by_recip(sa[x], recip) << 24) | (div_by_recip(sr[x], recip) << 16) |
				(div_by_recip(sg[x], recip) << 8) | div_by_recip(sb[x], recip);
		}
		int32_t o = y - r;
		int32_t i = y + r + 1;
		if (o < 0) {
			o = 0;
		}
		if (i >= h) {
			i = h - 1;
		}
		const uint32_t *orow = src + (size_t)o * (size_t)w;
		const uint32_t *irow = src + (size_t)i * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			uint32_t oc = orow[x], ic = irow[x];
			sa[x] += (ic >> 24) - (oc >> 24);
			sr[x] += ((ic >> 16) & 255) - ((oc >> 16) & 255);
			sg[x] += ((ic >> 8) & 255) - ((oc >> 8) & 255);
			sb[x] += (ic & 255) - (oc & 255);
		}
	}
	free(acc);
}

/* Two channels in one 32-bit sum: R in bits 16..31 with B in bits 0..15, and A in bits 16..31 with G in
   bits 0..15. A 16-bit lane holds the sum of up to 255 values of 0..255 (65025), so radii up to 127 are
   exact; the sliding window then adds and removes two channels at once (half the work of the old four sums). */
static void box_blur_argb_h(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, int32_t r)
{
	if (r > 127) {
		box_blur_argb_h_wide(dst, src, w, h, r);
		return;
	}
	int32_t div = 2 * r + 1;
	const uint8_t *lut = blur_div_table(div);
	const uint32_t lanes = 0x00FF00FFu;
	if (lut != NULL) {
		for (int32_t y = 0; y < h; y++) {
			const uint32_t *row = src + (size_t)y * (size_t)w;
			uint32_t *out = dst + (size_t)y * (size_t)w;
			uint32_t srb = 0, sag = 0;
			for (int32_t k = -r; k <= r; k++) {
				int32_t x = k < 0 ? 0 : (k >= w ? w - 1 : k);
				uint32_t c = row[x];
				srb += c & lanes;
				sag += (c >> 8) & lanes;
			}
			for (int32_t x = 0; x < w; x++) {
				out[x] = ((uint32_t)lut[sag >> 16] << 24) | ((uint32_t)lut[srb >> 16] << 16) |
					((uint32_t)lut[sag & 0xFFFFu] << 8) | (uint32_t)lut[srb & 0xFFFFu];
				int32_t o = x - r;
				int32_t i = x + r + 1;
				if (o < 0) {
					o = 0;
				}
				if (i >= w) {
					i = w - 1;
				}
				uint32_t oc = row[o], ic = row[i];
				srb += (ic & lanes) - (oc & lanes);
				sag += ((ic >> 8) & lanes) - ((oc >> 8) & lanes);
			}
		}
		return;
	}
	uint64_t recip = div_recip32(div);
	for (int32_t y = 0; y < h; y++) {
		const uint32_t *row = src + (size_t)y * (size_t)w;
		uint32_t *out = dst + (size_t)y * (size_t)w;
		uint32_t srb = 0, sag = 0;
		for (int32_t k = -r; k <= r; k++) {
			int32_t x = k < 0 ? 0 : (k >= w ? w - 1 : k);
			uint32_t c = row[x];
			srb += c & lanes;
			sag += (c >> 8) & lanes;
		}
		for (int32_t x = 0; x < w; x++) {
			out[x] = (div_by_recip(sag >> 16, recip) << 24) | (div_by_recip(srb >> 16, recip) << 16) |
				(div_by_recip(sag & 0xFFFFu, recip) << 8) | div_by_recip(srb & 0xFFFFu, recip);
			int32_t o = x - r;
			int32_t i = x + r + 1;
			if (o < 0) {
				o = 0;
			}
			if (i >= w) {
				i = w - 1;
			}
			uint32_t oc = row[o], ic = row[i];
			srb += (ic & lanes) - (oc & lanes);
			sag += ((ic >> 8) & lanes) - ((oc >> 8) & lanes);
		}
	}
}

static void box_blur_argb_v(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, int32_t r)
{
	if (r > 127) {
		box_blur_argb_v_wide(dst, src, w, h, r);
		return;
	}
	int32_t div = 2 * r + 1;
	const uint8_t *lut = blur_div_table(div);
	const uint32_t lanes = 0x00FF00FFu;
	if (lut != NULL) {
		uint32_t *acc = (uint32_t *)malloc((size_t)w * 2 * sizeof(uint32_t));
		if (acc == NULL) {
			for (int32_t x = 0; x < w; x++) {
				uint32_t srb = 0, sag = 0;
				for (int32_t k = -r; k <= r; k++) {
					int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
					uint32_t c = src[(size_t)y * (size_t)w + (size_t)x];
					srb += c & lanes;
					sag += (c >> 8) & lanes;
				}
				for (int32_t y = 0; y < h; y++) {
					dst[(size_t)y * (size_t)w + (size_t)x] = ((uint32_t)lut[sag >> 16] << 24) |
						((uint32_t)lut[srb >> 16] << 16) | ((uint32_t)lut[sag & 0xFFFFu] << 8) | (uint32_t)lut[srb & 0xFFFFu];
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
					srb += (ic & lanes) - (oc & lanes);
					sag += ((ic >> 8) & lanes) - ((oc >> 8) & lanes);
				}
			}
			return;
		}
		uint32_t *srb = acc, *sag = acc + w;
		memset(acc, 0, (size_t)w * 2 * sizeof(uint32_t));
		for (int32_t k = -r; k <= r; k++) {
			int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
			const uint32_t *row = src + (size_t)y * (size_t)w;
			for (int32_t x = 0; x < w; x++) {
				uint32_t c = row[x];
				srb[x] += c & lanes;
				sag[x] += (c >> 8) & lanes;
			}
		}
		for (int32_t y = 0; y < h; y++) {
			uint32_t *out = dst + (size_t)y * (size_t)w;
			for (int32_t x = 0; x < w; x++) {
				uint32_t rb = srb[x], ag = sag[x];
				out[x] = ((uint32_t)lut[ag >> 16] << 24) | ((uint32_t)lut[rb >> 16] << 16) |
					((uint32_t)lut[ag & 0xFFFFu] << 8) | (uint32_t)lut[rb & 0xFFFFu];
			}
			int32_t o = y - r;
			int32_t i = y + r + 1;
			if (o < 0) {
				o = 0;
			}
			if (i >= h) {
				i = h - 1;
			}
			const uint32_t *orow = src + (size_t)o * (size_t)w;
			const uint32_t *irow = src + (size_t)i * (size_t)w;
			for (int32_t x = 0; x < w; x++) {
				uint32_t oc = orow[x], ic = irow[x];
				srb[x] += (ic & lanes) - (oc & lanes);
				sag[x] += ((ic >> 8) & lanes) - ((oc >> 8) & lanes);
			}
		}
		free(acc);
		return;
	}
	uint64_t recip = div_recip32(div);
	uint32_t *acc = (uint32_t *)malloc((size_t)w * 2 * sizeof(uint32_t));
	if (acc == NULL) {
		for (int32_t x = 0; x < w; x++) {
			uint32_t srb = 0, sag = 0;
			for (int32_t k = -r; k <= r; k++) {
				int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
				uint32_t c = src[(size_t)y * (size_t)w + (size_t)x];
				srb += c & lanes;
				sag += (c >> 8) & lanes;
			}
			for (int32_t y = 0; y < h; y++) {
				dst[(size_t)y * (size_t)w + (size_t)x] = (div_by_recip(sag >> 16, recip) << 24) |
					(div_by_recip(srb >> 16, recip) << 16) | (div_by_recip(sag & 0xFFFFu, recip) << 8) |
					div_by_recip(srb & 0xFFFFu, recip);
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
				srb += (ic & lanes) - (oc & lanes);
				sag += ((ic >> 8) & lanes) - ((oc >> 8) & lanes);
			}
		}
		return;
	}
	uint32_t *srb = acc, *sag = acc + w;
	memset(acc, 0, (size_t)w * 2 * sizeof(uint32_t));
	for (int32_t k = -r; k <= r; k++) {
		int32_t y = k < 0 ? 0 : (k >= h ? h - 1 : k);
		const uint32_t *row = src + (size_t)y * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			uint32_t c = row[x];
			srb[x] += c & lanes;
			sag[x] += (c >> 8) & lanes;
		}
	}
	for (int32_t y = 0; y < h; y++) {
		uint32_t *out = dst + (size_t)y * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			uint32_t rb = srb[x], ag = sag[x];
			out[x] = (div_by_recip(ag >> 16, recip) << 24) | (div_by_recip(rb >> 16, recip) << 16) |
				(div_by_recip(ag & 0xFFFFu, recip) << 8) | div_by_recip(rb & 0xFFFFu, recip);
		}
		int32_t o = y - r;
		int32_t i = y + r + 1;
		if (o < 0) {
			o = 0;
		}
		if (i >= h) {
			i = h - 1;
		}
		const uint32_t *orow = src + (size_t)o * (size_t)w;
		const uint32_t *irow = src + (size_t)i * (size_t)w;
		for (int32_t x = 0; x < w; x++) {
			uint32_t oc = orow[x], ic = irow[x];
			srb[x] += (ic & lanes) - (oc & lanes);
			sag[x] += ((ic >> 8) & lanes) - ((oc >> 8) & lanes);
		}
	}
	free(acc);
}

/* exact (num / alpha) for num <= 65152 with a 32-bit reciprocal (the 3DS has no divide instruction;
   the unpremultiply loops divided by the alpha three times a pixel for every translucent edge pixel) */
static uint32_t alpha_recip[256];
static inline uint32_t div_alpha(uint32_t num, uint32_t alpha)
{
	if (alpha < 2) {
		return num; /* alpha 1: num is at most 255 */
	}
	uint32_t inv = alpha_recip[alpha];
	if (inv == 0) {
		inv = (uint32_t)(0xFFFFFFFFull / alpha) + 1;
		alpha_recip[alpha] = inv;
	}
	return (uint32_t)(((uint64_t)num * inv) >> 32);
}

/* a filter's picture stays on the CPU: an object's is made there again each time it changes. Not the game's own canvas (stageCanvas):
   one blur, or one frame without room for its surface, kept all that the game drew into it on the CPU for the rest of the play
   (@gfx_canvas_faults, 2026-12-23) */
static void filtered_by_cpu(BitmapData *target)
{
	if (target != Gpu_screen && !target->stageCanvas) {
		target->gpuNoAuto = true;
	}
}

/* A WIDE BLUR AT A SMALLER SIZE. Beyond 16 pixels a blur leaves nothing that is one pixel wide: the picture is averaged into cells
   of 2, 4 or 8 pixels along that axis, blurred there, and drawn back large with its values between the cells' middles. Fewer
   pixels are blurred at each pass, and the two work pictures are smaller by the same factor (a background of 2113 x 778 took
   two of 6.4 MB). One pass is so cheap that the smaller size pays from 64 pixels on only (measured).
   ADAPTATION: not Flash's own pixels, up to 10 steps of 255 beside them (test @blur_small). FLASH_BLUR_FULL=1 on the PC blurs at
   the full size. The idea is that of next2d/player's FilterApplyBlurFilterUseCase (MIT, Next2D); the code and the steps are
   this engine's own. */
bool FilterNative_blurFull; /* the full size for every blur (@blur_small, FLASH_BLUR_FULL) */

static int32_t blur_cell(int32_t r, int32_t passes)
{
	static int asked = -1;
	if (asked < 0) {
		const char *v = getenv("FLASH_BLUR_FULL");
		asked = v != NULL && v[0] == '1';
	}
	return FilterNative_blurFull || asked == 1 || r <= (passes == 1 ? 32 : 8) ? 1 : r <= 32 ? 2 : r <= 64 ? 4 : 8;
}

/* is the outermost row or column of pixels anywhere drawn on? The blur goes on beyond the picture with those pixels as they are,
   which a cell's average is not: such a picture is blurred at its full size (one with room around it for its blur is not) */
static bool blur_edges(const BitmapData *source, int32_t x0, int32_t y0, int32_t w, int32_t h)
{
	for (int32_t y = 0; y < h; y++) {
		if (y0 + y < 0 || y0 + y >= source->height) {
			continue;
		}
		const uint32_t *row = source->pixels + (size_t)(y0 + y) * (size_t)source->width;
		const int32_t step = y == 0 || y == h - 1 || w < 2 ? 1 : w - 1;
		for (int32_t x = 0; x < w; x += step) {
			if (x0 + x >= 0 && x0 + x < source->width && row[x0 + x] >> 24 != 0) {
				return true;
			}
		}
	}
	return false;
}

/* the radius in cells whose box is the nearest to 2 r + 1 pixels */
static int32_t blur_cells(int32_t r, int32_t cell)
{
	return cell == 1 ? r : (2 * r + 1) / (2 * cell);
}

/* premultiplied, as the blur wants it */
static inline uint32_t blur_premultiply(uint32_t c)
{
	const uint32_t al = c >> 24;
	if (al == 0 || al == 255) {
		return al == 0 ? 0 : c;
	}
	return al << 24 | (((c >> 16) & 255) * al + 127) / 255 << 16 | (((c >> 8) & 255) * al + 127) / 255 << 8 | ((c & 255) * al + 127) / 255;
}

/* one row of cells: the average of ky rows (fewer at the end) from y on, each cell kx pixels (fewer at the end). sum: 4 a cell */
static void blur_cells_row(uint32_t *out, uint32_t *sum, const BitmapData *source, int32_t sx0, int32_t sy, int32_t w, int32_t rows, int32_t kx)
{
	const int32_t cells = (w + kx - 1) / kx;
	memset(sum, 0, (size_t)cells * 4 * sizeof *sum);
	for (int32_t j = 0; j < rows; j++) {
		if (sy + j < 0 || sy + j >= source->height) {
			continue;
		}
		const uint32_t *row = source->pixels + (size_t)(sy + j) * (size_t)source->width;
		uint32_t *cell = sum;
		for (int32_t x = 0; x < w; cell += 4) {
			const int32_t end = x + kx < w ? x + kx : w;
			for (; x < end; x++) {
				const int32_t sx = sx0 + x;
				if (sx >= 0 && sx < source->width && row[sx] >> 24 != 0) {
					const uint32_t c = blur_premultiply(row[sx]);
					cell[0] += c >> 24, cell[1] += (c >> 16) & 255, cell[2] += (c >> 8) & 255, cell[3] += c & 255;
				}
			}
		}
	}
	for (int32_t i = 0; i < cells; i++, sum += 4) {
		const uint32_t n = (uint32_t)rows * (uint32_t)(i == cells - 1 ? w - i * kx : kx), half = n / 2;
		out[i] = (sum[0] + half) / n << 24 | (sum[1] + half) / n << 16 | (sum[2] + half) / n << 8 | (sum[3] + half) / n;
	}
}

/* a colour f / 256 of the way from a to b: two channels in each word */
static inline uint32_t blur_between(uint32_t a, uint32_t b, uint32_t f)
{
	if (a == b) {
		return a;
	}
	const uint32_t m = 0x00FF00FFu;
	const uint32_t low = ((a & m) * (256 - f) + (b & m) * f + 0x00800080u) >> 8 & m;
	return low | ((((a >> 8) & m) * (256 - f) + ((b >> 8) & m) * f + 0x00800080u) & ~m);
}

/* where pixel i lies between the cells' middles: the cell before it, and how far on to the next one in 256ths */
static inline int32_t blur_place(int32_t i, int32_t cell, int32_t cells, uint32_t *f)
{
	const int32_t at = ((2 * i + 1) * 128) / cell - 128; /* 256ths of a cell from the first one's middle */
	*f = 0;
	if (at <= 0) {
		return 0;
	}
	if (at >> 8 >= cells - 1) {
		return cells - 1;
	}
	*f = (uint32_t)at & 255;
	return at >> 8;
}

/* row y of the large picture; mid has room for a row of cells */
static void blur_large_row(uint32_t *out, uint32_t *mid, const uint32_t *small, int32_t w, int32_t cw, int32_t ch, int32_t kx, int32_t ky, int32_t y)
{
	uint32_t f;
	const int32_t cy = blur_place(y, ky, ch, &f);
	const uint32_t *a = small + (size_t)cy * (size_t)cw;
	if (f != 0) {
		for (int32_t i = 0; i < cw; i++) {
			mid[i] = blur_between(a[i], a[i + cw], f);
		}
		a = mid;
	}
	for (int32_t x = 0; x < w; x++) {
		const int32_t cx = blur_place(x, kx, cw, &f);
		out[x] = f == 0 ? a[cx] : blur_between(a[cx], a[cx + 1], f);
	}
}

void FilterNative_blur(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	Number blurX, Number blurY, int32_t quality)
{
	if (target == NULL || source == NULL) {
		return;
	}
	if (Gpu_surfaceFilters && target->gpuSurface && source == target) {
		int32_t gsx0 = (int32_t)as3_floor(sourceRect.x), gsy0 = (int32_t)as3_floor(sourceRect.y);
		int32_t gw = (int32_t)sourceRect.width, gh = (int32_t)sourceRect.height;
		int32_t gdx0 = (int32_t)as3_floor(destPoint.x), gdy0 = (int32_t)as3_floor(destPoint.y);
		int32_t grx = blurX > 0 ? (int32_t)(blurX * 0.5) : 0;
		int32_t gry = blurY > 0 ? (int32_t)(blurY * 0.5) : 0;
		int32_t gpasses = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
		if (gsx0 == 0 && gsy0 == 0 && gdx0 == 0 && gdy0 == 0 && gw > 0 && gh > 0 &&
				gw <= target->width && gh <= target->height && Gpu_filterBlur(target, gw, gh, grx, gry, gpasses)) {
			return;
		}
	}
	FLASH_PROF(FLASH_PROF_FILTER, target, source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(target);
	BITMAP_PIXELS(source);
	BITMAP_PIXELS(target);
	BITMAP_WRITTEN(target);
	target->solid = false;
	filtered_by_cpu(target);
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)sourceRect.width, h = (int32_t)sourceRect.height;
	int32_t dx0 = (int32_t)as3_floor(destPoint.x), dy0 = (int32_t)as3_floor(destPoint.y);
	if (w <= 0 || h <= 0) {
		return;
	}
	int32_t rx = blurX > 0 ? (int32_t)(blurX * 0.5) : 0;
	int32_t ry = blurY > 0 ? (int32_t)(blurY * 0.5) : 0;
	int32_t passes = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
	bool same = source == target;
	bool identity = same && sx0 == dx0 && sy0 == dy0;
	/* no blur radius: the two premultiply loops change nothing but their rounding; do it in one pass with no buffers */
	if (rx == 0 && ry == 0 && (!same || identity)) {
		for (int32_t y = 0; y < h; y++) {
			int32_t sy = sy0 + y, dy = dy0 + y;
			if (dy < 0 || dy >= target->height) {
				continue;
			}
			const uint32_t *srcRow = sy >= 0 && sy < source->height ? source->pixels + (size_t)sy * (size_t)source->width : NULL;
			uint32_t *outRow = target->pixels + (size_t)dy * (size_t)target->width;
			for (int32_t x = 0; x < w; x++) {
				int32_t dx = dx0 + x;
				if (dx < 0 || dx >= target->width) {
					continue;
				}
				int32_t sx = sx0 + x;
				uint32_t c = srcRow != NULL && sx >= 0 && sx < source->width ? srcRow[sx] : 0;
				uint32_t al = c >> 24;
				if (al == 0) {
					outRow[dx] = target->transparent ? 0 : 0xFF000000u;
				} else if (al == 255) {
					outRow[dx] = c;
				} else {
					uint32_t r = (((c >> 16) & 255) * al + 127) / 255;
					uint32_t g = (((c >> 8) & 255) * al + 127) / 255;
					uint32_t bl = ((c & 255) * al + 127) / 255;
					r = div_alpha(r * 255u + (al >> 1), al);
					g = div_alpha(g * 255u + (al >> 1), al);
					bl = div_alpha(bl * 255u + (al >> 1), al);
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
		return;
	}
	/* the work pictures: cells of kx x ky pixels, cw x ch of them (blur_cell; 1 x 1: the pixels themselves) */
	int32_t kx = blur_cell(rx, passes), ky = blur_cell(ry, passes);
	if ((kx > 1 || ky > 1) && blur_edges(source, sx0, sy0, w, h)) {
		kx = ky = 1;
	}
	const int32_t cw = (w + kx - 1) / kx, ch = (h + ky - 1) / ky;
	const bool reduced = kx > 1 || ky > 1;
	size_t n = (size_t)cw * (size_t)ch;
	uint32_t *a = malloc(n * sizeof(uint32_t));
	uint32_t *b = malloc(n * sizeof(uint32_t));
	uint32_t *rowOf = reduced ? malloc(((size_t)w + 4 * (size_t)cw) * sizeof(uint32_t)) : NULL; /* a large row and one of cells (or their sums) */
	if (a == NULL || b == NULL || (reduced && rowOf == NULL)) {
		free(a);
		free(b);
		free(rowOf);
		return;
	}
	for (int32_t y = 0; reduced && y < ch; y++) {
		blur_cells_row(a + (size_t)y * (size_t)cw, rowOf + w, source, sx0, sy0 + y * ky, w, y == ch - 1 ? h - y * ky : ky, kx);
	}
	/* Read and premultiply RGB by alpha so transparent pixels do not bleed black halos. */
	for (int32_t y = 0; !reduced && y < h; y++) {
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
				dstRow[x] = blur_premultiply(srcRow[sx]);
			}
		}
	}
	uint32_t *cur = a, *tmp = b;
	rx = blur_cells(rx, kx), ry = blur_cells(ry, ky);
	for (int32_t p = 0; p < passes; p++) {
		if (rx > 0) {
			box_blur_argb_h(tmp, cur, cw, ch, rx);
			uint32_t *sw = cur;
			cur = tmp;
			tmp = sw;
		}
		if (ry > 0) {
			box_blur_argb_v(tmp, cur, cw, ch, ry);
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
		if (reduced) {
			blur_large_row(rowOf, rowOf + w, cur, w, cw, ch, kx, ky, y);
			inRow = rowOf;
		}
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
				uint32_t r = div_alpha(((c >> 16) & 255) * 255u + (al >> 1), al);
				uint32_t g = div_alpha(((c >> 8) & 255) * 255u + (al >> 1), al);
				uint32_t bl = div_alpha((c & 255) * 255u + (al >> 1), al);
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
	free(rowOf);
}

/* one shadow pixel: the shadow colour with its scaled alpha `sa` (0..255) put with the source pixel s */
/* Small shadows (menu text, buttons) fit here: no malloc/free and no allocator churn every frame */
#define SHADOW_SCRATCH_PIXELS (16 * 1024)
static uint8_t shadow_scratch_a[SHADOW_SCRATCH_PIXELS];
static uint8_t shadow_scratch_b[SHADOW_SCRATCH_PIXELS];

static inline uint32_t shadow_pixel(uint32_t s, uint32_t sa, uint32_t rgb, bool inner, bool knockout, bool hideObject)
{
	if (inner) {
		uint32_t al = s >> 24;
		uint32_t ia = (sa * al) / 255u;
		uint32_t inside = (ia << 24) | rgb;
		if (knockout) {
			return inside;
		}
		if (ia == 0) {
			return s;
		}
		if (ia == 255) {
			return inside;
		}
		if (al == 255) {
			/* filter_over((ia << 24) | rgb, opaque s) with ia == sa: the 255s cancel, so 3 fast
			   divisions by 255 instead of the three runtime divisions by 65025 in filter_over
			   (the opaque pixels of text and buttons were most of an inner shadow's cost) */
			uint32_t inv = 255u - sa;
			uint32_t r = (((rgb >> 16) & 255u) * sa + ((s >> 16) & 255u) * inv + 127u) / 255u;
			uint32_t g = (((rgb >> 8) & 255u) * sa + ((s >> 8) & 255u) * inv + 127u) / 255u;
			uint32_t b = ((rgb & 255u) * sa + (s & 255u) * inv + 127u) / 255u;
			return 0xFF000000u | (r << 16) | (g << 8) | b;
		}
		return filter_over(inside, s);
	}
	if (knockout) {
		uint32_t al = s >> 24;
		uint32_t ka = sa > al ? sa - al : 0u;
		return (ka << 24) | rgb;
	}
	if (hideObject) {
		return (sa << 24) | rgb;
	}
	uint32_t al = s >> 24;
	if (al == 0) {
		return (sa << 24) | rgb;
	}
	if (al == 255 || sa == 0) {
		return s;
	}
	return filter_over(s, (sa << 24) | rgb);
}

void FilterNative_shadow(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	uint32_t color, Number alpha, Number blurX, Number blurY, Number strength, int32_t quality,
	Number dx, Number dy, bool inner, bool knockout, bool hideObject)
{
	if (target == NULL || source == NULL) {
		return;
	}
	if (Gpu_surfaceFilters && target->gpuSurface && source == target) {
		int32_t gsx0 = (int32_t)as3_floor(sourceRect.x), gsy0 = (int32_t)as3_floor(sourceRect.y);
		int32_t gw = (int32_t)sourceRect.width, gh = (int32_t)sourceRect.height;
		int32_t gdx0 = (int32_t)as3_floor(destPoint.x), gdy0 = (int32_t)as3_floor(destPoint.y);
		if (gsx0 == 0 && gsy0 == 0 && gdx0 == 0 && gdy0 == 0 && gw > 0 && gh > 0 &&
				gw <= target->width && gh <= target->height) {
			int32_t gox = (int32_t)as3_floor(dx + 0.5), goy = (int32_t)as3_floor(dy + 0.5);
			int32_t grx = blurX > 0 ? (int32_t)(blurX * 0.5) : 0;
			int32_t gry = blurY > 0 ? (int32_t)(blurY * 0.5) : 0;
			int32_t gpasses = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
			Number gscale = strength * alpha;
			if (gscale < 0.0) {
				gscale = 0.0;
			}
			if (Gpu_filterShadow(target, gw, gh, color & 0xFFFFFFu, grx, gry, gpasses, gox, goy, gscale, inner, knockout, hideObject)) {
				return;
			}
		}
	}
	FLASH_PROF(FLASH_PROF_FILTER, target, source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(target);
	BITMAP_PIXELS(source);
	BITMAP_PIXELS(target);
	BITMAP_WRITTEN(target);
	target->solid = false;
	filtered_by_cpu(target);
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)sourceRect.width, h = (int32_t)sourceRect.height;
	int32_t dx0 = (int32_t)as3_floor(destPoint.x), dy0 = (int32_t)as3_floor(destPoint.y);
	if (w <= 0 || h <= 0) {
		return;
	}
	int32_t ox = (int32_t)as3_floor(dx + 0.5), oy = (int32_t)as3_floor(dy + 0.5);
	int32_t rx = blurX > 0 ? (int32_t)(blurX * 0.5) : 0;
	int32_t ry = blurY > 0 ? (int32_t)(blurY * 0.5) : 0;
	int32_t passes = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
	uint32_t rgb = color & 0xFFFFFFu;
	float scale = (float)(strength * alpha);
	if (scale < 0.0f) {
		scale = 0.0f;
	}
	/* the scaled alpha of every mask value (0..255), once a call: was a float multiply and two conversions
	   on every pixel (the 3DS FPU is slow) */
	uint8_t lut[256];
	for (int32_t m = 0; m < 256; m++) {
		float sf = (float)m * scale;
		lut[m] = sf >= 255.0f ? 255u : (uint8_t)(uint32_t)sf;
	}
	bool identity = source == target && sx0 == dx0 && sy0 == dy0;
	/* no blur and no shift, in place: the alpha plane is the source's own alpha, so one pass over the pixels does it */
	if (rx == 0 && ry == 0 && ox == 0 && oy == 0 && identity) {
		/* The output colour of this filter is a fixed per-alpha blend of the source colour and the shadow colour:
		   tables of alphaOut and fixed-point coefficients replace the divisions and branches per pixel. */
		uint32_t kR[256], kG[256], kB[256], kS[256];
		uint8_t outA[256];
		bool fast = !knockout && !hideObject;
		if (fast) {
			for (int32_t a = 0; a < 256; a++) {
				uint32_t sa = lut[inner ? 255 - a : a];
				if (!inner) {
					if (a == 255 || (sa == 0 && a > 0)) {
						outA[a] = (uint8_t)a;
						kS[a] = 65536u;
						kR[a] = kG[a] = kB[a] = 0;
					} else if (a == 0) {
						outA[a] = (uint8_t)sa;
						kS[a] = 0;
						kR[a] = (rgb >> 16) << 16;
						kG[a] = ((rgb >> 8) & 255u) << 16;
						kB[a] = (rgb & 255u) << 16;
					} else {
						uint32_t den = (uint32_t)a * 255u + sa * (255u - (uint32_t)a);
						uint32_t inv = filt_recip32(den);
						uint32_t ws = (uint32_t)a * 255u, wr = sa * (255u - (uint32_t)a);
						outA[a] = (uint8_t)((den + 127u) / 255u);
						kS[a] = (uint32_t)(((uint64_t)ws * inv) >> 16);
						kR[a] = (uint32_t)(((uint64_t)(wr * ((rgb >> 16) & 255u)) * inv) >> 16);
						kG[a] = (uint32_t)(((uint64_t)(wr * ((rgb >> 8) & 255u)) * inv) >> 16);
						kB[a] = (uint32_t)(((uint64_t)(wr * (rgb & 255u)) * inv) >> 16);
					}
				} else {
					uint32_t ia = (sa * (uint32_t)a) / 255u;
					if (ia == 0) {
						outA[a] = (uint8_t)a;
						kS[a] = 65536u;
						kR[a] = kG[a] = kB[a] = 0;
					} else if (ia == 255) {
						outA[a] = 255;
						kS[a] = 0;
						kR[a] = ((rgb >> 16) & 255u) << 16;
						kG[a] = ((rgb >> 8) & 255u) << 16;
						kB[a] = (rgb & 255u) << 16;
					} else {
						uint32_t inv255 = 255u - ia;
						uint32_t den = ia * 255u + (uint32_t)a * inv255;
						uint32_t inv = filt_recip32(den);
						uint32_t ws = (uint32_t)a * inv255, wr = ia * 255u;
						outA[a] = (uint8_t)((den + 127u) / 255u);
						kS[a] = (uint32_t)(((uint64_t)ws * inv) >> 16);
						kR[a] = (uint32_t)(((uint64_t)(wr * ((rgb >> 16) & 255u)) * inv) >> 16);
						kG[a] = (uint32_t)(((uint64_t)(wr * ((rgb >> 8) & 255u)) * inv) >> 16);
						kB[a] = (uint32_t)(((uint64_t)(wr * (rgb & 255u)) * inv) >> 16);
					}
				}
			}
		}
		for (int32_t y = 0; y < h; y++) {
			int32_t ty = dy0 + y;
			if (ty < 0 || ty >= target->height) {
				continue;
			}
			uint32_t *row = target->pixels + (size_t)ty * (size_t)target->width;
			for (int32_t x = 0; x < w; x++) {
				int32_t tx = dx0 + x;
				if (tx < 0 || tx >= target->width) {
					continue;
				}
				uint32_t s = row[tx];
				if (fast) {
					uint32_t a = s >> 24;
					uint32_t r = (((s >> 16) & 255u) * kS[a] + kR[a] + 32768u) >> 16;
					uint32_t g = (((s >> 8) & 255u) * kS[a] + kG[a] + 32768u) >> 16;
					uint32_t b = ((s & 255u) * kS[a] + kB[a] + 32768u) >> 16;
					if (r > 255u) {
						r = 255u;
					}
					if (g > 255u) {
						g = 255u;
					}
					if (b > 255u) {
						b = 255u;
					}
					uint32_t res = ((uint32_t)outA[a] << 24) | (r << 16) | (g << 8) | b;
					if (!target->transparent) {
						res |= 0xFF000000u;
					}
					if (res != s) {
						row[tx] = res;
					}
					continue;
				}
				uint32_t al = s >> 24;
				if (!inner && !knockout && !hideObject && al == 255) {
					continue; /* the glow goes under an opaque source: nothing changes */
				}
				uint32_t mask = inner ? 255u - al : al;
				uint32_t res = shadow_pixel(s, lut[mask], rgb, inner, knockout, hideObject);
				if (!target->transparent) {
					res |= 0xFF000000u;
				}
				if (res != s) {
					row[tx] = res;
				}
			}
		}
		return;
	}
	size_t n = (size_t)w * (size_t)h;
	uint32_t *srcCopy = NULL;
	/* in place with another source rectangle: keep a copy of the original source pixels; elsewhere
	   the source can be read where it is (most calls filter a bitmap in place at its own origin) */
	bool direct = source != target || (sx0 == dx0 && sy0 == dy0);
	if (!direct) {
		srcCopy = malloc(n * sizeof(uint32_t));
		if (srcCopy == NULL) {
			return;
		}
		for (int32_t y = 0; y < h; y++) {
			int32_t sy = sy0 + y;
			uint32_t *dstRow = srcCopy + (size_t)y * (size_t)w;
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
	}
	uint8_t *shA, *shB;
	bool shScratch = n <= SHADOW_SCRATCH_PIXELS;
	if (shScratch) {
		AS3_SKIP_ROOT_ONCE(shadow_scratch_a);
		AS3_SKIP_ROOT_ONCE(shadow_scratch_b);
		shA = shadow_scratch_a;
		shB = shadow_scratch_b;
	} else {
		shA = malloc(n);
		shB = malloc(n);
		if (shA == NULL || shB == NULL) {
			free(srcCopy);
			free(shA);
			free(shB);
			return;
		}
	}
	/* the alpha plane (inverted for an inner shadow), shifted by ox / oy, directly from the source */
	for (int32_t y = 0; y < h; y++) {
		int32_t py = y - oy;
		uint8_t *shRow = shA + (size_t)y * (size_t)w;
		if (py < 0 || py >= h) {
			memset(shRow, inner ? 255 : 0, (size_t)w);
			continue;
		}
		int32_t sy = sy0 + py;
		if (sy < 0 || sy >= source->height) {
			memset(shRow, inner ? 255 : 0, (size_t)w);
			continue;
		}
		const uint32_t *srcRow = source->pixels + (size_t)sy * (size_t)source->width;
		for (int32_t x = 0; x < w; x++) {
			int32_t px = x - ox;
			uint32_t a = 0;
			if (px >= 0 && px < w) {
				int32_t sx = sx0 + px;
				if (sx >= 0 && sx < source->width) {
					a = srcRow[sx] >> 24;
				}
			}
			shRow[x] = inner ? (uint8_t)(255u - a) : (uint8_t)a;
		}
	}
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
	for (int32_t y = 0; y < h; y++) {
		int32_t ty = dy0 + y;
		if (ty < 0 || ty >= target->height) {
			continue;
		}
		uint32_t *outRow = target->pixels + (size_t)ty * (size_t)target->width;
		const uint8_t *shRow = cur + (size_t)y * (size_t)w;
		const uint32_t *copyRow = srcCopy != NULL ? srcCopy + (size_t)y * (size_t)w : NULL;
		int32_t sy = sy0 + y;
		const uint32_t *srcRow = NULL;
		if (copyRow == NULL && sy >= 0 && sy < source->height) {
			srcRow = source->pixels + (size_t)sy * (size_t)source->width;
		}
		for (int32_t x = 0; x < w; x++) {
			int32_t tx = dx0 + x;
			if (tx < 0 || tx >= target->width) {
				continue;
			}
			uint32_t s;
			if (copyRow != NULL) {
				s = copyRow[x];
			} else {
				int32_t sx = sx0 + x;
				s = (srcRow != NULL && sx >= 0 && sx < source->width) ? srcRow[sx] : 0;
			}
			uint32_t al = s >> 24;
			uint32_t res;
			if (!inner && !knockout && !hideObject) {
				if (al == 255) {
					continue; /* the shadow goes under an opaque source: nothing changes */
				}
				uint32_t sa = lut[shRow[x]];
				if (al == 0) {
					res = (sa << 24) | rgb;
				} else if (sa == 0) {
					res = s;
				} else {
					res = filter_over(s, (sa << 24) | rgb);
				}
			} else if (inner && !knockout) {
				if (target->transparent && al == 0) {
					continue; /* the inner shadow is drawn inside the source only: transparent stays */
				}
				uint32_t sa = lut[shRow[x]];
				uint32_t ia = (sa * al) / 255u;
				if (ia == 0) {
					res = s;
				} else if (ia == 255) {
					res = (255u << 24) | rgb;
				} else if (al == 255) {
					uint32_t inv = 255u - sa;
					uint32_t r = (((rgb >> 16) & 255u) * sa + ((s >> 16) & 255u) * inv + 127u) / 255u;
					uint32_t g = (((rgb >> 8) & 255u) * sa + ((s >> 8) & 255u) * inv + 127u) / 255u;
					uint32_t b = ((rgb & 255u) * sa + (s & 255u) * inv + 127u) / 255u;
					res = 0xFF000000u | (r << 16) | (g << 8) | b;
				} else {
					res = filter_over((ia << 24) | rgb, s);
				}
			} else {
				res = shadow_pixel(s, lut[shRow[x]], rgb, inner, knockout, hideObject);
			}
			if (!target->transparent) {
				res |= 0xFF000000u;
			}
			if (!identity || res != s) {
				outRow[tx] = res;
			}
		}
	}
	free(srcCopy);
	if (!shScratch) {
		free(shA);
		free(shB);
	}
}
