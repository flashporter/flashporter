/* The rows of a PNG for PngDecoder.as (tools/as2c/lib/flash/display): the five row filters undone and the pixels stored.
   It was ActionScript, a list element and a setPixel32 at a time: 10 s of Samorost 1's start in Azahar (2026-12-22).
   Included by flash.c. */

static inline int png_sample(const uint8_t *row, int n, int depth)
{
	if (depth == 8) {
		return row[n];
	}
	if (depth == 16) {
		return row[n * 2]; /* the high byte */
	}
	int bit = n * depth;
	return (row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
}

static void png_unfilter(uint8_t *row, const uint8_t *prev, int stride, int bpp, int filter)
{
	int i;
	switch (filter) {
	case 1:
		for (i = bpp; i < stride; i++) {
			row[i] = (uint8_t)(row[i] + row[i - bpp]);
		}
		break;
	case 2:
		for (i = 0; i < stride; i++) {
			row[i] = (uint8_t)(row[i] + prev[i]);
		}
		break;
	case 3:
		for (i = 0; i < stride; i++) {
			row[i] = (uint8_t)(row[i] + (((i >= bpp ? row[i - bpp] : 0) + prev[i]) >> 1));
		}
		break;
	case 4:
		for (i = 0; i < stride; i++) {
			int a = i >= bpp ? row[i - bpp] : 0, up = prev[i], c = i >= bpp ? prev[i - bpp] : 0;
			int pa = up - c, pb = a - c, pc = pa + pb;
			pa = pa < 0 ? -pa : pa;
			pb = pb < 0 ? -pb : pb;
			pc = pc < 0 ? -pc : pc;
			row[i] = (uint8_t)(row[i] + (pa <= pb && pa <= pc ? a : pb <= pc ? up : c));
		}
		break;
	default:
		break;
	}
}

/* data: the uncompressed rows, each behind its filter byte; palette: PLTE's bytes; alphas: tRNS's (both may be empty) */
static size_t png_rows_bytes(const BitmapData *bd, int depth, int ctype)
{
	const int channels = ctype == 2 ? 3 : ctype == 4 ? 2 : ctype == 6 ? 4 : 1;
	return ((((size_t)bd->width * (size_t)(channels * depth) + 7u) >> 3) + 1u) * (size_t)bd->height;
}

static bool png_rows(BitmapData *bd, const uint8_t *raw, const As3Bytes *data, int32_t depth, int32_t ctype, const As3Bytes *palette,
	const As3Bytes *alphas);

bool NativePicture_pngRows(BitmapData *bd, const As3Bytes *data, int32_t depth, int32_t ctype, const As3Bytes *palette, const As3Bytes *alphas)
{
	return data != NULL && png_rows(bd, NULL, data, depth, ctype, palette, alphas);
}

/* The same from the compressed bytes of IDAT: how long the rows are is known, so they get one block of that size.
   ByteArray.uncompress doubles its block: 8 MB beside the 4 MB before for 1024x1024 pixels of Samorost 1 (2026-12-22).
   false: not exactly these rows; the caller goes the long way */
bool NativePicture_pngDeflated(BitmapData *bd, const As3Bytes *data, int32_t depth, int32_t ctype, const As3Bytes *palette, const As3Bytes *alphas)
{
	if (bd == NULL || data == NULL || data->length < 6u || bd->width < 1 || bd->height < 1) {
		return false;
	}
	size_t need = png_rows_bytes(bd, depth, ctype);
	uint8_t *in = malloc(data->length);
	if (in == NULL) {
		return false;
	}
	As3Bytes_copyOut(data, 0, in, data->length);
	bool ok = (in[0] & 0x0F) == 8 && (in[0] >> 4) <= 7 && ((uint32_t)in[0] << 8 | in[1]) % 31u == 0 && (in[1] & 0x20) == 0;
	uint8_t *raw = ok && need < 0x7FFFFFFFu ? as3_alloc_atomic(need) : NULL;
	ok = raw != NULL && as3_inflate_into(in + 2, data->length - 2u, raw, need);
	free(in);
	ok = ok && png_rows(bd, raw, NULL, depth, ctype, palette, alphas);
	if (raw != NULL && need >= 16u * 1024u) {
		as3_gc_drop(raw);
	}
	return ok;
}

static bool png_rows(BitmapData *bd, const uint8_t *raw, const As3Bytes *data, int32_t depth, int32_t ctype, const As3Bytes *palette,
	const As3Bytes *alphas)
{
	if (bd == NULL || bd->width < 1 || bd->height < 1 || (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16)) {
		return false;
	}
	const int w = bd->width, h = bd->height, channels = ctype == 2 ? 3 : ctype == 4 ? 2 : ctype == 6 ? 4 : 1;
	const int bpp = channels * depth >= 8 ? channels * depth >> 3 : 1;
	const size_t stride = ((size_t)w * (size_t)(channels * depth) + 7u) >> 3;
	if (raw == NULL && (uint64_t)data->length < (uint64_t)(stride + 1u) * (uint64_t)h) {
		return false;
	}
	uint32_t colours[256];
	int trnsGrey = -1;
	uint32_t colourCount = palette != NULL ? palette->length / 3u : 0, alphaCount = alphas != NULL ? alphas->length : 0;
	for (uint32_t i = 0; i < 256u; i++) {
		uint8_t c[3] = {0, 0, 0}, a = 255;
		if (i < colourCount) {
			As3Bytes_copyOut(palette, i * 3u, c, 3);
		}
		if (i < alphaCount && ctype == 3) {
			As3Bytes_copyOut(alphas, i, &a, 1);
		}
		colours[i] = (uint32_t)a << 24 | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
	}
	if (ctype == 0 && alphaCount >= 2u) {
		uint8_t g[2];
		As3Bytes_copyOut(alphas, 0, g, 2);
		trnsGrey = g[0] << 8 | g[1];
	}
	uint8_t *rows = calloc(2, stride + 1u);
	if (rows == NULL) {
		return false;
	}
	BITMAP_SETTLE(bd);
	BITMAP_PIXELS(bd);
	BITMAP_WRITTEN(bd);
	bd->solid = false;
	uint8_t *prev = rows, *row = rows + stride + 1u;
	const int scale = depth == 1 ? 255 : depth == 2 ? 85 : depth == 4 ? 17 : 1;
	for (int y = 0; y < h; y++) {
		if (raw != NULL) {
			memcpy(row, raw + (stride + 1u) * (size_t)y, stride + 1u);
		} else {
			As3Bytes_copyOut(data, (uint32_t)((stride + 1u) * (size_t)y), row, (uint32_t)(stride + 1u));
		}
		const uint8_t *q = row + 1;
		png_unfilter(row + 1, prev + 1, (int)stride, bpp, row[0]);
		uint32_t *out = bd->pixels + (size_t)y * (size_t)w;
		if (ctype == 3) {
			for (int x = 0; x < w; x++) {
				out[x] = colours[png_sample(q, x, depth) & 255];
			}
		} else if (ctype == 0) {
			for (int x = 0; x < w; x++) {
				int raw = depth == 16 ? q[x * 2] << 8 | q[x * 2 + 1] : png_sample(q, x, depth);
				uint32_t g = (uint32_t)(depth == 16 ? raw >> 8 : raw * scale);
				out[x] = (raw == trnsGrey ? 0u : 0xFF000000u) | g * 0x010101u;
			}
		} else {
			const int step = depth == 16 ? 2 : 1;
			for (int x = 0; x < w; x++, q += channels * step) {
				if (ctype == 4) {
					out[x] = (uint32_t)q[step] << 24 | (uint32_t)q[0] * 0x010101u;
				} else {
					out[x] = (ctype == 6 ? (uint32_t)q[3 * step] << 24 : 0xFF000000u) | (uint32_t)q[0] << 16 | (uint32_t)q[step] << 8 | q[2 * step];
				}
			}
		}
		uint8_t *swap = prev;
		prev = row;
		row = swap;
	}
	free(rows);
	return true;
}
