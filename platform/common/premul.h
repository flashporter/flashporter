/* A pixel's colours times its alpha, for a texel of the GPU. Plain C: every console and the PC take the same words. */
#ifndef PORT_PREMUL_H
#define PORT_PREMUL_H
#include <stdint.h>

/* 0xAARRGGBB -> 0xRRGGBBAA, each colour (v * a + 127) / 255: exact for every v and a, without a divide (ARM11 has none).
   Red and blue go through one multiplication: they lie 16 bits apart, and v * a + 127 + 255 stays below 65536, so neither
   reaches the other (test_premul.py tries all of them) */
static inline uint32_t premul_texel(uint32_t p)
{
	const uint32_t a = p >> 24;
	uint32_t rb = (p & 0xFF00FFu) * a + 0x7F007Fu, g = (p >> 8 & 255u) * a + 127u;
	rb += (rb >> 8 & 0xFF00FFu) + 0x10001u; /* (its upper bytes are the colours) */
	g += (g >> 8) + 1u;
	return (rb & 0xFF00FF00u) | (g & 0xFF00u) << 8 | a;
}
#endif
