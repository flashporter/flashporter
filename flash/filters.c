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

/* THE SAME NOISE AGAIN. The last large one that was made, and with what: asked for once more it is a copy, which shares the pixels
   while neither is painted on (Happy Wheels' menu makes two of 900x500 with the same numbers, 1.7 s each: Azahar, 2026-12-24) */
enum { NOISE_KEPT = 65536 };
typedef struct NoiseAsked {
	Number baseX, baseY, at[16];
	uint32_t octaves, channels, offsets;
	int32_t seed, width, height;
	bool stitch, fractal, grey, transparent;
} NoiseAsked;
static struct { void **cell; uint32_t gen; NoiseAsked asked; } lastNoise; /* (a weak cell: the bitmap) */

static bool noise_again(BitmapData *self, const NoiseAsked *asked)
{
	const BitmapData *last = lastNoise.cell != NULL ? *lastNoise.cell : NULL;
	if (last == NULL || last == self || last->disposed || last->gen != lastNoise.gen || last->ctPending || memcmp(asked, &lastNoise.asked, sizeof *asked) != 0) {
		return false;
	}
	BitmapData_copyPixels(self, last, Rectangle_new(0, 0, self->width, self->height), Point_new(0, 0), false);
	return true;
}

typedef struct {
	BitmapData *self;
	const Turbulence *T;
	const TurbAxis *cols;
	size_t columns;
	uint32_t numOctaves;
	double fy;
	int64_t tileH;
	bool stitch, fractalNoise, grayScale;
	int channels[4];
	int32_t first, step;
	const Point *offsets;
	uint32_t offsetCount;
} PerlinRowsJob;

static void perlin_rows(void *ctx, int32_t y0, int32_t y1)
{
	const PerlinRowsJob *j = (const PerlinRowsJob *)ctx;
	BitmapData *self = j->self;
	const Turbulence *T = j->T;
	const TurbAxis *cols = j->cols;
	const size_t columns = j->columns;
	const uint32_t numOctaves = j->numOctaves;
	const bool stitch = j->stitch, fractalNoise = j->fractalNoise, grayScale = j->grayScale;
	const int32_t first = j->first, step = j->step;
	double *sum = malloc(columns * sizeof *sum + 1);
	uint8_t *line = malloc(columns * 4 + 1);
	if (sum == NULL || line == NULL) {
		free(sum);
		free(line);
		return;
	}
	TurbAxis rows[32];
	for (int32_t y = y0; y < y1; y++) {
		for (uint32_t o = 0; o < numOctaves; o++) {
			double v = (y + (o < j->offsetCount ? j->offsets[o].y : 0)) * j->fy * (double)(1ull << o);
			int64_t span = j->tileH * ((int64_t)1 << o);
			rows[o] = stitch && j->tileH > 0 ? turb_axis_stitch(T, v, false, PerlinN + span, span) : turb_axis(T, v, false);
		}
		const TurbAxis *col = cols;
		if (numOctaves == 1 && grayScale && !fractalNoise && !j->channels[3] && step > 1) {
			uint32_t *out = self->pixels + (size_t)y * self->width;
			for (int32_t x = first; x < self->width; x += step, col++) {
				double value = fabs(turb_noise2(T, 0, col, rows)) * 255;
				uint32_t grey = value > 255 ? 255 : (uint32_t)(value + 0.5);
				out[x] = 0xFF000000u | (grey * 0x010101u);
			}
			continue;
		}
		const uint8_t *made[4] = {NULL, NULL, NULL, NULL};
		int chan = 0;
		for (int c = 0; c < 4; c++) {
			if (grayScale ? c != 0 && c != 3 : !j->channels[c]) {
				continue;
			}
			if (c == 3 && (!j->channels[3] || !self->transparent)) {
				continue;
			}
			turb_row(T, chan, cols, columns, numOctaves, rows, fractalNoise, sum, line + (size_t)c * columns);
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
}

void BitmapData_perlinNoise(BitmapData *self, Number baseX, Number baseY, uint32_t numOctaves, int32_t randomSeed,
	bool stitch, bool fractalNoise, uint32_t channelOptions, bool grayScale, const Point *offsets, uint32_t offsetCount)
{
	FLASH_PROF(FLASH_PROF_NOISE, self, NULL);
	NoiseAsked asked;
	const bool keeps = as3_gc_enabled && (int64_t)self->width * self->height >= NOISE_KEPT && !(Gpu_recording && self->gpuSparse >= 0 && Gpu_waterSeg / 2 > 1);
	if (keeps) {
		memset(&asked, 0, sizeof asked); /* (compared whole, the gaps too) */
		asked.baseX = baseX, asked.baseY = baseY, asked.octaves = numOctaves, asked.channels = channelOptions, asked.seed = randomSeed;
		asked.offsets = offsetCount < 8 ? offsetCount : 8; /* (no more octaves are made) */
		for (uint32_t i = 0; i < asked.offsets; i++) {
			asked.at[i * 2] = offsets[i].x, asked.at[i * 2 + 1] = offsets[i].y;
		}
		asked.width = self->width, asked.height = self->height;
		asked.stitch = stitch, asked.fractal = fractalNoise, asked.grey = grayScale, asked.transparent = self->transparent;
		if (noise_again(self, &asked)) {
			return;
		}
	}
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
	TurbAxis *cols = malloc(sizeof(TurbAxis) * (columns * numOctaves + 1));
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
	PerlinRowsJob job = {
		self, &T, cols, columns, numOctaves, fy, tileH, stitch, fractalNoise, grayScale,
		{channels[0], channels[1], channels[2], channels[3]}, first, step, offsets, offsetCount
	};
	if (FlashParallel_split != NULL && self->height >= 32 && (size_t)columns * (size_t)self->height >= 32768) {
		FlashParallel_split(perlin_rows, &job, self->height);
	} else {
		perlin_rows(&job, 0, self->height);
	}
	free(cols);
	if (keeps) {
		lastNoise.cell = as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
		*lastNoise.cell = self;
		lastNoise.gen = self->gen, lastNoise.asked = asked;
	}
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
	/* (only a picture displaced in place is the GPU's: from another one, nothing of that one was drawn, @canvas_read) */
	if (source == self && Gpu_skipDisplacement(self, f->mapBitmap, f->mapPoint, f->componentX, f->componentY, f->scaleX, f->scaleY)) {
		if (as3_streq(f->mode, "color")) {
			Gpu_rippleOutside(self, ((uint32_t)(f->alpha * 255 + 0.5) << 24) | (f->color & 0x00FFFFFFu));
		}
		return;
	}
	BITMAP_WRITTEN(self);
	self->solid = false;
	BitmapData *src = BitmapData_clone(source);
	BITMAP_READ(src); /* (a canvas's clone may be a canvas) */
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
static AS3_PLAIN int32_t cm_prod[4][256][4];

/* The same translation applies to both rectangles. Clip once before a
   shifted self-copy, and give the workers only rows with writable pixels. */
static int32_t cm_clip(int32_t *src, int32_t *dst, int32_t size, int32_t srcSize, int32_t dstSize)
{
	int64_t skip = *src < *dst ? -(int64_t)*src : -(int64_t)*dst;
	if (skip < 0) {
		skip = 0;
	}
	int64_t end = (int64_t)srcSize - *src;
	if ((int64_t)dstSize - *dst < end) {
		end = (int64_t)dstSize - *dst;
	}
	if (size < end) {
		end = size;
	}
	if (end <= skip) {
		return 0;
	}
	*src = (int32_t)(*src + skip);
	*dst = (int32_t)(*dst + skip);
	return (int32_t)(end - skip);
}

static void color_matrix_rows(void *ctx, int32_t j0, int32_t j1)
{
	ColorMatrixRows *c = ctx;
	BitmapData *self = c->self;
	const BitmapData *source = c->source;
	int shift = cm_shift;
	uint32_t opaque = self->transparent ? 0 : 0xFF000000u;
	for (int32_t j = j0; j < j1; j++) {
		const uint32_t *src = source->pixels + (c->y0 + j) * source->width + c->x0;
		uint32_t *dst = self->pixels + (c->dyo + j) * self->width + c->dxo;
		/* A matrix depends only on the input pixel. Keep one result per
		   row, even when writing in place. Include RGB at zero alpha. */
		uint32_t last = ~src[0], result = 0;
		for (int32_t i = 0; i < c->w; i++) {
			uint32_t p = src[i];
			if (p != last) {
				last = p;
				const int32_t *red = cm_prod[0][(p >> 16) & 255], *green = cm_prod[1][(p >> 8) & 255];
				const int32_t *blue = cm_prod[2][p & 255], *alpha = cm_prod[3][p >> 24];
				uint32_t out[4];
				for (int r = 0; r < 4; r++) {
					int32_t v = (red[r] + green[r] + blue[r] + alpha[r]) >> shift;
					out[r] = v <= 0 ? 0 : v >= 255 ? 255 : (uint32_t)v;
				}
				result = opaque | out[3] << 24 | out[0] << 16 | out[1] << 8 | out[2];
			}
			dst[i] = result;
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
	int32_t dx = (int32_t)as3_floor(destPoint.x), dy = (int32_t)as3_floor(destPoint.y);
	w = cm_clip(&x0, &dx, w, source->width, self->width);
	h = cm_clip(&y0, &dy, h, source->height, self->height);
	if (w == 0 || h == 0) {
		return;
	}
	/* the filter applied from a bitmap onto itself at another place: the rows (split between threads too)
	   read pixels already written; from a copy (audit GFX-01, 2026-11-25) */
	bool cloned = false;
	if (source == self && (dx != x0 || dy != y0)) {
		source = BitmapData_clone(source);
		BITMAP_READ(source); /* (a canvas's clone may be a canvas) */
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
		/* Group all four outputs for each input byte. Fold the constant
		   term and the original rounding bias into just the red table. */
		for (int k = 0; k < 4; k++) {
			for (int c = 0; c < 256; c++) {
				for (int r = 0; r < 4; r++) {
					int32_t bias = k == 0 ? qm[r * 5 + 4] + ((1 << cm_shift) >> 1) : 0;
					cm_prod[k][c][r] = qm[r * 5 + k] * c + bias;
				}
			}
		}
		memcpy(lastM, fm, sizeof fm);
		prodValid = true;
	}
	ColorMatrixRows job = {self, source, x0, y0, w, dx, dy};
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
	if (BitmapData_recipeFilter(self, source, RECIPE_MATRIX, sourceRect, destPoint, matrix, 20)) {
		return;
	}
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
	JOB_SCOPE(JOB_MATRIX, sourceRect.width * sourceRect.height, 1);
	BITMAP_READ(source);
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
static inline void filt_prepare_recip(void)
{
	if (!filt_recip_ready) {
		for (uint32_t i = 128; i < 256; i++) {
			filt_recip_seed[i] = (uint32_t)(0x80000000ull / ((uint64_t)(i << 8) + 128u));
		}
		filt_recip_ready = true;
	}
}

static inline uint32_t filt_recip32(uint32_t d)
{
	if (d <= 1) {
		return 0xFFFFFFFFu;
	}
	filt_prepare_recip();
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

/* division by the window's width is the same for every pixel of a pass: a multiply and a shift, as the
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
static AS3_PLAIN uint8_t blur_div_lut[2][256 * BLUR_LUT_MAX_DIV];
static int blur_div_lut_div[2];
static int blur_div_lut_next = 0;
static const uint8_t *blur_div_table(int32_t div)
{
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

/* The window of one pass of Flash's box blur of width b, along one axis: the 2 * full + 1 taps in the middle count whole, the
   next one on each side counts in part, so an even width has two half taps at its ends (blurX 4: 1/2 1 1 1 1/2, over 4; the
   box of 5 equal taps there made every blur wider and dimmer, 2026-12-24). b <= 1 blurs nothing. After Box.of and FixedBox in
   swf2es's packages/native/src/render/blur.zig (bebcb2eb0, Apache-2.0: docs/SWF2ES_LICENSE.txt), whose values are those
   recorded in Adobe AIR; written again for this file in C with integer weights.
   The weights are whole / div and edge / div. */
typedef struct {
	int32_t full;
	uint32_t whole, edge, div;
} BlurBox;

static BlurBox blur_box(Number b)
{
	BlurBox box = {0, 0, 0, 0};
	if (!(b > 1)) {
		return box; /* (NaN too) */
	}
	if (b > 255) {
		b = 255; /* Flash's largest */
	}
	double half = (double)b * 0.5;
	box.full = (int32_t)(half - 0.5);
	double part = half - box.full - 0.5;
	uint32_t unit = b < 16 ? 256 : b < 64 ? 64 : 16; /* a sum times div stays below 2^32: div_by_recip is exact */
	box.edge = (uint32_t)(part * unit + 0.5);
	box.whole = unit;
	while ((box.whole & 1) == 0 && (box.edge & 1) == 0) {
		box.whole >>= 1;
		box.edge >>= 1;
	}
	box.div = box.whole * (uint32_t)(2 * box.full + 1) + 2 * box.edge;
	return box;
}

static inline int32_t blur_at(int32_t i, int32_t n)
{
	return i < 0 ? 0 : i >= n ? n - 1 : i;
}

static inline uint32_t blur_div(uint32_t sum, const uint8_t *lut, uint64_t recip)
{
	return lut != NULL ? lut[sum] : div_by_recip(sum, recip);
}

/* Moving one pixel adds the far tap to the sum and takes the first whole one out, which becomes the near tap. Each loop is
   compiled for the odd widths (whole 1, edge 0), the even ones (2, 1) and the rest: BLUR_FOR_BOX. */
#define BLUR_FOR_BOX(loop, ...) \
	do { \
		if (box.edge == 0) { \
			loop(__VA_ARGS__, 1, 0); \
		} else if (box.whole == 2) { \
			loop(__VA_ARGS__, 2, 1); \
		} else { \
			loop(__VA_ARGS__, box.whole, box.edge); \
		} \
	} while (0)

static inline void blur_u8_h_loop(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h, int32_t f, const uint8_t *lut,
	uint64_t recip, uint32_t whole, uint32_t edge)
{
	for (int32_t y = 0; y < h; y++) {
		const uint8_t *row = src + (size_t)y * (size_t)w;
		uint8_t *out = dst + (size_t)y * (size_t)w;
		uint32_t sum = 0, near = row[0], far = row[blur_at(f + 1, w)];
		for (int32_t k = -f; k <= f; k++) {
			sum += row[blur_at(k, w)];
		}
		for (int32_t x = 0; x < w; x++) {
			/* The two extreme sums prove that every central sample has
			   the same alpha. While both edges agree, the running sum
			   cannot change. Resume at the first unequal incoming tap. */
			if ((sum == 0 || sum == 255u * (uint32_t)(2 * f + 1)) && near == far &&
					near == (sum ? 255u : 0u)) {
				do {
					out[x++] = (uint8_t)near;
					far = row[blur_at(x + f + 1, w)];
				} while (x < w && far == near);
				if (x == w) {
					break;
				}
			}
			out[x] = (uint8_t)blur_div(whole * sum + edge * (near + far), lut, recip);
			near = row[blur_at(x - f, w)];
			sum += far - near;
			far = row[blur_at(x + f + 2, w)];
		}
	}
}

static void box_blur_u8_h(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h, BlurBox box)
{
	const uint8_t *lut = blur_div_table((int32_t)box.div);
	uint64_t recip = div_recip32((int32_t)box.div);
	BLUR_FOR_BOX(blur_u8_h_loop, dst, src, w, h, box.full, lut, recip);
}

/* The columns' sums, one per column and channel: rows in order (striding down a column missed the cache). Without room for
   them the picture goes in strips of columns that fit here. */
#define BLUR_STRIP 32

/* THE ROWS A BLUR DOWN THE COLUMNS STILL NEEDS, blurred along the row already: 2 * full + 3 of them, in turn. So a pass goes over the
   picture once, in its own place, and a second picture is not needed (@blur_rows). The picture's row is read before it is written:
   the window reaches one row further than the one that is made */
typedef struct {
	uint8_t *rows;
	const uint8_t *px;
	size_t rowBytes, size, pitch; /* packed window and physical source stride */
	int32_t w, count, have;
	BlurBox bx;
	int32_t first, end, savedFirst, savedEnd;
	const uint8_t *saved;
} BlurRows;
static void box_blur_u8_h(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h, BlurBox box);
static void box_blur_argb_h(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, BlurBox box);
static const void *blur_row(BlurRows *r, int32_t i)
{
	for (; r->have <= i; r->have++) {
		uint8_t *to = r->rows + (size_t)(r->have % r->count) * r->rowBytes;
		const uint8_t *from = r->saved && r->have >= r->savedFirst && r->have < r->savedEnd ?
			r->saved + (size_t)(r->have - r->savedFirst) * r->rowBytes : r->px + (size_t)r->have * r->pitch;
		if (r->bx.div == 0) {
			memcpy(to, from, r->rowBytes);
		} else if (r->size == 4) {
			box_blur_argb_h((uint32_t *)(void *)to, (const uint32_t *)(const void *)from, r->w, 1, r->bx);
		} else {
			box_blur_u8_h(to, from, r->w, 1, r->bx);
		}
	}
	return r->rows + (size_t)(i % r->count) * r->rowBytes;
}

static inline void blur_u8_v_loop(uint8_t *dst, const uint8_t *src, BlurRows *rows, uint32_t *acc, int32_t w, int32_t x0, int32_t x1, int32_t h,
	int32_t f, const uint8_t *lut, uint64_t recip, uint32_t whole, uint32_t edge)
{
	int32_t n = x1 - x0;
	memset(acc, 0, (size_t)n * sizeof(uint32_t));
	src += x0;
	dst += x0;
	int32_t first = rows ? rows->first : 0, end = rows ? rows->end : h;
	for (int32_t k = first - f; k <= first + f; k++) {
		const uint8_t *row = rows != NULL ? (const uint8_t *)blur_row(rows, blur_at(k, h)) : src + (size_t)blur_at(k, h) * (size_t)w;
		for (int32_t x = 0; x < n; x++) {
			acc[x] += row[x];
		}
	}
	for (int32_t y = first; y < end; y++) {
		uint8_t *out = dst + (size_t)y * (rows ? rows->pitch / sizeof *dst : (size_t)w);
		const uint8_t *near = rows != NULL ? (const uint8_t *)blur_row(rows, blur_at(y - f - 1, h)) : src + (size_t)blur_at(y - f - 1, h) * (size_t)w;
		const uint8_t *far = rows != NULL ? (const uint8_t *)blur_row(rows, blur_at(y + f + 1, h)) : src + (size_t)blur_at(y + f + 1, h) * (size_t)w;
		const uint8_t *gone = rows != NULL ? (const uint8_t *)blur_row(rows, blur_at(y - f, h)) : src + (size_t)blur_at(y - f, h) * (size_t)w;
		for (int32_t x = 0; x < n; x++) {
			uint32_t in = far[x];
			out[x] = (uint8_t)blur_div(whole * acc[x] + edge * (near[x] + in), lut, recip);
			acc[x] += in - gone[x];
		}
	}
}

static void box_blur_u8_v(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h, BlurBox box)
{
	const uint8_t *lut = blur_div_table((int32_t)box.div);
	uint64_t recip = div_recip32((int32_t)box.div);
	uint32_t strip[BLUR_STRIP];
	uint32_t *acc = (uint32_t *)malloc((size_t)w * sizeof(uint32_t));
	int32_t step = acc != NULL ? w : BLUR_STRIP;
	for (int32_t x = 0; x < w; x += step) {
		BLUR_FOR_BOX(blur_u8_v_loop, dst, src, NULL, acc != NULL ? acc : strip, w, x, x + step < w ? x + step : w, h, box.full, lut, recip);
	}
	free(acc);
}

/* Two channels in one 32-bit sum: R in bits 16..31 with B in bits 0..15, and A in bits 16..31 with G in bits 0..15. A 16-bit lane
   holds the unweighted sum even at the largest width (255 * 255). */
#define BLUR_LANES 0x00FF00FFu
#define BLUR_LANES_DIV 257

/* A fractional width can give the weights a denominator in the thousands.
   Separate the two channels before weighting in this case. This keeps the
   same integer rounding while using the same row buffer and single scan
   as for small integer blurs (Waterlollies, Azahar 64 MB, 2026-12-26). */
static inline uint32_t blur_two(uint32_t sum, uint32_t ends, uint32_t whole, uint32_t edge,
	uint32_t taps, const uint8_t *lut, uint64_t recip)
{
	if (whole * taps + 2 * edge > BLUR_LANES_DIV) {
		uint32_t hi = whole * (sum >> 16) + edge * (ends >> 16);
		uint32_t lo = whole * (sum & 65535u) + edge * (ends & 65535u);
		return div_by_recip(hi, recip) << 16 | div_by_recip(lo, recip);
	}
	uint32_t v = whole * sum + edge * ends;
	return blur_div(v >> 16, lut, recip) << 16 | blur_div(v & 65535u, lut, recip);
}

static inline void blur_argb_h_loop(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, int32_t f, const uint8_t *lut,
	uint64_t recip, uint32_t whole, uint32_t edge)
{
	for (int32_t y = 0; y < h; y++) {
		const uint32_t *row = src + (size_t)y * (size_t)w;
		uint32_t *out = dst + (size_t)y * (size_t)w;
		uint32_t srb = 0, sag = 0, near = row[0], far = row[blur_at(f + 1, w)];
		for (int32_t k = -f; k <= f; k++) {
			uint32_t c = row[blur_at(k, w)];
			srb += c & BLUR_LANES;
			sag += (c >> 8) & BLUR_LANES;
		}
		for (int32_t x = 0; x < w; x++) {
			uint32_t frb = far & BLUR_LANES, fag = (far >> 8) & BLUR_LANES;
			uint32_t taps = (uint32_t)(2 * f + 1);
			uint32_t rb = blur_two(srb, (near & BLUR_LANES) + frb, whole, edge, taps, lut, recip);
			uint32_t ag = blur_two(sag, ((near >> 8) & BLUR_LANES) + fag, whole, edge, taps, lut, recip);
			out[x] = (ag << 8) | rb;
			near = row[blur_at(x - f, w)];
			srb += frb - (near & BLUR_LANES);
			sag += fag - ((near >> 8) & BLUR_LANES);
			far = row[blur_at(x + f + 2, w)];
		}
	}
}

static inline void blur_argb_v_loop(uint32_t *dst, const uint32_t *src, BlurRows *rows, uint32_t *acc, int32_t w, int32_t x0, int32_t x1, int32_t h,
	int32_t f, const uint8_t *lut, uint64_t recip, uint32_t whole, uint32_t edge)
{
	int32_t n = x1 - x0;
	uint32_t *srb = acc, *sag = acc + n;
	memset(acc, 0, (size_t)n * 2 * sizeof(uint32_t));
	src += x0;
	dst += x0;
	int32_t first = rows ? rows->first : 0, end = rows ? rows->end : h;
	for (int32_t k = first - f; k <= first + f; k++) {
		const uint32_t *row = rows != NULL ? (const uint32_t *)blur_row(rows, blur_at(k, h)) : src + (size_t)blur_at(k, h) * (size_t)w;
		for (int32_t x = 0; x < n; x++) {
			srb[x] += row[x] & BLUR_LANES;
			sag[x] += (row[x] >> 8) & BLUR_LANES;
		}
	}
	for (int32_t y = first; y < end; y++) {
		uint32_t *out = dst + (size_t)y * (rows ? rows->pitch / sizeof *dst : (size_t)w);
		const uint32_t *near = rows != NULL ? (const uint32_t *)blur_row(rows, blur_at(y - f - 1, h)) : src + (size_t)blur_at(y - f - 1, h) * (size_t)w;
		const uint32_t *far = rows != NULL ? (const uint32_t *)blur_row(rows, blur_at(y + f + 1, h)) : src + (size_t)blur_at(y + f + 1, h) * (size_t)w;
		const uint32_t *gone = rows != NULL ? (const uint32_t *)blur_row(rows, blur_at(y - f, h)) : src + (size_t)blur_at(y - f, h) * (size_t)w;
		for (int32_t x = 0; x < n; x++) {
			uint32_t lo = edge != 0 ? near[x] : 0, hi = far[x], old = gone[x];
			uint32_t frb = hi & BLUR_LANES, fag = (hi >> 8) & BLUR_LANES;
			uint32_t taps = (uint32_t)(2 * f + 1);
			uint32_t rb = blur_two(srb[x], (lo & BLUR_LANES) + frb, whole, edge, taps, lut, recip);
			uint32_t ag = blur_two(sag[x], ((lo >> 8) & BLUR_LANES) + fag, whole, edge, taps, lut, recip);
			out[x] = (ag << 8) | rb;
			srb[x] += frb - (old & BLUR_LANES);
			sag[x] += fag - ((old >> 8) & BLUR_LANES);
		}
	}
}

static void box_blur_argb_h(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, BlurBox box)
{
	const uint8_t *lut = blur_div_table((int32_t)box.div);
	uint64_t recip = div_recip32((int32_t)box.div);
	BLUR_FOR_BOX(blur_argb_h_loop, dst, src, w, h, box.full, lut, recip);
}

static void box_blur_argb_v(uint32_t *dst, const uint32_t *src, int32_t w, int32_t h, BlurBox box)
{
	const uint8_t *lut = blur_div_table((int32_t)box.div);
	uint64_t recip = div_recip32((int32_t)box.div);
	uint32_t strip[2 * BLUR_STRIP];
	uint32_t *acc = (uint32_t *)malloc((size_t)w * 2 * sizeof(uint32_t));
	int32_t step = acc != NULL ? w : BLUR_STRIP;
	for (int32_t x = 0; x < w; x += step) {
		BLUR_FOR_BOX(blur_argb_v_loop, dst, src, NULL, acc != NULL ? acc : strip, w, x, x + step < w ? x + step : w, h, box.full, lut, recip);
	}
	free(acc);
}

/* Independent output bands share a read-only snapshot of the input rows
   across their join. The radius includes the two fractional end taps.
   Each band keeps its own rolling sums, never a second full image. */
typedef struct {
	BlurRows bands[2];
	uint32_t *acc[2];
	int32_t height;
	BlurBox by;
	const uint8_t *lut;
	uint64_t recip;
} BlurPass;

static void blur_bands(void *ctx, int32_t from, int32_t to)
{
	BlurPass *job = ctx;
	const BlurBox box = job->by;
	for (int32_t i = from; i < to; i++) {
		BlurRows *r = &job->bands[i];
		r->have = blur_at(r->first - box.full - 1, job->height);
		int32_t w = r->w;
		if (r->size == 4) {
			BLUR_FOR_BOX(blur_argb_v_loop, (uint32_t *)r->px, (const uint32_t *)r->px, r, job->acc[i], w, 0, w, job->height, box.full, job->lut, job->recip);
		} else {
			BLUR_FOR_BOX(blur_u8_v_loop, (uint8_t *)r->px, r->px, r, job->acc[i], w, 0, w, job->height, box.full, job->lut, job->recip);
		}
	}
}

static inline uint32_t blur_value(const uint8_t *row, int32_t x, size_t size)
{
	return size == 1 ? row[x] : ((const uint32_t *)(const void *)row)[x];
}

/* A constant border stays constant outside the combined reach of all
   passes. Find that reach in the shifted mask or premultiplied image,
   before any writes. A crop edge inside the image is still constant
   when read by the last pass, so clamping there gives the same taps. */
static bool blur_window(uint8_t **start, size_t size, int32_t *width, int32_t *height, BlurBox bx, BlurBox by, int32_t passes)
{
	int32_t w = *width, h = *height;
	size_t pitch = (size_t)w * size;
	const uint8_t *px = *start;
	uint32_t base = blur_value(px, 0, size);
	int32_t top = 0, bottom = h, left = w, right = 0;
	int32_t rx = bx.div ? passes * (bx.full + 1) : 0;
	int32_t ry = by.div ? passes * (by.full + 1) : 0;
	while (top < bottom) {
		const uint8_t *row = px + (size_t)top * pitch;
		if (blur_value(row, 0, size) != base || memcmp(row, row + size, pitch - size)) {
			break;
		}
		top++;
	}
	if (top == bottom) {
		return false;
	}
	while (bottom > top + 1) {
		const uint8_t *row = px + (size_t)(bottom - 1) * pitch;
		if (blur_value(row, 0, size) != base || memcmp(row, row + size, pitch - size)) {
			break;
		}
		bottom--;
	}
	for (int32_t y = top; y < bottom && (left > rx || right < w - rx); y++) {
		const uint8_t *row = px + (size_t)y * pitch;
		int32_t x = 0;
		while (x < left && blur_value(row, x, size) == base) {
			x++;
		}
		left = x;
		x = w;
		while (x > right && blur_value(row, x - 1, size) == base) {
			x--;
		}
		right = x;
	}
	left = left > rx ? left - rx : 0;
	right = right < w - rx ? right + rx : w;
	top = top > ry ? top - ry : 0;
	bottom = bottom < h - ry ? bottom + ry : h;
	*start += (size_t)top * pitch + (size_t)left * size;
	*width = right - left;
	*height = bottom - top;
	return true;
}

/* `passes` passes over w x h numbers of `size` bytes (4: ARGB, 1: one channel) in their own place, with the rows of BlurRows. false:
   nothing is done, there is no room for them */
static bool blur_by_rows(void *px, size_t size, int32_t w, int32_t h, BlurBox bx, BlurBox by, int32_t passes)
{
	if (FlashWork_fails) {
		return false;
	}
	const size_t pitch = (size_t)w * size;
	uint8_t *start = px;
	if ((size_t)w * h >= 32768 && !blur_window(&start, size, &w, &h, bx, by, passes)) {
		return true;
	}
	px = start;
	const int32_t count = by.div == 0 ? 1 : 2 * by.full + 3 < h ? 2 * by.full + 3 : h;
	BlurRows r = {NULL, px, (size_t)w * size, size, pitch, w, count, 0, bx, 0, h, 0, 0, NULL};
	const size_t sums = by.div == 0 ? 0 : (size_t)w * 2 * sizeof(uint32_t);
	uint32_t *acc = malloc(sums + (size_t)count * r.rowBytes);
	if (acc == NULL) {
		return false;
	}
	r.rows = (uint8_t *)acc + sums;
	BlurPass job = {.bands = {r, r}, .acc = {acc, NULL}, .height = h, .by = by};
	const int32_t radius = by.full + 1, middle = h / 2;
	const size_t overlap = 2 * (size_t)radius * r.rowBytes;
	const size_t extra = sums + (size_t)count * r.rowBytes + overlap;
	if (by.div && FlashParallel_split && middle >= 2 * radius && (size_t)w * h >= 32768 && extra <= 256u * 1024u) {
		job.acc[1] = malloc(extra);
	}
	uint8_t *saved = NULL;
	if (job.acc[1]) {
		job.bands[1].rows = (uint8_t *)job.acc[1] + sums;
		saved = job.bands[1].rows + (size_t)count * r.rowBytes;
		job.bands[0].end = job.bands[1].first = middle;
		for (int i = 0; i < 2; i++) {
			job.bands[i].savedFirst = middle - radius;
			job.bands[i].savedEnd = middle + radius;
			job.bands[i].saved = saved;
		}
	}
	if (by.div) {
		/* Resolve both division tables before the worker can read them. */
		if (bx.div) {
			(void)blur_div_table((int32_t)bx.div);
		}
		job.lut = blur_div_table((int32_t)by.div);
		job.recip = div_recip32((int32_t)by.div);
		if (bx.div) {
			(void)blur_div_table((int32_t)bx.div);
		}
	}
	for (int32_t p = 0; p < passes; p++) {
		r.have = 0;
		if (by.div == 0) {
			for (int32_t y = 0; y < h && bx.div > 0; y++) {
				memcpy((uint8_t *)px + (size_t)y * pitch, blur_row(&r, y), r.rowBytes);
			}
			continue;
		}
		if (saved) {
			const uint8_t *join = start + (size_t)(middle - radius) * pitch;
			if (pitch == r.rowBytes) {
				memcpy(saved, join, overlap);
			} else {
				for (int32_t y = 0; y < 2 * radius; y++) {
					memcpy(saved + (size_t)y * r.rowBytes, join + (size_t)y * pitch, r.rowBytes);
				}
			}
			FlashParallel_split(blur_bands, &job, 2);
		} else {
			blur_bands(&job, 0, 1);
		}
	}
	free(job.acc[1]);
	free(acc);
	return true;
}

/* one pass so without room even for those rows: row by row, then in strips of a few columns, each through a small buffer. The same numbers */
static void blur_in_place(void *px, size_t size, int32_t w, int32_t h, BlurBox bx, BlurBox by)
{
	FlashWork_wholes++;
	int32_t strip = 8;
	uint8_t *work = NULL;
	size_t rowBytes = (size_t)w * size;
	for (; strip > 0 && work == NULL; strip = work == NULL ? strip / 2 : strip) {
		size_t two = (size_t)strip * (size_t)h * size * 2;
		work = malloc(two > rowBytes ? two : rowBytes);
		if (work != NULL) {
			break;
		}
	}
	if (work == NULL) {
		return;
	}
	for (int32_t y = 0; y < h && bx.div > 0; y++) {
		uint8_t *row = (uint8_t *)px + (size_t)y * rowBytes;
		if (size == 4) {
			box_blur_argb_h((uint32_t *)(void *)work, (const uint32_t *)(const void *)row, w, 1, bx);
		} else {
			box_blur_u8_h(work, row, w, 1, bx);
		}
		memcpy(row, work, rowBytes);
	}
	for (int32_t x = 0; x < w && by.div > 0; x += strip) {
		int32_t n = w - x < strip ? w - x : strip;
		size_t bytes = (size_t)n * size;
		uint8_t *out = work + bytes * (size_t)h, *at = (uint8_t *)px + (size_t)x * size;
		for (int32_t y = 0; y < h; y++) {
			memcpy(work + (size_t)y * bytes, at + (size_t)y * rowBytes, bytes);
		}
		if (size == 4) {
			box_blur_argb_v((uint32_t *)(void *)out, (const uint32_t *)(const void *)work, n, h, by);
		} else {
			box_blur_u8_v(out, work, n, h, by);
		}
		for (int32_t y = 0; y < h; y++) {
			memcpy(at + (size_t)y * rowBytes, out + (size_t)y * bytes, bytes);
		}
	}
	free(work);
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
		int32_t gpasses = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
		if (gsx0 == 0 && gsy0 == 0 && gdx0 == 0 && gdy0 == 0 && gw > 0 && gh > 0 &&
				gw <= target->width && gh <= target->height && Gpu_filterBlur(target, gw, gh, blurX, blurY, gpasses)) {
			return;
		}
	}
	if (BitmapData_recipeFilter(target, source, RECIPE_BLUR, sourceRect, destPoint, (const Number[]){blurX, blurY, quality}, 3)) {
		filtered_by_cpu(target);
		return;
	}
	FLASH_PROF(FLASH_PROF_FILTER, target, source);
	BITMAP_READ(source);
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
	BlurBox bx = blur_box(blurX), by = blur_box(blurY); /* (div 0: no blur along that axis) */
	int32_t passes = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
	bool same = source == target;
	bool identity = same && sx0 == dx0 && sy0 == dy0;
	/* no blur: the two premultiply loops change nothing but their rounding; do it in one pass with no buffers */
	if (bx.div == 0 && by.div == 0 && (!same || identity)) {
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
	size_t n = (size_t)w * (size_t)h;
	JOB_SCOPE(JOB_BLUR, n, passes);
	FlashWork_blurred += (uint32_t)n;
	FlashWork workA = {NULL, false};
	uint32_t *a = identity && sx0 == 0 && sy0 == 0 && w == target->width && h <= target->height ? target->pixels :
		FlashWork_take(&workA, n * sizeof(uint32_t));
	if (a == NULL) {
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
	uint32_t *cur = a, *tmp = NULL, *b = NULL;
	if (blur_by_rows(a, sizeof *a, w, h, bx, by, passes)) {
		passes = 0;
	} else {
		FlashWork_wholes++;
		tmp = b = FlashWork_fails ? NULL : malloc(n * sizeof(uint32_t));
	}
	if (b == NULL) {
		for (int32_t p = 0; p < passes; p++) {
			blur_in_place(cur, sizeof *cur, w, h, bx, by);
		}
		passes = 0;
	}
	for (int32_t p = 0; p < passes; p++) {
		if (bx.div > 0) {
			box_blur_argb_h(tmp, cur, w, h, bx);
			uint32_t *sw = cur;
			cur = tmp;
			tmp = sw;
		}
		if (by.div > 0) {
			box_blur_argb_v(tmp, cur, w, h, by);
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
	FlashWork_give(&workA);
	free(b);
}

/* one shadow pixel: the shadow colour with its scaled alpha `sa` (0..255) put with the source pixel s */
/* Small shadows (menu text, buttons) fit here: no malloc/free and no allocator churn every frame */
#define SHADOW_SCRATCH_PIXELS (16 * 1024)
static AS3_PLAIN uint8_t shadow_scratch[SHADOW_SCRATCH_PIXELS];

/* the blurred alpha of a source rectangle, in the scratch above or in memory of its own (shadow_plane_give). NULL: no room */
typedef struct {
	FlashWork a;
} ShadowPlane;

static void shadow_plane_give(ShadowPlane *p)
{
	FlashWork_give(&p->a);
}

/* Build the entire mask before the first blur. Workers only read settled
   source pixels. No bitmap calls, allocation or publication on the worker. */
typedef struct {
	const BitmapData *source;
	uint8_t *mask;
	int32_t left, top, width, height, ox, oy;
	bool inner;
} ShadowAlpha;

static void shadow_alpha_rows(void *ctx, int32_t from, int32_t to)
{
	const ShadowAlpha *job = ctx;
	const BitmapData *source = job->source;
	uint8_t *shA = job->mask;
	const int32_t sx0 = job->left, sy0 = job->top, w = job->width, h = job->height, ox = job->ox, oy = job->oy;
	const bool inner = job->inner;
	/* the alpha plane (inverted for an inner shadow), shifted by ox / oy, directly from the source */
	for (int32_t y = from; y < to; y++) {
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
}

static uint8_t *shadow_plane(ShadowPlane *p, const BitmapData *source, int32_t sx0, int32_t sy0, int32_t w, int32_t h, int32_t ox, int32_t oy,
	bool inner, BlurBox bx, BlurBox by, int32_t passes)
{
	*p = (ShadowPlane){{NULL, false}};
	size_t n = (size_t)w * (size_t)h;
	uint8_t *shA;
	if (n <= SHADOW_SCRATCH_PIXELS) {
		shA = shadow_scratch;
	} else {
		shA = FlashWork_take(&p->a, n);
		if (shA == NULL) {
			return NULL;
		}
	}
	ShadowAlpha alphaJob = {source, shA, sx0, sy0, w, h, ox, oy, inner};
	if (FlashParallel_split && n >= 32768 && h > 1) {
		FlashParallel_split(shadow_alpha_rows, &alphaJob, h);
	} else {
		shadow_alpha_rows(&alphaJob, 0, h);
	}
	if (!blur_by_rows(shA, sizeof *shA, w, h, bx, by, passes)) {
		for (int32_t pass = 0; pass < passes; pass++) {
			blur_in_place(shA, sizeof *shA, w, h, bx, by);
		}
	}
	return shA;
}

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

typedef struct {
	BitmapData *target;
	const BitmapData *source;
	const uint8_t *mask, *lut;
	const uint32_t *copy;
	int32_t sx0, sy0, dx0, dy0, width;
	uint32_t rgb;
	bool inner, knockout, hideObject, identity;
} ShadowBlend;

static void shadow_blend_rows(void *ctx, int32_t from, int32_t to)
{
	const ShadowBlend *job = ctx;
	BitmapData *target = job->target;
	const BitmapData *source = job->source;
	const uint8_t *cur = job->mask, *lut = job->lut;
	const uint32_t *srcCopy = job->copy;
	const int32_t sx0 = job->sx0, sy0 = job->sy0, dx0 = job->dx0, dy0 = job->dy0, w = job->width;
	const uint32_t rgb = job->rgb;
	const bool inner = job->inner, knockout = job->knockout, hideObject = job->hideObject, identity = job->identity;
	for (int32_t y = from; y < to; y++) {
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
				if (al == 255 && identity) {
					continue; /* the shadow goes under an opaque source: nothing changes */
				}
				uint32_t sa = lut[shRow[x]];
				if (al == 0) {
					res = (sa << 24) | rgb;
				} else if (sa == 0 || al == 255) {
					res = s;
				} else {
					res = filter_over(s, (sa << 24) | rgb);
				}
			} else if (inner && !knockout) {
				if (target->transparent && al == 0 && identity) {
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
			int32_t gpasses = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
			Number gscale = strength * alpha;
			if (gscale < 0.0) {
				gscale = 0.0;
			}
			if (Gpu_filterShadow(target, gw, gh, color & 0xFFFFFFu, blurX, blurY, gpasses, gox, goy, gscale, inner, knockout, hideObject)) {
				return;
			}
		}
	}
	if (BitmapData_recipeFilter(target, source, RECIPE_SHADOW, sourceRect, destPoint,
			(const Number[]){color, alpha, blurX, blurY, strength, quality, dx, dy, inner, knockout, hideObject}, 11)) {
		filtered_by_cpu(target);
		return;
	}
	FLASH_PROF(FLASH_PROF_FILTER, target, source);
	BITMAP_READ(source);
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
	BlurBox bx = blur_box(blurX), by = blur_box(blurY); /* (div 0: no blur along that axis) */
	int32_t passes = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
	JOB_SCOPE(JOB_SHADOW, w * h, passes);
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
	if (bx.div == 0 && by.div == 0 && ox == 0 && oy == 0 && identity) {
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
	FlashWork copyWork = {NULL, false};
	uint32_t *srcCopy = NULL;
	/* in place with another source rectangle: keep a copy of the original source pixels; elsewhere
	   the source can be read where it is (most calls filter a bitmap in place at its own origin) */
	bool direct = source != target || (sx0 == dx0 && sy0 == dy0);
	if (!direct) {
		srcCopy = FlashWork_take(&copyWork, n * sizeof(uint32_t));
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
	ShadowPlane plane;
	uint8_t *cur = shadow_plane(&plane, source, sx0, sy0, w, h, ox, oy, inner, bx, by, passes);
	if (cur == NULL) {
		FlashWork_give(&copyWork);
		return;
	}
	ShadowBlend blend = {target, source, cur, lut, srcCopy, sx0, sy0, dx0, dy0, w, rgb, inner, knockout, hideObject, identity};
	/* Only an exact in-place mapping or a detached input copy proves that
	   writing the lower half cannot affect reads in the upper half. */
	if (FlashParallel_split && (identity || srcCopy != NULL) && n >= 32768 && h > 1) {
		filt_prepare_recip(); /* both threads must see a read-only table */
		FlashParallel_split(shadow_blend_rows, &blend, h);
	} else {
		shadow_blend_rows(&blend, 0, h);
	}
	FlashWork_give(&copyWork);
	shadow_plane_give(&plane);
}

/* ---- the gradient filters (GradientGlowFilter, GradientBevelFilter, and BevelFilter outside the object) ----
   As Flash Player 32 paints them (T_GradientFilters): the glow's place in the gradient is the blurred alpha, inside the object as
   well as outside; the bevel's is 128 and half the difference of the blurred alpha `(dx, dy)` ahead and behind. They were AS3 loops
   over Vectors: 850 ms a frame for the hill of littleFoot's night in Azahar (2026-12-25). */
static double gradient_at(As3List *of, uint32_t i, double without)
{
	return of != NULL && i < of->length ? any_to_num(List_get(of, (int32_t)i)) : without;
}

static uint32_t gradient_stop(As3List *colors, As3List *alphas, uint32_t i)
{
	double a = gradient_at(alphas, i, 1);
	a = a > 0 ? (a < 1 ? a : 1) : 0;
	return ((uint32_t)(a * 255 + 0.5) << 24) | ((uint32_t)(int64_t)any_to_num(List_get(colors, (int32_t)i)) & 0xFFFFFFu);
}

/* the gradient's 256 colours; between two stops Flash mixes them as they are, not times their alpha */
static void gradient_table(uint32_t out[256], As3List *colors, As3List *alphas, As3List *ratios)
{
	uint32_t n = colors != NULL ? colors->length : 0, i = 0;
	if (n == 0) {
		memset(out, 0, 256 * sizeof *out);
		return;
	}
	double r0 = 0, r1 = gradient_at(ratios, 0, 0);
	uint32_t c0 = gradient_stop(colors, alphas, 0), c1 = c0;
	for (int32_t v = 0; v < 256; v++) {
		while (i < n && v > r1) {
			i++;
			c0 = c1;
			r0 = r1;
			if (i < n) {
				r1 = gradient_at(ratios, i, i * 255.0 / (n - 1));
				c1 = gradient_stop(colors, alphas, i);
			}
		}
		if (i == 0 || i == n || r1 <= r0) {
			out[v] = c1;
			continue;
		}
		float t = (float)((v - r0) / (r1 - r0));
		uint32_t res = 0;
		for (int32_t s = 0; s < 32; s += 8) {
			res |= (uint32_t)((float)((c0 >> s) & 255) * (1 - t) + (float)((c1 >> s) & 255) * t + 0.5f) << s;
		}
		out[v] = res;
	}
}

static inline uint32_t gradient_fade(uint32_t c, uint32_t by)
{
	return (((c >> 24) * by + 127) / 255 << 24) | (c & 0xFFFFFFu);
}

/* the gradient's colour g with the object's pixel s */
static inline uint32_t gradient_pixel(uint32_t s, uint32_t g, int32_t place, bool knockout)
{
	uint32_t al = s >> 24;
	if (place == 1) {
		return al == 255 ? (knockout ? 0 : s) : al == 0 ? g : knockout ? gradient_fade(g, 255 - al) : filter_over(s, g);
	}
	if (place == 2) {
		return knockout ? g : filter_over(g, s);
	}
	if (knockout) {
		return al == 0 ? 0 : gradient_fade(g, al);
	}
	uint32_t ga = g >> 24, inv = 255 - ga;
	if (ga == 0 || al == 0) {
		return s;
	}
	uint32_t r = (((g >> 16) & 255) * ga + ((s >> 16) & 255) * inv + 127) / 255;
	uint32_t gr = (((g >> 8) & 255) * ga + ((s >> 8) & 255) * inv + 127) / 255;
	uint32_t b = ((g & 255) * ga + (s & 255) * inv + 127) / 255;
	return (al << 24) | (r << 16) | (gr << 8) | b;
}

typedef struct {
	BitmapData *target;
	const BitmapData *source;
	const uint8_t *plane;
	const uint32_t *at; /* 511 colours */
	int32_t sx0, sy0, dx0, dy0, width, height, ox, oy, place;
	bool bevel, knockout;
} GradientBlend;

static void gradient_blend_rows(void *ctx, int32_t from, int32_t to)
{
	const GradientBlend *job = ctx;
	BitmapData *target = job->target;
	const BitmapData *source = job->source;
	const uint8_t *px = job->plane;
	const uint32_t *at = job->at;
	const int32_t sx0 = job->sx0, dx0 = job->dx0, w = job->width, h = job->height, ox = job->ox, oy = job->oy, place = job->place;
	const bool bevel = job->bevel, knockout = job->knockout, transparent = target->transparent;
	for (int32_t y = from; y < to; y++) {
		int32_t ty = job->dy0 + y, sy = job->sy0 + y;
		if (ty < 0 || ty >= target->height) {
			continue;
		}
		uint32_t *outRow = target->pixels + (size_t)ty * (size_t)target->width;
		const uint32_t *srcRow = sy >= 0 && sy < source->height ? source->pixels + (size_t)sy * (size_t)source->width : NULL;
		const uint8_t *row = px + (size_t)y * (size_t)w;
		const uint8_t *ahead = y + oy >= 0 && y + oy < h ? px + (size_t)(y + oy) * (size_t)w : NULL;
		const uint8_t *behind = y - oy >= 0 && y - oy < h ? px + (size_t)(y - oy) * (size_t)w : NULL;
		int32_t x1 = w < target->width - dx0 ? w : target->width - dx0;
		for (int32_t x = dx0 < 0 ? -dx0 : 0; x < x1; x++) {
			int32_t sx = sx0 + x;
			uint32_t s = srcRow != NULL && sx >= 0 && sx < source->width ? srcRow[sx] : 0;
			uint32_t res;
			if (place == 0 && s >> 24 == 0) {
				res = knockout ? 0 : s; /* (inside the object only) */
			} else {
				int32_t d;
				if (bevel) {
					int32_t xa = x + ox, xb = x - ox;
					d = (ahead != NULL && xa >= 0 && xa < w ? ahead[xa] : 0) - (behind != NULL && xb >= 0 && xb < w ? behind[xb] : 0);
				} else {
					d = row[x];
				}
				res = gradient_pixel(s, at[d + 255], place, knockout);
			}
			outRow[dx0 + x] = transparent ? res : res | 0xFF000000u;
		}
	}
}

void FilterNative_gradient(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	As3List *colors, As3List *alphas, As3List *ratios, Number blurX, Number blurY, Number strength, int32_t quality,
	Number dx, Number dy, bool bevel, int32_t place, bool knockout)
{
	if (target == NULL || source == NULL) {
		return;
	}
	FLASH_PROF(FLASH_PROF_FILTER, target, source);
	BITMAP_READ(source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(target);
	BITMAP_PIXELS(source);
	BITMAP_PIXELS(target);
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)sourceRect.width, h = (int32_t)sourceRect.height;
	int32_t dx0 = (int32_t)as3_floor(destPoint.x), dy0 = (int32_t)as3_floor(destPoint.y);
	if (w <= 0 || h <= 0) {
		return;
	}
	bool cloned = source == target && (sx0 != dx0 || sy0 != dy0);
	if (cloned) {
		source = BitmapData_clone(source);
		BITMAP_READ(source); /* (a canvas's clone may be a canvas) */
		BITMAP_PIXELS(source); /* a clone shares its source's pixels until they are asked for */
	}
	BITMAP_WRITTEN(target);
	target->solid = false;
	filtered_by_cpu(target);
	int32_t ox = (int32_t)as3_floor(dx + 0.5), oy = (int32_t)as3_floor(dy + 0.5);
	int32_t passes = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
	uint32_t table[256], at[511]; /* at: the colour of a blurred alpha (glow, from 255 on) or of a difference of two, -255..255 (bevel) */
	gradient_table(table, colors, alphas, ratios);
	JOB_SCOPE(JOB_GRADIENT, w * h, passes);
	float scale = strength > 0 ? (float)strength : 0;
	for (int32_t d = -255; d <= 255; d++) {
		float v = bevel ? 128 + (float)d * scale * 0.5f : (float)d * scale;
		at[d + 255] = table[v >= 255 ? 255 : v > 0 ? (int32_t)v : 0];
	}
	ShadowPlane plane;
	uint8_t *px = shadow_plane(&plane, source, sx0, sy0, w, h, bevel ? 0 : ox, bevel ? 0 : oy, false, blur_box(blurX), blur_box(blurY), passes);
	if (px != NULL) {
		GradientBlend blend = {target, source, px, at, sx0, sy0, dx0, dy0, w, h, ox, oy, place, bevel, knockout};
		/* (as the shadow's: only in place, or from a copy, no half writes what the other one reads) */
		if (FlashParallel_split && (cloned || source == target) && (size_t)w * (size_t)h >= 32768 && h > 1) {
			filt_prepare_recip();
			FlashParallel_split(gradient_blend_rows, &blend, h);
		} else {
			gradient_blend_rows(&blend, 0, h);
		}
	}
	shadow_plane_give(&plane);
	if (cloned) {
		BitmapData_dispose((BitmapData *)source);
	}
}
