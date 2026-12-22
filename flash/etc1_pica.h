/* ETC1 blocks of an ATF (rows of 4x4 blocks from the top, big endian; the alpha as a second, grey ETC1 picture)
   -> the PICA200's ETC1 / ETC1A4 texture memory: 8x8 tiles of 2x2 blocks, little endian, 4 bits of alpha a pixel in
   front of each block, and the picture's last row first, as stage3d_pica.inc stores every texture. The colours are not
   decoded: a block is turned upside down as it is. Plain C, so that the PC can check it (@etc1_pica). */
#ifndef FLASH_ETC1_PICA_H
#define FLASH_ETC1_PICA_H

#include <stddef.h>
#include <stdint.h>

static inline uint32_t Etc1_word(const uint8_t *q)
{
	return ((uint32_t)q[0] << 24) | ((uint32_t)q[1] << 16) | ((uint32_t)q[2] << 8) | q[3];
}

static inline void Etc1_storeLittle(uint8_t *out, uint32_t lo, uint32_t hi)
{
	for (int i = 0; i < 4; i++) {
		out[i] = (uint8_t)(lo >> (8 * i));
		out[4 + i] = (uint8_t)(hi >> (8 * i));
	}
}

/* a colour block upside down */
static inline void Etc1_flip(uint32_t *hi, uint32_t *lo)
{
	uint32_t v = *lo; /* bit x * 4 + y of each half: y is turned in every group of four */
	*lo = ((v & 0x11111111u) << 3) | ((v & 0x22222222u) << 1) | ((v & 0x44444444u) >> 1) | ((v & 0x88888888u) >> 3);
	uint32_t h = *hi;
	if ((h & 1u) == 0u) {
		return; /* its halves stand side by side */
	}
	uint32_t out = (h & 3u) | ((h >> 5) & 7u) << 2 | ((h >> 2) & 7u) << 5;
	for (int at = 8; at < 32; at += 8) {
		uint32_t c = (h >> at) & 255u;
		if ((h & 2u) != 0u) {
			int first = (int)(c >> 3), step = (int)(c & 7u) - ((c & 4u) != 0u ? 8 : 0);
			first += step;
			first = first < 0 ? 0 : first > 31 ? 31 : first;
			step = step == -4 ? 3 : -step; /* +4 does not fit: one step of 31 off */
			c = (uint32_t)first << 3 | ((uint32_t)step & 7u);
		} else {
			c = (c >> 4) | (c & 15u) << 4;
		}
		out |= c << at;
	}
	*hi = out;
}

/* a grey block upside down as 16 times 4 bits */
static inline void Etc1_alpha(const uint8_t *q, uint32_t out[2])
{
	static const uint8_t table[8][2] = {{2, 8}, {5, 17}, {9, 29}, {13, 42}, {18, 60}, {24, 80}, {33, 106}, {47, 183}};
	uint32_t hi = Etc1_word(q), lo = Etc1_word(q + 4);
	int first, second;
	uint32_t g = (hi >> 16) & 255u;
	if ((hi & 2u) != 0u) {
		first = (int)(g >> 3);
		second = first + (int)(g & 7u) - ((g & 4u) != 0u ? 8 : 0);
		second = second < 0 ? 0 : second > 31 ? 31 : second;
		first = first << 3 | first >> 2;
		second = second << 3 | second >> 2;
	} else {
		first = (int)(g >> 4) * 17;
		second = (int)(g & 15u) * 17;
	}
	uint32_t nibble[2][4];
	for (int half = 0; half < 2; half++) {
		const uint8_t *t = table[(hi >> (half == 0 ? 5 : 2)) & 7u];
		for (int i = 0; i < 4; i++) {
			int v = (half == 0 ? first : second) + ((i & 2) != 0 ? -t[i & 1] : t[i & 1]);
			v = v < 0 ? 0 : v > 255 ? 255 : v;
			nibble[half][i] = (uint32_t)(v + 8) / 17u;
		}
	}
	out[0] = out[1] = 0;
	for (int i = 0; i < 16; i++) {
		int x = i >> 2, y = i & 3, to = x * 4 + 3 - y;
		int half = ((hi & 1u) != 0u ? y : x) >> 1;
		uint32_t n = nibble[half][((lo >> (16 + i)) & 1u) << 1 | ((lo >> i) & 1u)];
		out[to >> 3] |= n << (4 * (to & 7));
	}
}

/* one level, its sides powers of two and 8 or more; alpha: the grey blocks or NULL. dst: w * h (with alpha) or w * h / 2 bytes */
static inline void Etc1_toPica(uint8_t *dst, const uint8_t *colour, const uint8_t *alpha, int w, int h)
{
	int bw = w >> 2, bh = h >> 2;
	for (int ty = 0; ty < bh; ty += 2) {
		for (int tx = 0; tx < bw; tx += 2) {
			for (int k = 0; k < 4; k++) {
				size_t at = ((size_t)(bh - 1 - ty - (k >> 1)) * (size_t)bw + (size_t)(tx + (k & 1))) * 8u;
				if (alpha != NULL) {
					uint32_t a[2];
					Etc1_alpha(alpha + at, a);
					Etc1_storeLittle(dst, a[0], a[1]);
					dst += 8;
				}
				uint32_t hi = Etc1_word(colour + at), lo = Etc1_word(colour + at + 4);
				Etc1_flip(&hi, &lo);
				Etc1_storeLittle(dst, lo, hi);
				dst += 8;
			}
		}
	}
}

#endif
