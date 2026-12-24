/* JPEG decoder (baseline and progressive, 8 bits, 1 or 3 components) for Loader.loadBytes (NativePicture_decodeJpeg).

   Its Huffman tables, block readers, whole-number inverse DCT and colour step are those of stb_image v2.30 by Sean Barrett and
   its contributors (http://nothings.org/stb, public domain or MIT; taken from the copy in sammycage/plutovg; docs/STB_IMAGE_LICENSE.txt), rewritten for this
   engine's bytes, bitmaps and braces. The decoder before it read a Huffman code bit by bit and did each 8x8 block as 1024
   multiplications of floats, and refused a progressive file (test @jpeg).
   Kept from that decoder: the colour planes are enlarged by repeating a sample, a file that breaks off inside its picture data
   shows what was read before, and four components (CMYK) are refused. */

#define JPG_FAST 9 /* bits looked up at once */
#define JPG_NO_MARKER 0xFF

typedef struct {
	uint8_t fast[1 << JPG_FAST]; /* the next JPG_FAST bits -> the symbol's index, 255: a longer code */
	uint16_t code[256];
	uint8_t values[256];
	uint8_t size[257];
	uint32_t maxcode[18];
	int delta[17]; /* first symbol - first code of each length */
} JpgHuff;

typedef struct {
	int id, h, v, tq;
	int hd, ha;
	int dcPred;
	int x, y;       /* its samples that the picture has */
	int bw, bh;     /* its samples in whole MCUs */
	uint8_t *pix;
	int16_t *coeff; /* progressive: every block's coefficients, until the last scan */
} JpgComp;

typedef struct {
	const uint8_t *src;
	size_t len, pos;
	uint32_t bits; /* the next bits, from the top */
	int nbits;
	uint8_t marker; /* met while the bits were filled */
	bool nomore;
	int width, height, ncomp;
	int maxH, maxV, mcuX, mcuY;
	bool progressive;
	int specStart, specEnd, succHigh, succLow, eobRun;
	int adobe; /* the APP14 colour transform, -1: none */
	bool jfif;
	int restart, todo;
	int scanN, order[3];
	uint16_t dequant[4][64];
	bool hasDc[4], hasAc[4];
	JpgHuff dc[4], ac[4];
	int16_t fastAc[4][1 << JPG_FAST]; /* short AC codes with their value: value << 8 | run << 4 | bits */
	JpgComp comp[3];
} JpgDec;

static const uint8_t jpgZigzag[64 + 15] = {
	0, 1, 8, 16, 9, 2, 3, 10,
	17, 24, 32, 25, 18, 11, 4, 5,
	12, 19, 26, 33, 40, 48, 41, 34,
	27, 20, 13, 6, 7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36,
	29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46,
	53, 60, 61, 54, 47, 55, 62, 63,
	63, 63, 63, 63, 63, 63, 63, 63, /* a run past the end of a broken file */
	63, 63, 63, 63, 63, 63, 63
};

static inline uint8_t jpg_clamp(int v)
{
	return (unsigned)v > 255 ? (v < 0 ? 0 : 255) : (uint8_t)v;
}

static inline int jpg_get8(JpgDec *d)
{
	return d->pos < d->len ? d->src[d->pos++] : 0;
}

static int jpg_get16(JpgDec *d)
{
	int hi = jpg_get8(d);
	return hi << 8 | jpg_get8(d);
}

static bool jpg_build_huff(JpgHuff *h, const int count[16])
{
	int k = 0, code = 0;
	for (int i = 0; i < 16; i++) {
		for (int j = 0; j < count[i]; j++) {
			h->size[k++] = (uint8_t)(i + 1);
		}
	}
	const int total = k;
	h->size[k] = 0;
	k = 0;
	for (int j = 1; j <= 16; j++) {
		h->delta[j] = k - code;
		while (h->size[k] == j) {
			h->code[k++] = (uint16_t)code++;
		}
		if (code > 1 << j) {
			return false;
		}
		h->maxcode[j] = (uint32_t)code << (16 - j); /* compared with 16 bits, whatever the length */
		code <<= 1;
	}
	h->maxcode[17] = 0xFFFFFFFFu;
	memset(h->fast, 255, sizeof h->fast);
	for (int i = 0; i < total; i++) {
		int s = h->size[i];
		if (s <= JPG_FAST) {
			memset(h->fast + (h->code[i] << (JPG_FAST - s)), i, (size_t)1 << (JPG_FAST - s));
		}
	}
	return true;
}

/* a short AC code and the value's own bits behind it, in one look */
static void jpg_build_fast_ac(int16_t *fastAc, const JpgHuff *h)
{
	for (int i = 0; i < 1 << JPG_FAST; i++) {
		int fast = h->fast[i];
		fastAc[i] = 0;
		if (fast == 255) {
			continue;
		}
		int rs = h->values[fast], run = rs >> 4, bits = rs & 15, len = h->size[fast];
		if (bits != 0 && len + bits <= JPG_FAST) {
			int k = ((i << len) & ((1 << JPG_FAST) - 1)) >> (JPG_FAST - bits);
			if (k < 1 << (bits - 1)) {
				k += 1 - (1 << bits);
			}
			if (k >= -128 && k <= 127) {
				fastAc[i] = (int16_t)(k * 256 + run * 16 + len + bits);
			}
		}
	}
}

static void jpg_fill_bits(JpgDec *d)
{
	do {
		uint32_t b = d->nomore ? 0 : (uint32_t)jpg_get8(d);
		if (b == 0xFF) {
			int c = jpg_get8(d);
			while (c == 0xFF) {
				c = jpg_get8(d);
			}
			if (c != 0) {
				d->marker = (uint8_t)c;
				d->nomore = true;
				return;
			}
		}
		d->bits |= b << (24 - d->nbits);
		d->nbits += 8;
	} while (d->nbits <= 24);
}

/* the next symbol, -1: no such code */
static inline int jpg_symbol(JpgDec *d, const JpgHuff *h)
{
	if (d->nbits < 16) {
		jpg_fill_bits(d);
	}
	int k = h->fast[d->bits >> (32 - JPG_FAST)];
	if (k < 255) {
		int s = h->size[k];
		if (s > d->nbits) {
			return -1;
		}
		d->bits <<= s;
		d->nbits -= s;
		return h->values[k];
	}
	uint32_t top = d->bits >> 16;
	k = JPG_FAST + 1;
	while (top >= h->maxcode[k]) {
		k++;
	}
	if (k == 17 || k > d->nbits) {
		return -1;
	}
	int c = (int)(d->bits >> (32 - k)) + h->delta[k];
	if (c < 0 || c > 255) {
		return -1;
	}
	d->bits <<= k;
	d->nbits -= k;
	return h->values[c];
}

static inline int jpg_take(JpgDec *d, int n)
{
	if (n == 0) {
		return 0;
	}
	if (d->nbits < n) {
		jpg_fill_bits(d);
	}
	if (d->nbits < n) {
		return 0; /* the file ends here */
	}
	int v = (int)(d->bits >> (32 - n));
	d->bits <<= n;
	d->nbits -= n;
	return v;
}

/* n bits as a signed value: the first half of the range is below zero */
static inline int jpg_extend(JpgDec *d, int n)
{
	if (n == 0) {
		return 0;
	}
	if (d->nbits < n) {
		jpg_fill_bits(d);
	}
	if (d->nbits < n) {
		return 0;
	}
	int v = (int)(d->bits >> (32 - n));
	d->bits <<= n;
	d->nbits -= n;
	return v < 1 << (n - 1) ? v + 1 - (1 << n) : v;
}

static bool jpg_dc(JpgDec *d, JpgComp *c, int *dc)
{
	int t = jpg_symbol(d, &d->dc[c->hd]);
	if (t < 0 || t > 15) {
		return false;
	}
	c->dcPred += jpg_extend(d, t);
	*dc = c->dcPred;
	return c->dcPred >= -32768 && c->dcPred <= 32767;
}

static bool jpg_block(JpgDec *d, JpgComp *c, int16_t data[64])
{
	const uint16_t *q = d->dequant[c->tq];
	const JpgHuff *ac = &d->ac[c->ha];
	const int16_t *fastAc = d->fastAc[c->ha];
	int dc;
	if (!jpg_dc(d, c, &dc)) {
		return false;
	}
	memset(data, 0, 64 * sizeof *data);
	data[0] = (int16_t)(dc * q[0]);
	int k = 1;
	do {
		if (d->nbits < 16) {
			jpg_fill_bits(d);
		}
		int r = fastAc[d->bits >> (32 - JPG_FAST)];
		if (r != 0) {
			int s = r & 15;
			k += (r >> 4) & 15;
			if (s > d->nbits) {
				return false;
			}
			d->bits <<= s;
			d->nbits -= s;
			int z = jpgZigzag[k++];
			data[z] = (int16_t)((r >> 8) * q[z]);
			continue;
		}
		int rs = jpg_symbol(d, ac);
		if (rs < 0) {
			return false;
		}
		int s = rs & 15;
		if (s == 0) {
			if (rs != 0xF0) {
				break;
			}
			k += 16;
		} else {
			k += rs >> 4;
			int z = jpgZigzag[k++];
			data[z] = (int16_t)(jpg_extend(d, s) * q[z]);
		}
	} while (k < 64);
	return true;
}

static bool jpg_block_dc(JpgDec *d, JpgComp *c, int16_t data[64])
{
	if (d->specEnd != 0) {
		return false;
	}
	if (d->succHigh == 0) {
		int dc;
		if (!jpg_dc(d, c, &dc)) {
			return false;
		}
		data[0] = (int16_t)(dc * (1 << d->succLow));
	} else if (jpg_take(d, 1)) {
		data[0] = (int16_t)(data[0] + (1 << d->succLow));
	}
	return true;
}

/* a later scan's one bit more for a coefficient that is not zero */
static inline void jpg_refine(JpgDec *d, int16_t *p, int bit)
{
	if (jpg_take(d, 1) && (*p & bit) == 0) {
		*p = (int16_t)(*p > 0 ? *p + bit : *p - bit);
	}
}

static bool jpg_block_ac(JpgDec *d, const JpgComp *c, int16_t data[64])
{
	const JpgHuff *ac = &d->ac[c->ha];
	const int bit = 1 << d->succLow;
	int k = d->specStart;
	if (d->succHigh == 0) {
		if (d->eobRun > 0) {
			d->eobRun--;
			return true;
		}
		do {
			int rs = jpg_symbol(d, ac);
			if (rs < 0) {
				return false;
			}
			int s = rs & 15, r = rs >> 4;
			if (s == 0) {
				if (r < 15) {
					d->eobRun = (1 << r) + jpg_take(d, r) - 1;
					break;
				}
				k += 16;
			} else {
				k += r;
				data[jpgZigzag[k++]] = (int16_t)(jpg_extend(d, s) * bit);
			}
		} while (k <= d->specEnd);
		return true;
	}
	if (d->eobRun > 0) {
		d->eobRun--;
		for (; k <= d->specEnd; k++) {
			int16_t *p = &data[jpgZigzag[k]];
			if (*p != 0) {
				jpg_refine(d, p, bit);
			}
		}
		return true;
	}
	do {
		int rs = jpg_symbol(d, ac);
		if (rs < 0) {
			return false;
		}
		int s = rs & 15, r = rs >> 4;
		if (s == 0) {
			if (r < 15) {
				d->eobRun = (1 << r) + jpg_take(d, r) - 1;
				r = 64; /* to the block's end */
			}
		} else if (s == 1) {
			s = jpg_take(d, 1) ? bit : -bit;
		} else {
			return false;
		}
		while (k <= d->specEnd) {
			int16_t *p = &data[jpgZigzag[k++]];
			if (*p != 0) {
				jpg_refine(d, p, bit);
			} else if (r-- == 0) {
				*p = (int16_t)s;
				break;
			}
		}
	} while (k <= d->specEnd);
	return true;
}

#define JPG_FIX(x) ((int)((x) * 4096 + 0.5))
/* one row or column of the inverse DCT (jidctint's "slow" one, as stb_image has it) */
#define JPG_IDCT(s0, s1, s2, s3, s4, s5, s6, s7) \
	int t0, t1, t2, t3, p1, p2, p3, p4, p5, x0, x1, x2, x3; \
	p2 = s2, p3 = s6; \
	p1 = (p2 + p3) * JPG_FIX(0.5411961); \
	t2 = p1 + p3 * JPG_FIX(-1.847759065); \
	t3 = p1 + p2 * JPG_FIX(0.765366865); \
	p2 = s0, p3 = s4; \
	t0 = (p2 + p3) * 4096, t1 = (p2 - p3) * 4096; \
	x0 = t0 + t3, x3 = t0 - t3, x1 = t1 + t2, x2 = t1 - t2; \
	t0 = s7, t1 = s5, t2 = s3, t3 = s1; \
	p3 = t0 + t2, p4 = t1 + t3, p1 = t0 + t3, p2 = t1 + t2; \
	p5 = (p3 + p4) * JPG_FIX(1.175875602); \
	t0 = t0 * JPG_FIX(0.298631336); \
	t1 = t1 * JPG_FIX(2.053119869); \
	t2 = t2 * JPG_FIX(3.072711026); \
	t3 = t3 * JPG_FIX(1.501321110); \
	p1 = p5 + p1 * JPG_FIX(-0.899976223); \
	p2 = p5 + p2 * JPG_FIX(-2.562915447); \
	p3 = p3 * JPG_FIX(-1.961570560); \
	p4 = p4 * JPG_FIX(-0.390180644); \
	t3 += p1 + p4, t2 += p2 + p3, t1 += p2 + p4, t0 += p1 + p3;

static void jpg_idct_8x8(const int16_t *d, uint8_t *out, int stride)
{
	int val[64], *v = val;
	for (int i = 0; i < 8; i++, d++, v++) {
		if ((d[8] | d[16] | d[24] | d[32] | d[40] | d[48] | d[56]) == 0) {
			v[0] = v[8] = v[16] = v[24] = v[32] = v[40] = v[48] = v[56] = d[0] * 4;
		} else {
			JPG_IDCT(d[0], d[8], d[16], d[24], d[32], d[40], d[48], d[56])
			x0 += 512, x1 += 512, x2 += 512, x3 += 512; /* two bits more than the result are kept */
			v[0] = (x0 + t3) >> 10, v[56] = (x0 - t3) >> 10;
			v[8] = (x1 + t2) >> 10, v[48] = (x1 - t2) >> 10;
			v[16] = (x2 + t1) >> 10, v[40] = (x2 - t1) >> 10;
			v[24] = (x3 + t0) >> 10, v[32] = (x3 - t0) >> 10;
		}
	}
	v = val;
	for (int i = 0; i < 8; i++, v += 8, out += stride) {
		JPG_IDCT(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7])
		const int half = 65536 + (128 << 17); /* rounded, and -128..127 becomes 0..255 */
		x0 += half, x1 += half, x2 += half, x3 += half;
		out[0] = jpg_clamp((x0 + t3) >> 17), out[7] = jpg_clamp((x0 - t3) >> 17);
		out[1] = jpg_clamp((x1 + t2) >> 17), out[6] = jpg_clamp((x1 - t2) >> 17);
		out[2] = jpg_clamp((x2 + t1) >> 17), out[5] = jpg_clamp((x2 - t1) >> 17);
		out[3] = jpg_clamp((x3 + t0) >> 17), out[4] = jpg_clamp((x3 - t0) >> 17);
	}
}

static bool jpg_restarts(int m)
{
	return m >= 0xD0 && m <= 0xD7;
}

static int jpg_marker(JpgDec *d)
{
	if (d->marker != JPG_NO_MARKER) {
		int m = d->marker;
		d->marker = JPG_NO_MARKER;
		return m;
	}
	int x = jpg_get8(d);
	if (x != 0xFF) {
		return JPG_NO_MARKER;
	}
	while (x == 0xFF && d->pos < d->len) {
		x = jpg_get8(d);
	}
	return x;
}

/* the next marker, over whatever lies before it */
static int jpg_find_marker(JpgDec *d)
{
	int m = jpg_marker(d);
	while ((m == JPG_NO_MARKER || m == 0) && d->pos < d->len) {
		m = jpg_marker(d);
	}
	return m;
}

static void jpg_reset(JpgDec *d)
{
	d->bits = 0, d->nbits = 0;
	d->nomore = false;
	d->marker = JPG_NO_MARKER;
	d->eobRun = 0;
	d->todo = d->restart > 0 ? d->restart : 0x7FFFFFFF;
	for (int i = 0; i < d->ncomp; i++) {
		d->comp[i].dcPred = 0;
	}
}

/* one block of c, at block bx, by of its plane */
static bool jpg_one(JpgDec *d, JpgComp *c, int bx, int by)
{
	if (d->progressive) {
		int16_t *data = c->coeff + 64 * ((size_t)by * (size_t)(c->bw / 8) + (size_t)bx);
		return d->specStart == 0 ? jpg_block_dc(d, c, data) : jpg_block_ac(d, c, data);
	}
	int16_t data[64];
	if (!jpg_block(d, c, data)) {
		return false;
	}
	jpg_idct_8x8(data, c->pix + ((size_t)by * (size_t)c->bw + (size_t)bx) * 8, c->bw);
	return true;
}

/* an MCU is done. False: a restart is due and is not there; the scan ends */
static bool jpg_mcu_done(JpgDec *d)
{
	if (--d->todo > 0) {
		return true;
	}
	if (d->nbits < 24) {
		jpg_fill_bits(d);
	}
	if (!jpg_restarts(d->marker)) {
		return false;
	}
	jpg_reset(d);
	return true;
}

/* the picture data of one scan. False: it is broken */
static bool jpg_scan(JpgDec *d)
{
	jpg_reset(d);
	if (d->scanN == 1) { /* its own blocks alone, row by row */
		JpgComp *c = &d->comp[d->order[0]];
		int w = (c->x + 7) >> 3, h = (c->y + 7) >> 3;
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				if (!jpg_one(d, c, x, y)) {
					return false;
				}
				if (!jpg_mcu_done(d)) {
					return true;
				}
			}
		}
		return true;
	}
	for (int my = 0; my < d->mcuY; my++) {
		for (int mx = 0; mx < d->mcuX; mx++) {
			for (int k = 0; k < d->scanN; k++) {
				JpgComp *c = &d->comp[d->order[k]];
				for (int y = 0; y < c->v; y++) {
					for (int x = 0; x < c->h; x++) {
						if (!jpg_one(d, c, mx * c->h + x, my * c->v + y)) {
							return false;
						}
					}
				}
			}
			if (!jpg_mcu_done(d)) {
				return true;
			}
		}
	}
	return true;
}

static bool jpg_tables(JpgDec *d, int m, size_t end)
{
	while (d->pos < end) {
		int q = jpg_get8(d);
		if (m == 0xDB) {
			bool wide = q >> 4 != 0;
			if ((q & 15) > 3 || d->pos + (wide ? 128 : 64) > end) {
				return false;
			}
			for (int i = 0; i < 64; i++) {
				d->dequant[q & 15][jpgZigzag[i]] = (uint16_t)(wide ? jpg_get16(d) : jpg_get8(d));
			}
			continue;
		}
		int th = q & 15, count[16], total = 0;
		if (q >> 4 > 1 || th > 3 || d->pos + 16 > end) {
			return false;
		}
		for (int i = 0; i < 16; i++) {
			count[i] = jpg_get8(d);
			total += count[i];
		}
		if (total > 256 || d->pos + (size_t)total > end) {
			return false;
		}
		JpgHuff *h = q >> 4 ? &d->ac[th] : &d->dc[th];
		memset(h->values, 0, sizeof h->values);
		if (!jpg_build_huff(h, count)) {
			return false;
		}
		for (int i = 0; i < total; i++) {
			h->values[i] = (uint8_t)jpg_get8(d);
		}
		if (q >> 4) {
			jpg_build_fast_ac(d->fastAc[th], h);
			d->hasAc[th] = true;
		} else {
			d->hasDc[th] = true;
		}
	}
	return true;
}

static bool jpg_frame(JpgDec *d, size_t end)
{
	if (d->ncomp != 0 || d->pos + 6 > end || jpg_get8(d) != 8) {
		return false;
	}
	d->height = jpg_get16(d);
	d->width = jpg_get16(d);
	int n = jpg_get8(d);
	if (d->width <= 0 || d->height <= 0 || d->width > 4096 || d->height > 4096 || (n != 1 && n != 3) || d->pos + 3 * (size_t)n > end) {
		return false;
	}
	d->ncomp = n;
	d->maxH = d->maxV = 1;
	for (int i = 0; i < n; i++) {
		JpgComp *c = &d->comp[i];
		c->id = jpg_get8(d);
		int hv = jpg_get8(d);
		c->h = hv >> 4, c->v = hv & 15;
		c->tq = jpg_get8(d) & 3;
		if (c->h < 1 || c->v < 1 || c->h > 4 || c->v > 4) {
			return false;
		}
		d->maxH = c->h > d->maxH ? c->h : d->maxH;
		d->maxV = c->v > d->maxV ? c->v : d->maxV;
	}
	d->mcuX = (d->width + d->maxH * 8 - 1) / (d->maxH * 8);
	d->mcuY = (d->height + d->maxV * 8 - 1) / (d->maxV * 8);
	for (int i = 0; i < n; i++) {
		JpgComp *c = &d->comp[i];
		c->x = (d->width * c->h + d->maxH - 1) / d->maxH;
		c->y = (d->height * c->v + d->maxV - 1) / d->maxV;
		c->bw = d->mcuX * c->h * 8, c->bh = d->mcuY * c->v * 8;
		size_t size = (size_t)c->bw * (size_t)c->bh;
		c->pix = malloc(size);
		c->coeff = d->progressive ? calloc(size, sizeof *c->coeff) : NULL;
		if (c->pix == NULL || (d->progressive && c->coeff == NULL)) {
			return false;
		}
		memset(c->pix, 128, size); /* what a broken file does not reach: grey */
	}
	return true;
}

static bool jpg_scan_header(JpgDec *d, size_t end)
{
	d->scanN = jpg_get8(d);
	if (d->ncomp == 0 || d->scanN < 1 || d->scanN > d->ncomp || d->pos + 2 * (size_t)d->scanN + 3 > end) {
		return false;
	}
	for (int i = 0; i < d->scanN; i++) {
		int id = jpg_get8(d), q = jpg_get8(d), which = 0;
		while (which < d->ncomp && d->comp[which].id != id) {
			which++;
		}
		if (which == d->ncomp || q >> 4 > 3 || (q & 15) > 3) {
			return false;
		}
		d->comp[which].hd = q >> 4, d->comp[which].ha = q & 15;
		d->order[i] = which;
	}
	d->specStart = jpg_get8(d), d->specEnd = jpg_get8(d);
	int a = jpg_get8(d);
	d->succHigh = a >> 4, d->succLow = a & 15;
	if (!d->progressive) {
		d->specStart = d->succHigh = d->succLow = 0, d->specEnd = 63;
	} else if (d->specStart > 63 || d->specEnd > 63 || d->specStart > d->specEnd || d->succHigh > 13 || d->succLow > 13 ||
		(d->specStart > 0 && d->scanN != 1)) {
		return false;
	}
	for (int i = 0; i < d->scanN; i++) {
		const JpgComp *c = &d->comp[d->order[i]];
		if ((d->specStart == 0 && d->succHigh == 0 && !d->hasDc[c->hd]) || (d->specEnd > 0 && !d->hasAc[c->ha])) {
			return false; /* a table that the file does not have */
		}
	}
	return true;
}

/* the file up to its end, into the planes. False: nothing to show */
static bool jpg_read(JpgDec *d)
{
	bool seen = false; /* a scan was begun: from here on what is there is shown */
	for (int m = jpg_find_marker(d); m != 0xD9 && d->pos < d->len; m = jpg_find_marker(d)) {
		if (m == 0x01 || m == 0xD8 || jpg_restarts(m)) {
			continue;
		}
		size_t end = d->pos;
		int size = jpg_get16(d);
		end += (size_t)size;
		if (size < 2 || end > d->len) {
			return seen;
		}
		if (m == 0xDB || m == 0xC4) {
			if (!jpg_tables(d, m, end)) {
				return seen;
			}
		} else if (m == 0xDD && size >= 4) {
			d->restart = jpg_get16(d);
		} else if (m == 0xE0 && size >= 7) {
			d->jfif = memcmp(d->src + d->pos, "JFIF", 5) == 0;
		} else if (m == 0xEE && size >= 14 && memcmp(d->src + d->pos, "Adobe", 5) == 0) {
			d->adobe = d->src[d->pos + 11];
		} else if (m >= 0xC0 && m <= 0xCF && m != 0xC8 && m != 0xCC) {
			d->progressive = m == 0xC2;
			if (m > 0xC2 || !jpg_frame(d, end)) {
				return false; /* (lossless, hierarchical and arithmetic files too) */
			}
		} else if (m == 0xDA) {
			if (!jpg_scan_header(d, end)) {
				return seen;
			}
			d->pos = end;
			seen = true;
			if (!jpg_scan(d)) {
				return true;
			}
			continue;
		}
		d->pos = end;
	}
	return seen;
}

/* a progressive file's blocks, when all scans are read */
static void jpg_finish(JpgDec *d)
{
	for (int n = 0; n < d->ncomp; n++) {
		JpgComp *c = &d->comp[n];
		const uint16_t *q = d->dequant[c->tq];
		int w = c->bw / 8, h = c->bh / 8;
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				int16_t *data = c->coeff + 64 * ((size_t)y * (size_t)w + (size_t)x);
				for (int i = 0; i < 64; i++) {
					data[i] = (int16_t)(data[i] * q[i]);
				}
				jpg_idct_8x8(data, c->pix + ((size_t)y * (size_t)c->bw + (size_t)x) * 8, c->bw);
			}
		}
		free(c->coeff);
		c->coeff = NULL;
	}
}

/* one row of three planes as pixels. The two colour planes have the same width nearly always: what a colour sample adds is
   worked out once for the pixels it covers (12 bits behind the point: 0..255 * 1.772 stays far inside an int) */
static void jpg_row(uint32_t *out, int width, const uint8_t *r0, const uint8_t *r1, const uint8_t *r2, const JpgDec *d, bool rgb)
{
	const int maxH = d->maxH, h0 = d->comp[0].h, h1 = d->comp[1].h, h2 = d->comp[2].h;
	if (!rgb && h0 == maxH && h1 == h2 && maxH % h1 == 0) {
		const int each = maxH / h1;
		for (int x = 0; x < width; r1++, r2++) {
			const int cb = *r1 - 128, cr = *r2 - 128;
			const int r = cr * 5743 + 2048, g = -cb * 1410 - cr * 2925 + 2048, b = cb * 7258 + 2048;
			const int end = x + each < width ? x + each : width;
			for (; x < end; x++) {
				const int y = r0[x] * 4096;
				out[x] = 0xFF000000u | (uint32_t)jpg_clamp((y + r) >> 12) << 16 | (uint32_t)jpg_clamp((y + g) >> 12) << 8 | jpg_clamp((y + b) >> 12);
			}
		}
		return;
	}
	for (int x = 0; x < width; x++) {
		int y = r0[x * h0 / maxH], u = r1[x * h1 / maxH], v = r2[x * h2 / maxH];
		if (!rgb) {
			const int cb = u - 128, cr = v - 128, l = y * 4096 + 2048;
			y = jpg_clamp((l + cr * 5743) >> 12), u = jpg_clamp((l - cb * 1410 - cr * 2925) >> 12), v = jpg_clamp((l + cb * 7258) >> 12);
		}
		out[x] = 0xFF000000u | (uint32_t)y << 16 | (uint32_t)u << 8 | (uint32_t)v;
	}
}

static BitmapData *jpg_decode_bytes(const uint8_t *data, size_t len)
{
	if (data == NULL || len < 4 || data[0] != 0xFF || data[1] != 0xD8) {
		return NULL;
	}
	JpgDec *d = calloc(1, sizeof *d); /* 18 KB: not on the stack */
	if (d == NULL) {
		return NULL;
	}
	d->src = data, d->len = len, d->pos = 2;
	d->marker = JPG_NO_MARKER;
	d->adobe = -1;
	BitmapData *bd = NULL;
	if (jpg_read(d)) {
		if (d->progressive) {
			jpg_finish(d);
		}
		bd = BitmapData_new(d->width, d->height, false, 0xFF000000u);
	}
	if (bd != NULL) {
		BITMAP_PIXELS(bd);
	}
	if (bd != NULL && bd->pixels != NULL) {
		bd->solid = false;
		bd->gen++;
		/* three planes are red, green and blue when Adobe's marker or the planes' names say so */
		const bool rgb = d->ncomp == 3 && ((d->adobe == 0 && !d->jfif) || (d->comp[0].id == 'R' && d->comp[1].id == 'G' && d->comp[2].id == 'B'));
		for (int y = 0; y < d->height; y++) {
			const uint8_t *row[3] = {NULL, NULL, NULL};
			for (int i = 0; i < d->ncomp; i++) {
				row[i] = d->comp[i].pix + (size_t)(y * d->comp[i].v / d->maxV) * (size_t)d->comp[i].bw;
			}
			uint32_t *out = bd->pixels + (size_t)y * (size_t)d->width;
			if (d->ncomp == 3) {
				jpg_row(out, d->width, row[0], row[1], row[2], d, rgb);
			} else {
				for (int x = 0; x < d->width; x++) {
					out[x] = 0xFF000000u | row[0][x] * 0x010101u;
				}
			}
		}
	}
	for (int i = 0; i < 3; i++) {
		free(d->comp[i].pix);
		free(d->comp[i].coeff);
	}
	free(d);
	return bd;
}
