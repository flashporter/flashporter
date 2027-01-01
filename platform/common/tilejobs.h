/* Split the CPU conversion of a page only at complete PICA tile rows.
   The renderer owns allocation, eviction, cache flushes and submission.
   The helper reads immutable source arrays and writes disjoint bytes. */
#ifndef FLASH_TILEJOBS_H
#define FLASH_TILEJOBS_H
#include <stdbool.h>
#include "tiletexels.h"

typedef struct {
	void *dst;
	int tw, th, w, h, x, y, wide, high;
	const uint32_t *raw, *pal, *first;
	const uint8_t *ix;
	const uint16_t (*lut)[16];
	const uint8_t *alpha;
	uint32_t count, force;
	int by, kind;
	bool grey;
} TileJob;

static inline void TileJob_rows(void *ctx, int32_t from, int32_t to)
{
	const TileJob *j = ctx;
	const int start = from * 8, end = to * 8 < j->high ? to * 8 : j->high;
	const int high = end - start, top = j->y + start;
	/* Only the last job owns the vertical padding. */
	const int th = end == j->high ? j->th - start : high;
	const size_t base = (size_t)start * j->tw;
	if (j->raw) {
		uint8_t *out = (uint8_t *)j->dst + base * TileTexels_bytes(j->kind);
		TileTexels_rawPage(out, j->tw, th, j->raw, j->w, j->h, j->x, top, j->wide, high, j->force, j->kind);
	} else if (j->lut) {
		TileTexels_indexShort((uint16_t *)j->dst + base, j->tw, th, j->ix, j->w, j->h, j->x, top, j->wide, high, j->lut);
	} else if (j->alpha) {
		TileTexels_indexAlpha((uint8_t *)j->dst + base, j->tw, th, j->ix, j->w, j->h, j->x, top, j->wide, high, j->alpha);
	} else if (j->by) {
		TileTexels_foldIndex((uint32_t *)j->dst + base, j->tw, j->ix, j->w, j->h, j->pal, j->first,
			j->x, top, j->wide, high, j->by, j->force);
	} else {
		TileTexels_writePage(j->grey ? NULL : (uint32_t *)j->dst + base, j->grey ? (uint16_t *)j->dst + base : NULL,
			j->tw, j->ix, j->w, j->h, j->pal, j->first, j->count, j->x, top, j->wide, high, j->force);
	}
}

static inline void TileJob_run(TileJob *job, void (*split)(void (*)(void *, int32_t, int32_t), void *, int32_t))
{
	const int rows = (job->high + 7) / 8;
	const int scale = job->by ? job->by : 1;
	if (split && rows >= 2 && job->wide * job->high * scale * scale >= 32768) {
		split(TileJob_rows, job, rows);
	} else {
		TileJob_rows(job, 0, rows);
	}
}
#endif
