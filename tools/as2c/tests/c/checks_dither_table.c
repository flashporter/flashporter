/* Dither 16-bit pages in the same Morton order and rounding as the GPU upload.
   Test every possible value, including the 255 boundary and nonuniform tiles. */
static int check_dither_table(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const uint8_t order[16] = {0, 8, 12, 4, 2, 10, 14, 6, 3, 11, 15, 7, 1, 9, 13, 5};
	uint32_t page[4 * 64];
	uint16_t out[4 * 64];
	int bad = 0;
	for (int mode = 0; mode < 2; mode++) {
		for (uint32_t shift = 0; shift < 256; shift++) {
			for (uint32_t j = 0; j < 256; j++) {
				uint32_t v = (shift + (j < 32 ? 0 : j * 13)) & 255;
				page[j] = v << 24 | ((v * 13) & 255) << 16 | ((v * 71) & 255) << 8 | (255 - v);
			}
			TileTexels_dither(out, page, 4, mode ? TILETEXELS_SHORT : TILETEXELS_COVERED);
			for (int i = 0; i < 256; i++) {
				uint32_t want = 0;
				for (int k = 0; k < (mode ? 4 : 3); k++) {
					unsigned bits = mode ? 4 : k == 1 ? 6 : 5, n = (1u << bits) - 1;
					uint32_t c = (page[i] >> (24 - 8 * k)) & 255;
					want = (want << bits) | ((c * n * 16 + order[i & 15] * 255 + 127) / 4080);
				}
				bad += out[i] != want;
			}
		}
	}
	if (bad) {
		printf("%d wrong dither values\n", bad);
		return 1;
	}
	printf("ok\n");
	return 0;
}
