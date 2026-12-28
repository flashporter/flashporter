/* A palette per 32x32 square can number a row's colour differently.
   A one-pixel antialiased border is not part of the repeated middle. */
static int check_row_strip(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 101, H = 35 };
	uint8_t ix[W * H];
	uint32_t first[8], pal[16];
	for (int q = 0; q < 8; q++) {
		first[q] = 2 * q;
		pal[2*q + (q & 1)] = q < 4 ? 0xFF234567u : 0xFF345678u;
		pal[2*q + !(q & 1)] = 0x80223344u;
	}
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			ix[y*W+x] = (x >> 5) & 1;
		}
	}
	if (TileTexels_rowStrip(ix, W, H, pal, first) != 1) {
		return 1;
	}
	ix[0] ^= 1;
	ix[W*H-1] ^= 1;
	if (TileTexels_rowStrip(ix, W, H, pal, first) != 2) {
		return 1;
	}
	for (int x = 1; x < W-1; x++) {
		ix[W*34+x] ^= 1;
		if (TileTexels_rowStrip(ix, W, H, pal, first)) {
			printf("lost detail at %d\n", x);
			return 1;
		}
		ix[W*34+x] ^= 1;
	}
	memset(ix, 0, sizeof ix);
	if (TileTexels_rowStrip(ix, W, H, pal, first)) {
		printf("same index but different palettes\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}
