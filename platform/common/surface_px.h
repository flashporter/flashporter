/* HOW MANY BYTES A PIXEL OF A CANVAS TAKES IN VIDEO MEMORY (platform/3ds/gpu.c, and the check @surface_px).

   A texture's width is a power of two: a canvas of 720x576 took 1024x584 pixels of four bytes, 2.3 MB, and its whole declared
   square of 4 MB must end inside video memory. So one such canvas fitted beside the screens and never two: Waterlollies' plant draws
   from one into the other, and all of it was the processor's, 150 ms a time (Azahar, 64 MB, 2026-12-25). A canvas without
   transparency needs no alpha: three bytes hold the same picture, 1.7 MB, and two fit. Small ones stay as they are. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SURFACE_THREE_LEAST ((size_t)1 << 20) /* bytes, with four a pixel */
static inline int SurfacePx_bytes(bool opaque, int texW, int rows)
{
	return opaque && (size_t)texW * (size_t)rows * 4 >= SURFACE_THREE_LEAST ? 3 : 4;
}

/* At most one sixth of currently free linear memory, with the old
   64 KiB chunk as the minimum attempt. Large canvases otherwise need
   dozens of synchronous texture transfers per read. */
static inline uint32_t SurfacePx_pieceRows(uint32_t rowBytes, uint32_t rows, size_t room)
{
	size_t budget = room >= (size_t)3 << 20 ? (512u << 10) : room >= (size_t)1 << 20 ? (128u << 10) : (64u << 10);
	uint32_t count = (uint32_t)(budget / rowBytes);
	return count < 1 ? 1 : count < rows ? count : rows;
}

static inline bool SurfacePx_transparent8(const uint32_t *row)
{
	return !((row[0] | row[1] | row[4] | row[5] | row[16] | row[17] | row[20] | row[21]) & 255u);
}

/* the pixel `at` (counted in the order of the tiles) of a texture of three bytes a pixel, as 0xFFRRGGBB: blue comes first */
static inline uint32_t SurfacePx_read3(const uint8_t *tiles, size_t at)
{
	const uint8_t *p = tiles + at * 3;
	return 0xFF000000u | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}
