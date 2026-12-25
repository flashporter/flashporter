/* A picture of palette indices as a PICA200 texture: tiles of 8x8, their pixels in Morton order (platform/3ds/gpu.c; test
   @tile_texels).

   Tile by tile and not row by row: a tile is 256 bytes in one place, a row of the picture goes through all tiles of its row.
   Most tiles of vector art have one colour: seen in sixteen comparisons, then written in a row. Icarus Needs' change from the
   title to the game is a shape tween of 16 pictures of 800x480, each loaded once: 30 ms each, 100 ms cut into squares (Azahar,
   2026-12-22). */
#ifndef TILETEXELS_H
#define TILETEXELS_H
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
	uint32_t r = ((p0 >> 16) & 255) * a0 + ((p1 >> 16) & 255) * a1 + ((p2 >> 16) & 255) * a2 + ((p3 >> 16) & 255) * a3;
	uint32_t g = ((p0 >> 8) & 255) * a0 + ((p1 >> 8) & 255) * a1 + ((p2 >> 8) & 255) * a2 + ((p3 >> 8) & 255) * a3;
	uint32_t b = (p0 & 255) * a0 + (p1 & 255) * a1 + (p2 & 255) * a2 + (p3 & 255) * a3;
	return ((a + 2) / 4) << 24 | ((r + a / 2) / a) << 16 | ((g + a / 2) / a) << 8 | (b + a / 2) / a;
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
	return age != otherAge ? age > otherAge : age < 2 && turn > otherTurn;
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

/* n whole tiles as that kind */
static inline void TileTexels_pack(void *to, const uint32_t *from, size_t tiles, int kind)
{
	if (kind == TILETEXELS_FULL) {
		memcpy(to, from, tiles * 64 * sizeof *from);
		return;
	}
	/* the pattern 0 8 2 10 / 12 4 14 6 / 3 11 1 9 / 15 7 13 5 in the order of a tile's pixels */
	static const uint8_t spread[16] = {0, 8, 12, 4, 2, 10, 14, 6, 3, 11, 15, 7, 1, 9, 13, 5};
	uint8_t *a = to;
	uint16_t *d = to;
	size_t same = 0; /* the texels from here on that need no look: 16 of one colour are what the 16 of that colour before them became */
	const size_t bytes = (size_t)TileTexels_bytes(kind) * 16;
	for (size_t i = 0; i < tiles * 64; i++) {
		if ((i & 15) == 0) {
			const uint32_t one = from[i];
			uint32_t other = 0;
			for (int k = 1; k < 16; k++) {
				other |= from[i + (size_t)k] ^ one;
			}
			if (other == 0 && same != 0 && from[i - 1] == one) {
				memcpy(a + i / 16 * bytes, a + (i / 16 - 1) * bytes, bytes);
				i += 15;
				continue;
			}
			same = other == 0;
		}
		uint32_t v = from[i], r = v >> 24, g = (v >> 16) & 255, b = (v >> 8) & 255, alpha = v & 255, s = spread[i & 15];
		switch (kind) {
		case TILETEXELS_ALPHA:
			a[i] = (uint8_t)alpha;
			break;
		case TILETEXELS_GREY:
			d[i] = (uint16_t)(r << 8 | alpha);
			break;
		case TILETEXELS_COVERED: /* (value * 31 / 255, the rest rounded up in as many of the 16 places as it has sixteenths) */
			d[i] = (uint16_t)((r * 31 * 16 + s * 255 + 127) / (255 * 16) << 11 | (g * 63 * 16 + s * 255 + 127) / (255 * 16) << 5 |
				(b * 31 * 16 + s * 255 + 127) / (255 * 16));
			break;
		case TILETEXELS_SHORT: { /* (the colour is never more than the alpha: the same place of the pattern for all) */
			d[i] = (uint16_t)((r * 15 * 16 + s * 255 + 127) / (255 * 16) << 12 | (g * 15 * 16 + s * 255 + 127) / (255 * 16) << 8 |
				(b * 15 * 16 + s * 255 + 127) / (255 * 16) << 4 | (alpha * 15 * 16 + s * 255 + 127) / (255 * 16));
			break;
		}
		default:
			((uint32_t *)to)[i] = v;
		}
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
static inline int tileside_texels(int pixels)
{
	int s = 8;
	while (s < pixels + 2) {
		s *= 2;
	}
	return s;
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
