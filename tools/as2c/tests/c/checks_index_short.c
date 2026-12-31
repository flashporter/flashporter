/* An indexed page sent again in RGBA4 must be identical to the two-step
   upload, including clamped edges, the dither pattern and row padding. */
#include "platform/common/tilejobs.h"
static int check_index_short(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { W = 49, H = 29, SIDE = 32 };
	static const uint8_t spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	static AS3_PLAIN uint8_t src[W * H];
	static AS3_PLAIN uint32_t rgba[SIDE * SIDE], palette[256];
	static AS3_PLAIN uint16_t lut[256][16], got[SIDE * SIDE], want[SIDE * SIDE];
	int bad = 0;
	for (uint32_t i = 0; i < 256; i++) {
		palette[i] = i * 0x01010101u;
	}
	static TileTexelsTable saved;
	bad += !TileTexels_useTable(&saved, palette, 255, TILETEXELS_GREY);
	bad += TileTexels_useTable(&saved, palette, 255, TILETEXELS_GREY);
	bad += !TileTexels_useTable(&saved, palette, 256, TILETEXELS_GREY);
	bad += !TileTexels_useTable(&saved, palette, 256, TILETEXELS_SHORT);
	palette[255] ^= 0xFFFFFF00u;
	bad += !TileTexels_useTable(&saved, palette, 256, TILETEXELS_SHORT);
	TileTexels_shortTable(lut, palette, 256, TILETEXELS_SHORT);
	bad += memcmp(saved.lut, lut, sizeof lut) != 0;
	palette[255] ^= 0xFFFFFF00u;
	for (int mode = 0; mode < 5; mode++) {
		for (int i = 0; i < W * H; i++) {
			src[i] = i % W < 16 ? 7 : (uint8_t)(i * 71);
		}
		if (mode == 1) {
			palette[7] = 0xABCDEFEEu;
		} else if (mode == 2) {
			for (int i = 0; i < 256; i++) {
				palette[i] |= 255;
			}
		} else if (mode == 3) {
			for (uint32_t i = 0; i < 256; i++) {
				palette[i] = i * 0xF31AD457u;
			}
		}
		if (mode == 4) {
			for (int i = 0; i < 256; i++) {
				palette[i] = (uint32_t)i;
			}
		}
		for (int y0 = -1; y0 <= 23; y0 += 8) {
			for (int x0 = -1; x0 <= 47; x0 += 3) {
				memset(rgba, 0, sizeof rgba);
				for (int y = 0; y < 24; y++) {
					int sy = y + y0 < 0 ? 0 : y + y0 < H ? y + y0 : H - 1;
					for (int x = 0; x < 24; x++) {
						int sx = x + x0 < 0 ? 0 : x + x0 < W ? x + x0 : W - 1;
						rgba[((y >> 3) * 4 + (x >> 3)) * 64 + spread[y & 7] * 2 + spread[x & 7]] = palette[src[sy * W + sx]];
					}
				}
				bad += TileTexels_indexKind(src, W, H, x0, y0, 24, 24, palette, 256) != TileTexels_kind(rgba, 4, 3, 3);
				static AS3_PLAIN uint8_t thin[SIDE * SIDE], thinWant[SIDE * SIDE];
				uint8_t alpha[256];
				for (int i = 0; i < 256; i++) {
					alpha[i] = (uint8_t)palette[i];
				}
				memset(thin, 0xEE, sizeof thin);
				TileTexels_pack(thinWant, rgba, SIDE * SIDE / 64, TILETEXELS_ALPHA);
				/* (in two parts, as the two cores do it) */
				TileJob job = {.dst = thin, .tw = SIDE, .th = SIDE, .ix = src, .w = W, .h = H, .x = x0, .y = y0, .wide = 24, .high = 24, .alpha = alpha};
				TileJob_rows(&job, 1, 3);
				TileJob_rows(&job, 0, 1);
				bad += memcmp(thin, thinWant, sizeof thin) != 0;
				for (int kind = TILETEXELS_GREY; kind <= TILETEXELS_SHORT; kind++) {
					memset(got, 0xEE, sizeof got);
					TileTexels_shortTable(lut, palette, 256, kind);
					TileTexels_pack(want, rgba, SIDE * SIDE / 64, kind);
					TileTexels_indexShort(got, SIDE, SIDE, src, W, H, x0, y0, 24, 24, lut);
					bad += memcmp(got, want, sizeof got) != 0;
				}
			}
		}
	}
	/* Direct ARGB conversion must match the expanded page, including
	   clipped borders, dithering phase and the otherwise unused padding. */
	static AS3_PLAIN uint32_t raw[W * H], direct[SIDE * SIDE], staged[SIDE * SIDE];
	for (unsigned mode = 0; mode < 6; mode++) {
		uint32_t force = mode == 5 ? 0xFF000000u : 0;
		for (unsigned i = 0; i < W * H; i++) {
			uint32_t p = (i + 1) * 0x931725afu;
			raw[i] = mode == 0 ? p & 0xff000000u : mode == 1 ? (p & 255) * 0x01010101u :
				mode == 2 ? p | 0xff000000u : mode == 3 ? p : mode == 4 ? 0x00887766u : p;
		}
		for (int y0 = -1; y0 < H; y0 += 5) {
			for (int x0 = -1; x0 < W; x0 += 7) {
				memset(rgba, 0, sizeof rgba);
				for (int y = 0; y < 24; y++) {
					int sy = y0 + y < 0 ? 0 : y0 + y < H ? y0 + y : H - 1;
					for (int x = 0; x < 24; x++) {
						int sx = x0 + x < 0 ? 0 : x0 + x < W ? x0 + x : W - 1;
						rgba[((y >> 3) * 4 + (x >> 3)) * 64 + spread[y & 7] * 2 + spread[x & 7]] =
							TileTexels_plain(raw[sy * W + sx] | force);
					}
				}
				int full = TileTexels_kind(rgba, 4, 3, 3);
				bad += TileTexels_rawKind(raw, W, H, x0, y0, 24, 24, force) != full;
				for (int pushed = 0; pushed < 2; pushed++) {
					int kind = pushed && full == TILETEXELS_FULL ? TILETEXELS_SHORT : full;
					memset(direct, 0xcd, sizeof direct);
					memset(staged, 0xcd, sizeof staged);
					TileTexels_pack(staged, rgba, SIDE * SIDE / 64, kind);
					TileTexels_rawPage(direct, SIDE, SIDE, raw, W, H, x0, y0, 24, 24, force, kind);
					bad += memcmp(direct, staged, sizeof direct) != 0;
				}
			}
		}
	}
	printf("wrong pages %d\n%s\n", bad, bad ? "wrong" : "ok");
	return bad != 0;
}
