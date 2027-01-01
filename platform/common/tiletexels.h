/* A picture of palette indices as a PICA200 texture: tiles of 8x8, their pixels in Morton order (platform/3ds/gpu.c; test
   @tile_texels).

   Tile by tile and not row by row: a tile is 256 bytes in one place, a row of the picture goes through all tiles of its row.
   Most tiles of vector art have one colour: seen in sixteen comparisons, then written in a row. Icarus Needs' change from the
   title to the game is a shape tween of 16 pictures of 800x480, each loaded once: 30 ms each, 100 ms cut into squares (Azahar,
   2026-12-22). */
#ifndef TILETEXELS_H
#define TILETEXELS_H
#include "../../as3/words.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* one whole tile; texel: the texture's value for each index */
static inline void TileTexels_tile(uint32_t *tile, const uint8_t *src, size_t stride, const uint32_t *texel)
{
	uint32_t all = 0;
	const uint32_t one = src[0] * 0x01010101u;
	const uint8_t *s = src;
	for (int y = 0; y < 8 && all == 0; y++, s += stride) {
		uint32_t w[2];
		memcpy(w, s, 8);
		all = (w[0] ^ one) | (w[1] ^ one);
	}
	if (all == 0) {
		const uint32_t v = texel[src[0]];
		for (int i = 0; i < 64; i += 8) {
			tile[i] = v, tile[i + 1] = v, tile[i + 2] = v, tile[i + 3] = v;
			tile[i + 4] = v, tile[i + 5] = v, tile[i + 6] = v, tile[i + 7] = v;
		}
		return;
	}
	for (uint32_t y = 0; y < 8; y++, src += stride) {
		uint32_t *row = tile + (((y & 1) << 1) | ((y & 2) << 2) | ((y & 4) << 3));
		row[0] = texel[src[0]], row[1] = texel[src[1]], row[4] = texel[src[2]], row[5] = texel[src[3]];
		row[16] = texel[src[4]], row[17] = texel[src[5]], row[20] = texel[src[6]], row[21] = texel[src[7]];
	}
}

/* w x h pixels from a tile's corner on; tilesWide: the tiles in a row of the texture. What is right of and below them in the last
   tiles stays as it was */
static inline void TileTexels_picture(uint32_t *dst, size_t tilesWide, const uint8_t *src, size_t stride, int w, int h, const uint32_t *texel)
{
	static const uint8_t spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	for (int y = 0; y < h; y += 8) {
		uint32_t *tile = dst + (size_t)(y >> 3) * tilesWide * 64;
		const uint8_t *s = src + (size_t)y * stride;
		for (int x = 0; x < w; x += 8, tile += 64, s += 8) {
			if (x + 8 <= w && y + 8 <= h) {
				TileTexels_tile(tile, s, stride, texel);
				continue;
			}
			for (int py = 0; py < 8 && y + py < h; py++)
				for (int px = 0; px < 8 && x + px < w; px++)
					tile[spread[py] * 2 + spread[px]] = texel[s[(size_t)py * stride + (size_t)px]];
		}
	}
}
/* the mean of four ARGB pixels (straight alpha): a pixel of the picture at half its size. A clear one adds no colour */
static inline uint32_t TileTexels_mean(uint32_t p0, uint32_t p1, uint32_t p2, uint32_t p3)
{
	if (p0 == p1 && p0 == p2 && p0 == p3) {
		return p0;
	}
	uint32_t a0 = p0 >> 24, a1 = p1 >> 24, a2 = p2 >> 24, a3 = p3 >> 24, a = a0 + a1 + a2 + a3;
	if (a == 4 * 255) { /* two colours at a time */
		uint32_t rb = (p0 & 0xFF00FFu) + (p1 & 0xFF00FFu) + (p2 & 0xFF00FFu) + (p3 & 0xFF00FFu) + 0x020002u;
		uint32_t g = (p0 & 0xFF00u) + (p1 & 0xFF00u) + (p2 & 0xFF00u) + (p3 & 0xFF00u) + 0x0200u;
		return 0xFF000000u | ((rb >> 2) & 0xFF00FFu) | ((g >> 2) & 0xFF00u);
	}
	if (a == 0) {
		return 0;
	}
	/* One colour that is more and less clear, as a soft light or a shadow: its mean is that colour, exactly. The console's processor has no
	   division: the three below were 12 to 15 ms for a glow of 510x367 at a quarter (littleFoot's night, Azahar, 2026-12-31) */
	if ((((p0 ^ p1) | (p0 ^ p2) | (p0 ^ p3)) & 0xFFFFFFu) == 0) {
		return ((a + 2) / 4) << 24 | (p0 & 0xFFFFFFu);
	}
	uint32_t r = ((p0 >> 16) & 255) * a0 + ((p1 >> 16) & 255) * a1 + ((p2 >> 16) & 255) * a2 + ((p3 >> 16) & 255) * a3;
	uint32_t g = ((p0 >> 8) & 255) * a0 + ((p1 >> 8) & 255) * a1 + ((p2 >> 8) & 255) * a2 + ((p3 >> 8) & 255) * a3;
	uint32_t b = (p0 & 255) * a0 + (p1 & 255) * a1 + (p2 & 255) * a2 + (p3 & 255) * a3;
	return ((a + 2) / 4) << 24 | ((r + a / 2) / a) << 16 | ((g + a / 2) / a) << 8 | (b + a / 2) / a;
}

/* how many of n bytes (one at least) are like the first. By whole words at their own addresses: the console's compiler makes no other
   access to a word (as3/words.h), a memcpy from anywhere was a call for every sixteen pixels */
static inline int TileTexels_run(const uint8_t *p, int n)
{
	const uint32_t one = *p * 0x01010101u;
	int i = 1;
	while (i < n && ((uintptr_t)(p + i) & 3)) {
		if (p[i] != *p) {
			return i;
		}
		i++;
	}
	while (i + 4 <= n) {
		uint32_t four;
#ifdef __GNUC__
		memcpy(&four, __builtin_assume_aligned(p + i, 4), 4);
#else
		memcpy(&four, p + i, 4);
#endif
		if (four != one) {
			break;
		}
		i += 4;
	}
	while (i < n && p[i] == *p) {
		i++;
	}
	return i;
}

/* A fresh plain texture needs no page for transparent pixels. Check in
   memory order before converting to Morton order. Ignore RGB under zero alpha.
   Repeating the edge for padding cannot introduce another alpha value. */
static inline bool TileTexels_ink(const uint32_t *argb, const uint8_t *ix, const uint32_t *texel, int w, int h,
	int x0, int y0, int x1, int y1)
{
	const int left = x0 < 0 ? 0 : x0, right = x1 < w ? x1 : w, end = y1 < h ? y1 : h;
	if (left >= right) {
		return false;
	}
	for (int y = y0 < 0 ? 0 : y0; y < end; y++) {
		const size_t offset = (size_t)y * w + left;
		int n = right - left;
		if (argb != NULL) {
			const uint32_t *p = argb + offset;
			for (; n >= 16; n -= 16, p += 16) {
				uint32_t a = p[0] | p[1] | p[2] | p[3] | p[4] | p[5] | p[6] | p[7];
				uint32_t b = p[8] | p[9] | p[10] | p[11] | p[12] | p[13] | p[14] | p[15];
				if ((a | b) >> 24) {
					return true;
				}
			}
			for (; n > 0; n--, p++) {
				if (*p >> 24) {
					return true;
				}
			}
		} else {
			const uint8_t *p = ix + offset;
			if (texel[*p] & 255) {
				return true;
			}
			const int same = TileTexels_run(p, n);
			for (n -= same, p += same; n > 0; n--, p++) {
				if (texel[*p] & 255) {
					return true;
				}
			}
		}
	}
	return false;
}

/* The plain premultiplied RGBA texel used by the handheld. */
static inline uint32_t TileTexels_plain(uint32_t p)
{
	const unsigned a = p >> 24;
	if (a == 0 || a == 255) {
		return a ? (p << 8) | a : 0;
	}
	unsigned r = ((p >> 16) & 255) * a + 127, g = ((p >> 8) & 255) * a + 127, b = (p & 255) * a + 127;
	return ((r + (r >> 8) + 1) >> 8) << 24 | ((g + (g >> 8) + 1) >> 8) << 16 | ((b + (b >> 8) + 1) >> 8) << 8 | a;
}

/* Convert each local palette once per 32x32 square instead of unpacking
   eight rows and converting their colours again for each tile. An 8x8
   hardware tile can straddle four source squares because of the border. */
static inline void TileTexels_writePage(uint32_t *dst, uint16_t *grey, int tw, const uint8_t *ix, int w, int h,
	const uint32_t *pal, const uint32_t *first, uint32_t count, int x0, int y0, int wide, int high, uint32_t force)
{
	static const int spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	const int across = (w + 31) >> 5, squares = across * ((h + 31) >> 5);
	uint32_t table[256];
	for (int y = 0; y < high;) {
		int sy = y + y0 < 0 ? 0 : y + y0;
		int bottom = (sy | 31) + 1;
		bottom = first && bottom < h && bottom - y0 < high ? bottom - y0 : high;
		for (int x = 0; x < wide;) {
			int sx = x + x0 < 0 ? 0 : x + x0;
			int right = (sx | 31) + 1;
			right = first && right < w && right - x0 < wide ? right - x0 : wide;
			const int k = (sy >> 5) * across + (sx >> 5);
			const uint32_t base = first ? first[k] : 0;
			const uint32_t end = first && k + 1 < squares ? first[k + 1] : count;
			for (uint32_t i = 0; i < 256 && base + i < end; i++) {
				uint32_t p = TileTexels_plain(pal[base + i] | force);
				table[i] = grey ? (p >> 24) << 8 | (p & 255) : p;
			}
			const int stop = (right < w - x0 ? right : w - x0) & ~7;
			for (int j = y; j < bottom; j++) {
				int v = j + y0;
				const uint8_t *row = ix + (size_t)(v < 0 ? 0 : v < h ? v : h - 1) * w;
				size_t offset = (size_t)(j >> 3) * tw * 8 + spread[j & 7] * 2;
				uint32_t *out = dst ? dst + offset : NULL;
				uint16_t *la = grey ? grey + offset : NULL;
				int i = x;
				for (; i < right && ((i & 7) || i + x0 < 0); i++) {
					int u = i + x0;
					int at = (i >> 3) * 64 + spread[i & 7];
					uint32_t v = table[row[u < 0 ? 0 : u < w ? u : w - 1]];
					if (la) {
						la[at] = (uint16_t)v;
					} else {
						out[at] = v;
					}
				}
				for (; i < stop; i += 8) {
					const uint8_t *s = row + (i + x0);
					if (la) {
						uint16_t *d = la + i * 8;
						d[0] = table[s[0]], d[1] = table[s[1]], d[4] = table[s[2]], d[5] = table[s[3]];
						d[16] = table[s[4]], d[17] = table[s[5]], d[20] = table[s[6]], d[21] = table[s[7]];
					} else {
						uint32_t *d = out + i * 8;
						d[0] = table[s[0]], d[1] = table[s[1]], d[4] = table[s[2]], d[5] = table[s[3]];
						d[16] = table[s[4]], d[17] = table[s[5]], d[20] = table[s[6]], d[21] = table[s[7]];
					}
				}
				for (; i < right; i++) {
					int u = i + x0;
					int at = (i >> 3) * 64 + spread[i & 7];
					uint32_t v = table[row[u < w ? u : w - 1]];
					if (la) {
						la[at] = (uint16_t)v;
					} else {
						out[at] = v;
					}
				}
			}
			x = right;
		}
		y = bottom;
	}
}

/* A lit sample within the page rules out alpha-only storage. On a miss
   leave exact classification to the normal path, even for very thin lines. */
static inline bool TileTexels_hasLight(const uint8_t *ix, int w, int h, const uint32_t *pal, const uint32_t *first,
	int x0, int y0, int wide, int high, uint32_t force)
{
	const int endX = x0 + wide < w ? x0 + wide : w, endY = y0 + high < h ? y0 + high : h;
	for (int y = y0 < 0 ? 0 : y0; y < endY; y += 8) {
		const uint8_t *row = ix + (size_t)y * w;
		const uint32_t *bases = first + (y >> 5) * ((w + 31) >> 5);
		for (int x = x0 < 0 ? 0 : x0; x < endX; x += 8) {
			if (TileTexels_plain(pal[bases[x >> 5] + row[x]] | force) >> 8) {
				return true;
			}
		}
	}
	return false;
}

static inline bool TileTexels_greyPalette(const uint32_t *pal, uint32_t count, uint32_t force)
{
	for (uint32_t i = 0; i < count; i++) {
		uint32_t p = pal[i] | force;
		if ((p >> 24) && ((p ^ (p >> 8)) & 0xffffu)) {
			return false;
		}
	}
	return true;
}

static inline void TileTexels_palettePage(uint32_t *dst, int tw, const uint8_t *ix, int w, int h,
	const uint32_t *pal, const uint32_t *first, uint32_t count, int x0, int y0, int wide, int high, uint32_t force)
{
	TileTexels_writePage(dst, NULL, tw, ix, w, h, pal, first, count, x0, y0, wide, high, force);
}

static inline void TileTexels_greyPage(uint16_t *dst, int tw, const uint8_t *ix, int w, int h,
	const uint32_t *pal, const uint32_t *first, uint32_t count, int x0, int y0, int wide, int high, uint32_t force)
{
	TileTexels_writePage(NULL, dst, tw, ix, w, h, pal, first, count, x0, y0, wide, high, force);
}

/* A 4x4 group of reduced texels is contiguous in Morton order.
   One comparison per four source indices (as3_load4: a memcpy from any address is a call on the console). */
static inline bool TileTexels_sameIndex(const uint8_t *src, int stride, int side)
{
	const uint32_t one = *src * 0x01010101u;
	for (int y = 0; y < side; y++) {
		const uint8_t *s = src + (size_t)y * stride;
		if (as3_load4(s) != one || as3_load4(s + 4) != one || (side == 16 && (as3_load4(s + 8) != one || as3_load4(s + 12) != one))) {
			return false;
		}
	}
	return true;
}

static inline uint32_t TileTexels_pairMean(const uint8_t *u, const uint8_t *v, const uint32_t *pal, uint32_t force)
{
	if (u[0] == u[1] && v[0] == u[0] && v[1] == u[0]) {
		return pal[u[0]] | force;
	}
	return TileTexels_mean(pal[u[0]] | force, pal[u[1]] | force, pal[v[0]] | force, pal[v[1]] | force);
}

/* A vertical gradient can have a translucent right edge, and the same colour
   can have different indices in successive 32-pixel palettes. */
static inline bool TileTexels_rowColour(const uint8_t *row, const uint32_t *palette, const uint32_t *first,
	int x, int end, uint32_t *colour)
{
	*colour = palette[(first ? first[x / 32] : 0) + row[x]];
	while (x < end) {
		int to = (x | 31) + 1;
		to = to < end ? to : end;
		const uint32_t index = row[x];
		if (palette[(first ? first[x / 32] : 0) + index] != *colour) {
			return false;
		}
		if (to - x == 32) {
			uint32_t run[8];
			memcpy(run, row + x, sizeof run);
			const uint32_t same = index * 0x01010101u;
			if (run[0] != same || run[1] != same || run[2] != same || run[3] != same ||
				run[4] != same || run[5] != same || run[6] != same || run[7] != same) {
				return false;
			}
			x = to;
		} else {
			while (x < to) {
				if (row[x++] != index) {
					return false;
				}
			}
		}
	}
	return true;
}

/* Fill the complete tiles of four rows when each source row has one colour.
   The final partial tile and its clamped edge still use the general path. */
static inline bool TileTexels_gradient(uint32_t *out, const uint8_t *ix, int w, const uint32_t *palette,
	const uint32_t *first, int x0, int y0, int wide, int by, uint32_t force)
{
	uint32_t colours[16];
	for (int i = 0; i < by * 4; i++) {
		const int y = y0 * by + i;
		const uint32_t *offset = first ? first + (y / 32) * ((w + 31) / 32) : NULL;
		if (!TileTexels_rowColour(ix + (size_t)y * w, palette, offset, x0 * by, (x0 + wide) * by, &colours[i])) {
			return false;
		}
		colours[i] |= force;
	}
	for (int i = 0; i < 4; i++) {
		const uint32_t *src = colours + by * i;
		uint32_t p = TileTexels_mean(src[0], src[0], src[1], src[1]);
		if (by == 4) {
			uint32_t b = TileTexels_mean(src[2], src[2], src[3], src[3]);
			p = TileTexels_mean(p, p, b, b);
		}
		colours[i] = TileTexels_plain(p);
	}
	for (int x = 0; x < wide; x += 8) {
		for (int k = 0; k <= 16; k += 16) {
			uint32_t *v = out + (size_t)x * 8 + k;
			v[0] = v[1] = v[4] = v[5] = colours[0];
			v[2] = v[3] = v[6] = v[7] = colours[1];
			v[8] = v[9] = v[12] = v[13] = colours[2];
			v[10] = v[11] = v[14] = v[15] = colours[3];
		}
	}
	return true;
}

/* An indexed picture reduced by two or four. The 32-pixel palette boundaries
   never split a sample. Copy the last reduced texel into the page padding,
   just as half_fill does. A null output tests visibility before allocation. */
static inline bool TileTexels_foldIndex(uint32_t *out, int tw, const uint8_t *ix, int w, int h, const uint32_t *palette,
	const uint32_t *first, int x0, int y0, int wide, int high, int by, uint32_t force)
{
	static const int spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	const int across = (w + 31) / 32, side = 4 * by;
	const int lastX = (w - 1) & -by, lastY = (h - 1) & -by;
	const int body = ((w - 1) / by - x0) & ~7;
	const int stripe = body < wide ? body : wide;
	for (int y = 0; y < high; y += 4) {
		int start = 0;
		if (out != NULL && stripe >= 16 && (y0 + y + 4) * by <= h &&
				TileTexels_gradient(out + (size_t)(y >> 3) * tw * 8 + spread[y & 7] * 2,
					ix, w, palette, first, x0, y0 + y, stripe, by, force)) {
			start = stripe;
		}
		for (int x = start; x < wide; x += 4) {
			const int sx = (x0 + x) * by, sy = (y0 + y) * by;
			uint32_t *tile = out == NULL ? NULL : out + (size_t)(y >> 3) * tw * 8 + (x >> 3) * 64 + spread[y & 7] * 2 + spread[x & 7];
			const bool inside = sx + side <= w && sy + side <= h;
			const bool single = !first || ((sx & 31) + side <= 32 && (sy & 31) + side <= 32);
			if (inside && single && TileTexels_sameIndex(ix + (size_t)sy * w + sx, w, side)) {
				const uint32_t base = first ? first[sy / 32 * across + sx / 32] : 0;
				uint32_t p = palette[base + ix[(size_t)sy * w + sx]] | force;
				if (tile == NULL) {
					if (p >> 24) {
						return true;
					}
				} else {
					uint32_t v = TileTexels_plain(p);
					for (int i = 0; i < 16; i++) {
						tile[i] = v;
					}
				}
				continue;
			}
			for (int j = 0; j < 4; j++) {
				int v = sy + j * by;
				v = v <= lastY ? v : lastY;
				for (int i = 0; i < 4; i++) {
					int u = sx + i * by;
					u = u <= lastX ? u : lastX;
					const uint32_t *pal = palette + (first ? first[v / 32 * across + u / 32] : 0);
					const uint8_t *src = ix + (size_t)v * w + u;
					int stride = w;
					uint8_t edge[16];
					if (!inside && (u + by > w || v + by > h)) {
						for (int r = 0; r < by; r++) {
							int row = v + r < h ? v + r : h - 1;
							for (int k = 0; k < by; k++) {
								edge[r * 4 + k] = ix[(size_t)row * w + (u + k < w ? u + k : w - 1)];
							}
						}
						src = edge;
						stride = 4;
					}
					uint32_t p = TileTexels_pairMean(src, src + stride, pal, force);
					if (by == 4) {
						const uint8_t *low = src + 2 * stride;
						p = TileTexels_mean(p, TileTexels_pairMean(src + 2, src + stride + 2, pal, force),
							TileTexels_pairMean(low, low + stride, pal, force), TileTexels_pairMean(low + 2, low + stride + 2, pal, force));
					}
					if (tile != NULL) {
						tile[spread[j] * 2 + spread[i]] = TileTexels_plain(p);
					} else if (p >> 24) {
						return true;
					}
				}
			}
		}
	}
	return out != NULL;
}

/* HOW OFTEN A PICTURE CAN BE HALVED and still have a texel for each pixel of the screen it is shown on: 0, 1 or 2 times. a..d: its matrix,
   scale: the screen's. The camera of Prowlies makes pictures 2.3 times as large as the stage, on a screen half the stage: 98 tiles of
   256 x 256 at a fifth of their size. At half their size they were 6.3 MB, had no room together and were made again in every frame,
   400 ms (Azahar, 64 MB, 2026-12-25) */
static inline int TileTexels_folds(float a, float b, float c, float d, float scale)
{
	/* For a skew the most stretched direction can lie between the two axes.
	   M^T M must fit below the squared limit in every direction. Check both
	   diagonals and the determinant of limit * I - M^T M, without a square root. */
	const float s = scale * scale;
	const float across = (a * a + b * b) * s, down = (c * c + d * d) * s;
	const float dot = (a * c + b * d) * s;
	if (across <= 0.0625f && down <= 0.0625f && dot * dot <= (0.0625f - across) * (0.0625f - down)) {
		return 2;
	}
	return across <= 0.25f && down <= 0.25f && dot * dot <= (0.25f - across) * (0.25f - down) ? 1 : 0;
}

/* WHICH TEXTURE GOES WHEN THERE IS NO ROOM: the one not used for the longest time. Of those the last frame drew, all wanted again in this
   one, the one it drew last: that is needed latest. The first in turn went before, then the next was missing, and so on: all of them
   were made again in every frame for want of room for one. ages in frames, turns: the order of the drawing */
static inline bool TileTexels_goesFirst(uint32_t age, uint32_t turn, uint32_t otherAge, uint32_t otherTurn)
{
	/* A short loop larger than memory asks for the oldest picture next.
	   Among the last dozen frames give up the most recent eligible one
	   instead. Keep the previous frame until last, and idle pictures first. */
	if (age >= 2 && age <= 12 && otherAge >= 2 && otherAge <= 12) {
		return age < otherAge;
	}
	return age != otherAge ? age > otherAge : age < 2 && turn > otherTurn;
}

/* One contiguous block can satisfy the request. Leave larger blocks
   available for later allocations, and break equal-size ties by age. */
static inline bool TileTexels_betterFit(size_t need, uint32_t idle, size_t bytes, uint32_t age, size_t best, uint32_t bestAge)
{
	return bytes >= need && age >= idle && (!best || bytes < best || (bytes == best && age > bestAge));
}

/* THE SAME TEXTURE AT HALF ITS WIDTH AND HEIGHT, in place: w x h of its tiles are filled, tilesWide lie in a row (more than one).
   Four texels that follow each other in a tile are a square of 2 x 2 (Morton order), so a tile becomes sixteen texels in a row, and
   four tiles one. The colours are multiplied by the alpha already: the plain mean. What lies beside the filled ones
   in the last tiles is clear */
static inline void TileTexels_halve(uint32_t *texels, size_t tilesWide, int w, int h)
{
	for (int y = 0; y < h + (h & 1); y++) {
		for (int x = 0; x < w + (w & 1); x++) {
			const uint32_t *from = texels + ((size_t)y * tilesWide + (size_t)x) * 64;
			uint32_t *to = texels + ((size_t)(y >> 1) * (tilesWide >> 1) + (size_t)(x >> 1)) * 64 + ((y & 1) * 2 + (x & 1)) * 16;
			for (int i = 0; i < 16; i++, from += 4) {
				if (x >= w || y >= h) {
					to[i] = 0;
					continue;
				}
				const uint32_t low = (from[0] & 0xFF00FFu) + (from[1] & 0xFF00FFu) + (from[2] & 0xFF00FFu) + (from[3] & 0xFF00FFu) + 0x020002u;
				const uint32_t high = (from[0] >> 8 & 0xFF00FFu) + (from[1] >> 8 & 0xFF00FFu) + (from[2] >> 8 & 0xFF00FFu) + (from[3] >> 8 & 0xFF00FFu) + 0x020002u;
				to[i] = (low >> 2 & 0xFF00FFu) | (high >> 2 & 0xFF00FFu) << 8;
			}
		}
	}
}

/* SMALLER TEXELS. A texel has four bytes, red << 24 | green << 16 | blue << 8 | alpha, the colour multiplied by the alpha. The shadow
   round a room (black that is more or less clear) needs only its alpha, a grey picture two bytes; the GPU gives the same colours for
   them, no draw is told. A covered picture in 5, 6 and 5 bits and any other in 4 bits each are not the same: the rest is spread
   over the neighbours (ordered dithering, a Bayer pattern of 4 x 4), for a console whose memory is full */
enum { TILETEXELS_FULL, TILETEXELS_ALPHA, TILETEXELS_GREY, TILETEXELS_COVERED, TILETEXELS_SHORT };

/* A single coloured sample and a single non-opaque sample prove that
   kind() must choose RGBA8. A miss only means we must use the normal path.
   Sample actual indices within the requested page, never unused colours. */
static inline bool TileTexels_needsRGBA(const uint8_t *ix, int w, int h, const uint32_t *pal,
	const uint32_t *first, int x0, int y0, int wide, int high)
{
	int x1 = x0 + wide < w ? x0 + wide : w, y1 = y0 + high < h ? y0 + high : h;
	bool colour = false, alpha = false;
	for (int y = y0 < 0 ? 0 : y0; y < y1; y += 8) {
		const uint8_t *row = ix + (size_t)y * w;
		for (int x = x0 < 0 ? 0 : x0; x < x1; x += 8) {
			uint32_t base = first ? first[(y >> 5) * ((w + 31) >> 5) + (x >> 5)] : 0;
			uint32_t v = TileTexels_plain(pal[base + row[x]]);
			alpha |= (v & 255) != 255;
			colour |= ((v ^ (v << 8)) & 0xFFFF0000u) != 0;
			if (alpha && colour) {
				return true;
			}
		}
	}
	return false;
}

/* the smallest kind that can hold these tiles (w x h of them in a texture tilesWide wide) */
static inline int TileTexels_kind(const uint32_t *texels, size_t tilesWide, int w, int h)
{
	uint32_t any = 0, all = 0xFFFFFFFFu, colours = 0, last = texels[0] + 1; /* (a texel like the one before says nothing new) */
	for (int y = 0; y < h; y++) {
		const uint32_t *t = texels + (size_t)y * tilesWide * 64;
		for (int i = 0; i < w * 64; i++) {
			uint32_t v = t[i];
			if (v == last) {
				continue;
			}
			last = v;
			any |= v, all &= v;
			colours |= (v ^ v << 8) & 0xFFFF0000u; /* red and green, green and blue */
			if (colours != 0 && (all & 255) != 255) {
				return TILETEXELS_FULL; /* no later texel can change either fact */
			}
		}
	}
	return (any & 0xFFFFFF00u) == 0 ? TILETEXELS_ALPHA : colours == 0 ? TILETEXELS_GREY : (all & 255) == 255 ? TILETEXELS_COVERED : TILETEXELS_FULL;
}

static inline int TileTexels_bytes(int kind)
{
	return kind == TILETEXELS_FULL ? 4 : kind == TILETEXELS_ALPHA ? 1 : 2;
}

/* A PICTURE THAT GAVE ITS TEXTURE UP WHILE IT WAS IN USE and is wanted again soon: two bytes a texel instead of four from now on. given:
   the frame it gave it up (0: never), now: this one. The seven pictures of Alter's turning cloud and what stood round them had no
   room together: each took the place of the one that came next, and one was made anew in every frame, 46 ms (Azahar, 64 MB, 2026-12-24) */
#define TILETEXELS_SOON 300 /* frames */
static inline int TileTexels_pushed(uint32_t given, uint32_t now)
{
	return given != 0 && now - given < TILETEXELS_SOON;
}
static inline int TileTexels_thrifty(int kind, uint32_t given, uint32_t now)
{
	return kind == TILETEXELS_FULL && TileTexels_pushed(given, now) ? TILETEXELS_SHORT : kind;
}

/* Round each channel to sixteenths once. Adding the phase before dropping
   four bits is exactly (value * max * 16 + phase * 255 + 127) / 4080.
   A page may be converted every frame when linear memory is full. */
#define TILE_LEVEL(m, i) (((i) * (m) * 16 + 127) / 255)
#define TILE_FOUR(m, i) TILE_LEVEL(m, i), TILE_LEVEL(m, (i)+1), TILE_LEVEL(m, (i)+2), TILE_LEVEL(m, (i)+3)
#define TILE_16(m, i) TILE_FOUR(m, i), TILE_FOUR(m, (i)+4), TILE_FOUR(m, (i)+8), TILE_FOUR(m, (i)+12)
#define TILE_64(m, i) TILE_16(m, i), TILE_16(m, (i)+16), TILE_16(m, (i)+32), TILE_16(m, (i)+48)
#define TILE_LEVELS(m) {TILE_64(m, 0), TILE_64(m, 64), TILE_64(m, 128), TILE_64(m, 192)}
static inline void TileTexels_dither(uint16_t *out, const uint32_t *from, size_t tiles, int kind)
{
	static const uint8_t four[256] = TILE_LEVELS(15);
	static const uint16_t five[256] = TILE_LEVELS(31), six[256] = TILE_LEVELS(63);
	static const uint8_t spread[16] = {0, 8, 12, 4, 2, 10, 14, 6, 3, 11, 15, 7, 1, 9, 13, 5};
	bool flat = false;
	for (size_t i = 0; i < tiles * 64; i += 16) {
		const uint32_t v = from[i];
		uint32_t other = 0;
		for (int j = 1; j < 16; j++) {
			other |= from[i + j] ^ v;
		}
		if (!other && flat && from[i - 1] == v) {
			memcpy(out + i, out + i - 16, 32);
			continue;
		}
		flat = !other;
		if (kind == TILETEXELS_SHORT) {
			for (int j = 0; j < 16; j++) {
				const uint32_t p = from[i + j], s = spread[j];
				out[i + j] = (uint16_t)(((four[p >> 24] + s) >> 4) << 12 | ((four[(p >> 16) & 255] + s) >> 4) << 8 |
					((four[(p >> 8) & 255] + s) & 240) | ((four[p & 255] + s) >> 4));
			}
		} else {
			for (int j = 0; j < 16; j++) {
				const uint32_t p = from[i + j], s = spread[j];
				out[i + j] = (uint16_t)(((five[p >> 24] + s) >> 4) << 11 | ((six[(p >> 16) & 255] + s) >> 4) << 5 |
					((five[(p >> 8) & 255] + s) >> 4));
			}
		}
	}
}
#undef TILE_LEVELS
#undef TILE_64
#undef TILE_16
#undef TILE_FOUR
#undef TILE_LEVEL

/* n whole tiles as that kind */
static inline void TileTexels_pack(void *to, const uint32_t *from, size_t tiles, int kind)
{
	if (kind == TILETEXELS_COVERED || kind == TILETEXELS_SHORT) {
		TileTexels_dither(to, from, tiles, kind);
	} else if (kind == TILETEXELS_ALPHA) {
		for (size_t i = 0; i < tiles * 64; i++) {
			((uint8_t *)to)[i] = (uint8_t)from[i];
		}
	} else if (kind == TILETEXELS_GREY) {
		for (size_t i = 0; i < tiles * 64; i++) {
			((uint16_t *)to)[i] = (uint16_t)((from[i] >> 24) << 8 | (from[i] & 255));
		}
	} else {
		memcpy(to, from, tiles * 64 * sizeof *from);
	}
}

/* Clamping repeats pixels already present in this rectangle. Stop as soon
   as a coloured pixel and non-opaque alpha prove we need all four channels. */
static inline int TileTexels_rawKind(const uint32_t *src, int w, int h, int x0, int y0, int wide, int high, uint32_t force)
{
	int x1 = x0 + wide < w ? x0 + wide : w, y1 = y0 + high < h ? y0 + high : h;
	uint32_t colour = 0, lit = 0, all = 0xffffffffu;
	for (int y = y0 < 0 ? 0 : y0; y < y1; y++) {
		const uint32_t *row = src + (size_t)y * w;
		int x = x0 < 0 ? 0 : x0;
		if (colour) {
			if (force) {
				return TILETEXELS_COVERED;
			}
			for (; x + 8 <= x1; x += 8) {
				const uint32_t *p = row + x;
				all &= p[0] & p[1] & p[2] & p[3] & p[4] & p[5] & p[6] & p[7];
			}
		}
		for (; x < x1; x++) {
			uint32_t v = row[x] | force;
			all &= v;
			if (!colour) {
				uint32_t pixel = TileTexels_plain(v);
				lit |= pixel >> 8;
				colour |= (pixel ^ (pixel << 8)) & 0xffff0000u;
			}
		}
		if (colour && (all >> 24) != 255) {
			return TILETEXELS_FULL;
		}
	}
	return colour ? TILETEXELS_COVERED : lit ? TILETEXELS_GREY : TILETEXELS_ALPHA;
}

/* Stream one 8x8 hardware tile at a time. Its 64 pixels start at phase
   zero of the 16-pixel dither pattern, just like the whole-page packer. */
static inline void TileTexels_rawPage(void *dst, int tw, int th, const uint32_t *src, int w, int h,
	int x0, int y0, int wide, int high, uint32_t force, int kind)
{
	static const int spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	uint32_t tile[64];
	const int bytes = TileTexels_bytes(kind);
	uint8_t *out = dst;
	for (int y = 0; y < high; y += 8) {
		for (int x = 0; x < wide; x += 8) {
			uint32_t *block = kind == TILETEXELS_FULL ? (uint32_t *)out : tile;
			int left = x0 + x;
			for (int j = 0; j < 8; j++) {
				int sy = y0 + y + j;
				const uint32_t *row = src + (size_t)(sy < 0 ? 0 : sy < h ? sy : h - 1) * w;
				uint32_t *d = block + spread[j] * 2;
				if (left >= 0 && left + 8 <= w) {
					const uint32_t *p = row + left;
					if (kind == TILETEXELS_COVERED || force ||
						((p[0] & p[1] & p[2] & p[3] & p[4] & p[5] & p[6] & p[7]) >> 24) == 255) {
						for (int i = 0; i < 8; i++) {
							d[spread[i]] = (p[i] << 8) | 255;
						}
						continue;
					}
				}
				for (int i = 0; i < 8; i++) {
					int sx = left + i;
					d[spread[i]] = TileTexels_plain(row[sx < 0 ? 0 : sx < w ? sx : w - 1] | force);
				}
			}
			if (block == tile) {
				TileTexels_pack(out, tile, 1, kind);
			}
			out += 64 * bytes;
		}
		memset(out, 0, (size_t)(tw - wide) * 8 * bytes);
		out += (tw - wide) * 8 * bytes;
	}
	memset(out, 0, (size_t)(th - high) * tw * bytes);
}

/* Write at most 32 scanlines into an unpublished texture. The next
   strip starts on a Morton tile boundary. Palette borders are clamped
   in image coordinates, exactly as in the synchronous page writer. */
static inline int TileTexels_stage(uint32_t *dst, int tw, const uint32_t *pixels, const uint8_t *ix, int w, int h,
	const uint32_t *pal, const uint32_t *first, uint32_t count, int x0, int y0, int wide, int high, int row, uint32_t force)
{
	int lines = high - row < 32 ? high - row : 32;
	dst += (size_t)row * tw;
	if (pixels) {
		TileTexels_rawPage(dst, tw, lines, pixels, w, h, x0, y0 + row, wide, lines, force, TILETEXELS_FULL);
	} else {
		/* The last strip can be pure padding. Clamp before selecting
		   its first local palette, just as the row reader clamps pixels. */
		int top = y0 + row < h ? y0 + row : h - 1;
		TileTexels_palettePage(dst, tw, ix, w, h, pal, first, count, x0, top, wide, lines, force);
	}
	return row + lines;
}

/* Pick the same format as TileTexels_kind before expanding a page.
   Only used indices count. Repeating the edge does not affect the result. */
static inline int TileTexels_indexKind(const uint8_t *src, int w, int h, int x0, int y0, int wide, int high, const uint32_t *palette, int n)
{
	const int x1 = x0 + wide < w ? x0 + wide : w, y1 = y0 + high < h ? y0 + high : h;
	enum { LIT = 1, COLOUR = 2, CLEAR = 4 };
	uint8_t flags[256];
	int possible = 0;
	for (int i = 0; i < n; i++) {
		const uint32_t v = palette[i];
		flags[i] = (v >> 8 ? LIT : 0) | (((v ^ (v << 8)) & 0xFFFF0000u) ? COLOUR : 0) | ((v & 255) != 255 ? CLEAR : 0);
		possible |= flags[i];
	}
	if (!(possible & LIT)) {
		return TILETEXELS_ALPHA;
	}
	/* An unused palette entry can rule out a shortcut, never select a format. */
	int seen = 0;
	for (int y = y0 < 0 ? 0 : y0; y < y1; y++) {
		const uint8_t *row = src + (size_t)y * w;
		int x = x0 < 0 ? 0 : x0;
		for (; x + 8 <= x1; x += 8) {
			seen |= flags[row[x]] | flags[row[x + 1]] | flags[row[x + 2]] | flags[row[x + 3]] |
				flags[row[x + 4]] | flags[row[x + 5]] | flags[row[x + 6]] | flags[row[x + 7]];
			if ((seen & (COLOUR | CLEAR)) == (COLOUR | CLEAR)) {
				return TILETEXELS_FULL;
			}
		}
		for (; x < x1; x++) {
			seen |= flags[row[x]];
		}
		if ((seen & LIT) && !(possible & COLOUR)) {
			return TILETEXELS_GREY;
		}
		if ((seen & COLOUR) && !(possible & CLEAR)) {
			return TILETEXELS_COVERED;
		}
	}
	return !(seen & LIT) ? TILETEXELS_ALPHA : !(seen & COLOUR) ? TILETEXELS_GREY :
		(seen & CLEAR) ? TILETEXELS_FULL : TILETEXELS_COVERED;
}

/* The same sixteen dither positions repeat in each quarter of an 8x8 tile.
   Convert a palette once, with exactly the same rounding as the full path. */
static inline void TileTexels_shortTable(uint16_t lut[256][16], const uint32_t *palette, int n, int kind)
{
	uint32_t block[64];
	for (int i = 0; i < n; i += 4) {
		for (int k = 0; k < 64; k++) {
			block[k] = i + k / 16 < n ? palette[i + k / 16] : 0;
		}
		TileTexels_pack(lut[i], block, 1, kind);
	}
}

/* A picture may span several pages. Compare converted values, not the
   bitmap address: a caller can change its pixels or texel form in place. */
typedef struct {
	uint32_t palette[256];
	uint16_t lut[256][16];
	int count, kind;
} TileTexelsTable;

static inline bool TileTexels_useTable(TileTexelsTable *table, const uint32_t *palette, int n, int kind)
{
	size_t bytes = (size_t)n * sizeof *palette;
	if (table->count == n && table->kind == kind && !memcmp(table->palette, palette, bytes)) {
		return false;
	}
	memcpy(table->palette, palette, bytes);
	table->count = n;
	table->kind = kind;
	TileTexels_shortTable(table->lut, palette, n, kind);
	return true;
}

/* wide and high include the neighbours and are rounded up to whole tiles. */
static inline void TileTexels_indexShort(uint16_t *out, int tw, int th, const uint8_t *src, int w, int h,
	int x0, int y0, int wide, int high, const uint16_t lut[256][16])
{
	static const uint8_t spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	for (int y = 0; y < high; y += 8) {
		const uint8_t *rows[8];
		for (int j = 0; j < 8; j++) {
			int sy = y + y0 + j;
			rows[j] = src + (size_t)(sy < 0 ? 0 : sy < h ? sy : h - 1) * (size_t)w;
		}
		for (int x = 0; x < wide; x += 8, out += 64) {
			int sx = x + x0;
			if (sx < 0 || sx + 8 > w) {
				for (int i = 0; i < 8; i++) {
					int k = sx + i < 0 ? 0 : sx + i < w ? sx + i : w - 1;
					for (int j = 0; j < 8; j++) {
						const int at = spread[i] + spread[j] * 2;
						out[at] = lut[rows[j][k]][at & 15];
					}
				}
				continue;
			}
			const uint32_t one = rows[0][sx] * 0x01010101u;
			uint32_t other = 0;
			for (int j = 0; j < 8 && !other; j++) {
				other = (as3_load4(rows[j] + sx) ^ one) | (as3_load4(rows[j] + sx + 4) ^ one);
			}
			if (!other) {
				const uint16_t *same = lut[rows[0][sx]];
				for (int k = 0; k < 64; k += 16) {
					memcpy(out + k, same, 32);
				}
				continue;
			}
			for (int j = 0; j < 8; j++) {
				const uint8_t *s = rows[j] + sx;
				uint16_t *d = out + spread[j] * 2;
				const int p = (spread[j] * 2) & 15;
				d[0] = lut[s[0]][p], d[1] = lut[s[1]][p + 1], d[4] = lut[s[2]][p + 4], d[5] = lut[s[3]][p + 5];
				d[16] = lut[s[4]][p], d[17] = lut[s[5]][p + 1], d[20] = lut[s[6]][p + 4], d[21] = lut[s[7]][p + 5];
			}
		}
		if (wide < tw) {
			memset(out, 0, (size_t)(tw - wide) * 8 * sizeof *out);
			out += (tw - wide) * 8;
		}
	}
	if (high < th) {
		memset(out, 0, (size_t)(th - high) * (size_t)tw * sizeof *out);
	}
}

/* the same for texels of alpha alone (a silhouette, a shadow): one byte each, `alpha` for every index. wide and high are whole tiles */
static inline void TileTexels_indexAlpha(uint8_t *out, int tw, int th, const uint8_t *src, int w, int h,
	int x0, int y0, int wide, int high, const uint8_t alpha[256])
{
	static const uint8_t spread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
	for (int y = 0; y < high; y += 8) {
		const uint8_t *rows[8];
		for (int j = 0; j < 8; j++) {
			int sy = y + y0 + j;
			rows[j] = src + (size_t)(sy < 0 ? 0 : sy < h ? sy : h - 1) * (size_t)w;
		}
		for (int x = 0; x < wide; x += 8, out += 64) {
			int sx = x + x0;
			if (sx < 0 || sx + 8 > w) {
				for (int i = 0; i < 8; i++) {
					int k = sx + i < 0 ? 0 : sx + i < w ? sx + i : w - 1;
					for (int j = 0; j < 8; j++) {
						out[spread[i] + spread[j] * 2] = alpha[rows[j][k]];
					}
				}
				continue;
			}
			const uint32_t one = rows[0][sx] * 0x01010101u;
			uint32_t other = 0;
			for (int j = 0; j < 8 && !other; j++) {
				other = (as3_load4(rows[j] + sx) ^ one) | (as3_load4(rows[j] + sx + 4) ^ one);
			}
			if (!other) {
				memset(out, alpha[rows[0][sx]], 64);
				continue;
			}
			for (int j = 0; j < 8; j++) {
				const uint8_t *s = rows[j] + sx;
				uint8_t *d = out + spread[j] * 2;
				d[0] = alpha[s[0]], d[1] = alpha[s[1]], d[4] = alpha[s[2]], d[5] = alpha[s[3]];
				d[16] = alpha[s[4]], d[17] = alpha[s[5]], d[20] = alpha[s[6]], d[21] = alpha[s[7]];
			}
		}
		if (wide < tw) {
			memset(out, 0, (size_t)(tw - wide) * 8);
			out += (tw - wide) * 8;
		}
	}
	if (high < th) {
		memset(out, 0, (size_t)(th - high) * (size_t)tw);
	}
}

/* HOW LARGE THE SQUARES OF A PICTURE THAT IS MOSTLY EMPTY SHOULD BE. One with nothing to see in it takes no texture; with squares of 254
   there is hardly one: the glints of Battle Panic's river, a few white lines on 157x653, were 384 KB for each of twenty pictures, more
   than a console of 64 MB has, and went to the GPU again and again (27 ms a frame, Azahar, 2026-12-24, @tile_side). The rows are looked
   at once for all three sizes; smaller ones only when they halve the texels, for each square is a drawing of its own */
enum { TILESIDE_SIZES = 3, TILESIDE_LARGEST = 2048, TILESIDE_ACROSS = TILESIDE_LARGEST / 62 + 1, TILESIDE_MOST = 32 };
static const int tileSides[TILESIDE_SIZES] = {254, 126, 62}; /* (a texture's 2^n less a pixel of the neighbours on each side) */
typedef struct {
	int w, h;
	uint8_t seen[TILESIDE_SIZES][TILESIDE_ACROSS * TILESIDE_ACROSS];
} TileSide;
static inline void TileSide_begin(TileSide *l, int w, int h)
{
	memset(l, 0, sizeof *l);
	l->w = w, l->h = h;
}
/* n pixels (0xAARRGGBB) from (x, y) on */
static inline void TileSide_look(TileSide *l, int x, int y, const uint32_t *px, int n)
{
	if (l->w > TILESIDE_LARGEST || l->h > TILESIDE_LARGEST) {
		return;
	}
	for (int i = 0; i < n; i++) {
		if (px[i] >> 24 != 0) {
			int next = l->w; /* (what comes before the end of all three squares says nothing new) */
			for (int k = 0; k < TILESIDE_SIZES; k++) {
				const int at = (x + i) / tileSides[k], end = (at + 1) * tileSides[k];
				l->seen[k][y / tileSides[k] * TILESIDE_ACROSS + at] = 1;
				next = end < next ? end : next;
			}
			i = next - x - 1;
		}
	}
}
/* A vertical gradient may exceed 256 colours overall, with a different
   palette in every 32-square. Return 1 for uniform rows, 2 when just
   the antialiased edges differ. The middle must be exactly uniform. */
static inline int TileTexels_rowStrip(const uint8_t *ix, int w, int h, const uint32_t *pal, const uint32_t *first)
{
	if (w < 3 || h < 1 || !first) {
		return 0;
	}
	const int across = (w + 31) >> 5;
	int kind = 1;
	for (int y = 0; y < h; y++) {
		const uint8_t *row = ix + (size_t)y * w;
		const uint32_t *bases = first + (y >> 5) * across;
		uint32_t colour;
		if (!TileTexels_rowColour(row, pal, bases, 1, w - 1, &colour)) {
			return 0;
		}
		if (pal[bases[0] + row[0]] != colour || pal[bases[across - 1] + row[w - 1]] != colour) {
			kind = 2;
		}
	}
	return kind;
}

/* Find the first painted pixel of a candidate square without unpacking
   the image. A row can cross several local 32x32 palettes. */
static inline bool TileSide_indexInk(const uint8_t *ix, const uint32_t *pal, const uint32_t *first,
	int stride, int x0, int y0, int x1, int y1)
{
	const int across = (stride + 31) >> 5;
	for (int y = y0; y < y1; y++) {
		const uint8_t *row = ix + (size_t)y * stride;
		for (int x = x0; x < x1;) {
			const uint32_t *p = first ? pal + first[(y >> 5) * across + (x >> 5)] : pal;
			const int edge = (x | 31) + 1;
			const int end = first && edge < x1 ? edge : x1;
			if (p[row[x]] >> 24) {
				return true;
			}
			for (x += TileTexels_run(row + x, end - x); x < end; x++) {
				if (p[row[x]] >> 24) {
					return true;
				}
			}
		}
	}
	return false;
}

/* The same occupancy map as TileSide_look, without unpacking a row. Between two edges of any of the three sizes a row belongs to one square
   of each: such a piece is looked at once for all of them, and not at all when the three are known to be painted. Each size had a look of
   its own, and one hill's shape of 481x491, new in every frame, took 13 ms before its first texel (littleFoot, Azahar, 2026-12-31) */
static inline void TileSide_probe(TileSide *l, const uint32_t *pixels, const uint8_t *ix, const uint32_t *pal, const uint32_t *first)
{
	if (l->w > TILESIDE_LARGEST || l->h > TILESIDE_LARGEST) {
		return;
	}
	struct { int16_t from, to; uint8_t at[TILESIDE_SIZES]; } piece[TILESIDE_SIZES * TILESIDE_ACROSS];
	int pieces = 0;
	for (int x = 0; x < l->w; pieces++) {
		int next = l->w;
		for (int k = 0; k < TILESIDE_SIZES; k++) {
			const int at = x / tileSides[k], end = (at + 1) * tileSides[k];
			piece[pieces].at[k] = (uint8_t)at;
			next = end < next ? end : next;
		}
		piece[pieces].from = (int16_t)x, piece[pieces].to = (int16_t)next;
		x = next;
	}
	for (int y = 0; y < l->h; y++) {
		uint8_t *seen[TILESIDE_SIZES];
		for (int k = 0; k < TILESIDE_SIZES; k++) {
			seen[k] = l->seen[k] + y / tileSides[k] * TILESIDE_ACROSS;
		}
		for (int i = 0; i < pieces; i++) {
			uint8_t *a = seen[0] + piece[i].at[0], *b = seen[1] + piece[i].at[1], *c = seen[2] + piece[i].at[2];
			if (*a & *b & *c) {
				continue;
			}
			if (pixels ? TileTexels_ink(pixels, NULL, NULL, l->w, l->h, piece[i].from, y, piece[i].to, y + 1) :
				TileSide_indexInk(ix, pal, first, l->w, piece[i].from, y, piece[i].to, y + 1)) {
				*a = *b = *c = 1;
			}
		}
	}
}
static inline int tileside_texels(int pixels)
{
	int s = 8;
	while (s < pixels + 2) {
		s *= 2;
	}
	return s;
}
/* A partial view can touch four large pages just to show their corners.
   Count the border and the rounded last page too. Require a quarter less
   work and limit the number of draws and the size of the page table.
   Zero leaves the existing transparency-based layout in charge.
   sheet: the drawing itself asks for a piece of the picture (TileSide_sheet). The next one asks for another piece, but the squares
   stay: the first tile of 32x32 cut Naya's Quest's sheet of 640x960 into squares of 126, its tiles lay across their edges and on
   many textures, and a frame's drawing took 16 ms instead of 7 (Azahar, 64 MB, 2026-12-31, @tile_window) */
static inline bool TileSide_sheet(int w, int h, float sw, float sh, int pieces)
{
	return pieces > 0 || sw * sh < (float)w * (float)h * 0.5f;
}
static inline int TileSide_window(int w, int h, const float *box, bool one, bool sheet)
{
	if (sheet || box == NULL || w < 32 || h < 32 || w > TILESIDE_LARGEST || h > TILESIDE_LARGEST ||
			(box[2] - box[0]) * (box[3] - box[1]) > (float)(w * h) * 0.65f) {
		return 0;
	}
	int best = 0, cost = 0;
	for (int k = 0; k < TILESIDE_SIZES; k++) {
		int side = k == 0 && one ? 256 : tileSides[k];
		if ((w + side - 1) / side * ((h + side - 1) / side) > 128) {
			break;
		}
		int span[2] = {0}, count = 1;
		for (int i = 0; i < 2; i++) {
			int end = i ? h : w, pieces = 0;
			for (int at = 0; at < end && at < box[i + 2]; at += side) {
				if (at + side > box[i]) {
					int part = end - at < side ? end - at : side;
					span[i] += tileside_texels(part - (side == 256 ? 2 : 0));
					pieces++;
				}
			}
			count *= pieces;
		}
		int area = span[0] * span[1];
		if (k == 0) {
			cost = area;
		} else if (count && count <= 16 && area * 4 <= cost * 3) {
			best = side;
			cost = area;
		}
	}
	return best;
}

static inline int TileSide_best(const TileSide *l)
{
	int best = 0;
	long bestTexels = 0;
	for (int k = 0; k < TILESIDE_SIZES && l->w <= TILESIDE_LARGEST && l->h <= TILESIDE_LARGEST; k++) {
		const int side = tileSides[k];
		long texels = 0;
		int count = 0;
		for (int y = 0; y < l->h; y += side) {
			for (int x = 0; x < l->w; x += side) {
				if (l->seen[k][y / side * TILESIDE_ACROSS + x / side]) {
					texels += (long)tileside_texels(l->w - x < side ? l->w - x : side) * tileside_texels(l->h - y < side ? l->h - y : side);
					count++;
				}
			}
		}
		if (k == 0 || (count <= TILESIDE_MOST && texels * 2 <= bestTexels)) {
			best = k, bestTexels = texels;
		}
	}
	return tileSides[best];
}

/* does the 8x8 tile whose first pixel is (tx, ty) of a picture of w x h show a pixel of box (x0, y0, x1, y1)? A tile that reaches past
   the picture repeats its edge (platform/3ds/gpu.c sparse_fill). Only such tiles of a square are written again: a square of 256x256 is
   256 KB, and a few dots that fly over four of them were 1 MB and 37 ms a frame (Waterlollies, Azahar, 2026-12-25; test @tiles_touched) */
static inline bool TileTexels_shows(const int32_t box[4], int tx, int ty, int w, int h)
{
	const int left = tx < 0 ? 0 : tx < w ? tx : w - 1, right = tx + 7 < 0 ? 0 : tx + 7 < w ? tx + 7 : w - 1;
	const int top = ty < 0 ? 0 : ty < h ? ty : h - 1, low = ty + 7 < 0 ? 0 : ty + 7 < h ? ty + 7 : h - 1;
	return box[0] <= right && box[2] > left && box[1] <= low && box[3] > top;
}

#endif
