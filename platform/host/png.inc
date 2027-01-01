/* PNG writer without libpng (the Windows host build has none): RGB, 8 bit, packed by the engine's own deflate (stored when that is
   no smaller): a film compared picture by picture left 5.5 GB of stored ones on the disk (2027-01-01) */
static uint32_t png_crc(const uint8_t *p, size_t n, uint32_t crc)
{
	static uint32_t table[256];
	if (!table[1])
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = i;
			for (int k = 0; k < 8; k++)
				c = (c >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(c & 1));
			table[i] = c;
		}
	crc = ~crc;
	while (n--)
		crc = table[(crc ^ *p++) & 255] ^ (crc >> 8);
	return ~crc;
}

static void png_chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
	uint8_t head[8] = {(uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len};
	memcpy(head + 4, type, 4);
	fwrite(head, 1, 8, f);
	if (len)
		fwrite(data, 1, len, f);
	uint32_t crc = png_crc((const uint8_t *)type, 4, 0);
	crc = png_crc(data, len, crc);
	uint8_t tail[4] = {(uint8_t)(crc >> 24), (uint8_t)(crc >> 16), (uint8_t)(crc >> 8), (uint8_t)crc};
	fwrite(tail, 1, 4, f);
}

static void write_png(const char *path, const BitmapData *bd)
{
	FILE *f = fopen(path, "wb");
	if (!f)
		return;
	BITMAP_PIXELS(bd);
	size_t rowBytes = (size_t)bd->width * 3 + 1, rawLen = rowBytes * (size_t)bd->height;
	uint8_t *raw = malloc(rawLen);
	for (int32_t y = 0; y < bd->height; y++) {
		uint8_t *row = raw + (size_t)y * rowBytes;
		*row++ = 0; /* filter: none */
		for (int32_t x = 0; x < bd->width; x++) {
			uint32_t p = bd->pixels[y * bd->width + x];
			*row++ = (uint8_t)(p >> 16);
			*row++ = (uint8_t)(p >> 8);
			*row++ = (uint8_t)p;
		}
	}
	size_t blocks = (rawLen + 65534) / 65535, zLen = 2 + rawLen + blocks * 5 + 4;
	uint8_t *z = malloc(zLen), *q = z;
	*q++ = 0x78, *q++ = 0x01;
	uint32_t a = 1, b = 0;
	for (size_t i = 0; i < rawLen; i++)
		a = (a + raw[i]) % 65521, b = (b + a) % 65521;
	const uint32_t end = as3_deflate_fixed(raw, (uint32_t)rawLen, z, 2, (uint32_t)(2 + rawLen));
	if (end > 0) {
		q = z + end;
	}
	for (size_t off = 0; end == 0 && off < rawLen; off += 65535) {
		uint32_t n = rawLen - off > 65535 ? 65535 : (uint32_t)(rawLen - off);
		*q++ = off + n >= rawLen;
		*q++ = (uint8_t)n, *q++ = (uint8_t)(n >> 8), *q++ = (uint8_t)~n, *q++ = (uint8_t)(~n >> 8);
		memcpy(q, raw + off, n);
		q += n;
	}
	*q++ = (uint8_t)(b >> 8), *q++ = (uint8_t)b, *q++ = (uint8_t)(a >> 8), *q++ = (uint8_t)a;
	static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
	uint8_t ihdr[13] = {(uint8_t)(bd->width >> 24), (uint8_t)(bd->width >> 16), (uint8_t)(bd->width >> 8), (uint8_t)bd->width,
		(uint8_t)(bd->height >> 24), (uint8_t)(bd->height >> 16), (uint8_t)(bd->height >> 8), (uint8_t)bd->height, 8, 2, 0, 0, 0};
	fwrite(sig, 1, 8, f);
	png_chunk(f, "IHDR", ihdr, 13);
	png_chunk(f, "IDAT", z, (uint32_t)(q - z));
	png_chunk(f, "IEND", NULL, 0);
	free(raw);
	free(z);
	fclose(f);
}
