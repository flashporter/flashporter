/* A page can lie beyond the last image row in its padding. Only alpha
   determines whether a fresh plain RGBA texture is needed. */
static int check_page_ink(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 67, H = 37 };
	uint32_t rgba[W * H], pal[256] = {0};
	uint8_t ix[W * H];
	int bad = 0;
	for (int i = 0; i < W * H; i++) {
		rgba[i] = 0x00FFFFFF;
		ix[i] = 11;
	}
	pal[11] = 0xFFFFFF00u;
	pal[17] = 1;
	for (int i = -1; i < W * H; i++) {
		if (i >= 0) {
			rgba[i] |= 1u << 24;
			ix[i] = 17;
		}
		for (int y = -1; y < H; y += 16) {
			for (int x = -1; x < W; x += 32) {
				bool want = i >= 0 && i % W >= x && i % W < x + 40 && i / W >= y && i / W < y + 24;
				bad += TileTexels_ink(rgba, NULL, NULL, W, H, x, y, x + 40, y + 24) != want;
				bad += TileTexels_ink(NULL, ix, pal, W, H, x, y, x + 40, y + 24) != want;
			}
		}
		if (i >= 0) {
			rgba[i] = 0x00FFFFFF;
			ix[i] = 11;
		}
	}
	if (bad) {
		printf("%d wrong visible pages\n", bad);
		return 1;
	}
	printf("ok\n");
	return 0;
}
