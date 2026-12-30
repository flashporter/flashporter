/* A GPU page starts one pixel before its visible rectangle. Each source
   square may have a different palette, even in the middle of an 8x8 tile. */
static int check_palette_page(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 309, H = 269, N = ((W + 31) / 32) * ((H + 31) / 32) };
	static AS3_PLAIN uint32_t first[N], pal[256 * N], dst[256 * 256];
	static AS3_PLAIN uint8_t ix[W * H];
	static const int spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	int bad = 0;
	for (unsigned i = 0; i < N * 256; i++) {
		pal[i] = i * 0x71A735B5u;
		first[i >> 8] = i & ~255u;
	}
	for (int i = 0; i < W * H; i++) {
		ix[i] = (uint8_t)(i * 31 + i / 67);
	}
	for (int n = 0; n < 6; n++) {
		const uint32_t force = (n & 1) ? 0xFF000000u : 0;
		for (int y0 = -1; y0 < H; y0 += 127) {
			for (int x0 = -1; x0 < W; x0 += 127) {
				int wide = x0 < 250 ? 192 : 64, high = y0 < 250 ? 152 : 24;
				if (n >= 4) { /* ordinary textures, no padded border and a partial last tile */
					wide -= 3;
					high -= 5;
				}
				memset(dst, 0x55, sizeof dst);
				TileTexels_palettePage(dst, 256, ix, W, H, pal, n >= 2 ? first : NULL, n >= 2 ? N * 256 : 256,
					x0, y0, wide, high, force);
				/* A partial upload is never visible. Completing strips in idle
				   passes must reproduce the original image including borders. */
				static AS3_PLAIN uint32_t staged[256 * 256];
				memset(staged, 0x55, sizeof staged);
				for (int offset = 0; offset < high;) {
					int next = TileTexels_stage(staged, 256, NULL, ix, W, H, pal, n >= 2 ? first : NULL,
						n >= 2 ? N * 256 : 256, x0, y0, wide, high, offset, force);
					if (next <= offset || next > high || next - offset > 32) {
						return 1;
					}
					offset = next;
				}
				bad += memcmp(staged, dst, sizeof staged) != 0;
				for (int y = 0; y < 256; y++) {
					int sy = y + y0 < 0 ? 0 : y + y0 < H ? y + y0 : H - 1;
					for (int x = 0; x < 256; x++) {
						int sx = x + x0 < 0 ? 0 : x + x0 < W ? x + x0 : W - 1;
						int at = (y >> 3) * 2048 + (x >> 3) * 64 + spread[y & 7] * 2 + spread[x & 7];
						uint32_t start = n >= 2 ? first[(sy >> 5) * ((W + 31) / 32) + (sx >> 5)] : 0;
						uint32_t p = pal[start + ix[sy * W + sx]] | force;
						bad += dst[at] != (x < wide && y < high ? TileTexels_plain(p) : 0x55555555u);
					}
				}
			}
		}
	}
	/* A 32-row source with a clamped border has a final strip
	   beginning entirely below the picture. A sentinel after the last
	   palette catches an incorrect row lookup without an invalid read. */
	{
		uint8_t indices[8 * 32] = {0};
		uint32_t colours[2] = {0xff012345u, 0xffabcdefu}, starts[2] = {0, 1};
		uint32_t last[8 * 40], raw[8 * 32], direct[8 * 40];
		for (int i = 0; i < 8 * 32; i++) {
			raw[i] = colours[0];
		}
		for (int row = 0; row < 40; row += 32) {
			TileTexels_stage(last, 8, NULL, indices, 8, 32, colours, starts, 2, 0, 0, 8, 40, row, 0);
			TileTexels_stage(direct, 8, raw, NULL, 8, 32, NULL, NULL, 0, 0, 0, 8, 40, row, 0);
		}
		for (int i = 0; i < 8 * 40; i++) {
			bad += last[i] != TileTexels_plain(colours[0]) || direct[i] != last[i];
		}
	}
	/* All palette entries are grey. Check the direct LA8 path against
	   the expanded page for both local and global palettes. */
	static AS3_PLAIN uint16_t grey[256 * 256];
	for (unsigned i = 0; i < N * 256; i++) {
		pal[i] = ((i * 37u) << 24) | (((i / 3) & 255) * 0x010101u);
	}
	for (int start = -1; start <= 253; start += 127) {
		memset(dst, 0, sizeof dst);
		memset(grey, 0, sizeof grey);
		TileTexels_palettePage(dst, 256, ix, W, H, pal, first, N * 256, start, start, 192, 152, 0);
		TileTexels_greyPage(grey, 256, ix, W, H, pal, first, N * 256, start, start, 192, 152, 0);
		for (int i = 0; i < 256 * 256; i++) {
			bad += grey[i] != (uint16_t)((dst[i] >> 24) << 8 | (dst[i] & 255));
		}
	}
	bad += !TileTexels_greyPalette(pal, N * 256, 0);
	/* Black-only pages must stay A8 even when grey neighbours share the file. */
	memset(ix, 0, sizeof ix);
	memset(pal, 0, sizeof pal);
	pal[1] = 0xff999999;
	bad += TileTexels_hasLight(ix, W, H, pal, first, 0, 0, 32, 32, 0);
	ix[8] = 1;
	bad += !TileTexels_hasLight(ix, W, H, pal, first, 0, 0, 32, 32, 0);
	bad += TileTexels_hasLight(ix, W, H, pal, first, 32, 0, 32, 32, 0);
	pal[301] = 0xff995566u;
	bad += TileTexels_greyPalette(pal, N * 256, 0);
	/* No false positives on hidden colour, greys, unused entries or clipped pages. */
	memset(ix, 0, sizeof ix);
	pal[0] = 0x0000ff00u;
	pal[1] = 0xff123456u;
	pal[256] = 0xff999999u;
	bad += TileTexels_needsRGBA(ix, W, H, pal, first, -1, -1, 48, 32);
	ix[32] = 1;
	pal[257] = 0xff123456u;
	bad += !TileTexels_needsRGBA(ix, W, H, pal, first, -1, -1, 48, 32);
	bad += TileTexels_needsRGBA(ix, W, H, pal, first, -1, -1, 32, 32);
	bad += !TileTexels_needsRGBA(ix, W, H, pal, NULL, -1, -1, 48, 32);
	bad += TileTexels_needsRGBA(ix, W, H, pal, first, 32, 0, 16, 32);
	if (bad) {
		printf("%d wrong palette pixels\n", bad);
		return 1;
	}
	printf("ok\n");
	return 0;
}
