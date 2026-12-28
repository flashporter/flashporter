/* Quarter and half textures must keep the two successive rounded means,
   clamped edges, per-square palettes and all 64 Morton positions. */
static int check_fold_index(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const unsigned at[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	enum { W = 107, H = 95, N = 19 };
	uint8_t ix[W * H];
	uint32_t pal[12 * N], first[12], got[32 * 24];
	int bad = 0;
	for (int i = 0; i < 12; i++) {
		first[i] = i * N;
		for (int j = 0; j < N; j++) {
			pal[i * N + j] = j == 0 ? 0x00123456u : (i * N + j) * 0x487AB273u;
		}
	}
	/* Identical colours with different indices on opposite sides of a palette
	   boundary. The final edge may be translucent. Neither may hide a change. */
	uint32_t rowPal[8] = {0, 0xFF111111u, 0xFF111111u, 0, 0, 0xFF111111u, 0xFF111111u, 0};
	uint32_t offsets[] = {0, 2, 4, 6};
	uint32_t colour = 0;
	for (int i = 0; i < W; i++) {
		ix[i] = 1 - (i / 32 % 2);
	}
	ix[W - 1] = 1;
	bad += !TileTexels_rowColour(ix, rowPal, offsets, 3, W - 1, &colour) || colour != 0xFF111111u;
	bad += TileTexels_rowColour(ix, rowPal, offsets, 3, W, &colour);
	for (int i = 3; i < W - 1; i++) {
		ix[i] ^= 1;
		bad += TileTexels_rowColour(ix, rowPal, offsets, 3, W - 1, &colour);
		ix[i] ^= 1;
	}
	for (int pattern = 0; pattern < 5; pattern++) {
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				ix[y * W + x] = pattern == 0 ? 0 : pattern == 1 ? 5 : pattern == 2 ? (x / 16 + y / 16) % N :
					pattern == 4 ? (x == W - 1 ? 0 : y % N) : (x * 13 + y * 7) % N;
			}
		}
		for (int mode = 0; mode < 16; mode++) {
			const int by = mode & 1 ? 4 : 2, x0 = mode & 2 ? (W - 1) / by - 18 : 0, y0 = mode & 2 ? (H - 1) / by - 21 : 0;
			const uint32_t force = mode & 4 ? 0xFF000000u : 0;
			const uint32_t *offset = mode & 8 ? first : NULL;
			memset(got, 0xCE, sizeof got);
			bool visible = TileTexels_foldIndex(NULL, 32, ix, W, H, pal, offset, x0, y0, 24, 24, by, force);
			TileTexels_foldIndex(got, 32, ix, W, H, pal, offset, x0, y0, 24, 24, by, force);
			int any = 0;
			for (int y = 0; y < 24; y++) {
				for (int x = 0; x < 24; x++) {
					uint32_t block[16], q[4];
					for (int j = 0; j < by; j++) {
						for (int k = 0; k < by; k++) {
							int u = ((x + x0) * by < W ? (x + x0) * by : (W - 1) / by * by) + k;
							int v = ((y + y0) * by < H ? (y + y0) * by : (H - 1) / by * by) + j;
							u = u < W ? u : W - 1;
							v = v < H ? v : H - 1;
							block[j * 4 + k] = pal[(offset ? offset[v / 32 * 4 + u / 32] : 0) + ix[v * W + u]] | force;
						}
					}
					for (int k = 0; k < (by == 2 ? 1 : 4); k++) {
						uint32_t *s = block + (k >> 1) * 8 + (k & 1) * 2;
						q[k] = TileTexels_mean(s[0], s[1], s[4], s[5]);
					}
					uint32_t p = by == 2 ? q[0] : TileTexels_mean(q[0], q[1], q[2], q[3]);
					unsigned a = p >> 24, want = a;
					for (int k = 0; k < 24; k += 8) {
						want |= ((((p >> k) & 255) * a + 127) / 255) << (k + 8);
					}
					any |= a;
					bad += got[(y / 8 * 4 + x / 8) * 64 + at[y & 7] * 2 + at[x & 7]] != want;
				}
			}
			bad += visible != (any != 0);
			for (int j = 0; j < 3; j++) {
				bad += got[(j * 4 + 3) * 64] != 0xCECECECEu;
			}
		}
	}
	if (bad) {
		printf("%d wrong texels or pages\n", bad);
		return 1;
	}
	printf("ok\n");
	return 0;
}
