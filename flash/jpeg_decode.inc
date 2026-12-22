/* Compact baseline JPEG decoder (SOF0/SOF1, 1 or 3 components, YCbCr/gray).
   Used by NativePicture_decodeJpeg for Loader.loadBytes(). */

typedef struct {
	int count[16];
	uint8_t sym[256];
	int maxCode[16];
	int valOffset[16];
	bool valid;
} JpgHuff;

typedef struct {
	int id;
	int h, v;
	int qIdx;
	int dcIdx, acIdx;
	int dcPred;
	int bw, bh;
	uint8_t *pix;
} JpgComp;

typedef struct {
	const uint8_t *src;
	size_t len;
	size_t pos;
	uint32_t bits;
	int nbits;
	bool eof;
	int width, height;
	int ncomp;
	int maxH, maxV;
	int restartInt;
	int qtab[4][64];
	bool qvalid[4];
	JpgHuff huff[2][4];
	JpgComp comp[3];
} JpgDec;

static const uint8_t jpgZigzag[64] = {
	 0,  1,  8, 16,  9,  2,  3, 10,
	17, 24, 32, 25, 18, 11,  4,  5,
	12, 19, 26, 33, 40, 48, 41, 34,
	27, 20, 13,  6,  7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36,
	29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46,
	53, 60, 61, 54, 47, 55, 62, 63
};

static uint8_t jpg_clamp(int v)
{
	if (v < 0) {
		return 0;
	}
	if (v > 255) {
		return 255;
	}
	return (uint8_t)v;
}

static void jpg_build_huff(JpgHuff *h)
{
	int code = 0;
	int si = 0;
	for (int i = 0; i < 16; i++) {
		if (h->count[i] == 0) {
			h->maxCode[i] = -1;
		} else {
			h->valOffset[i] = si - code;
			h->maxCode[i] = code + h->count[i] - 1;
			code += h->count[i];
			si += h->count[i];
		}
		code <<= 1;
	}
	h->valid = true;
}

static void jpg_fill_bits(JpgDec *d, int need)
{
	while (d->nbits < need && !d->eof) {
		if (d->pos >= d->len) {
			d->eof = true;
			break;
		}
		uint8_t b = d->src[d->pos++];
		if (b == 0xFF) {
			if (d->pos >= d->len) {
				d->eof = true;
				break;
			}
			uint8_t m = d->src[d->pos++];
			if (m == 0x00) {
				/* stuffed 0xFF data byte */
			} else if (m >= 0xD0 && m <= 0xD7) {
				/* restart marker: wait for caller to realign */
				d->pos -= 2;
				break;
			} else {
				d->pos -= 2;
				d->eof = true;
				break;
			}
		}
		d->bits = (d->bits << 8) | b;
		d->nbits += 8;
	}
}

static int jpg_get_bits(JpgDec *d, int n)
{
	if (n <= 0) {
		return 0;
	}
	jpg_fill_bits(d, n);
	if (d->nbits < n) {
		int v = (int)(d->bits << (n - d->nbits)) & ((1 << n) - 1);
		d->nbits = 0;
		return v;
	}
	d->nbits -= n;
	return (int)((d->bits >> d->nbits) & ((1u << n) - 1u));
}

static int jpg_decode_huff(JpgDec *d, const JpgHuff *h)
{
	int code = 0;
	for (int i = 0; i < 16; i++) {
		code = (code << 1) | jpg_get_bits(d, 1);
		if (code <= h->maxCode[i]) {
			int idx = code + h->valOffset[i];
			if (idx >= 0 && idx < 256) {
				return h->sym[idx];
			}
			return -1;
		}
	}
	return -1;
}

static int jpg_extend(int v, int s)
{
	if (s <= 0) {
		return 0;
	}
	int vt = 1 << (s - 1);
	if (v < vt) {
		return v - ((1 << s) - 1);
	}
	return v;
}

static void jpg_idct_8x8(const int coef[64], uint8_t *out, int stride)
{
	static bool init = false;
	static float ctab[8][8];
	if (!init) {
		const float invSqrt2 = 0.70710678f;
		const float pi16 = 3.14159265f / 16.0f;
		for (int u = 0; u < 8; u++) {
			float cu = (u == 0) ? invSqrt2 : 1.0f;
			for (int x = 0; x < 8; x++) {
				ctab[u][x] = 0.5f * cu * cosf((float)(2 * x + 1) * (float)u * pi16);
			}
		}
		init = true;
	}
	float tmp[64];
	for (int y = 0; y < 8; y++) {
		for (int x = 0; x < 8; x++) {
			float s = 0.0f;
			for (int u = 0; u < 8; u++) {
				int cv = coef[y * 8 + u];
				if (cv != 0) {
					s += (float)cv * ctab[u][x];
				}
			}
			tmp[y * 8 + x] = s;
		}
	}
	for (int x = 0; x < 8; x++) {
		for (int y = 0; y < 8; y++) {
			float s = 0.0f;
			for (int v = 0; v < 8; v++) {
				s += tmp[v * 8 + x] * ctab[v][y];
			}
			out[y * stride + x] = jpg_clamp((int)(s + 128.5f));
		}
	}
}

static bool jpg_decode_block(JpgDec *d, JpgComp *c, int out[64])
{
	memset(out, 0, 64 * sizeof(int));
	const JpgHuff *dcH = &d->huff[0][c->dcIdx];
	const JpgHuff *acH = &d->huff[1][c->acIdx];
	if (!dcH->valid || !acH->valid || !d->qvalid[c->qIdx]) {
		return false;
	}
	const int *qt = d->qtab[c->qIdx];
	int s = jpg_decode_huff(d, dcH);
	if (s < 0 || s > 15) {
		return false;
	}
	int diff = s > 0 ? jpg_extend(jpg_get_bits(d, s), s) : 0;
	c->dcPred += diff;
	out[0] = c->dcPred * qt[0];
	int k = 1;
	while (k < 64) {
		int rs = jpg_decode_huff(d, acH);
		if (rs < 0) {
			return false;
		}
		if (rs == 0) {
			break;
		}
		int r = (rs >> 4) & 0xF;
		int sz = rs & 0xF;
		if (sz == 0) {
			if (r == 15) {
				k += 16;
				continue;
			}
			break;
		}
		k += r;
		if (k >= 64) {
			break;
		}
		int val = jpg_extend(jpg_get_bits(d, sz), sz);
		out[jpgZigzag[k]] = val * qt[k];
		k++;
	}
	return true;
}

static void jpg_skip_restart(JpgDec *d)
{
	d->nbits = 0;
	d->bits = 0;
	while (d->pos + 1 < d->len) {
		if (d->src[d->pos] == 0xFF) {
			uint8_t m = d->src[d->pos + 1];
			if (m >= 0xD0 && m <= 0xD7) {
				d->pos += 2;
				break;
			}
			if (m == 0xFF) {
				d->pos++;
				continue;
			}
			break;
		}
		d->pos++;
	}
	for (int i = 0; i < d->ncomp; i++) {
		d->comp[i].dcPred = 0;
	}
}

static BitmapData *jpg_decode_bytes(const uint8_t *data, size_t len)
{
	if (data == NULL || len < 4 || data[0] != 0xFF || data[1] != 0xD8) {
		return NULL;
	}
	JpgDec d;
	memset(&d, 0, sizeof d);
	d.src = data;
	d.len = len;
	d.pos = 2;

	bool haveSof = false;
	bool haveSos = false;
	while (d.pos + 1 < d.len) {
		if (d.src[d.pos] != 0xFF) {
			return NULL;
		}
		while (d.pos < d.len && d.src[d.pos] == 0xFF) {
			d.pos++;
		}
		if (d.pos >= d.len) {
			return NULL;
		}
		uint8_t m = d.src[d.pos++];
		if (m == 0xD9) {
			break;
		}
		if (m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
			continue;
		}
		if (d.pos + 2 > d.len) {
			return NULL;
		}
		int segLen = (d.src[d.pos] << 8) | d.src[d.pos + 1];
		size_t segEnd = d.pos + (size_t)segLen;
		if (segLen < 2 || segEnd > d.len) {
			return NULL;
		}
		d.pos += 2;
		if (m == 0xDB) {
			/* DQT */
			while (d.pos < segEnd) {
				uint8_t pq = d.src[d.pos++];
				int prec = (pq >> 4) & 0xF;
				int qi = pq & 0xF;
				if (qi >= 4) {
					return NULL;
				}
				for (int i = 0; i < 64; i++) {
					if (prec != 0) {
						if (d.pos + 2 > segEnd) {
							return NULL;
						}
						d.qtab[qi][i] = (d.src[d.pos] << 8) | d.src[d.pos + 1];
						d.pos += 2;
					} else {
						if (d.pos + 1 > segEnd) {
							return NULL;
						}
						d.qtab[qi][i] = d.src[d.pos++];
					}
				}
				d.qvalid[qi] = true;
			}
		} else if (m == 0xC4) {
			/* DHT */
			while (d.pos < segEnd) {
				uint8_t tc = d.src[d.pos++];
				int cls = (tc >> 4) & 1;
				int idx = tc & 0xF;
				if (idx >= 4 || d.pos + 16 > segEnd) {
					return NULL;
				}
				JpgHuff *h = &d.huff[cls][idx];
				memset(h, 0, sizeof *h);
				int total = 0;
				for (int i = 0; i < 16; i++) {
					h->count[i] = d.src[d.pos++];
					total += h->count[i];
				}
				if (total > 256 || d.pos + (size_t)total > segEnd) {
					return NULL;
				}
				for (int i = 0; i < total; i++) {
					h->sym[i] = d.src[d.pos++];
				}
				jpg_build_huff(h);
			}
		} else if (m == 0xDD) {
			/* DRI */
			if (segLen >= 4) {
				d.restartInt = (d.src[d.pos] << 8) | d.src[d.pos + 1];
			}
		} else if (m == 0xC0 || m == 0xC1) {
			/* SOF0 / SOF1 */
			if (segLen < 8 || d.src[d.pos] != 8) {
				return NULL;
			}
			d.height = (d.src[d.pos + 1] << 8) | d.src[d.pos + 2];
			d.width = (d.src[d.pos + 3] << 8) | d.src[d.pos + 4];
			d.ncomp = d.src[d.pos + 5];
			d.pos += 6;
			if (d.width <= 0 || d.height <= 0 || d.width > 4096 || d.height > 4096 ||
				(d.ncomp != 1 && d.ncomp != 3)) {
				return NULL;
			}
			d.maxH = 1;
			d.maxV = 1;
			for (int i = 0; i < d.ncomp; i++) {
				if (d.pos + 3 > segEnd) {
					return NULL;
				}
				d.comp[i].id = d.src[d.pos++];
				uint8_t hv = d.src[d.pos++];
				d.comp[i].h = (hv >> 4) & 0xF;
				d.comp[i].v = hv & 0xF;
				d.comp[i].qIdx = d.src[d.pos++] & 3;
				if (d.comp[i].h < 1 || d.comp[i].v < 1 || d.comp[i].h > 4 || d.comp[i].v > 4) {
					return NULL;
				}
				if (d.comp[i].h > d.maxH) {
					d.maxH = d.comp[i].h;
				}
				if (d.comp[i].v > d.maxV) {
					d.maxV = d.comp[i].v;
				}
			}
			haveSof = true;
		} else if (m == 0xC2) {
			/* Progressive JPEG not supported */
			return NULL;
		} else if (m == 0xDA) {
			/* SOS */
			if (!haveSof || d.pos + 1 > segEnd) {
				return NULL;
			}
			int ns = d.src[d.pos++];
			if (ns != d.ncomp) {
				return NULL;
			}
			for (int i = 0; i < ns; i++) {
				if (d.pos + 2 > segEnd) {
					return NULL;
				}
				int cid = d.src[d.pos++];
				uint8_t tdta = d.src[d.pos++];
				for (int j = 0; j < d.ncomp; j++) {
					if (d.comp[j].id == cid) {
						d.comp[j].dcIdx = (tdta >> 4) & 3;
						d.comp[j].acIdx = tdta & 3;
					}
				}
			}
			d.pos = segEnd;
			haveSos = true;
			break;
		}
		d.pos = segEnd;
	}
	if (!haveSof || !haveSos) {
		return NULL;
	}

	int mcuW = d.maxH * 8;
	int mcuH = d.maxV * 8;
	int mcuX = (d.width + mcuW - 1) / mcuW;
	int mcuY = (d.height + mcuH - 1) / mcuH;
	for (int i = 0; i < d.ncomp; i++) {
		d.comp[i].bw = mcuX * d.comp[i].h * 8;
		d.comp[i].bh = mcuY * d.comp[i].v * 8;
		d.comp[i].pix = malloc((size_t)d.comp[i].bw * (size_t)d.comp[i].bh);
		if (d.comp[i].pix == NULL) {
			for (int j = 0; j < i; j++) {
				free(d.comp[j].pix);
			}
			return NULL;
		}
	}

	int block[64];
	int mcuCount = 0;
	bool ok = true;
	for (int my = 0; my < mcuY && ok; my++) {
		for (int mx = 0; mx < mcuX && ok; mx++) {
			if (d.restartInt > 0 && mcuCount > 0 && (mcuCount % d.restartInt) == 0) {
				jpg_skip_restart(&d);
			}
			for (int ci = 0; ci < d.ncomp && ok; ci++) {
				JpgComp *c = &d.comp[ci];
				for (int bv = 0; bv < c->v && ok; bv++) {
					for (int bh = 0; bh < c->h && ok; bh++) {
						if (!jpg_decode_block(&d, c, block)) {
							ok = false;
							break;
						}
						int px = (mx * c->h + bh) * 8;
						int py = (my * c->v + bv) * 8;
						jpg_idct_8x8(block, c->pix + (size_t)py * (size_t)c->bw + px, c->bw);
					}
				}
			}
			mcuCount++;
		}
	}

	BitmapData *bd = BitmapData_new(d.width, d.height, false, 0xFF000000u);
	if (bd != NULL) {
		BITMAP_PIXELS(bd);
		bd->solid = false;
		bd->gen++;
		if (d.ncomp == 1) {
			for (int y = 0; y < d.height; y++) {
				const uint8_t *yr = d.comp[0].pix + (size_t)y * (size_t)d.comp[0].bw;
				for (int x = 0; x < d.width; x++) {
					uint32_t g = yr[x];
					bd->pixels[y * d.width + x] = 0xFF000000u | (g << 16) | (g << 8) | g;
				}
			}
		} else {
			int hs0 = d.comp[0].h, vs0 = d.comp[0].v;
			int hs1 = d.comp[1].h, vs1 = d.comp[1].v;
			int hs2 = d.comp[2].h, vs2 = d.comp[2].v;
			for (int y = 0; y < d.height; y++) {
				int y0 = (y * vs0) / d.maxV;
				int y1 = (y * vs1) / d.maxV;
				int y2 = (y * vs2) / d.maxV;
				const uint8_t *r0 = d.comp[0].pix + (size_t)y0 * (size_t)d.comp[0].bw;
				const uint8_t *r1 = d.comp[1].pix + (size_t)y1 * (size_t)d.comp[1].bw;
				const uint8_t *r2 = d.comp[2].pix + (size_t)y2 * (size_t)d.comp[2].bw;
				for (int x = 0; x < d.width; x++) {
					float yy = (float)r0[(x * hs0) / d.maxH];
					float cb = (float)r1[(x * hs1) / d.maxH] - 128.0f;
					float cr = (float)r2[(x * hs2) / d.maxH] - 128.0f;
					uint32_t rr = jpg_clamp((int)(yy + 1.402f * cr + 0.5f));
					uint32_t gg = jpg_clamp((int)(yy - 0.344136f * cb - 0.714136f * cr + 0.5f));
					uint32_t bb = jpg_clamp((int)(yy + 1.772f * cb + 0.5f));
					bd->pixels[y * d.width + x] = 0xFF000000u | (rr << 16) | (gg << 8) | bb;
				}
			}
		}
	}
	for (int i = 0; i < d.ncomp; i++) {
		free(d.comp[i].pix);
	}
	return bd;
}
