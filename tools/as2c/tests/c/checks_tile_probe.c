/* The page layout must be identical to scanning every source pixel, including
   32x32 palette changes, partial right and bottom pages and hidden RGB. */
static int check_tile_probe(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 521, H = 273, N = ((W + 31) / 32) * ((H + 31) / 32) };
	static AS3_PLAIN uint32_t first[N], pal[4 * N], pixels[W * H];
	static AS3_PLAIN uint8_t ix[W * H];
	for (int z = 0; z < 3; z++) {
		for (int k = 0; k < N; k++) {
			first[k] = 4 * k;
			for (int j = 0; j < 4; j++) {
				pal[4 * k + j] = 0x00112233u | (j == (k % 3) + 1 ? 0x01000000u : 0);
			}
		}
		for (int f = 0; f < 14; f++) {
			const int w = W - f * 13, h = H - f;
			TileSide ref, got;
			TileSide_begin(&ref, w, h);
			TileSide_begin(&got, w, h);
			for (int y = 0; y < h; y++) {
				for (int x = 0; x < w; x++) {
					int i = y * w + x, k = z == 2 ? y / 32 * ((w + 31) / 32) + x / 32 : 0;
					int hit = f == 0 ? 0 : f == 1 ? 1 : f == 2 ? x == w - 1 && y == h - 1 :
						(x * 319 + y * 17 + f) % (1 << f) == 0;
					ix[i] = hit ? (uint8_t)(k % 3 + 1) : 0;
					pixels[i] = pal[first[k] + ix[i]];
				}
				TileSide_look(&ref, 0, y, pixels + y * w, w);
			}
			TileSide_probe(&got, z ? NULL : pixels, z ? ix : NULL, pal, z == 2 ? first : NULL);
			if (memcmp(ref.seen, got.seen, sizeof ref.seen) != 0 || TileSide_best(&ref) != TileSide_best(&got)) {
				printf("layout mismatch %d %d\n", z, f);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}
