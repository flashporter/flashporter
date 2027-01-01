#include "flash.h"
#include "../as3/as3rt.h" /* As3FieldInfo: the reflection of BitmapData below */
#include "gpu.h"
#include "readahead.h"
#include "foresee.h"
#include "text.h"
#include "../platform/common/frame_trace.h"
#include "filters.h"
#include <errno.h>
#ifdef PORT_JOB_LOG
#include <sys/stat.h>
#endif
#include <stdio.h>
#include <stdlib.h> /* getenv */

/* ---- Matrix ------------------------------------------------------------ */

void Matrix_identity(Matrix *m)
{
	*m = Matrix_new();
}

void Matrix_translate(Matrix *m, Number dx, Number dy)
{
	m->tx += dx;
	m->ty += dy;
}

void Matrix_scale(Matrix *m, Number sx, Number sy)
{
	m->a *= sx;
	m->b *= sy;
	m->c *= sx;
	m->d *= sy;
	m->tx *= sx;
	m->ty *= sy;
}

void Matrix_concat(Matrix *m, const Matrix *n)
{
	Matrix r;
	r.a = m->a * n->a + m->b * n->c;
	r.b = m->a * n->b + m->b * n->d;
	r.c = m->c * n->a + m->d * n->c;
	r.d = m->c * n->b + m->d * n->d;
	r.tx = m->tx * n->a + m->ty * n->c + n->tx;
	r.ty = m->tx * n->b + m->ty * n->d + n->ty;
	*m = r;
}

void Matrix_rotate(Matrix *m, Number angle)
{
	Number c = cos(angle), s = sin(angle);
	Matrix r = {c, s, -s, c, 0, 0};
	Matrix_concat(m, &r);
}

ColorTransform ColorTransform_new(Number redMultiplier, Number greenMultiplier, Number blueMultiplier,
	Number alphaMultiplier, Number redOffset, Number greenOffset, Number blueOffset, Number alphaOffset)
{
	return (ColorTransform){redMultiplier, greenMultiplier, blueMultiplier, alphaMultiplier,
		redOffset, greenOffset, blueOffset, alphaOffset};
}

/* ---- BitmapData -------------------------------------------------------- */

static inline uint32_t argb(uint32_t a, uint32_t r, uint32_t g, uint32_t b)
{
	return (a << 24) | (r << 16) | (g << 8) | b;
}

void (*Gpu_releaseTexture)(BitmapData *self);
uint64_t (*Flash_profClock)(void);
uint64_t Flash_prof[FLASH_PROF_KINDS];
int Flash_profDepth;

/* flash.h Flash_profSite: the drawing time by site (kind, sizes, where the target is), in the profiled frames */
typedef struct ProfSite { int kind, w, h, sw, sh, where; uint64_t us; uint32_t calls; } ProfSite;
#define PROF_SITES 96
static ProfSite profSites[PROF_SITES + 1]; /* the last one: all that found no room */
static int profSiteCount;

void Flash_profSite(int kind, const BitmapData *target, const BitmapData *source, uint64_t us)
{
	if (target == NULL) {
		return;
	}
	AS3_SKIP_ROOT_ONCE(profSites);
	/* where the target is after the call: 0 the stage picture, 1 a camera view, 2 a GPU surface, 3 a CPU bitmap,
	   4 a CPU bitmap that went back to the CPU */
	int where = target == Gpu_screen ? 0 : target->gpuView ? 1 : target->gpuSurface ? 2 : target->gpuNoAuto ? 4 : 3;
	int w = (int)target->width, h = (int)target->height, sw = source ? (int)source->width : 0, sh = source ? (int)source->height : 0;
	ProfSite *s = NULL;
	for (int i = 0; i < profSiteCount; i++) {
		ProfSite *t = &profSites[i];
		if (t->kind == kind && t->w == w && t->h == h && t->sw == sw && t->sh == sh && t->where == where) {
			s = t;
			break;
		}
	}
	if (s == NULL) {
		if (profSiteCount < PROF_SITES) {
			s = &profSites[profSiteCount++];
			*s = (ProfSite){kind, w, h, sw, sh, where, 0, 0};
		} else {
			s = &profSites[PROF_SITES];
			s->kind = -1;
		}
	}
	s->us += us;
	s->calls++;
}

void Flash_profSitesText(char *out, size_t n, double frames)
{
	static const char *const kinds[] = {"fill", "copy", "draw", "colour", "filter", "noise", "shape"};
	static const char *const wheres[] = {"stage", "view", "surface", "cpu", "cpu-noauto"};
	size_t used = 0;
	out[0] = 0;
	if (frames <= 0) {
		frames = 1;
	}
	for (int k = 0; k < 12; k++) { /* the 12 costliest, costliest first */
		int best = -1;
		for (int i = 0; i <= PROF_SITES; i++)
			if (profSites[i].calls != 0 && (best < 0 || profSites[i].us > profSites[best].us)) {
				best = i;
			}
		if (best < 0 || profSites[best].us == 0) {
			break;
		}
		ProfSite *s = &profSites[best];
		int len = snprintf(out + used, n - used, "     %5.2f ms/frame %6.1f calls/frame  %s %dx%d -> %dx%d %s\n",
			s->us / 1000.0 / frames, s->calls / frames, s->kind >= 0 ? kinds[s->kind] : "(others)", s->sw, s->sh, s->w, s->h,
			s->kind >= 0 ? wheres[s->where] : "");
		if (len < 0 || (size_t)len >= n - used) {
			break;
		}
		used += (size_t)len;
		s->us = 0; /* taken: the next round finds the next one */
		s->calls = 0;
	}
	memset(profSites, 0, sizeof profSites);
	profSiteCount = 0;
}

#include "work.h"

/* ---- PACKED pixels (flash.h) ---------------------------------------------------------------------------
   The bitmaps that may be packed: every one with at least PACK_LISTED pixels made, in a plain malloc list (the
   collector does not see it: the finalizer takes a bitmap out before it is freed). */
bool BitmapData_packing;
#define PACK_MIN 4096          /* pixels: smaller ones are not worth it while there is memory */
#define PACK_LISTED 512        /* ... and are packed, or go to the card, when it has run out: Battle Panic's 1600 frames of small figures
                                  were 14 MB, in no list, as its memory ended (Azahar, 64 MB, 2026-12-24) */
#define PACK_IDLE 30           /* frames without its pixels changed, made or needed before packing */
#define PACK_BUDGET (128u * 1024u) /* pixels BitmapData_packIdle looks at in one frame (one bitmap at least) */
#define PACK_SLICE 64u             /* listed bitmaps BitmapData_packIdle goes over in one frame */
#include "pieces.h"
#define LIST_PIECE 1024u
#define LIST_PIECES 256u
static AS3_PLAIN void *packPiece[LIST_PIECES];
#define PACK_LIST(i) (((BitmapData **)packPiece[(i) / LIST_PIECE])[(i) % LIST_PIECE]) /* (i twice: no ++ in it) */
static uint32_t packCount, packCursor;
static uint32_t packFrame; /* BitmapData_packIdle's calls: the frames a bitmap's idle count is measured in */

static void pack_note(BitmapData *bd)
{
	if (!BitmapData_packing || bd->pack.slot != 0 || (int64_t)bd->width * bd->height < PACK_LISTED) {
		return;
	}
	if (!pieces_room(packPiece, LIST_PIECES, packCount, LIST_PIECE, sizeof bd)) {
		return;
	}
	PACK_LIST(packCount) = bd;
	packCount++;
	bd->pack.slot = packCount;
	bd->pack.idle = 0;
	bd->pack.seen = packFrame;
	bd->pack.gen = bd->gen;
}

/* the views (flash.h), so that a bitmap they look at can be packed: they are moved onto the packed block
   and the old one is freed. malloc's memory, as packPiece. */
static AS3_PLAIN void *viewPiece[LIST_PIECES];
#define VIEW_LIST(i) (((BitmapData **)viewPiece[(i) / LIST_PIECE])[(i) % LIST_PIECE])
static uint32_t viewCount;

static void view_note(BitmapData *bd)
{
	if (bd->viewSlot != 0) {
		return;
	}
	if (!pieces_room(viewPiece, LIST_PIECES, viewCount, LIST_PIECE, sizeof bd)) {
		return;
	}
	VIEW_LIST(viewCount) = bd;
	viewCount++;
	bd->viewSlot = viewCount;
}

static void view_forget(BitmapData *bd)
{
	if (bd->viewSlot == 0) {
		return;
	}
	uint32_t i = bd->viewSlot - 1;
	viewCount--;
	VIEW_LIST(i) = VIEW_LIST(viewCount);
	if (i < viewCount) {
		VIEW_LIST(i)->viewSlot = i + 1;
	}
	bd->viewSlot = 0;
}

static void pack_forget(BitmapData *bd)
{
	view_forget(bd);
	if (bd->pack.slot == 0) {
		return;
	}
	uint32_t i = bd->pack.slot - 1;
	packCount--;
	PACK_LIST(i) = PACK_LIST(packCount);
	if (i < packCount) {
		PACK_LIST(i)->pack.slot = i + 1;
	}
	bd->pack.slot = 0;
}

#ifdef FLASH_BITMAP_CHECK
/* flash.h BITMAP_CHECK: the states BITMAPDATA_FIELDS promises, checked at every BITMAP_* use in the
   test builds (run_tests.py -DFLASH_BITMAP_CHECK). A wrong one ends the program: an invariant that
   only "usually" holds would hide the bug it is for. The table is docs/MIMARI_HEDEFLER.md 2.4. */
void BitmapData_check(const BitmapData *bd, const char *where)
{
	if (bd == NULL) {
		return;
	}
	const char *bad = NULL;
	if (bd->width < 0 || bd->height < 0) {
		bad = "a negative size";
	} else if (bd->pixels != NULL && (bd->viewPixels != NULL || bd->packed != NULL)) {
		bad = "pixels and a view or a packed block at once";
	} else if (bd->viewPixels != NULL && bd->packed != NULL) {
		bad = "a view and a packed block at once";
	} else if (bd->etc != NULL && (bd->pixels != NULL || bd->viewPixels != NULL || bd->packed != NULL || bd->solid)) {
		bad = "ETC1 blocks and other pixels at once";
	} else if (bd->viewPacked && bd->viewPixels == NULL) {
		bad = "viewPacked without a view";
	} else if ((bd->viewOf != NULL) != (bd->viewPixels != NULL)) {
		bad = "viewOf and viewPixels disagree";
	} else if (bd->gpuAuto && bd->cpuState > 2) {
		bad = "cpuState above 2";
	} else if (bd->pack.slot != 0 && (bd->pack.slot > packCount || PACK_LIST(bd->pack.slot - 1) != bd)) {
		bad = "pack.slot does not name it in the pack list";
	} else if (bd->viewSlot != 0 && (bd->viewSlot > viewCount || VIEW_LIST(bd->viewSlot - 1) != bd)) {
		bad = "viewSlot does not name it in the view list";
	} else if (as3_gc_enabled && bd->pixels != NULL && !as3_gc_is_live(bd->pixels)) {
		bad = "its pixels were freed"; /* (read all the same in one run of Battle Panic in 24, Azahar, 64 MB, 2026-12-24) */
	} else if (as3_gc_enabled && bd->packed != NULL && !as3_gc_is_live(bd->packed)) {
		bad = "its packed block was freed";
	} else if (as3_gc_enabled && bd->viewPixels != NULL && !as3_gc_is_live(bd->viewPixels)) {
		bad = "the block it looks at was freed";
	}
	if (bad != NULL) {
		as3_report("BITMAP_CHECK at %s: bitmap %u (%dx%d): %s; pixels %p packed %p view %p of %p old %p, shared %d away %d store %u gen %u, embedded %s", where, bd->serial,
			(int)bd->width, (int)bd->height, bad, (void *)bd->pixels, (const void *)bd->packed, (const void *)bd->viewPixels, (const void *)bd->viewOf, (void *)bd->pack.old,
			bd->pixelsShared, bd->away, (unsigned)bd->store, (unsigned)bd->gen, bd->embedName != NULL ? bd->embedName : "no");
		abort();
	}
}

void BitmapData_checkAll(const char *where, int step)
{
	char at[64];
	snprintf(at, sizeof at, "%s %d", where, step);
	for (uint32_t i = 0; i < packCount; i++) {
		if (!as3_gc_doomed(PACK_LIST(i))) {
			BitmapData_check(PACK_LIST(i), at);
		}
	}
	for (uint32_t i = 0; i < viewCount; i++) {
		if (!as3_gc_doomed(VIEW_LIST(i))) {
			BitmapData_check(VIEW_LIST(i), at);
		}
	}
}
#endif

static bool pack_with(BitmapData *bd, uint32_t *block);

/* the pixels from the palette, or from the squares' palettes (flash.h) */
void Packed_read(const PackedPixels *p, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t *out, int32_t outStride)
{
	const int32_t side = 1 << PACKED_SHIFT;
	for (int32_t j = 0; j < h && p->fine != NULL; j++) {
		const int32_t fine = 1 << FINE_SHIFT, line = ((y + j) & (fine - 1)) * fine;
		const uint32_t *row = Fine_row(p->fine, (y + j) >> FINE_SHIFT);
		uint32_t *to = out + (size_t)j * (size_t)outStride;
		for (int32_t i = 0; i < w;) {
			const uint32_t *q = row + row[1 + ((x + i) >> FINE_SHIFT)];
			int32_t end = i + fine - ((x + i) & (fine - 1));
			end = end < w ? end : w;
			if (q[0] == 0) {
				for (; i < end; i++) {
					to[i] = q[1];
				}
			} else if (q[0] > FINE_HALF && q[0] != FINE_RAW) {
				const uint8_t *ix = (const uint8_t *)(q + 1 + q[0]) + line;
				for (; i < end; i++) {
					to[i] = q[1 + ix[(x + i) & (fine - 1)]];
				}
			} else {
				for (; i < end; i++) {
					to[i] = Fine_at(q, line + ((x + i) & (fine - 1)));
				}
			}
		}
	}
	if (p->fine != NULL) {
		return;
	}
	for (int32_t j = 0; j < h; j++) {
		const uint8_t *ix = p->ix + (size_t)(y + j) * (size_t)p->stride + (size_t)x;
		uint32_t *to = out + (size_t)j * (size_t)outStride;
		if (p->first == NULL) {
			for (int32_t i = 0; i < w; i++)
				to[i] = p->pal[ix[i]];
			continue;
		}
		const uint32_t *first = p->first + (size_t)((y + j) >> PACKED_SHIFT) * (size_t)p->across;
		const uint32_t *table = p->patch != NULL ? p->patch + PATCH_TABLE + (size_t)((y + j) >> PACKED_SHIFT) * (size_t)p->across : NULL;
		for (int32_t i = 0; i < w;) {
			const uint32_t *pal = p->pal + first[(x + i) >> PACKED_SHIFT];
			int32_t end = i + side - ((x + i) & (side - 1));
			end = end < w ? end : w;
			if (table != NULL && table[(x + i) >> PACKED_SHIFT] != 0) {
				const uint32_t *q = p->patch + table[(x + i) >> PACKED_SHIFT];
				const uint8_t *row = (const uint8_t *)(q + 1 + q[0]) + ((y + j) & (side - 1)) * side;
				for (; i < end; i++) {
					to[i] = q[1 + row[(x + i) & (side - 1)]];
				}
				continue;
			}
			for (; i < end; i++) {
				to[i] = pal[ix[i]];
			}
		}
	}
}

size_t Packed_bytes(const uint32_t *block, int32_t width, int32_t height)
{
	PackedPixels p = Packed_open(block, width);
	if (p.patch != NULL) {
		return (size_t)p.patch[3] * sizeof(uint32_t); /* without the block below, which others may show as well */
	}
	if (p.fine != NULL) {
		size_t words = FINE_ROWS;
		for (int32_t r = 0; r < (height + (1 << FINE_SHIFT) - 1) >> FINE_SHIFT; r++) {
			words += (Fine_row(p.fine, r)[0] & ~FINE_HELD) + (sizeof(uint32_t *) + 3) / 4;
		}
		return words * sizeof(uint32_t);
	}
	return (size_t)(p.ix - (const uint8_t *)block) + (size_t)width * (size_t)height;
}

static void unpack_into(uint32_t *px, const uint32_t *packed, int32_t width, int32_t height)
{
	PackedPixels p = Packed_open(packed, width);
	Packed_read(&p, 0, 0, width, height, px, width);
}

/* packs bd's pixels if it has 256 colours or fewer: true when it did */
static bool pack_now(BitmapData *bd)
{
	size_t n = (size_t)bd->width * (size_t)bd->height;
	if (bd->pack.old != NULL && bd->pack.oldGen == bd->gen) {
		/* unchanged since it was unpacked: its old packed block again (no scan, no second copy) */
		uint32_t *again = bd->pack.old;
		bd->pack.old = NULL;
		return pack_with(bd, again);
	}
	bd->pack.old = NULL;
	const uint32_t *px = bd->pixels;
	enum { SLOTS = 1024 };
	uint32_t keys[SLOTS];
	int16_t vals[SLOTS];
	uint32_t pal[256];
	int count = 0;
	memset(vals, -1, sizeof vals);
	uint32_t last = px[0] ^ 1u;
	for (size_t i = 0; i < n; i++) {
		uint32_t c = px[i];
		if (c == last) {
			continue; /* runs: pixel art is mostly runs */
		}
		last = c;
		uint32_t h = (c * 2654435761u) >> 22;
		while (vals[h] >= 0 && keys[h] != c)
			h = (h + 1) & (SLOTS - 1);
		if (vals[h] < 0) {
			if (count == 256) {
				return false;
			}
			keys[h] = c, vals[h] = (int16_t)count, pal[count++] = c;
		}
	}
	uint32_t *block = as3_alloc_atomic(sizeof(uint32_t) * (size_t)(1 + count) + n);
	block[0] = (uint32_t)count;
	memcpy(block + 1, pal, sizeof(uint32_t) * (size_t)count);
	uint8_t *ix = (uint8_t *)(block + 1 + count);
	last = px[0] ^ 1u;
	uint8_t lastIx = 0;
	for (size_t i = 0; i < n; i++) {
		uint32_t c = px[i];
		if (c != last) {
			last = c;
			uint32_t h = (c * 2654435761u) >> 22;
			while (keys[h] != c || vals[h] < 0)
				h = (h + 1) & (SLOTS - 1);
			lastIx = (uint8_t)vals[h];
		}
		ix[i] = lastIx;
	}
	return pack_with(bd, block);
}

/* A part (from x, y on, whole squares) of a picture packed by squares changed: a block with these squares alone over the
   old one (flash.h PACKED_PATCHED), which is kept for the rest. NULL: a square has more than 256 colours now */
static uint32_t *squares_changed(const uint32_t *old, const BitmapData *part, int32_t x, int32_t y)
{
	const int32_t side = 1 << PACKED_SHIFT, bytes = side * side;
	const int32_t width = (int32_t)old[1], height = (int32_t)old[2];
	const int32_t across = (width + side - 1) >> PACKED_SHIFT, down = (height + side - 1) >> PACKED_SHIFT;
	const uint32_t *was = (old[0] & PACKED_PATCHED) != 0 ? old : NULL;
	const uint32_t *base = was != NULL ? *(const uint32_t *const *)(const void *)(was + PATCH_BASE) : old;
	int32_t cols = (part->width + side - 1) >> PACKED_SHIFT, rows = (part->height + side - 1) >> PACKED_SHIFT;
	int32_t col0 = x >> PACKED_SHIFT, row0 = y >> PACKED_SHIFT;
	const uint32_t table = PATCH_TABLE + (uint32_t)across * (uint32_t)down;
	uint32_t *made = malloc((size_t)cols * (size_t)rows * ((1 + 256) * sizeof(uint32_t) + (size_t)bytes));
	if (made == NULL) {
		return NULL;
	}
	uint32_t used = 0; /* words in made */
	for (int32_t r = 0; r < rows; r++) {
		for (int32_t c = 0; c < cols; c++) {
			uint32_t *mine = made + used + 1;
			uint32_t count = 0, last = 0;
			uint8_t ix[1 << (2 * PACKED_SHIFT)] = {0};
			int32_t toX = (c + 1) * side < part->width ? (c + 1) * side : part->width;
			int32_t toY = (r + 1) * side < part->height ? (r + 1) * side : part->height;
			for (int32_t j = r * side; j < toY; j++) {
				for (int32_t i = c * side; i < toX; i++) {
					uint32_t p = part->pixels[(size_t)j * (size_t)part->width + (size_t)i];
					if (count == 0 || mine[last] != p) {
						for (last = 0; last < count && mine[last] != p; last++) {
						}
						if (last == 256) {
							free(made);
							return NULL;
						}
						if (last == count) {
							mine[count++] = p;
						}
					}
					ix[(j - r * side) * side + i - c * side] = (uint8_t)last;
				}
			}
			made[used] = count;
			memcpy(mine + count, ix, (size_t)bytes);
			used += 1 + count + (uint32_t)bytes / 4;
		}
	}
	/* the squares changed before and not now */
	uint32_t kept = 0;
	for (int32_t i = 0; was != NULL && i < across * down; i++) {
		uint32_t at = was[PATCH_TABLE + i];
		int32_t c = i % across - col0, r = i / across - row0;
		if (at != 0 && !(c >= 0 && c < cols && r >= 0 && r < rows)) {
			kept += 1 + was[at] + (uint32_t)bytes / 4;
		}
	}
	uint32_t words = table + kept + used;
	uint32_t *block = as3_alloc((size_t)words * sizeof(uint32_t)); /* (scanned: it holds the old block) */
	memset(block, 0, table * sizeof(uint32_t));
	block[0] = PACKED_SQUARES | PACKED_PATCHED, block[1] = (uint32_t)width, block[2] = (uint32_t)height, block[3] = words;
	as3_store_ptr((void **)(void *)(block + PATCH_BASE), (void *)base);
	uint32_t to = table;
	for (int32_t i = 0; was != NULL && i < across * down; i++) {
		uint32_t at = was[PATCH_TABLE + i];
		int32_t c = i % across - col0, r = i / across - row0;
		if (at != 0 && !(c >= 0 && c < cols && r >= 0 && r < rows)) {
			uint32_t n = 1 + was[at] + (uint32_t)bytes / 4;
			memcpy(block + to, was + at, n * sizeof(uint32_t));
			block[PATCH_TABLE + i] = to;
			to += n;
		}
	}
	memcpy(block + to, made, used * sizeof(uint32_t));
	for (int32_t k = 0; k < cols * rows; k++) {
		block[PATCH_TABLE + (row0 + k / cols) * across + col0 + k % cols] = to;
		to += 1 + block[to] + (uint32_t)bytes / 4;
	}
	free(made);
	return block;
}

/* a view looks at this packed block from now on (flash.h PACKED_HELD) */
static void packed_held(uint32_t *block)
{
	if ((block[0] & (PACKED_SQUARES | PACKED_FINE)) == (PACKED_SQUARES | PACKED_FINE)) {
		block[0] |= PACKED_HELD;
	}
}

/* bd's pixels from now on in `block` (packed); its views move onto it */
static bool pack_with(BitmapData *bd, uint32_t *block)
{
	uint32_t *old = bd->pixels;
	as3_store_ptr(&bd->packed, block);
	bd->pixels = NULL; /* the collector takes the old block */
	bd->pack.idle = 0; /* from now on the frames it stays packed (BitmapData_pixelsNow: needed again soon?) */
	bd->pack.seen = packFrame;
	bd->pack.used = false;
	if (bd->pixelsShared) {
		/* its views look at the old block: they look at the packed one now (the same pixels), and the old
		   block goes. A packed block is never written: the bitmap's next pixels are a new block */
		for (uint32_t k = 0; k < viewCount; k++) {
			BitmapData *v = VIEW_LIST(k);
			if (v->viewPixels == old && !v->viewPacked && v->viewStride == bd->width) {
				as3_store_ptr(&v->viewPixels, block);
				v->viewPacked = true;
				packed_held(block);
			}
		}
		bd->pixelsShared = false;
	}
	return true;
}

/* once a frame (platform, between frames): the bitmaps idle for PACK_IDLE frames (more after each time one
   was needed again soon after) are packed, at most a few a frame */
void BitmapData_packIdle(void)
{
	if (!BitmapData_packing || packCount == 0) {
		return;
	}
	uint32_t packedNow = 0;
	static int check = -1;
	if (check < 0) {
		check = getenv("FLASH_PACK_CHECK") != NULL; /* diagnosis: every listed bitmap must be alive */
	}
	/* PACK_SLICE bitmaps a frame, the list in turn (packCursor): every listed bitmap each frame was ~3 % of
	   Snailiad's play in Azahar (2026-11-26). A bitmap's idle count goes up by the frames since it was last
	   brought up to date (pack.seen), so it is packed after as many frames as before. (The frames of a whole
	   round were added first: a bitmap listed in the middle of a round was packed at its first visit;
	   audit, 2026-11-26.) */
	packFrame++;
	if (packCursor >= packCount) {
		packCursor = 0;
	}
	uint32_t end = packCursor + PACK_SLICE < packCount ? packCursor + PACK_SLICE : packCount;
	for (uint32_t k = packCursor; k < end; k++) {
		BitmapData *bd = PACK_LIST(k);
		if (as3_gc_doomed(bd)) {
			continue; /* dead, its finalizer (pack_forget) not run yet: its pixels may be freed already */
		}
		if (check && (!as3_gc_is_live(bd) || (bd->pixels != NULL && !as3_gc_is_live(bd->pixels)))) {
			fprintf(stderr, "PACK_CHECK: listed bitmap %p (slot %lu of %lu) %s; serial %lu %dx%d\n", (void *)bd, (unsigned long)k, (unsigned long)packCount,
				!as3_gc_is_live(bd) ? "is not alive" : "has dead pixels", (unsigned long)bd->serial, (int)bd->width, (int)bd->height);
			abort();
		}
		uint32_t since = packFrame - bd->pack.seen;
		bd->pack.seen = packFrame;
		if (bd->gen != bd->pack.gen) {
			bd->pack.gen = bd->gen;
			bd->pack.idle = 0;
			bd->pack.never = false; /* new pixels: maybe few colours now */
			continue;
		}
		if (bd->pack.used) {
			/* read: packed it would be made again at once. Fear Less's 8.5 MB house, read every second frame and never
			   written, was packed and made again every two seconds, 75 ms each time (Azahar, 2026-12-17, @pack_used) */
			bd->pack.used = false;
			bd->pack.idle = 0;
			continue;
		}
		bd->pack.idle = (uint32_t)bd->pack.idle + since < 65535 ? (uint16_t)(bd->pack.idle + since) : 65535;
		uint32_t wait = (uint32_t)PACK_IDLE << (bd->pack.again < 6 ? bd->pack.again : 6);
		/* PACK_BUDGET pixels looked at a frame (one bitmap at least): a try that failed (more than 256
		   colours) was not counted, so one frame could scan every large idle bitmap (audit PF-15,
		   pack_now was 4 % of Snailiad's menu in Azahar's profile, 2026-11-26) */
		if (bd->pixels == NULL || (int64_t)bd->width * bd->height < PACK_MIN || bd->pack.never || bd->pack.keep || bd->pack.idle < wait || packedNow >= PACK_BUDGET ||
			bd->viewPixels != NULL || bd->gpuSurface || bd->gpuView || bd->gpuAuto || bd == Gpu_screen || bd->ctPending ||
			bd->disposed || bd->stereoTwin != NULL || bd == Stereo_left || bd == Stereo_right) {
			continue;
		}
		if (packedNow > 0 && packedNow + (uint32_t)(bd->width * bd->height) > PACK_BUDGET) {
			continue; /* a later frame */
		}
		packedNow += (uint32_t)(bd->width * bd->height);
		if (!pack_now(bd)) {
			bd->pack.never = true;
		}
	}
	packCursor = end;
}

#include "packed_fine.h"
#include "bitmap_store.h"
#include "bitmap_recipe.h"

uint32_t BitmapData_packAgain(void)
{
	uint32_t packed = 0;
	for (uint32_t k = 0; BitmapData_packing && k < packCount; k++) {
		BitmapData *bd = PACK_LIST(k);
		if (as3_gc_doomed(bd) || bd->pixels == NULL || bd->pack.old == NULL || bd->pack.oldGen != bd->gen || bd->viewPixels != NULL ||
			bd->gpuSurface || bd->gpuView || bd->gpuAuto || bd == Gpu_screen || bd->ctPending || bd->disposed || bd->pack.keep ||
			bd->stereoTwin != NULL || bd == Stereo_left || bd == Stereo_right || as3_gc_on_stack(bd, bd + 1) ||
			as3_gc_on_stack(bd->pixels, bd->pixels + (size_t)bd->width * (size_t)bd->height)) {
			continue;
		}
		uint32_t *px = !bd->pixelsShared && bd->gpuReadFrame == 0 && bd->gpuAlias == NULL ? bd->pixels : NULL, *old = bd->pack.old;
		bd->pack.old = NULL;
		pack_with(bd, old);
		as3_gc_drop(px); /* (else the collection takes it) */
		packed++;
	}
	return packed;
}

uint32_t BitmapData_packUrgent(void)
{
	/* pixels. The large ones first; smaller ones only when no larger one is left: 438 of the 439 pictures that Battle Panic had
	   made when its memory ended were below 256 KB each, 12 MB together, and none was packed (Azahar, 64 MB, 2026-12-23) */
	static const int32_t least[] = {65536, 16384, PACK_MIN, PACK_LISTED};
	enum { SIZES = sizeof least / sizeof *least };
	/* ... and no room for so many in a row: none for the rest either, and each is packed in vain first (1187 of Battle Panic's at each
	   step, a frame of 30 s: Azahar, 2026-12-24, @pack_in_vain). The next step makes room */
	enum { IN_VAIN = 8 };
	uint32_t packed = 0, inVain = 0;
	memset(BitmapData_urgentLeft, 0, sizeof BitmapData_urgentLeft);
	for (uint32_t at = 0, size = 0; BitmapData_packing && size < SIZES; at++) {
		if (at >= packCount || inVain >= IN_VAIN) {
			inVain = 0; /* the next size, when this one gave nothing */
			if (packed > 0) {
				break;
			}
			at = UINT32_MAX;
			size++;
			continue;
		}
		BitmapData *bd = PACK_LIST(at);
		if (as3_gc_doomed(bd) || bd->pixels == NULL || (int64_t)bd->width * bd->height < least[size] ||
			(size > 0 && (int64_t)bd->width * bd->height >= least[size - 1]) || bd->pack.urgentNo == bd->gen + 1 || bd->viewPixels != NULL || bd->gpuSurface ||
			bd->gpuView || bd->gpuAuto || bd == Gpu_screen || bd->ctPending || bd->disposed || bd->pack.keep || bd->stereoTwin != NULL ||
			bd == Stereo_left || bd == Stereo_right || (bd->embedName != NULL && bd->gen == bd->embedGen)) {
			continue; /* (the last: as in its file, Embed_letGo) */
		}
		if (as3_gc_on_stack(bd, bd + 1) || as3_gc_on_stack(bd->pixels, bd->pixels + (size_t)bd->width * (size_t)bd->height)) {
			BitmapData_urgentLeft[URGENT_IN_WORK]++;
			continue; /* the function that waits for memory works on it */
		}
		bd->pack.old = NULL;
		uint32_t *old = !bd->pixelsShared && bd->gpuReadFrame == 0 && bd->gpuAlias == NULL ? bd->pixels : NULL;
		uint32_t noSmaller = BitmapData_urgentLeft[URGENT_NO_SMALLER];
		if (!pack_fine(bd)) {
			inVain++;
			if (BitmapData_urgentLeft[URGENT_NO_SMALLER] > noSmaller) {
				bd->pack.urgentNo = bd->gen + 1; /* not looked at again until it is painted */
				inVain = 0;
			}
		} else {
			inVain = 0;
			packed++;
			BitmapData_sheets = BitmapData_sheets || size == 0;
			if (as3_gc_dropForRequest(old)) {
				break; /* one real fit, before another sheet or a new packing spare */
			}
			if (urgentSpare == NULL) {
				urgentSpare = as3_gc_try(URGENT_SPARE, true);
			}
		}
	}
	return packed;
}

/* the memory collector frees a BitmapData nobody references: its GPU texture goes as well */
static void bitmap_finalize(void *p)
{
	BitmapData *bd = p;
	if ((bd->gpu != NULL || bd->gpuHalf != NULL || bd->gpuSurface) && Gpu_releaseTexture != NULL) {
		Gpu_releaseTexture(bd);
	}
	pack_forget(bd);
	store_release(bd);
}

static void settle_drop(BitmapData *bd);
static bool covers(const BitmapData *bd, Rectangle r);

BitmapData *BitmapData_new(int32_t width, int32_t height, bool transparent, uint32_t fillColor)
{
	/* young (the nursery, as3gc.c): Kingdom makes ~14 bitmaps a frame and drops them (2026-11-27). The engine
	   keeps a new one only in the roots (globals, the GPU's command list) or in a block through the barrier */
	BitmapData *bd = as3_alloc_class_obj(sizeof *bd); /* (read by bitmapRefs) */
	bd->klass = &BitmapData_class; /* an object: `x is BitmapData`, bd.width read by name */
	BitmapData_ctor(bd, width, height, transparent, fillColor);
	return bd;
}

void BitmapData_ctor(BitmapData *bd, int32_t width, int32_t height, bool transparent, uint32_t fillColor)
{
	static bool registered;
	if (!registered) {
		registered = true;
		as3_gc_register_kind(&BitmapData_class); /* the collector's probe knows it from here, not by a Flash name */
	}
	if (width < 0) { width = 0; }
	if (height < 0) { height = 0; }
	/* Flash's bitmap size limits (Ruffle bitmap::is_size_valid, the modern ones): without them
	   32-bit width * height * 4 wraps and a small block is written past. A 0 side stays allowed
	   here (the engine makes empty pictures; Flash's AS3 constructor would refuse it). */
	if (width > 0 && height > 0 &&
		((uint64_t)width * (uint64_t)height > 0x20000000u || width > 0x666666 || height > 0x666666)) {
		as3_throw(as3_make_error("ArgumentError", "Error #2015: Invalid BitmapData.", 2015));
		return;
	}
	bd->width = width;
	bd->height = height;
	bd->transparent = transparent;
	bd->gpuSparse = -1;
	bd->stage3dFormat = 0;
	bd->stage3dMipmap = false;
	bd->embedName = NULL;
	bd->embedGen = 0;
	bd->texDirtyValid = false;
	static uint32_t serials;
	bd->serial = ++serials ? serials : ++serials; /* never 0 */
	as3_gc_set_finalizer(bd, bitmap_finalize);
	if (!transparent) {
		fillColor |= 0xFF000000u;
	}
	bd->pixels = NULL;
	bd->lazyColor = fillColor;	if (!BitmapData_lazyPixels) {
		BitmapData_pixelsNow(bd);
		return;
	}
	/* one colour everywhere, as after a fillRect over all of it: the GPU draws it as a fill, and a
	   whole fill, colour transform or copy from another such bitmap only changes the colour (lazy_*) */
	bd->solid = true;
	bd->solidColor = fillColor;
}

/* flash.h */
void BitmapData_changedIn(BitmapData *bd, uint32_t before, int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
	x0 = x0 > 0 ? x0 : 0, y0 = y0 > 0 ? y0 : 0;
	x1 = x1 < bd->width ? x1 : bd->width, y1 = y1 < bd->height ? y1 : bd->height;
	if (Flash_workOn) {
		work_wrote(bd, x0, y0, x1, y1);
	}
	if (bd->width > INT16_MAX || bd->height > INT16_MAX) {
		return;
	}
	if (x0 >= x1 || y0 >= y1) {
		x0 = y0 = x1 = y1 = 0; /* nothing, but its gen went on */
	}
	if (bd->allGen != 0 && bd->allGen - before - 1 < bd->gen - before) { /* changedAll since */
		x0 = y0 = 0, x1 = bd->width, y1 = bd->height;
	}
	if (before - bd->boxFrom <= bd->boxTo - bd->boxFrom && bd->boxTo != bd->boxFrom) { /* what is known goes on */
		if (bd->box[2] > bd->box[0] && x1 > x0) {
			x0 = x0 < bd->box[0] ? x0 : bd->box[0], y0 = y0 < bd->box[1] ? y0 : bd->box[1];
			x1 = x1 > bd->box[2] ? x1 : bd->box[2], y1 = y1 > bd->box[3] ? y1 : bd->box[3];
		} else if (x1 <= x0) {
			x0 = bd->box[0], y0 = bd->box[1], x1 = bd->box[2], y1 = bd->box[3];
		}
	} else {
		bd->boxFrom = before;
	}
	bd->box[0] = (int16_t)x0, bd->box[1] = (int16_t)y0, bd->box[2] = (int16_t)x1, bd->box[3] = (int16_t)y1;
	bd->boxTo = bd->gen;
}

void BitmapData_changedAll(BitmapData *bd)
{
	bd->allGen = bd->gen;
}

bool BitmapData_changedSince(const BitmapData *bd, uint32_t since, int32_t box[4])
{
	if (bd->boxTo != bd->gen || bd->boxFrom == bd->boxTo || since - bd->boxFrom > bd->boxTo - bd->boxFrom) {
		return false;
	}
	for (int i = 0; i < 4; i++) {
		box[i] = bd->box[i];
	}
	return true;
}

uint32_t *BitmapData_rewrite(BitmapData *bd)
{
	BITMAP_PIXELS(bd);
	settle_drop(bd);
	BITMAP_WRITTEN(bd); /* (no changedIn: all of it) */
	bd->solid = false;
	bd->copyFrom = 0;
	return bd->pixels;
}

/* the texture has all of it now: the next box begins here */
void BitmapData_boxSeen(BitmapData *bd)
{
	bd->boxFrom = bd->boxTo = bd->gen;
}

bool BitmapData_lazyPixels; /* flash.h: on in a game's run (platform/flash/main_3ds.c, host_main.c); the tests set it themselves */
void (*BitmapData_viewHook)(const BitmapData *bd);
void (*BitmapData_etcRead)(const BitmapData *bd, uint32_t *px);

/* Recycled large unshared pixel buffers from BitmapData.dispose() (safe even during
   incremental marking, when as3_gc_drop must wait). Flushed at BitmapData_flushDisposed(). */
#define PIXEL_RECYCLE_MAX 4
static uint32_t *recyclePx[PIXEL_RECYCLE_MAX];
static size_t recycleBytes[PIXEL_RECYCLE_MAX];

static uint32_t *recycle_take(size_t bytes)
{
	if (bytes < 65536u || bytes > 524288u) {
		return NULL;
	}
	for (int i = 0; i < PIXEL_RECYCLE_MAX; i++) {
		if (recyclePx[i] != NULL && recycleBytes[i] == bytes) {
			uint32_t *px = recyclePx[i];
			recyclePx[i] = NULL;
			recycleBytes[i] = 0;
			return px;
		}
	}
	return NULL;
}

static bool recycle_put(uint32_t *px, size_t bytes)
{
	if (px == NULL || bytes < 65536u || bytes > 524288u) {
		return false;
	}
	for (int i = 0; i < PIXEL_RECYCLE_MAX; i++) {
		if (recyclePx[i] == NULL) {
			recyclePx[i] = px;
			recycleBytes[i] = bytes;
			return true;
		}
	}
	return false;
}

/* flash.h */
bool NativePicture_roomFor(int32_t w, int32_t h)
{
	const size_t bytes = (size_t)(w > 0 ? w : 1) * (size_t)(h > 0 ? h : 1) * sizeof(uint32_t);
	return bytes < 65536u || as3_gc_room(bytes);
}

bool FlashWork_fails; /* flash.h */
uint32_t FlashWork_wholes; /* flash.h */
uint32_t FlashWork_blurred; /* flash.h */
void *FlashWork_take(FlashWork *w, size_t bytes)
{
	w->ofGc = false;
	w->p = FlashWork_fails || (as3_gc_failOver != 0 && bytes > as3_gc_failOver) ? NULL : malloc(bytes);
	if (w->p == NULL) {
		w->p = as3_gc_try(bytes, true);
		w->ofGc = w->p != NULL;
	}
	return w->p;
}

void FlashWork_give(FlashWork *w)
{
	if (w->ofGc) {
		as3_gc_drop(w->p);
	} else {
		free(w->p);
	}
	w->p = NULL;
}

/* flash.h BITMAP_PIXELS: the pixels made now, every one the fill colour */
uint32_t *BitmapData_pixelsNow(const BitmapData *cbd)
{
	BitmapData *bd = (BitmapData *)cbd; /* making them changes nothing the game can see */
	if (bd->away) {
		Embed_back(bd);
	}
	if (bd->pixels != NULL) {
		return bd->pixels;
	}
	int32_t width = bd->width, height = bd->height;
	/* young: ~400 KB a frame in Kingdom, old at birth they were a major collection every ~60 frames. Every store
	   of a pixel block into a bitmap: as3_store_ptr (it notes the place in an old bitmap) */
	size_t bytes = (size_t)(width ? width : 1) * (size_t)(height ? height : 1) * sizeof(uint32_t);
	uint32_t *px = recycle_take(bytes);
	if (px == NULL) {
		px = as3_alloc_atomic_young(bytes);
	}
	if (bd->etc != NULL) {
		BitmapData_etcRead(bd, px);
		bd->etc = NULL;
		as3_store_ptr(&bd->pixels, px);
		pack_note(bd);
		return px;
	}
	if (Flash_workOn && (bd->packed != NULL || (bd->viewPixels != NULL && bd->viewPacked))) {
		work_unpacked(bd, bd->packed != NULL && bd->pack.idle < 4 * PACK_IDLE);
	}
	if (bd->packed != NULL) {
		/* packed (flash.h): made again; needed again soon after packing, it waits longer next time */
		unpack_into(px, bd->packed, width, height);
		as3_store_ptr(&bd->pack.old, bd->packed); /* packed again as it is while these pixels do not change */
		bd->pack.oldGen = bd->gen;
		bd->packed = NULL;
		if (bd->pack.idle < 4 * PACK_IDLE && bd->pack.again < 255) {
			bd->pack.again++;
		}
		bd->pack.idle = 0;
		bd->pack.seen = packFrame;
		as3_store_ptr(&bd->pixels, px);
		pack_note(bd); /* one loaded packed (a palette image) is in no list yet */
		return px;
	}
	if (bd->viewPixels != NULL) {
		/* a view (flash.h): its part of the shared block, copied now */
		if (BitmapData_viewHook != NULL) {
			BitmapData_viewHook(bd);
		}
		if (bd->viewPacked) {
			PackedPixels p = Packed_open(bd->viewPixels, bd->viewStride);
			Packed_read(&p, bd->viewX, bd->viewY, width, height, px, width);
		} else {
			for (int32_t y = 0; y < height; y++)
				memcpy(px + (size_t)y * (size_t)width, bd->viewPixels + (size_t)(bd->viewY + y) * (size_t)bd->viewStride + (size_t)bd->viewX,
					(size_t)width * sizeof(uint32_t));
		}
		bd->viewPixels = NULL;
		bd->viewOf = NULL;
		bd->viewPacked = false;
	} else {
		if (BitmapData_viewHook != NULL && (size_t)width * (size_t)height >= 65536u) {
			BitmapData_viewHook(bd); /* diagnosis: a big one-colour bitmap gets its pixels */
		}
		uint32_t fill = bd->lazyColor;
		for (int32_t i = 0; i < width * height; i++)
			px[i] = fill;
	}
	as3_store_ptr(&bd->pixels, px);
	pack_note(bd);
	return px;
}

uint32_t BitmapData_smoothLooked;
uint32_t BitmapData_turnedLooked;

/* flash.h BITMAP_OWN: views look at bd's pixels, and bd is about to be written: bd gets a copy of its own,
   the views keep the block as it was */
void BitmapData_unshare(BitmapData *bd)
{
	bd->pixelsShared = false;
	if (bd->viewUnshares < 255) {
		bd->viewUnshares++;
	}
	if (bd->pixels == NULL) {
		return;
	}
	size_t n = (size_t)(bd->width ? bd->width : 1) * (size_t)(bd->height ? bd->height : 1);
	uint32_t *px = as3_alloc_atomic_young(n * sizeof(uint32_t));
	memcpy(px, bd->pixels, n * sizeof(uint32_t));
	as3_store_ptr(&bd->pixels, px); /* young: the place is noted in an old bitmap */
}

static void embed_live_named(const char *embedName, BitmapData *bd);
void BitmapData_fromEmbed(BitmapData *self, const char *embedName)
{
	const BitmapData *src = Embed_bitmapData(embedName);
	if (self == NULL || src == NULL) {
		return;
	}
	settle_drop(self); /* every pixel is replaced */
	self->width = src->width;
	self->height = src->height;
	self->transparent = src->transparent;
	/* src is new and nobody else's (Embed_bitmapData): its pixels are taken, not copied (a copy held the
	   image twice until the next collection: Snailiad's 3 MB tile sheet, 3DS out of memory) */
	self->pixelsShared = false; /* the views of the old pixels keep them */
	self->viewPixels = NULL;
	self->viewOf = NULL;
	self->viewPacked = false;
	self->packed = NULL;
	self->pack.old = NULL;
	if (src->packed != NULL) {
		/* a palette image (tools/port.py), loaded packed: it stays so */
		self->pixels = NULL;
		as3_store_ptr(&self->packed, src->packed);
		as3_store_ptr((void **)&self->packedOf, (void *)src->packedOf);
		self->gen++;
		self->solid = false;
		self->embedName = src->embedName;
		self->embedGen = self->gen;
		if (src->packedOf == NULL && as3_gc_enabled) {
			embed_live_named(embedName, self); /* src goes, self stays */
		}
		return;
	}
	as3_store_ptr(&self->pixels, BitmapData_pixelsNow(src));
	BITMAP_WRITTEN(self);
	self->embedName = src->embedName;
	self->embedGen = self->gen;
	self->solid = false;
	pack_note(self);
}

BitmapData *BitmapData_clone(const BitmapData *self)
{
	if (BITMAP_ONE_COLOUR(self) && !self->ctPending) { /* never used: the copy is only its colour as well */
		BitmapData *copy = BitmapData_new(self->width, self->height, self->transparent, self->lazyColor);
		Gpu_solidClone(self, copy);
		return copy;
	}
	BitmapData *unseen = recipe_clone(self);
	if (unseen != NULL) {
		return unseen;
	}
	if (self->ctPending) { /* (without one a packed picture or a view stays as it is: tests @pack_squares) */
		BITMAP_SETTLE(self);
	}
	if (Gpu_recording && Gpu_autoSurfaces && (self->gpuAlias != NULL || (self->gpuSurface && !Gpu_canRead((BitmapData *)self)))) {
		/* its picture is on the GPU, and what this frame draws into it cannot be played and read back now: the clone held the
		   picture of an earlier frame (@draw_orders). Else it is read, once: the canvas is the CPU's from then on (@canvas_read) */
		BitmapData *copy = BitmapData_new(self->width, self->height, self->transparent, 0);
		copy->aliasNever = true; /* (a clone is made to keep the picture) */
		BitmapData_copyPixels(copy, self, Rectangle_new(0, 0, self->width, self->height), Point_new(0, 0), false);
		return copy;
	}
	BITMAP_READ(self);
	if (self->away) {
		Embed_back((BitmapData *)self);
	}
	/* Reuse the existing viewPixels / pixelsShared copy-on-write mechanism: avoids duplicating
	   large read-only textures (e.g. Texture.uploadFromBitmapData's source.clone()) until either
	   side is written. */
	if (BitmapData_lazyPixels && self->width > 0 && self->height > 0 &&
		!self->gpuSurface && !self->gpuView && !self->gpuAuto && self->gpuAlias == NULL &&
		self != Gpu_screen && !(Stereo_twins && self->stereoTwin != NULL) &&
		self != Stereo_left && self != Stereo_right) {
		uint32_t *block = NULL;
		int32_t stride = 0, vx = 0, vy = 0;
		bool packedBlock = false;
		const BitmapData *of = self;
		if (self->pixels != NULL) {
			block = self->pixels, stride = self->width;
			((BitmapData *)self)->pixelsShared = true;
		} else if (self->packed != NULL) {
			block = self->packed, stride = self->width, packedBlock = true;
			packed_held(block);
		} else if (self->viewPixels != NULL) {
			block = self->viewPixels, stride = self->viewStride, vx = self->viewX, vy = self->viewY;
			packedBlock = self->viewPacked;
			of = self->viewOf;
		}
		if (block != NULL && of != NULL) {
			BitmapData *bd = BitmapData_new(self->width, self->height, self->transparent, 0);
			as3_store_ptr(&bd->viewPixels, block);
			as3_store_ptr((void **)&bd->viewOf, (void *)of);
			bd->viewStride = stride, bd->viewX = vx, bd->viewY = vy;
			bd->viewPacked = packedBlock;
			bd->solid = self->solid;
			bd->solidColor = self->solidColor;
			if (self->embedName != NULL && self->gen == self->embedGen) {
				bd->embedName = self->embedName;
				bd->embedGen = bd->gen;
			}
			view_note(bd);
			return bd;
		}
	}
	BitmapData *bd = BitmapData_new(self->width, self->height, self->transparent, 0);
	BITMAP_PIXELS(bd);
	BITMAP_SETTLE(self);
	memcpy(bd->pixels, self->pixels, (size_t)self->width * (size_t)self->height * sizeof(uint32_t));
	bd->solid = self->solid;
	bd->solidColor = self->solidColor;
	if (self->embedName != NULL && self->gen == self->embedGen) {
		bd->embedName = self->embedName;
		bd->embedGen = bd->gen;
	}
	return bd;
}


static void dispose_now(BitmapData *self)
{
	if (self->cpuPatch != NULL && self->cpuPatch->gpu != NULL && Gpu_releaseTexture != NULL) {
		Gpu_releaseTexture(self->cpuPatch); /* (the bitmap itself is the collector's) */
	}
	self->cpuPatch = NULL;
	if ((self->gpu != NULL || self->gpuHalf != NULL || self->gpuSurface) && Gpu_releaseTexture != NULL) {
		Gpu_releaseTexture(self);
	}
	/* the game may still hold the bitmap (Flash keeps a disposed BitmapData as an object):
	   it becomes an empty bitmap, its pixels are freed by the collector, the object itself
	   when nobody references it any more. An unshared large pixel block not referenced by
	   the GPU display list goes back at once via as3_gc_drop (avoids piling up disposed
	   MipmapGenerator/staging buffers inside a single loading frame).
	   One way with and without the collector (the tests' runs without it): two had come apart, and a disposed bitmap
	   kept its view or packed block there (T_DynBitmapData, T_EmbedShared, 2026-12-24) */
	uint32_t *oldPixels = !self->pixelsShared && self->gpuAlias == NULL ? self->pixels : NULL;
	const size_t oldBytes = (size_t)self->width * (size_t)self->height * sizeof(uint32_t);
	if (as3_gc_enabled && (self->gpuReadFrame != 0 || self->gpuSurface || self->gpuView || oldBytes < 16384u * sizeof(uint32_t))) {
		oldPixels = NULL; /* the collector's */
	}
	self->pixelsShared = false; /* the views of the old pixels keep them */
	self->viewPixels = NULL;
	self->viewOf = NULL;
	self->viewPacked = false;
	self->packed = NULL;
	self->etc = NULL;
	self->away = false;
	self->small = NULL;
	store_release(self);
	self->pixels = as3_alloc_atomic(sizeof(uint32_t));
	self->width = self->height = 0;
	BITMAP_WRITTEN(self);
	if (oldPixels == NULL) {
		return;
	}
	if (!as3_gc_enabled) {
		as3_free(oldPixels);
	} else if (!recycle_put(oldPixels, oldBytes)) {
		as3_gc_drop(oldPixels);
	}
}

/* bitmaps disposed while a GPU display list may still reference them are
   freed when the next frame starts (Gpu_beginFrame -> BitmapData_flushDisposed) */
static BitmapData **deferred;
static int deferredCount, deferredCap;

void BitmapData_flushDisposed(void)
{
	for (int i = 0; i < PIXEL_RECYCLE_MAX; i++) {
		recyclePx[i] = NULL;
		recycleBytes[i] = 0;
	}
	for (int i = 0; i < deferredCount; i++)
		dispose_now(deferred[i]);
	deferredCount = 0;
}

void BitmapData_dispose(BitmapData *self)
{
	if (self == NULL || self->disposed) {
		return;
	}
	if (self->inRecipes != NULL) {
		BitmapData_recipeSource(self);
	}
	self->recipe = NULL;
	self->recipeAt = 0;
	self->disposed = true;
	/* a Bitmap that shows it is empty now. Only one that was measured: the engine's own layers go several times a frame, and every
	   box of the stage was measured again each time, 2100 outlines a frame in Alter (T_HitBoxKept, 2026-12-24) */
	if (self->measured) {
		as3_shown(NULL);
	}
	/* one that no command recorded so far draws, draws into or has a texture of needs not wait: a game that makes its pictures in one
	   long frame, each through one it disposes, had all of those in memory at once (Battle Panic: 14 MB; test @dispose_at_once) */
	const bool unused = self->gpuReadFrame == 0 && self->gpu == NULL && self->gpuHalf == NULL && !self->gpuSurface && !self->gpuView && !self->gpuAuto &&
		self->gpuAlias == NULL && self->cpuPatch == NULL && self != Gpu_screen && self->stereoTwin == NULL && self != Stereo_left && self != Stereo_right &&
		!self->stageCanvas;
	if (Gpu_recording && !unused) {
		/* a GPU surface gives its video memory back at once: the next state's tile map needs it
		   in this very frame (the bitmap itself may still be in the display list, so it waits) */
		if (self->gpuSurface && Gpu_releaseTexture != NULL && !Gpu_seriesNext(self)) {
			Gpu_releaseTexture(self);
		}
		if (deferredCount == deferredCap) {
			deferredCap = deferredCap ? deferredCap * 2 : 32;
			/* as3_realloc, not realloc: the collector must see these bitmaps (malloc memory is not scanned) */
			deferred = as3_realloc(deferred, sizeof *deferred * (size_t)deferredCap);
			as3_gc_rescan_at_end((void *const *)&deferred); /* written without the barrier */
		}
		deferred[deferredCount++] = self;
		return;
	}
	dispose_now(self);
}

uint32_t BitmapData_getPixel32(const BitmapData *self, int32_t x, int32_t y)
{
	BITMAP_READ(self);
	/* a view or a packed bitmap with a pending colour transform as well: it read the pixel without the tint
	   its GPU draws have (code scan KS-62). Its pixels are made then (rare: a read of a tinted view) */
	if (self->pixels != NULL || self->ctPending) {
		BITMAP_SETTLE(self);
	}
	if (x < 0 || y < 0 || x >= self->width || y >= self->height) {
		return 0;
	}
	uint32_t p;
	if (self->away) {
		Embed_back((BitmapData *)self);
	}
	if (self->pixels != NULL) {
		p = self->pixels[y * self->width + x];
	} else if (self->viewPixels != NULL && self->viewPacked) {
		PackedPixels from = Packed_open(self->viewPixels, self->viewStride);
		p = Packed_at(&from, self->viewX + x, self->viewY + y);
	} else if (self->viewPixels != NULL) {
		p = self->viewPixels[(size_t)(self->viewY + y) * (size_t)self->viewStride + (size_t)(self->viewX + x)];
	} else if (self->packed != NULL) {
		PackedPixels from = Packed_open(self->packed, self->width);
		p = Packed_at(&from, x, y);
	} else {
		p = self->lazyColor; /* one colour: no pixels made */
	}
	/* Flash keeps a transparent bitmap's pixels premultiplied by alpha: a pixel of alpha 0 has no colour
	   left and reads back as 0 (pixels here are kept straight, so the colour is still there) */
	return self->transparent && (p >> 24) == 0 ? 0 : p;
}

uint32_t BitmapData_getPixel(const BitmapData *self, int32_t x, int32_t y)
{
	return BitmapData_getPixel32(self, x, y) & 0x00FFFFFFu;
}

void BitmapData_setPixel32(BitmapData *self, int32_t x, int32_t y, uint32_t color)
{
	Flash_workKind = FLASH_PROF_KINDS;
	const bool few = Gpu_recording && Gpu_pixelsFew(self);
	if (few && Gpu_setPixel(self, x, y, self->transparent ? color : (color | 0xFF000000u))) {
		return;
	}
	BITMAP_SETTLE(self);
	const uint32_t before = self->gen;
	BITMAP_WRITTEN(self);
	self->recGen += few ? self->gen - before : 0;
	BitmapData_changedIn(self, before, x, y, x + 1, y + 1);
	self->solid = false;
	if (x < 0 || y < 0 || x >= self->width || y >= self->height) {
		return;
	}
	if (!self->transparent) {
		color |= 0xFF000000u;
	}
	self->pixels[y * self->width + x] = color;
}

void BitmapData_setPixel(BitmapData *self, int32_t x, int32_t y, uint32_t color)
{
	/* (a transparent one keeps the alpha the pixel has: that must be read) */
	Flash_workKind = FLASH_PROF_KINDS;
	const bool few = Gpu_recording && !self->transparent && Gpu_pixelsFew(self);
	if (few && Gpu_setPixel(self, x, y, color | 0xFF000000u)) {
		return;
	}
	BITMAP_SETTLE(self);
	const uint32_t before = self->gen;
	BITMAP_WRITTEN(self);
	self->recGen += few ? self->gen - before : 0;
	BitmapData_changedIn(self, before, x, y, x + 1, y + 1);
	self->solid = false;
	if (x < 0 || y < 0 || x >= self->width || y >= self->height) {
		return;
	}
	uint32_t *p = &self->pixels[y * self->width + x];
	*p = (*p & 0xFF000000u) | (color & 0x00FFFFFFu);
}

/* Integer pixel bounds of a Flash rectangle (Flash rounds toward the pixel
   grid by truncation of the left/top edge). */
typedef struct IRect {
	int32_t x0, y0, x1, y1;
} IRect;

static IRect clip(Rectangle r, int32_t w, int32_t h)
{
	IRect c;
	c.x0 = (int32_t)as3_floor(r.x);
	c.y0 = (int32_t)as3_floor(r.y);
	c.x1 = (int32_t)as3_floor(r.x + r.width);
	c.y1 = (int32_t)as3_floor(r.y + r.height);
	if (c.x0 < 0) { c.x0 = 0; }
	if (c.y0 < 0) { c.y0 = 0; }
	if (c.x1 > w) { c.x1 = w; }
	if (c.y1 > h) { c.y1 = h; }
	return c;
}

/* flash.h: getPixels, setPixels, getVector, setVector (CLOP, Run 3, Fire Particles; 2026-12-23) */
static uint32_t *pixels_row(BitmapData *self, IRect r, int32_t y)
{
	return self->pixels + (size_t)y * (size_t)self->width + (size_t)r.x0;
}

static uint32_t bulk_order(const As3Bytes *b, uint32_t p)
{
	return as3_streq(b->endian, "littleEndian") ? p : (p << 24 | (p & 0xFF00u) << 8 | (p >> 8 & 0xFF00u) | p >> 24); /* (this machine is little-endian) */
}

void BitmapData_copyPixelsToByteArray(BitmapData *self, Rectangle rect, As3Bytes *data)
{
	BITMAP_READ(self);
	BITMAP_SETTLE(self);
	const IRect r = clip(rect, self->width, self->height);
	const int32_t w = r.x1 - r.x0, h = r.y1 - r.y0;
	if (w <= 0 || h <= 0) {
		return;
	}
	const uint32_t bytes = (uint32_t)w * 4u;
	if (data->length < data->position + bytes * (uint32_t)h) {
		As3Bytes_set_length(data, data->position + bytes * (uint32_t)h);
	}
	uint32_t *row = as3_alloc_atomic(bytes);
	for (int32_t y = r.y0; y < r.y1; y++) {
		const uint32_t *from = pixels_row(self, r, y);
		for (int32_t x = 0; x < w; x++) {
			row[x] = bulk_order(data, self->transparent && from[x] >> 24 == 0 ? 0 : from[x]); /* (BitmapData_getPixel32) */
		}
		As3Bytes_copyIn(data, data->position, row, bytes);
		data->position += bytes;
	}
}

As3Bytes *BitmapData_getPixels(BitmapData *self, Rectangle rect)
{
	As3Bytes *out = As3Bytes_new();
	BitmapData_copyPixelsToByteArray(self, rect, out);
	return out;
}

void BitmapData_setPixels(BitmapData *self, Rectangle rect, As3Bytes *bytes)
{
	const IRect r = clip(rect, self->width, self->height);
	const int32_t w = r.x1 - r.x0;
	if (w <= 0 || r.y1 <= r.y0) {
		return;
	}
	BITMAP_SETTLE(self);
	const uint32_t before = self->gen;
	BITMAP_WRITTEN(self);
	BitmapData_changedIn(self, before, r.x0, r.y0, r.x1, r.y1);
	self->solid = false;
	const uint32_t full = self->transparent ? 0 : 0xFF000000u;
	for (int32_t y = r.y0; y < r.y1; y++) {
		uint32_t *to = pixels_row(self, r, y);
		const uint32_t left = As3Bytes_get_bytesAvailable(bytes) / 4u;
		const uint32_t n = left < (uint32_t)w ? left : (uint32_t)w;
		As3Bytes_copyOut(bytes, bytes->position, to, n * 4u);
		bytes->position += n * 4u;
		for (uint32_t x = 0; x < n; x++) {
			to[x] = bulk_order(bytes, to[x]) | full;
		}
		if (n < (uint32_t)w) {
			(void)As3Bytes_readUnsignedInt(bytes); /* EOFError #2030, what was there is written */
			return;
		}
	}
}

As3List *BitmapData_getVector(BitmapData *self, Rectangle rect)
{
	BITMAP_READ(self);
	BITMAP_SETTLE(self);
	const IRect r = clip(rect, self->width, self->height);
	const int32_t w = r.x1 - r.x0, h = r.y1 - r.y0;
	if (w <= 0 || h <= 0) {
		return List_newUints();
	}
	As3List *out = List_filledUints(w * h, any_num(0));
	uint32_t i = 0;
	for (int32_t y = r.y0; y < r.y1; y++) {
		const uint32_t *from = pixels_row(self, r, y);
		for (int32_t x = 0; x < w; x++, i++) {
			List_set(out, (int32_t)i, any_num(self->transparent && from[x] >> 24 == 0 ? 0 : from[x]));
		}
	}
	return out;
}

void BitmapData_setVector(BitmapData *self, Rectangle rect, As3List *colors)
{
	const IRect r = clip(rect, self->width, self->height);
	const int32_t w = r.x1 - r.x0;
	if (w <= 0 || r.y1 <= r.y0) {
		return;
	}
	if ((uint64_t)colors->length < (uint64_t)w * (uint64_t)(r.y1 - r.y0)) {
		as3_throw(as3_make_error("RangeError", "Error #2006: The supplied index is out of bounds.", 2006));
	}
	BITMAP_SETTLE(self);
	const uint32_t before = self->gen;
	BITMAP_WRITTEN(self);
	BitmapData_changedIn(self, before, r.x0, r.y0, r.x1, r.y1);
	self->solid = false;
	const uint32_t full = self->transparent ? 0 : 0xFF000000u;
	uint32_t i = 0;
	for (int32_t y = r.y0; y < r.y1; y++) {
		uint32_t *to = pixels_row(self, r, y);
		for (int32_t x = 0; x < w; x++, i++) {
			to[x] = AS3_UINT(any_to_num(List_get(colors, (int32_t)i))) | full;
		}
	}
}

static void BitmapData_fillRect_impl(BitmapData *self, Rectangle rect, uint32_t color)
{
	BITMAP_PIXELS(self);
	/* already filled with exactly this colour everywhere: nothing changes */
	if (self->solid && rect.x <= 0 && rect.y <= 0 && rect.x + rect.width >= self->width && rect.y + rect.height >= self->height &&
		self->solidColor == (self->transparent ? color : (color | 0xFF000000u))) {
		return;
	}
	bool rows = BitmapData_rowsUniform(self);
	const uint32_t before = self->gen;
	BITMAP_WRITTEN(self);
	self->solid = rect.x <= 0 && rect.y <= 0 && rect.x + rect.width >= self->width && rect.y + rect.height >= self->height;
	self->solidColor = self->transparent ? color : (color | 0xFF000000u);
	IRect c = clip(rect, self->width, self->height);
	BitmapData_changedIn(self, before, c.x0, c.y0, c.x1, c.y1);
	if (!self->transparent) {
		color |= 0xFF000000u;
	}
	if (c.x0 >= c.x1 || c.y0 >= c.y1) {
		return;
	}
	if (c.x0 == 0 && c.x1 == self->width) {
		BitmapData_fillSpan(self->pixels + c.y0 * self->width, color, (c.y1 - c.y0) * self->width);
		if (rows) {
			self->rowsGen = self->gen + 1;
		}
		return;
	}
	for (int32_t y = c.y0; y < c.y1; y++)
		BitmapData_fillSpan(self->pixels + y * self->width + c.x0, color, c.x1 - c.x0);
}

/* Source-over composite of unpremultiplied colours.
   ADAPTATION: Flash composites premultiplied 8-bit values; results can
   differ by one step per channel for partially transparent pixels. */
/* x / d for d = 1..255 and x < 131588 (2^25 / 255), exactly: (x * ceil(2^25 / d)) >> 25 (Granlund-Montgomery;
   m * d - 2^25 < d, so the error x * (m * d - 2^25) / (d * 2^25) stays under 1 / d). The ARM11 has no divide:
   over()'s three divisions by oa a pixel were 3.3% of Kingdom's time on the 3DS, from text drawn into
   transparent bitmaps (__udivsi3 <- BitmapData_blendOver, azahar_profile.py 2026-11-27). Checked for every x and
   d by the tests (@blend_div). */
static uint32_t recip25[256];
static void recip25_init(void)
{
	for (uint32_t d = 1; d < 256; d++)
		recip25[d] = (uint32_t)(((1ull << 25) + d - 1) / d);
}
static inline uint32_t div_small(uint32_t x, uint32_t d)
{
	return (uint32_t)(((uint64_t)x * recip25[d]) >> 25);
}

uint32_t Flash_divSmall(uint32_t x, uint32_t d)
{
	if (recip25[1] == 0) {
		recip25_init();
	}
	return div_small(x, d);
}

/* x / 255 for x <= 65534, exactly (a product of two channels, or a mix of two by an alpha): shifts and adds; the compiler
   made a long multiplication of each "/ 255". Anodyne's fade draws a dozen layers of its title on the CPU, 70 ms a frame
   (3DS, 2026-12-03). Checked against the divide by the tests (@blend_same) */
static inline uint32_t div255(uint32_t x)
{
	return (x + 1 + (x >> 8)) >> 8;
}

static inline uint32_t over(uint32_t src, uint32_t dst, bool dstTransparent)
{
	uint32_t sa = src >> 24;
	if (sa == 255) {
		return src;
	}
	if (sa == 0) {
		return dst;
	}
	uint32_t da = dstTransparent ? (dst >> 24) : 255;
	if (da == 255) {
		/* opaque destination (the camera buffer): oa = 255 and
		   d*da*(255-sa)/255 = d*(255-sa) exactly, so the general formula
		   reduces to constant divisions -- same results, no runtime divide
		   (ARM11 has no divide instruction). Lanes as in the engine's
		   lume_blend_pixel: red/blue together, green apart. */
		uint32_t inv = 255 - sa;
		uint32_t rb = (src & 0x00FF00FFu) * sa + (dst & 0x00FF00FFu) * inv;
		uint32_t g = ((src >> 8) & 255) * sa + ((dst >> 8) & 255) * inv;
		rb = ((rb + 0x00010001u + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu; /* div255 of both lanes */
		return 0xFF000000u | rb | div255(g) << 8;
	}
	if (da == 0) {
		/* over nothing: oa = sa and each channel (s*sa)/sa = s, the source as it is, without the three divisions
		   (a text drawn into a cleared FlxText buffer: every pixel of it, 2026-12-10) */
		return src;
	}
	uint32_t oa = sa + da * (255 - sa) / 255;
	if (oa == 0) {
		return 0;
	}
	if (recip25[1] == 0) {
		recip25_init();
	}
	uint32_t ch[3];
	for (int i = 0; i < 3; i++) {
		uint32_t s = (src >> (16 - 8 * i)) & 255, d = (dst >> (16 - 8 * i)) & 255;
		uint32_t v = div_small(s * sa + d * da * (255 - sa) / 255, oa); /* (...) / oa */
		/* Flooring the alpha share can give 256 or 257 (two translucent whites, or a pale colour over a
		   soft shadow): clamping at 255 is exact here; subtracting v >> 8 left 256/257 and shifted them
		   into the neighbouring bytes (white became red 1, green 0). */
		ch[i] = v > 255 ? 255 : v;
	}
	return argb(dstTransparent ? oa : 255, ch[0], ch[1], ch[2]);
}

uint32_t BitmapData_blendOver(uint32_t src, uint32_t dst, bool dstTransparent)
{
	return over(src, dst, dstTransparent);
}

/* A large plain copy looks for the part where the two differ and writes only that: a canvas made anew each frame and copied whole into the
   one that is shown was uploaded whole, 1.5 MB and 52 ms a frame, for a few hundred dots (Waterlollies, Azahar, 2026-12-25; @copy_box).
   Two pictures that differ everywhere cost two pixels a row. force: what an opaque one has for alpha */
#define COPY_LOOKS_FROM (128 * 128) /* pixels; platform/3ds/gpu.c PART_LEAST */
static bool copy_changed(uint32_t *restrict d, const uint32_t *restrict s, int32_t w, uint32_t force, int32_t *left, int32_t *right)
{
	int32_t from = 0, to = w;
	while (from + 4 <= to && ((d[from] ^ (s[from] | force)) | (d[from + 1] ^ (s[from + 1] | force)) | (d[from + 2] ^ (s[from + 2] | force)) |
		(d[from + 3] ^ (s[from + 3] | force))) == 0) {
		from += 4;
	}
	while (from < to && d[from] == (s[from] | force)) {
		from++;
	}
	if (from == to) {
		return false;
	}
	while (d[to - 1] == (s[to - 1] | force)) {
		to--;
	}
	if (force == 0) {
		memcpy(d + from, s + from, (size_t)(to - from) * sizeof *d);
	} else {
		for (int32_t i = from; i < to; i++) {
			d[i] = s[i] | force;
		}
	}
	*left = from;
	*right = to;
	return true;
}

/* The most recent large copies, one changed span per row. No bitmap
   pointers are retained. A collision or a missed upload falls back to
   the rectangle covering all the changes. */
enum { COPY_ROWS = 1024, COPY_SLOTS = 2 };
typedef struct {
	uint32_t serial, before, after;
	int16_t x[COPY_ROWS][2];
} CopyRows;
static AS3_PLAIN CopyRows copyRows[COPY_SLOTS];

bool BitmapData_copyBand(const BitmapData *bd, uint32_t since, int32_t y, int32_t box[4])
{
	const CopyRows *rows = &copyRows[bd->serial % COPY_SLOTS];
	if (!bd->serial || rows->serial != bd->serial || rows->before != since || rows->after != bd->gen ||
		bd->height > COPY_ROWS || y < -7 || y >= bd->height + 8) {
		return false;
	}
	const int first = y < 0 ? 0 : y < bd->height ? y : bd->height - 1;
	const int end = y + 8 < bd->height ? y + 8 : bd->height;
	int l = bd->width, r = 0;
	for (int j = first; j < end; j++) {
		if (rows->x[j][1] > 0) {
			l = rows->x[j][0] < l ? rows->x[j][0] : l;
			r = rows->x[j][1] > r ? rows->x[j][1] : r;
		}
	}
	box[0] = l, box[2] = r;
	return true;
}

static void BitmapData_copyPixels_impl(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, bool mergeAlpha)
{
	BITMAP_PIXELS(self);
	BITMAP_PIXELS(source);
	const uint32_t before = self->gen;
	BITMAP_WRITTEN(self);
	const bool looks = !mergeAlpha && self != source && sourceRect.width * sourceRect.height >= COPY_LOOKS_FROM;
	if (!looks) {
		const IRect to = clip((Rectangle){destPoint.x - 1, destPoint.y - 1, sourceRect.width + 3, sourceRect.height + 3}, self->width, self->height);
		BitmapData_changedIn(self, before, to.x0, to.y0, to.x1, to.y1);
	}
	self->solid = false;
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx0;
	int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy0;
	/* the destination point is cut toward ZERO, as Flash does (int()): Flixel adds +-0.0000001 AWAY from
	   zero to every point it draws at (getScreenXY, FlxTilemap.draw) exactly so that this cut never
	   loses a pixel. as3_floor() turned the -0.0000001 of a map at x = 0 into -1: tilemapdemo's whole map
	   was drawn 1 px up and left (the edge pixels of its corner tiles missing), on the PC and the 3DS. */
	int32_t dx0 = (int32_t)trunc(destPoint.x), dy0 = (int32_t)trunc(destPoint.y);
	/* clip the copied area against both bitmaps once */
	if (sx0 < 0) { w += sx0; dx0 -= sx0; sx0 = 0; }
	if (sy0 < 0) { h += sy0; dy0 -= sy0; sy0 = 0; }
	if (dx0 < 0) { w += dx0; sx0 -= dx0; dx0 = 0; }
	if (dy0 < 0) { h += dy0; sy0 -= dy0; dy0 = 0; }
	if (sx0 + w > source->width) { w = source->width - sx0; }
	if (sy0 + h > source->height) { h = source->height - sy0; }
	if (dx0 + w > self->width) { w = self->width - dx0; }
	if (dy0 + h > self->height) { h = self->height - dy0; }
	if (w <= 0 || h <= 0) {
		if (looks) {
			BitmapData_changedIn(self, before, 0, 0, 0, 0);
		}
		return;
	}
	uint32_t force = source->transparent ? 0 : 0xFF000000u;
	/* a copy within one bitmap (Anodyne's glitch effect moves its camera buffer): the rows, and in one
	   row the pixels, go in the order that reads each source pixel before it is written over; down by
	   one row gave the first row four times (audit GFX-01, 2026-11-25) */
	bool same = self == source;
	if (!same && !mergeAlpha && w == self->width && h == self->height && BitmapData_rowsUniform(source)) {
		self->rowsGen = self->gen + 1; /* (the writing below raises gen no more) */
	}
	if (looks) {
		int32_t left = w, right = 0, top = h, low = 0;
		CopyRows *rows = NULL;
		if (self->height <= COPY_ROWS && self->width <= INT16_MAX && self->serial &&
			self->gen == before + 1 && self->allGen != self->gen) {
			rows = &copyRows[self->serial % COPY_SLOTS];
			rows->serial = self->serial, rows->before = before, rows->after = self->gen;
			memset(rows->x, 0, (size_t)self->height * sizeof rows->x[0]);
		}
		for (int32_t j = 0; j < h; j++) {
			int32_t first = w, end = 0;
			if (copy_changed(&self->pixels[(dy0 + j) * self->width + dx0], &source->pixels[(sy0 + j) * source->width + sx0], w,
				self->transparent ? force : 0xFF000000u, &first, &end)) {
				if (rows != NULL) {
					rows->x[dy0 + j][0] = (int16_t)(dx0 + first);
					rows->x[dy0 + j][1] = (int16_t)(dx0 + end);
				}
				left = first < left ? first : left;
				right = end > right ? end : right;
				top = j < top ? j : top;
				low = j + 1;
			}
		}
		if (low > 0) {
			BitmapData_changedIn(self, before, dx0 + left, dy0 + top, dx0 + right, dy0 + low);
		} else {
			BitmapData_changedIn(self, before, 0, 0, 0, 0);
		}
		return;
	}
	bool upward = same && dy0 > sy0, leftward = same && dy0 == sy0 && dx0 > sx0;
	for (int32_t jj = 0; jj < h; jj++) {
		int32_t j = upward ? h - 1 - jj : jj;
		const uint32_t *srow = &source->pixels[(sy0 + j) * source->width + sx0];
		uint32_t *drow = &self->pixels[(dy0 + j) * self->width + dx0];
		if (!mergeAlpha) {
			if (self->transparent && !force) {
				memmove(drow, srow, (size_t)w * sizeof(uint32_t));
			} else if (leftward) {
				for (int32_t i = w - 1; i >= 0; i--)
					drow[i] = srow[i] | 0xFF000000u; /* (an opaque source or target) */
			} else {
				int32_t i = 0;
				for (; !same && i + 4 <= w; i += 4) { /* (within one bitmap the rows may overlap: one after the other) */
					uint32_t p0 = srow[i], p1 = srow[i + 1], p2 = srow[i + 2], p3 = srow[i + 3];
					drow[i] = p0 | 0xFF000000u, drow[i + 1] = p1 | 0xFF000000u;
					drow[i + 2] = p2 | 0xFF000000u, drow[i + 3] = p3 | 0xFF000000u;
				}
				for (; i < w; i++)
					drow[i] = srow[i] | 0xFF000000u;
			}
			continue;
		}
		for (int32_t ii = 0; ii < w; ii++) {
			int32_t i = leftward ? w - 1 - ii : ii;
			uint32_t sp = srow[i] | force;
			uint32_t sa = sp >> 24;
			if (sa == 255) {
				drow[i] = sp;
			} else if (sa != 0) {
				drow[i] = over(sp, drow[i], self->transparent);
			}
		}
	}
}

static inline uint32_t apply_ct(uint32_t c, const ColorTransform *t)
{
	uint32_t a = c >> 24, r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
	return argb(flash_clamp255(a * t->alphaMultiplier + t->alphaOffset), flash_clamp255(r * t->redMultiplier + t->redOffset),
		flash_clamp255(g * t->greenMultiplier + t->greenOffset), flash_clamp255(b * t->blueMultiplier + t->blueOffset));
}

/* a colour transform for many pixels: a table for each channel, the same values (flash_clamp255) */
typedef struct CtRun {
	const ColorTransform *t; /* NULL: none */
	bool table;
	uint8_t lut[4][256];
} CtRun;

static void ct_run(CtRun *r, const ColorTransform *t, Number pixels)
{
	r->t = t;
	r->table = t != NULL && pixels >= 512;
	if (!r->table) {
		return;
	}
	const Number mul[4] = {t->alphaMultiplier, t->redMultiplier, t->greenMultiplier, t->blueMultiplier};
	const Number off[4] = {t->alphaOffset, t->redOffset, t->greenOffset, t->blueOffset};
	for (int k = 0; k < 4; k++) {
		for (int v = 0; v < 256; v++) {
			r->lut[k][v] = (uint8_t)flash_clamp255(v * mul[k] + off[k]);
		}
	}
}

static inline uint32_t ct_pixel(const CtRun *r, uint32_t p)
{
	if (r->table) {
		return (uint32_t)r->lut[0][p >> 24] << 24 | (uint32_t)r->lut[1][(p >> 16) & 255] << 16 | (uint32_t)r->lut[2][(p >> 8) & 255] << 8 |
			r->lut[3][p & 255];
	}
	return r->t != NULL ? apply_ct(p, r->t) : p;
}

static void BitmapData_colorTransform_impl(BitmapData *self, Rectangle rect, const ColorTransform *colorTransform)
{
	BITMAP_PIXELS(self);
	BITMAP_WRITTEN(self);
	self->solid = false;
	IRect c = clip(rect, self->width, self->height);
	/* Per-channel lookup tables: each 8-bit input maps to one output, so the
	   result is identical to evaluating the transform per pixel. */
	uint8_t lut[4][256];
	const Number mul[4] = {colorTransform->alphaMultiplier, colorTransform->redMultiplier, colorTransform->greenMultiplier, colorTransform->blueMultiplier};
	const Number off[4] = {colorTransform->alphaOffset, colorTransform->redOffset, colorTransform->greenOffset, colorTransform->blueOffset};
	/* fewer pixels than table entries: each channel computed as the table would compute it (the same values).
	   Kingdom transforms ~12 one-pixel bitmaps a frame: 1024 table entries each, ~0.7 ms a frame on the 3DS
	   (runtime.log drawing by site, 2026-11-27) */
	if ((int64_t)(c.x1 - c.x0) * (int64_t)(c.y1 - c.y0) < 256) {
		for (int32_t y = c.y0; y < c.y1; y++) {
			uint32_t *row = &self->pixels[y * self->width];
			for (int32_t x = c.x0; x < c.x1; x++) {
				uint32_t p = row[x], q = 0;
				if (self->transparent && p >> 24 == 0) {
					row[x] = 0; /* (Flash Player 32: also under an alphaOffset, T_ClearTint) */
					continue;
				}
				for (int k = 0; k < 4; k++) {
					int sh = 24 - 8 * k;
					q |= (uint32_t)(uint8_t)flash_clamp255(((p >> sh) & 255) * mul[k] + off[k]) << sh;
				}
				row[x] = self->transparent ? q : (q | 0xFF000000u);
			}
		}
		return;
	}
	for (int k = 0; k < 4; k++)
		for (int v = 0; v < 256; v++)
			lut[k][v] = (uint8_t)flash_clamp255(v * mul[k] + off[k]);
	for (int32_t y = c.y0; y < c.y1; y++) {
		uint32_t *row = &self->pixels[y * self->width];
		for (int32_t x = c.x0; x < c.x1; x++) {
			uint32_t p = row[x];
			if (self->transparent && p >> 24 == 0) {
				row[x] = 0;
				continue;
			}
			p = (uint32_t)lut[0][p >> 24] << 24 | (uint32_t)lut[1][(p >> 16) & 255] << 16 | (uint32_t)lut[2][(p >> 8) & 255] << 8 | lut[3][p & 255];
			row[x] = self->transparent ? p : (p | 0xFF000000u);
		}
	}
}

NativeBlendMode BlendMode_fromString(const char *blend)
{
	if (blend == NULL || as3_streq(blend, "normal")) {
		return BLEND_NORMAL;
	}
	if (as3_streq(blend, "multiply")) {
		return BLEND_MULTIPLY;
	}
	if (as3_streq(blend, "screen")) {
		return BLEND_SCREEN;
	}
	if (as3_streq(blend, "add")) {
		return BLEND_ADD;
	}
	if (as3_streq(blend, "overlay")) {
		return BLEND_OVERLAY;
	}
	if (as3_streq(blend, "hardlight")) {
		return BLEND_HARDLIGHT;
	}
	if (as3_streq(blend, "lighten")) {
		return BLEND_LIGHTEN;
	}
	if (as3_streq(blend, "darken")) {
		return BLEND_DARKEN;
	}
	if (as3_streq(blend, "difference")) {
		return BLEND_DIFFERENCE;
	}
	if (as3_streq(blend, "subtract")) {
		return BLEND_SUBTRACT;
	}
	if (as3_streq(blend, "invert")) {
		return BLEND_INVERT;
	}
	if (as3_streq(blend, "alpha")) {
		return BLEND_ALPHA;
	}
	if (as3_streq(blend, "erase")) {
		return BLEND_ERASE;
	}
	return BLEND_NORMAL; /* "normal", "layer" (a layer is the same in BitmapData.draw), "shader" */
}

static inline uint32_t blend_channel(NativeBlendMode mode, uint32_t s, uint32_t d)
{
	switch (mode) {
	case BLEND_MULTIPLY: return div255(s * d);
	case BLEND_SCREEN: return 255 - div255((255 - s) * (255 - d));
	case BLEND_ADD: return s + d > 255 ? 255 : s + d;
	case BLEND_OVERLAY: return d < 128 ? div255(2 * s * d) : 255 - div255(2 * (255 - s) * (255 - d));
	case BLEND_HARDLIGHT: return s < 128 ? div255(2 * s * d) : 255 - div255(2 * (255 - s) * (255 - d));
	case BLEND_LIGHTEN: return s > d ? s : d;
	case BLEND_DARKEN: return s < d ? s : d;
	case BLEND_DIFFERENCE: return s > d ? s - d : d - s;
	case BLEND_SUBTRACT: return d > s ? d - s : 0;
	case BLEND_INVERT: return 255 - d;
	default: return s;
	}
}

/* ADAPTATION: separable blend then source-over, as in the W3C compositing
   model that Flash's blend modes follow. */
static inline uint32_t blend(NativeBlendMode mode, uint32_t src, uint32_t dst, bool dstTransparent)
{
	if (mode == BLEND_NORMAL) {
		return over(src, dst, dstTransparent);
	}
	if (mode == BLEND_REPLACE) {
		return dstTransparent ? src : (src | 0xFF000000u);
	}
	uint32_t sa = src >> 24;
	if (mode == BLEND_ALPHA || mode == BLEND_ERASE) {
		/* only the destination's alpha changes; an opaque bitmap has none to change (Flash) */
		if (!dstTransparent) {
			return dst;
		}
		uint32_t f = mode == BLEND_ALPHA ? sa : 255 - sa;
		return (((dst >> 24) * f / 255) << 24) | (dst & 0xFFFFFFu);
	}
	if (sa == 0) {
		return dst;
	}
	uint32_t da = dstTransparent ? (dst >> 24) : 255;
	uint32_t mixed = 0;
	if (mode == BLEND_ADD || mode == BLEND_SUBTRACT) {
		/* the premultiplied colours are added or taken away, and the alphas added: Flash Player 32 (T_FilterBlend, 2026-12-24) */
		uint32_t oa = sa + da > 255 ? 255 : sa + da;
		for (int shift = 0; shift < 24; shift += 8) {
			uint32_t s = ((src >> shift) & 255) * sa, d = ((dst >> shift) & 255) * da;
			uint32_t v = mode == BLEND_ADD ? s + d : d > s ? d - s : 0;
			v = oa == 255 ? (v >= 65025 ? 255 : div255(v)) : v / oa;
			mixed |= (v > 255 ? 255 : v) << shift;
		}
		return oa << 24 | mixed;
	}
	if (da == 255) {
		/* opaque destination: c = (s*0 + b*255)/255 = b exactly */
		uint32_t sr = (src >> 16) & 255, sg = (src >> 8) & 255, sb = src & 255;
		uint32_t dr = (dst >> 16) & 255, dg = (dst >> 8) & 255, db = dst & 255;
		mixed = blend_channel(mode, sr, dr) << 16 | blend_channel(mode, sg, dg) << 8 | blend_channel(mode, sb, db);
		return over((sa << 24) | mixed, dst, dstTransparent);
	}
	for (int i = 0; i < 3; i++) {
		int shift = 16 - 8 * i;
		uint32_t s = (src >> shift) & 255, d = (dst >> shift) & 255;
		uint32_t b = blend_channel(mode, s, d);
		if (mode == BLEND_INVERT) {
			s = 255; /* the source counts with its alpha alone: white where nothing is below */
		}
		uint32_t c = div255(s * (255 - da) + b * da);
		mixed |= c << shift;
	}
	return over((sa << 24) | mixed, dst, dstTransparent);
}

/* one row in one mode without a colour transform: a loop for each common mode, so that the mode is not looked up for
   each channel of each pixel */
static void blend_row(NativeBlendMode mode, uint32_t *d, const uint32_t *s, int32_t n, uint32_t force, bool dstTransparent)
{
#define ROW(MODE) \
	for (int32_t i = 0; i < n; i++) \
		d[i] = blend(MODE, s[i] | force, d[i], dstTransparent); \
	break
	switch (mode) {
	case BLEND_MULTIPLY: ROW(BLEND_MULTIPLY);
	case BLEND_SCREEN: ROW(BLEND_SCREEN);
	case BLEND_ADD: ROW(BLEND_ADD);
	case BLEND_OVERLAY: ROW(BLEND_OVERLAY);
	default: ROW(mode);
	}
#undef ROW
}

static void BitmapData_draw_impl(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, NativeBlendMode mode, const Rectangle *clipRect, bool smoothing);

void BitmapData_drawPixels(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, const char *blendMode, const Rectangle *clipRect, bool smoothing)
{
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(self);
	BitmapData_draw_impl(self, source, matrix, colorTransform, BlendMode_fromString(blendMode), clipRect, smoothing);
}

void BitmapData_drawReplacePixels(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, const Rectangle *clipRect, bool smoothing)
{
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(self);
	BitmapData_draw_impl(self, source, matrix, colorTransform, BLEND_REPLACE, clipRect, smoothing);
}

/* the source at (x, y) in pixel-centre coordinates (pixel i covers i..i+1, its centre is i + 0.5,
   so x = i is exactly pixel i), bilinear; pixels outside are transparent. Interpolated with the
   colours weighted by alpha (premultiplied), as the GPU's filtering of premultiplied texels */
static uint32_t sample_bilinear(const BitmapData *src, Number x, Number y)
{
	int32_t x0 = (int32_t)as3_floor(x), y0 = (int32_t)as3_floor(y);
	Number wx = x - x0, wy = y - y0;
	Number acc[4] = {0, 0, 0, 0};
	for (int k = 0; k < 4; k++) {
		int32_t sx = x0 + (k & 1), sy = y0 + (k >> 1);
		if (sx < 0 || sy < 0 || sx >= src->width || sy >= src->height) {
			continue;
		}
		uint32_t p = src->pixels[sy * src->width + sx];
		Number a = src->transparent ? (p >> 24) : 255;
		Number w = ((k & 1) ? wx : 1 - wx) * ((k >> 1) ? wy : 1 - wy) * a;
		acc[0] += w;
		acc[1] += w * ((p >> 16) & 255);
		acc[2] += w * ((p >> 8) & 255);
		acc[3] += w * (p & 255);
	}
	if (acc[0] <= 0) {
		return 0;
	}
	uint32_t a = (uint32_t)(acc[0] + 0.5), r = (uint32_t)(acc[1] / acc[0] + 0.5), g = (uint32_t)(acc[2] / acc[0] + 0.5),
		b = (uint32_t)(acc[3] / acc[0] + 0.5);
	a = a > 255 ? 255 : a, r = r > 255 ? 255 : r, g = g > 255 ? 255 : g, b = b > 255 ? 255 : b;
	return a << 24 | r << 16 | g << 8 | b;
}

/* one source pixel over the target in normal mode without a colour transform: most pixels are opaque or empty.
   blend() worked out the mode for each one: the mirrored half of a sprite sheet (Flixel's addBitmap with Reverse,
   every game at every load) took 0.4 us a pixel, 200 ms at KingdomGen's start (3DS, 2026-12-03) */
static inline void draw_over(uint32_t *d, uint32_t sp, bool dstTransparent)
{
	uint32_t a = sp >> 24;
	if (a == 255) {
		*d = sp;
	} else if (a != 0) {
		*d = over(sp, *d, dstTransparent);
	}
}

/* 2^32 / d minus a small margin (underestimates, so div_by's +1 correction makes it exact), for d up
   65025 without a divide: a 17-bit normalised seed from 128 table entries, one Newton step, and a
   4-step safety margin. Replaces a runtime 0xFFFFFFFF / d in the alpha bilinear path (the 3DS ARM11
   has no divide instruction). */
static uint32_t recip_seed[256];
static bool recip_seed_ready = false;
static inline int bitlen32(uint32_t x)
{
	int b = 0;
	if (x >= 0x10000u) { x >>= 16; b += 16; }
	if (x >= 0x100u) { x >>= 8; b += 8; }
	if (x >= 0x10u) { x >>= 4; b += 4; }
	if (x >= 4u) { x >>= 2; b += 2; }
	if (x >= 2u) { x >>= 1; b += 1; }
	return b;
}
static inline uint32_t recip32_fast(uint32_t d)
{
	if (d <= 1) {
		return 0xFFFFFFFFu;
	}
	if (!recip_seed_ready) {
		for (uint32_t i = 128; i < 256; i++) {
			recip_seed[i] = (uint32_t)(0x80000000ull / ((uint64_t)(i << 8) + 128u));
		}
		recip_seed_ready = true;
	}
	int b = bitlen32(d);
	if (b > 15) {
		return 0xFFFFFFFFu / d;
	}
	int sh = 15 - b;
	uint32_t D = d << sh;
	uint32_t R = recip_seed[D >> 8];
	uint32_t prod = D * R;
	uint32_t R2;
	if (prod <= 0x80000000u) {
		uint32_t c = 0x80000000u - prod;
		R2 = R + (uint32_t)(((uint64_t)R * c) >> 31);
	} else {
		uint32_t c = prod - 0x80000000u;
		uint32_t dec = (uint32_t)(((uint64_t)R * c) >> 31);
		R2 = R > dec ? R - dec : 0;
	}
	R2 = R2 > 4 ? R2 - 4 : 0;
	return R2 << (sh + 1);
}

/* n / d rounded down, inv = 0xFFFFFFFF / d: the ARM11 has no divide instruction, three channels share one division.
   n < 2^32: n * inv >> 32 is the quotient or one less */
static inline uint32_t div_by(uint32_t n, uint32_t d, uint32_t inv)
{
	uint32_t q = (uint32_t)(((uint64_t)n * inv) >> 32);
	return n - q * d >= d ? q + 1 : q;
}

static inline bool ct_is_identity(const ColorTransform *t)
{
	return t->redMultiplier == 1 && t->greenMultiplier == 1 && t->blueMultiplier == 1 && t->alphaMultiplier == 1 &&
		t->redOffset == 0 && t->greenOffset == 0 && t->blueOffset == 0 && t->alphaOffset == 0;
}

/* the columns lo..hi of a row where at + step * column is inside -1 .. size */
static void turned_span(Number at, Number step, int32_t size, int32_t *lo, int32_t *hi)
{
	if (fabs(step) < 1e-9) {
		if (at <= -1 || at >= size) {
			*hi = *lo;
		}
		return;
	}
	Number from = (-1 - at) / step, to = (size - at) / step;
	if (from > to) {
		const Number swap = from;
		from = to, to = swap;
	}
	/* (a column more at each end: the loop looks itself) */
	if (from - 1 > *lo) {
		*lo = from - 1 >= *hi ? *hi : (int32_t)(from - 1);
	}
	if (to + 2 < *hi) {
		*hi = to + 2 <= *lo ? *lo : (int32_t)(to + 2);
	}
}

/* the four pixels round a place; u, v: how far it is from the first, in 32 bits. 0: nothing to see */
static inline uint32_t turned_mix(uint32_t p00, uint32_t p10, uint32_t p01, uint32_t p11, uint32_t any, uint32_t all, uint32_t u, uint32_t v)
{
	if (any != all || all >> 24 != 255) {
		const uint32_t wx = u >> 24, wy = v >> 24;
		const uint32_t w11 = wx * wy, w10 = (wx << 8) - w11, w01 = (wy << 8) - w11, w00 = 65536 - w10 - w01 - w11; /* sum = 65536 */
		if (all >> 24 == 255) {
			const uint32_t r = ((p00 >> 16) & 255) * w00 + ((p10 >> 16) & 255) * w10 + ((p01 >> 16) & 255) * w01 + ((p11 >> 16) & 255) * w11;
			const uint32_t g = ((p00 >> 8) & 255) * w00 + ((p10 >> 8) & 255) * w10 + ((p01 >> 8) & 255) * w01 + ((p11 >> 8) & 255) * w11;
			const uint32_t b = (p00 & 255) * w00 + (p10 & 255) * w10 + (p01 & 255) * w01 + (p11 & 255) * w11;
			return 0xFF000000u | ((r + 32768) >> 16) << 16 | ((g + 32768) >> 16) << 8 | (b + 32768) >> 16;
		} else {
			/* the colours weighted by their alpha */
			const uint32_t k00 = ((p00 >> 24) * w00) >> 8, k10 = ((p10 >> 24) * w10) >> 8, k01 = ((p01 >> 24) * w01) >> 8, k11 = ((p11 >> 24) * w11) >> 8;
			const uint32_t aw = k00 + k10 + k01 + k11; /* alpha * 256 */
			if (aw < 128) {
				return 0; /* less than half a step */
			}
			const uint32_t half = aw >> 1, by = recip32_fast(aw);
			const uint32_t r = div_by(((p00 >> 16) & 255) * k00 + ((p10 >> 16) & 255) * k10 + ((p01 >> 16) & 255) * k01 + ((p11 >> 16) & 255) * k11 + half, aw, by);
			const uint32_t g = div_by(((p00 >> 8) & 255) * k00 + ((p10 >> 8) & 255) * k10 + ((p01 >> 8) & 255) * k01 + ((p11 >> 8) & 255) * k11 + half, aw, by);
			const uint32_t b = div_by((p00 & 255) * k00 + (p10 & 255) * k10 + (p01 & 255) * k01 + (p11 & 255) * k11 + half, aw, by);
			return ((aw + 128) >> 8) << 24 | (r > 255 ? 255 : r) << 16 | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b);
		}
	}
	return p00;
}
static inline void turned_put(uint32_t *d, uint32_t sp, const CtRun *ct, NativeBlendMode mode, bool intoAlpha)
{
	if (ct->t != NULL) {
		sp = ct_pixel(ct, sp);
	}
	if (mode == BLEND_NORMAL) {
		draw_over(d, sp, intoAlpha);
	} else {
		*d = blend(mode, sp, *d, intoAlpha);
	}
}

/* A turned, smoothed draw: sample_bilinear for each pixel in whole numbers (places of 32.32 bits, weights of 8), and only the pixels of a
   row that the source reaches. In doubles Hack Slash Crawl's turned pieces of its creatures, drawn into their sheets, and Happy Wheels'
   backdrops were a third of the time of their loading (Azahar, 2026-12-23; T: @draw_turned) */
#define TURNED_INSIDE(x) (u + du * ((x) - from) >= 0 && u + du * ((x) - from) < endU && v + dv * ((x) - from) >= 0 && v + dv * ((x) - from) < endV)
static bool draw_turned(BitmapData *self, const BitmapData *source, const Matrix *m, const Matrix *inv, IRect c, const CtRun *ct, NativeBlendMode mode)
{
	enum { FAR = 16384 }; /* a step of more source pixels than this: not here */
	if (mode == BLEND_REPLACE || !(fabs(inv->a) < FAR && fabs(inv->b) < FAR && fabs(inv->c) < FAR && fabs(inv->d) < FAR) || source->width > FAR ||
		source->height > FAR) {
		return false;
	}
	const Number one = 4294967296.0;
	const int64_t du = (int64_t)floor(inv->a * one + 0.5), dv = (int64_t)floor(inv->b * one + 0.5);
	const int32_t W = source->width, H = source->height;
	const uint32_t force = source->transparent ? 0 : 0xFF000000u;
	const bool intoAlpha = self->transparent;
	for (int32_t y = c.y0; y < c.y1; y++) {
		const Number px = 0.5 - m->tx, py = y + 0.5 - m->ty;
		const Number u0 = inv->a * px + inv->c * py - 0.5, v0 = inv->b * px + inv->d * py - 0.5;
		int32_t from = c.x0, to = c.x1;
		turned_span(u0, inv->a, W, &from, &to);
		turned_span(v0, inv->b, H, &from, &to);
		if (from >= to) {
			continue;
		}
		int64_t u = (int64_t)floor((u0 + inv->a * from) * one), v = (int64_t)floor((v0 + inv->b * from) * one);
		uint32_t *d = &self->pixels[(size_t)y * (size_t)self->width + (size_t)from];
		/* from in0 to in1 all four pixels are inside the source: no place is asked about, and the empty ones, half of all in Battle
		   Panic's 64,000 turned draws, are passed at once (2026-12-24). The places go one way along the row: when both ends are inside,
		   all between them are */
		const int64_t endU = (int64_t)(W - 1) << 32, endV = (int64_t)(H - 1) << 32;
		int32_t in0 = from, in1 = to;
		turned_span(u0 - 1, inv->a, W - 2, &in0, &in1);
		turned_span(v0 - 1, inv->b, H - 2, &in0, &in1);
		while (in0 < in1 && !TURNED_INSIDE(in0)) { in0++; }
		while (in1 > in0 && !TURNED_INSIDE(in1 - 1)) { in1--; }
		for (int32_t x = from; x < to; x++, d++, u += du, v += dv) {
			if (x == in0 && in1 > in0) {
				for (; x < in1; x++, d++, u += du, v += dv) {
					const uint32_t *at = source->pixels + (ptrdiff_t)(int32_t)(v >> 32) * W + (int32_t)(u >> 32);
					const uint32_t p00 = at[0] | force, p10 = at[1] | force, p01 = at[W] | force, p11 = at[W + 1] | force;
					const uint32_t any = p00 | p10 | p01 | p11;
					if (any >> 24 == 0) {
						continue;
					}
					const uint32_t sp = turned_mix(p00, p10, p01, p11, any, p00 & p10 & p01 & p11, (uint32_t)u, (uint32_t)v);
					if (sp >> 24 != 0) {
						turned_put(d, sp, ct, mode, intoAlpha);
					}
				}
				if (x >= to) {
					break;
				}
			}
			const int32_t x0 = (int32_t)(u >> 32), y0 = (int32_t)(v >> 32);
			if (x0 < -1 || y0 < -1 || x0 >= W || y0 >= H) {
				continue;
			}
			if (source->piece) { /* a pixel whose middle is in it is all its own: the next tile has the others */
				const int32_t midX = (int32_t)((u + (1LL << 31)) >> 32), midY = (int32_t)((v + (1LL << 31)) >> 32);
				if (midX < 0 || midY < 0 || midX >= W || midY >= H) {
					continue;
				}
				const int32_t l = x0 < 0 ? 0 : x0, r = x0 + 1 < W ? x0 + 1 : W - 1;
				const uint32_t *upper = source->pixels + (size_t)(y0 < 0 ? 0 : y0) * (size_t)W, *lower = source->pixels + (size_t)(y0 + 1 < H ? y0 + 1 : H - 1) * (size_t)W;
				const uint32_t a = upper[l] | force, b = upper[r] | force, e = lower[l] | force, f = lower[r] | force;
				if ((a | b | e | f) >> 24 != 0) {
					const uint32_t sp = turned_mix(a, b, e, f, a | b | e | f, a & b & e & f, (uint32_t)u, (uint32_t)v);
					if (sp >> 24 != 0) {
						turned_put(d, sp, ct, mode, intoAlpha);
					}
				}
				continue;
			}
			uint32_t p00 = 0, p10 = 0, p01 = 0, p11 = 0; /* outside the source: transparent */
			const uint32_t *at = source->pixels + (ptrdiff_t)y0 * W + x0;
			if (y0 >= 0) {
				p00 = x0 >= 0 ? at[0] | force : 0;
				p10 = x0 + 1 < W ? at[1] | force : 0;
			}
			if (y0 + 1 < H) {
				p01 = x0 >= 0 ? at[W] | force : 0;
				p11 = x0 + 1 < W ? at[W + 1] | force : 0;
			}
			const uint32_t any = p00 | p10 | p01 | p11, all = p00 & p10 & p01 & p11;
			if (any >> 24 == 0) {
				continue;
			}
			const uint32_t sp = turned_mix(p00, p10, p01, p11, any, all, (uint32_t)u, (uint32_t)v);
			if (sp >> 24 != 0) {
				turned_put(d, sp, ct, mode, intoAlpha);
			}
		}
	}
	return true;
}

/* One source, independent destination rows. The caller prepares the
   interpolation tables and collects counters only after both jobs finish. */
typedef struct {
	BitmapData *target;
	const BitmapData *source;
	Matrix matrix;
	IRect bounds;
	const int32_t *fxs;
	int32_t from, to, maxY, lastX;
	uint32_t force;
	bool intoAlpha, over;
	NativeBlendMode mode;
	const CtRun *ct;
	uint32_t looked[2];
} SmoothRows;

static void smooth_rows(void *ctx, int32_t begin, int32_t end)
{
	SmoothRows *job = ctx;
	BitmapData *self = job->target;
	const BitmapData *source = job->source;
	const Matrix m = job->matrix;
	const IRect c = job->bounds;
	const int32_t *fxs = job->fxs;
	const int32_t from = job->from, to = job->to, maxY = job->maxY, lastX = job->lastX;
	const uint32_t force = job->force;
	const bool intoAlpha = job->intoAlpha, over_ = job->over;
	const NativeBlendMode mode = job->mode;
	const int32_t height = c.y1 - c.y0;
	const int32_t first = begin == 0 ? 0 : height / 2, endRow = end == 2 ? height : height / 2;
	uint32_t looked = 0;
	const float perColumn = (float)(m.a / 65536.0);
	for (int32_t y = c.y0 + first; y < c.y0 + endRow; y++) {
		Number syf = (y + 0.5 - m.ty) / m.d - 0.5;
		if (syf + 0.5 < 0 || syf + 0.5 >= source->height) {
			continue;
		}
		int32_t fy = (int32_t)as3_floor(syf * 65536.0);
		fy = fy < 0 ? 0 : fy > maxY ? maxY : fy;
		int32_t y0 = fy >> 16, y1 = y0 + 1 < source->height ? y0 + 1 : y0;
		uint32_t wy = ((uint32_t)fy >> 8) & 255;
		const uint32_t *row0 = &source->pixels[y0 * source->width], *row1 = &source->pixels[y1 * source->width];
		uint32_t *drow = &self->pixels[y * self->width];
		/* the source columns up to runEnd are one colour in both rows, from the one that was looked at on */
		int32_t runEnd = -1, have = -2;
		uint32_t haveRb = 0, haveG = 0; /* column `have`: both rows mixed by wy, 8.8 bits a channel (opaque pixels) */
		for (int32_t x = from; x < to; x++) {
			looked++;
			int32_t fx = fxs[x - c.x0];
			int32_t x0 = fx >> 16, x1 = x0 < lastX ? x0 + 1 : x0;
			if (over_) { /* what most pixels of a drawing are: nothing, or inside an area of one colour */
				uint32_t one = row0[x0];
				if (x0 > runEnd && row1[x0] == one) {
					runEnd = x0;
					while (runEnd < lastX && row0[runEnd + 1] == one && row1[runEnd + 1] == one) { runEnd++; }
				}
				one |= force;
				if (x1 <= runEnd && (one >> 24 == 0 || one >> 24 == 255)) {
					int32_t more = 0; /* the pixels after this one that are the same */
					if (runEnd == lastX) {
						more = to - 1 - x;
					} else if (runEnd - x0 > 1) { /* (about so many at this scale, then back to the last one that is) */
						const float about = (float)((runEnd << 16) - fx) * perColumn;
						more = about < (float)(to - 1 - x) ? (int32_t)about : to - 1 - x;
						while (more > 0 && fxs[x + more - c.x0] >> 16 >= runEnd) { more--; }
					}
					if (one != 0 && one >> 24 == 255) {
						for (uint32_t *d = &drow[x], *end = d + more; d <= end; d++) { *d = one; }
					}
					x += more;
					continue;
				}
			}
			uint32_t p00 = row0[x0] | force, p10 = row0[x1] | force, p01 = row1[x0] | force, p11 = row1[x1] | force;
			uint32_t any = p00 | p10 | p01 | p11, all = p00 & p10 & p01 & p11;
			if (over_ && any >> 24 == 0) {
				continue;
			}
			uint32_t wx = ((uint32_t)fx >> 8) & 255;
			uint32_t sp;
			if (all >> 24 == 255) {
				/* all four opaque: plain interpolation per channel, first down the columns (two channels at once, and the
				   right column is the next pixel's left one), then across: the same sum as of the four weights */
				uint32_t leftRb = haveRb, leftG = haveG;
				if (have != x0) {
					leftRb = (p00 & 0xFF00FFu) * (256 - wy) + (p01 & 0xFF00FFu) * wy;
					leftG = ((p00 >> 8) & 255) * (256 - wy) + ((p01 >> 8) & 255) * wy;
				}
				haveRb = (p10 & 0xFF00FFu) * (256 - wy) + (p11 & 0xFF00FFu) * wy;
				haveG = ((p10 >> 8) & 255) * (256 - wy) + ((p11 >> 8) & 255) * wy;
				have = x1;
				uint32_t r = ((leftRb >> 16) * (256 - wx) + (haveRb >> 16) * wx) >> 16;
				uint32_t g = (leftG * (256 - wx) + haveG * wx) >> 16;
				uint32_t b = ((leftRb & 0xFFFF) * (256 - wx) + (haveRb & 0xFFFF) * wx) >> 16;
				sp = 0xFF000000u | (r << 16) | (g << 8) | b;
			} else {
				/* interpolate with colours weighted by their alpha (premultiplied) */
				uint32_t w00 = (256 - wx) * (256 - wy), w10 = wx * (256 - wy), w01 = (256 - wx) * wy, w11 = wx * wy; /* sum = 65536 */
				uint32_t a00 = p00 >> 24, a10 = p10 >> 24, a01 = p01 >> 24, a11 = p11 >> 24;
				uint32_t a00w = a00 * w00, a10w = a10 * w10, a01w = a01 * w01, a11w = a11 * w11;
				uint32_t aw = (a00w + a10w + a01w + a11w) >> 8; /* alpha * 256 */
				if (aw == 0) {
					if (mode != BLEND_REPLACE) {
						continue;
					}
					sp = 0;
				} else {
					uint32_t k00 = a00w >> 8, k10 = a10w >> 8, k01 = a01w >> 8, k11 = a11w >> 8;
					uint32_t r, g, b;
					if ((any ^ all) << 8 == 0 && k00 + k10 + k01 + k11 == aw) { /* one colour, only the alpha differs: an edge */
						r = (p00 >> 16) & 255, g = (p00 >> 8) & 255, b = p00 & 255;
					} else {
						uint32_t inv = recip32_fast(aw);
						r = div_by(((p00 >> 16) & 255) * k00 + ((p10 >> 16) & 255) * k10 + ((p01 >> 16) & 255) * k01 + ((p11 >> 16) & 255) * k11, aw, inv);
						g = div_by(((p00 >> 8) & 255) * k00 + ((p10 >> 8) & 255) * k10 + ((p01 >> 8) & 255) * k01 + ((p11 >> 8) & 255) * k11, aw, inv);
						b = div_by((p00 & 255) * k00 + (p10 & 255) * k10 + (p01 & 255) * k01 + (p11 & 255) * k11, aw, inv);
					}
					uint32_t a = aw >> 8;
					sp = ((a > 255 ? 255 : a) << 24) | ((r > 255 ? 255 : r) << 16) | ((g > 255 ? 255 : g) << 8) | (b > 255 ? 255 : b);
				}
			}
			if (over_) {
				draw_over(&drow[x], sp, intoAlpha);
				continue;
			}
			if (job->ct) {
				sp = ct_pixel(job->ct, sp);
			}
			drow[x] = blend(mode, sp, drow[x], self->transparent);
		}
	}
	job->looked[begin] = looked;
}

static void BitmapData_draw_impl(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, NativeBlendMode mode, const Rectangle *clipRect, bool smoothing)
{
	if (colorTransform != NULL && ct_is_identity(colorTransform)) {
		colorTransform = NULL;
	}
	BITMAP_PIXELS(self);
	BITMAP_PIXELS(source);
	const uint32_t before = self->gen;
	BITMAP_WRITTEN(self);
	self->solid = false;
	Matrix m = matrix ? *matrix : Matrix_new();
	{
		const Number w = source->width, h = source->height;
		const Number left = m.tx + fmin(0, m.a * w) + fmin(0, m.c * h), top = m.ty + fmin(0, m.b * w) + fmin(0, m.d * h);
		IRect to = clip((Rectangle){left - 1, top - 1, fabs(m.a) * w + fabs(m.c) * h + 3, fabs(m.b) * w + fabs(m.d) * h + 3}, self->width, self->height);
		if (clipRect != NULL) {
			const IRect cut = clip((Rectangle){clipRect->x - 1, clipRect->y - 1, clipRect->width + 3, clipRect->height + 3}, self->width, self->height);
			to = (IRect){to.x0 > cut.x0 ? to.x0 : cut.x0, to.y0 > cut.y0 ? to.y0 : cut.y0, to.x1 < cut.x1 ? to.x1 : cut.x1, to.y1 < cut.y1 ? to.y1 : cut.y1};
		}
		BitmapData_changedIn(self, before, to.x0, to.y0, to.x1, to.y1);
	}
	Number det = m.a * m.d - m.b * m.c;
	if (det == 0) {
		return;
	}
	BitmapData *own = NULL;
	if (source == self) { /* drawn onto itself: from a copy, as GFX-01 */
		own = BitmapData_clone(source);
		BITMAP_READ(own); /* (a canvas's clone may be a canvas) */
		BITMAP_PIXELS(own); /* a clone shares its source's pixels until they are asked for */
		source = own;
	}
	CtRun ct;
	ct_run(&ct, colorTransform, fmin((Number)source->width * source->height * fabs(det), (Number)self->width * self->height));
	/* Fast path: translation without clipping (most sprite draws). A smoothed draw at a fractional place
	   is filtered below: rounded here it gave another picture than the same draw with a clip rectangle
	   that cut nothing (audit GFX-06, 2026-11-25). */
	if (m.a == 1 && m.b == 0 && m.c == 0 && m.d == 1 && clipRect == NULL &&
	    (!smoothing || (m.tx == as3_floor(m.tx) && m.ty == as3_floor(m.ty)))) {
		int32_t ox = (int32_t)as3_floor(m.tx + 0.5), oy = (int32_t)as3_floor(m.ty + 0.5);
		for (int32_t sy = 0; sy < source->height; sy++) {
			int32_t y = sy + oy;
			if (y < 0 || y >= self->height) {
				continue;
			}
			const uint32_t *srow = &source->pixels[sy * source->width];
			uint32_t *drow = &self->pixels[y * self->width];
			if (mode == BLEND_NORMAL && colorTransform == NULL) {
				int32_t s0 = ox < 0 ? -ox : 0, s1 = self->width - ox < source->width ? self->width - ox : source->width;
				uint32_t force = source->transparent ? 0 : 0xFF000000u;
				for (int32_t sx = s0; sx < s1; sx++)
					draw_over(&drow[sx + ox], srow[sx] | force, self->transparent);
				continue;
			}
			if (colorTransform == NULL) {
				int32_t s0 = ox < 0 ? -ox : 0, s1 = self->width - ox < source->width ? self->width - ox : source->width;
				if (s1 > s0) {
					blend_row(mode, drow + s0 + ox, srow + s0, s1 - s0, source->transparent ? 0 : 0xFF000000u, self->transparent);
				}
				continue;
			}
			for (int32_t sx = 0; sx < source->width; sx++) {
				int32_t x = sx + ox;
				if (x < 0 || x >= self->width) {
					continue;
				}
				uint32_t sp = srow[sx];
				if (!source->transparent) {
					sp |= 0xFF000000u;
				}
				if (colorTransform) {
					sp = ct_pixel(&ct, sp);
				}
				drow[x] = blend(mode, sp, drow[x], self->transparent);
			}
		}
		if (own != NULL) {
			BitmapData_dispose(own);
		}
		return;
	}
	/* Destination bounds of the transformed source. */
	Number xs[4] = {0, (Number)source->width, 0, (Number)source->width};
	Number ys[4] = {0, 0, (Number)source->height, (Number)source->height};
	Number minx = INFINITY, miny = INFINITY, maxx = -INFINITY, maxy = -INFINITY;
	for (int i = 0; i < 4; i++) {
		Number x = m.a * xs[i] + m.c * ys[i] + m.tx, y = m.b * xs[i] + m.d * ys[i] + m.ty;
		if (x < minx) { minx = x; }
		if (x > maxx) { maxx = x; }
		if (y < miny) { miny = y; }
		if (y > maxy) { maxy = y; }
	}
	Rectangle bounds = {minx, miny, maxx - minx + 1, maxy - miny + 1};
	if (clipRect) { /* the clip first: every way below draws inside it */
		Number x0 = Math_max(bounds.x, clipRect->x), y0 = Math_max(bounds.y, clipRect->y);
		Number x1 = Math_min(bounds.x + bounds.width, clipRect->x + clipRect->width);
		Number y1 = Math_min(bounds.y + bounds.height, clipRect->y + clipRect->height);
		bounds = (Rectangle){x0, y0, x1 - x0, y1 - y0};
	}
	if (smoothing && m.b == 0 && m.c == 0 && m.a > 0 && m.d > 0 && source->width > 0 && source->height > 0) {
		/* smoothing=true on an axis-aligned scale: bilinear filtering (what Flash does for a
		   smoothed Bitmap). Source positions are 16.16 fixed point so the loop has no
		   floating point (the 3DS has a slow FPU). ADAPTATION: Flash's exact filter weights
		   are not documented; this is the standard bilinear filter with edge clamping. */
		IRect c = clip(bounds, self->width, self->height);
		int32_t n = c.x1 > c.x0 ? c.x1 - c.x0 : 1;
		int32_t *fxs = malloc(sizeof(int32_t) * (size_t)n);
		int32_t maxX = (source->width - 1) << 16, maxY = (source->height - 1) << 16;
		const int32_t lastX = source->width - 1;
		const uint32_t force = source->transparent ? 0 : 0xFF000000u;
		const bool intoAlpha = self->transparent, over_ = mode == BLEND_NORMAL && colorTransform == NULL;
		for (int32_t x = c.x0; x < c.x1; x++) {
			Number sx = (x + 0.5 - m.tx) / m.a - 0.5;
			int32_t f = (int32_t)as3_floor(sx * 65536.0);
			/* a pixel whose centre is outside the source is not the picture's: the bounds have one more
			   column and row, and the edge clamp painted them (2x of 1x1 gave 3x3: audit GFX-05) */
			fxs[x - c.x0] = sx + 0.5 < 0 || sx + 0.5 >= source->width ? -1 : f < 0 ? 0 : f > maxX ? maxX : f;
		}
		/* from..to: the pixels that show the source */
		int32_t from = c.x0, to = c.x1;
		while (from < to && fxs[from - c.x0] < 0) { from++; }
		while (to > from && fxs[to - 1 - c.x0] < 0) { to--; }
		SmoothRows job = {self, source, m, c, fxs, from, to, maxY, lastX, force, intoAlpha,
			over_, mode, colorTransform ? &ct : NULL, {0, 0}};
		if (FlashParallel_split && over_ && self->pixels != source->pixels &&
			(int64_t)(to - from) * (c.y1 - c.y0) >= 32768) {
			if (recip25[1] == 0) {
				recip25_init();
			}
			(void)recip32_fast(2);
			FlashParallel_split(smooth_rows, &job, 2);
		} else {
			smooth_rows(&job, 0, 2);
		}
		BitmapData_smoothLooked += job.looked[0] + job.looked[1];
		free(fxs);
		if (own != NULL) {
			BitmapData_dispose(own);
		}
		return;
	}
	if (m.b == 0 && m.c == 0) {
		/* axis-aligned scale/flip: the source column/row of each destination
		   column/row is computed once. Same nearest-sample rule as below. */
		IRect c = clip(bounds, self->width, self->height);
		int32_t *cols = malloc(sizeof(int32_t) * (size_t)(c.x1 > c.x0 ? c.x1 - c.x0 : 1));
		for (int32_t x = c.x0; x < c.x1; x++)
			cols[x - c.x0] = (int32_t)as3_floor((x + 0.5 - m.tx) / m.a);
		for (int32_t y = c.y0; y < c.y1; y++) {
			int32_t sy = (int32_t)as3_floor((y + 0.5 - m.ty) / m.d);
			if (sy < 0 || sy >= source->height) {
				continue;
			}
			const uint32_t *srow = &source->pixels[sy * source->width];
			uint32_t *drow = &self->pixels[y * self->width];
			if (mode == BLEND_NORMAL && colorTransform == NULL) {
				uint32_t force = source->transparent ? 0 : 0xFF000000u;
				for (int32_t x = c.x0; x < c.x1; x++) {
					int32_t sx = cols[x - c.x0];
					if ((uint32_t)sx < (uint32_t)source->width) {
						draw_over(&drow[x], srow[sx] | force, self->transparent);
					}
				}
				continue;
			}
			for (int32_t x = c.x0; x < c.x1; x++) {
				int32_t sx = cols[x - c.x0];
				if (sx < 0 || sx >= source->width) {
					continue;
				}
				uint32_t sp = srow[sx];
				if (!source->transparent) {
					sp |= 0xFF000000u;
				}
				if (colorTransform) {
					sp = ct_pixel(&ct, sp);
				}
				drow[x] = blend(mode, sp, drow[x], self->transparent);
			}
		}
		free(cols);
		if (own != NULL) {
			BitmapData_dispose(own);
		}
		return;
	}
	IRect c = clip(bounds, self->width, self->height);
	Matrix inv = m;
	Matrix_invert(&inv); /* geom.c (det is not 0 here); only its 2x2 part is used, with the move taken off first */
	if (smoothing && draw_turned(self, source, &m, &inv, c, &ct, mode)) {
		if (own != NULL) {
			BitmapData_dispose(own);
		}
		return;
	}
	if (!smoothing && source->transparent && mode == BLEND_NORMAL && colorTransform == NULL && !source->gpuSurface && !source->gpuView &&
		source->gpuAlias == NULL && (int64_t)source->width * source->height <= 2 * (int64_t)(c.x1 - c.x0) * (c.y1 - c.y0)) {
		/* only where the picture has something: an empty pixel changes nothing. Naya's Quest turns 1,536 letters, each in a picture of
		   16 times its size: 3.1 of the 3.9 s of its first frame (Azahar, 2026-12-30; T: @draw_turned_plain) */
		Rectangle full = BitmapData_getColorBoundsRect(source, 0xFF000000u, 0, false);
		if (full.width == 0) { /* nothing, or the one pixel at the origin, for which Flash gives nothing */
			full = (Rectangle){0, 0, 1, 1};
		}
		const Number left = m.a * full.x + m.c * full.y + m.tx, top = m.b * full.x + m.d * full.y + m.ty;
		const Number dx = m.a * full.width, dy = m.b * full.width, ex = m.c * full.height, ey = m.d * full.height;
		const IRect part = clip((Rectangle){left + fmin(0, dx) + fmin(0, ex) - 1, top + fmin(0, dy) + fmin(0, ey) - 1, fabs(dx) + fabs(ex) + 3,
			fabs(dy) + fabs(ey) + 3}, self->width, self->height);
		c = (IRect){c.x0 > part.x0 ? c.x0 : part.x0, c.y0 > part.y0 ? c.y0 : part.y0, c.x1 < part.x1 ? c.x1 : part.x1, c.y1 < part.y1 ? c.y1 : part.y1};
	}
	if (!smoothing && c.x1 > c.x0 && c.y1 > c.y0) {
		BitmapData_turnedLooked += (uint32_t)((c.x1 - c.x0) * (c.y1 - c.y0));
	}
	Number ia = inv.a, ib = inv.b, ic = inv.c, id = inv.d;
	for (int32_t y = c.y0; y < c.y1; y++)
		for (int32_t x = c.x0; x < c.x1; x++) {
			Number px = x + 0.5 - m.tx, py = y + 0.5 - m.ty;
			Number fx = ia * px + ic * py, fy = ib * px + id * py;
			uint32_t s;
			if (smoothing) {
				/* smoothing=true (a rotated or clipped draw, FlxBloom's spinning squares): bilinear, as
				   Flash and the GPU do; it was nearest here. Outside the source is transparent: soft edges */
				if (fx < -0.5 || fy < -0.5 || fx > source->width + 0.5 || fy > source->height + 0.5) {
					continue;
				}
				s = sample_bilinear(source, fx - 0.5, fy - 0.5);
				if ((s >> 24) == 0 && mode != BLEND_REPLACE) {
					continue;
				}
			} else {
				int32_t sx = (int32_t)as3_floor(fx), sy = (int32_t)as3_floor(fy);
				if (sx < 0 || sy < 0 || sx >= source->width || sy >= source->height) {
					continue;
				}
				s = source->pixels[sy * source->width + sx];
				if (!source->transparent) {
					s |= 0xFF000000u;
				}
			}
			if (colorTransform) {
				s = ct_pixel(&ct, s);
			}
			uint32_t *d = &self->pixels[y * self->width + x];
			*d = blend(mode, s, *d, self->transparent);
		}
	if (own != NULL) {
		BitmapData_dispose(own);
	}
}

void BitmapData_noise(BitmapData *self, int32_t randomSeed, uint32_t low, uint32_t high,
	uint32_t channelOptions, bool grayScale)
{
	FLASH_PROF(FLASH_PROF_NOISE, self, NULL);
	settle_drop(self); /* every pixel is new */
	BITMAP_PIXELS(self);
	BITMAP_WRITTEN(self);
	self->solid = false;
	/* a number is drawn only for a channel that is asked for, a gray pixel draws one; a seed of 0 or below is 1 more than its
	   opposite (Flash Player 32's pixels, T_NoisePixels). Four were drawn for each pixel */
	uint32_t state = randomSeed > 0 ? (uint32_t)randomSeed : (0u - (uint32_t)randomSeed + 1u) & 0x7FFFFFFFu;
	const bool drawn[4] = {grayScale || (channelOptions & 1) != 0, !grayScale && (channelOptions & 2) != 0, !grayScale && (channelOptions & 4) != 0,
		self->transparent && (channelOptions & 8) != 0};
	uint32_t range = high >= low ? high - low + 1 : 1;
	/* The ARM11 has no divide instruction: the two remainders per channel were library calls (a 64-bit
	   one), ~4 us a pixel, Kingdom's 288x160 noise at the start of PlayState ~190 ms on the 3DS
	   (2026-11-21). The same numbers without dividing: p mod (2^31 - 1) = (p & M) + (p >> 31), once
	   corrected (p < 2^46 here); a power-of-two range (0..255) is a mask. */
	uint32_t mask = (range & (range - 1)) == 0 ? range - 1 : 0;
	for (int32_t i = 0; i < self->width * self->height; i++) {
		uint32_t v[4] = {0, 0, 0, 255};
		for (int k = 0; k < 4; k++) {
			if (!drawn[k]) {
				continue;
			}
			uint64_t p = (uint64_t)state * 16807u;
			uint32_t m = (uint32_t)(p & 0x7FFFFFFFu) + (uint32_t)(p >> 31);
			if (m >= 2147483647u) {
				m -= 2147483647u;
			}
			state = m;
			v[k] = low + (mask || range == 1 ? state & mask : state % range);
		}
		self->pixels[i] = grayScale ? argb(v[3], v[0], v[0], v[0]) : argb(v[3], v[0], v[1], v[2]);
	}
}

/* ---- Embedded images ----------------------------------------------------- */

const char *Embed_root = "assets";

/* Embedded images: <root>/<name>.argb, the width word (bit 31: run-length coded, tools/port.py
   rle_pixels), the height, the pixels. Read with one fread and decoded: a coded file is 5-10 times
   smaller (Fear Less!'s 8.8 MB sprite sheets took 4 s at a level start on Azahar, raw).
   Small images are kept decoded (EMBED_CACHE_BYTES in all): a game makes a new Bitmap of its embedded
   class for every object (Robot Wants Kitty: each new Alien, 280 reads in 3000 frames, each a stall on
   the 3DS). Every call gets its own BitmapData, a copy. A large image is decoded straight into it. */
#define EMBED_CACHE_BYTES ((size_t)6u << 20)
size_t Embed_cacheBytes = EMBED_CACHE_BYTES; /* flash.h: the platform may make it smaller */
#define EMBED_CACHE_ONE ((size_t)256u << 10) /* larger images are not kept */
#define EMBED_SOON_ONE ((size_t)3u << 20) /* nor read before they are shown: a sheet of Fear Less! has 2.2 MB unpacked, 80 ms (1 MB until 2027-01-01) */
/* the width word's flags (tools/port.py): run-length coded pixels; a PALETTE image (its colours, then a byte
   a pixel: the PACKED form of flash.h, loaded so when packing is on); written by a converter that tries
   the palette */
#define EMBED_RLE 0x80000000u
#define EMBED_PALETTE 0x40000000u
/* DEFLATE: what follows the header (and the palette) is [u32 deflated bytes][u32 bytes][raw deflate]: the
   palette's index bytes or the run-length codes. Palette files 23.7 -> 1.4 MB over the 23 games: less
   to read from a real SD card at a level start (2026-11-23) */
#define EMBED_DEFLATE 0x10000000u
/* RLE and PALETTE together: more than 256 colours, a palette for each square (flash.h PACKED_SQUARES): the header, the
   number of colours, then the whole packed block as embed_data */
#define EMBED_SQUARES (EMBED_RLE | EMBED_PALETTE)
/* OPAQUE: a picture whose file has no alpha (a PNG of RGB, a JPEG) is a bitmap without transparency in Flash: a clear
   pixel copied onto it leaves it as it is. Big Pixel Racing's start line cut a hole into its track (2026-12-22) */
#define EMBED_OPAQUE 0x04000000u
#define EMBED_WIDTH 0x03FFFFFFu /* (bit 27: a converter that knows both, tools/port.py ARGB_TRIED) */
/* a size a BitmapData can have (Flash: 8191 a side, 16 777 215 pixels; a little more allowed). A damaged
   .argb's height with bit 31 made width * height wrap, and the pixels were written past their block (code
   scan KS-61): such a file is a missing image */
static bool embed_size_ok(uint32_t w, uint32_t h)
{
	return w >= 1 && h >= 1 && w <= 16384 && h <= 16384 && (uint64_t)w * h <= ((uint64_t)1 << 24);
}

/* readahead.h: the bytes of a .argb file with what is deflated in it inflated, as if it had been written so. Called on the
   worker thread: nothing of the collector, nothing shared. The same block back: not deflated, or not enough memory */
uint8_t *Embed_unpackFile(uint8_t *file, size_t *size, void *work)
{
	EmbedUnpack info;
	return Embed_unpackWith(file, size, work, malloc, &info);
}

uint8_t *Embed_unpackWith(uint8_t *file, size_t *size, void *work, void *(*take)(size_t), EmbedUnpack *info)
{
	*info = (EmbedUnpack){UNPACK_INVALID, 0};
	uint32_t head[3], sizes[2];
	if (*size < sizeof head) {
		return file;
	}
	memcpy(head, file, sizeof head);
	if ((head[0] & EMBED_DEFLATE) == 0) {
		info->reason = UNPACK_PLAIN;
		return file;
	}
	size_t at = 8;
	if (head[0] & EMBED_PALETTE) {
		at = (head[0] & EMBED_RLE) != 0 ? 12 : head[2] <= 256 ? 12 + 4 * (size_t)head[2] : *size;
	}
	if (at + sizeof sizes > *size) {
		return file;
	}
	memcpy(sizes, file + at, sizeof sizes);
	if (sizes[0] > *size - at - sizeof sizes) {
		return file;
	}
	if (sizes[1] > EMBED_SOON_ONE) {
		info->reason = UNPACK_LIMIT;
		return file;
	}
	info->wanted = at + sizes[1];
	uint8_t *out = take(info->wanted);
	if (out == NULL) {
		info->reason = UNPACK_NO_ROOM;
		return file;
	}
	if (!as3_inflate_apart(work, file + at + sizeof sizes, sizes[0], out + at, sizes[1])) {
		info->reason = UNPACK_DECODE;
		free(out);
		return file;
	}
	memcpy(out, file, at);
	head[0] &= ~EMBED_DEFLATE;
	memcpy(out, head, sizeof head[0]);
	free(file);
	info->reason = UNPACK_DONE;
	*size = at + sizes[1];
	return out;
}

/* zlen deflated bytes from f, inflated into exactly n bytes at dst */
typedef struct EmbedPart {
	FILE *f;
	uint32_t left;
} EmbedPart;
static size_t embed_part(void *arg, uint8_t *to, size_t n)
{
	EmbedPart *p = arg;
	size_t got = fread(to, 1, n < p->left ? n : p->left, p->f);
	p->left -= (uint32_t)got;
	return got;
}
static bool embed_inflate(FILE *f, uint32_t zlen, uint8_t *dst, size_t n)
{
	EmbedPart p = {f, zlen};
	return as3_inflate_read(embed_part, &p, dst, n);
}

/* the bytes of a picture's packed squares */
static size_t squares_bytes(uint32_t w, uint32_t h, uint32_t colours)
{
	uint32_t side = 1u << PACKED_SHIFT;
	size_t squares = (size_t)((w + side - 1) >> PACKED_SHIFT) * ((h + side - 1) >> PACKED_SHIFT);
	return (3 + squares + colours) * sizeof(uint32_t) + (size_t)w * h;
}

/* n bytes of an image's data into dst: as they are in the file, or inflated (EMBED_DEFLATE) */
static bool embed_data(FILE *f, bool deflated, uint8_t *dst, size_t n)
{
	if (!deflated) {
		return fread(dst, 1, n, f) == n;
	}
	uint32_t sizes[2];
	if (fread(sizes, sizeof sizes, 1, f) != 1 || sizes[1] != n) {
		return false;
	}
	return embed_inflate(f, sizes[0], dst, n);
}

/* a block for the time of one read. No room: one of the collector's, which has other places and lets go of what can be made
   again (the picture came out empty otherwise, with 18 MB free in small holes: Lume, 2026-12-22) */
bool Embed_noScratch; /* tests: malloc has no room for it */
static void *scratchOfGc;
static void *embed_scratch(size_t bytes)
{
	void *p = Embed_noScratch ? NULL : malloc(bytes);
	if (p == NULL && as3_gc_enabled) {
		p = scratchOfGc = as3_alloc_atomic(bytes);
	}
	return p;
}
static void embed_scratch_done(void *p)
{
	if (p != NULL && p == scratchOfGc) {
		scratchOfGc = NULL; /* the collector's */
	} else {
		free(p);
	}
}

/* the rest of an image file as one malloc block (the run-length codes), inflated when deflated */
static uint8_t *embed_rest(FILE *f, bool deflated, size_t *bytes)
{
	if (deflated) {
		uint32_t sizes[2];
		if (fread(sizes, sizeof sizes, 1, f) != 1) {
			return NULL;
		}
		uint8_t *out = embed_scratch((size_t)sizes[1] + 4);
		if (out != NULL && !embed_inflate(f, sizes[0], out, sizes[1])) {
			embed_scratch_done(out);
			out = NULL;
		}
		*bytes = sizes[1];
		return out;
	}
	long at = ftell(f);
	fseek(f, 0, SEEK_END);
	long end = ftell(f);
	fseek(f, at, SEEK_SET);
	*bytes = end > at ? (size_t)(end - at) : 0;
	uint8_t *out = embed_scratch(*bytes + 4);
	if (out != NULL && fread(out, 1, *bytes, f) != *bytes) {
		embed_scratch_done(out);
		out = NULL;
	}
	return out;
}
typedef struct EmbedImage {
	char *name;
	uint32_t width, height;
	void *file; /* worker allocation containing either pixels or packed */
	uint32_t *pixels; /* kept pixels, or NULL */
	uint32_t *packed; /* a palette image kept packed (malloc), or NULL */
	size_t packedBytes;
	uint32_t live; /* its place + 1 in embedLive, 0 = none */
	bool missing, sized, palette, opaque;
	uint8_t soon; /* SOON_ASKED, SOON_READY (Embed_soon), or 0 */
	uint8_t reading; /* its file is being read, into `pixels` perhaps: they stay (embed_cache_drop) */
	bool likely;
	uint32_t told; /* the frame after the one in which the reader was told of it last; 0: not since it is on the list */
#ifdef PORT_FRAME_TRACE
	uint32_t imageTag, hintFrame, hintState;
#endif
#ifdef PORT_JOB_LOG
	uint32_t jobFile; /* the bytes of its file */
#endif
	struct EmbedImage *next, *bucket;
} EmbedImage;
/* Keep the last transition even if it precedes the selected trace window.
   Image tags correlate names within a build, never confer ownership. */
/* Append only. Old captures use 5 for any dropped entry. */
enum { HINT_ASKED = 1, HINT_LIKELY, HINT_SHOWN, HINT_SQUEEZE, HINT_DROPPED, HINT_REFUSED,
	HINT_EXPIRED, HINT_STALE, HINT_SUPERSEDED, HINT_BUDGET, HINT_UNAVAILABLE, HINT_PEEK_FAILED, HINT_CACHE_MISS,
	HINT_RENEWED_PENDING, HINT_RENEWED_READY, HINT_EXPIRED_PENDING, HINT_EXPIRED_READY };
#ifdef PORT_FRAME_TRACE
static void image_hint(EmbedImage *e, uint32_t state)
{
	e->hintFrame = Ft_main.frame + 1;
	e->hintState = state;
}
#else
#define image_hint(e, state) ((void)0)
#endif
static EmbedImage *embedImages;
/* by name: a SWF's timeline names a thousand pictures and more, and each show looked through them all */
#define EMBED_BUCKETS 512
static EmbedImage *embedBuckets[EMBED_BUCKETS];
static size_t embedCacheBytes;
/* the pictures of Embed_soon, in their order, the likely ones last: asked for, or read and waiting for their show */
enum { SOON = 192, SOON_ASKED = 1, SOON_READY = 2 };
static EmbedImage *soonList[SOON];
static uint32_t soonSince[SOON]; /* last confirmation, including files still waiting for the worker */
static uint32_t soonOldest; /* lower bound on imminent request dates, refreshed by expiry */
static int soonCount;
static size_t soonBytes;
static bool embedCacheOff; /* memory ran out once: images are read again each time, not kept */

uint32_t Embed_epoch, Embed_delivered;
static void embed_release(EmbedImage *e)
{
	if (e->file) {
		free(e->file);
		e->file = NULL;
	} else {
		free(e->pixels);
		free(e->packed);
	}
	e->packed = e->pixels = NULL;
}

/* as3_gc_squeeze_hook: memory ran out; the kept pixels go (they are read again from the file) */
static void embed_cache_drop(void)
{
	for (EmbedImage *e = embedImages; e != NULL; e = e->next) {
		if (e->reading != 0) {
			continue; /* (memory ran out in the middle of its own reading) */
		}
		embed_release(e);
	}
	embedCacheBytes = 0;
	embedCacheOff = true;
	for (int i = 0; i < soonCount; i++) {
		image_hint(soonList[i], HINT_SQUEEZE);
		JOB_NOTE(JOB_DROP, JobLog_name(soonList[i]->name), 0, HINT_SQUEEZE, 0);
		soonList[i]->soon = 0;
	}
	soonCount = 0, soonBytes = 0;
	Video_drop();
}

void Flash_squeezeVideos(void)
{
	as3_gc_squeeze_hook = embed_cache_drop;
}

static EmbedImage *embed_lookup(const char *embedName, bool create)
{
	uint32_t hash = 2166136261u;
	for (const char *c = embedName; *c != 0; c++) {
		hash = (hash ^ (uint8_t)*c) * 16777619u;
	}
	EmbedImage **bucket = &embedBuckets[(hash ^ hash >> 16) % EMBED_BUCKETS];
	for (EmbedImage *e = *bucket; e != NULL; e = e->bucket) {
		if (strcmp(e->name, embedName) == 0) {
			return e;
		}
	}
	if (!create) {
		return NULL;
	}
	EmbedImage *e = calloc(1, sizeof *e);
	if (e == NULL) {
		return NULL;
	}
	e->name = malloc(strlen(embedName) + 1);
	if (e->name == NULL) {
		free(e);
		return NULL;
	}
#ifdef PORT_FRAME_TRACE
	e->imageTag = hash ? hash : 1;
#endif
	strcpy(e->name, embedName);
	e->next = embedImages;
	embedImages = e;
	e->bucket = *bucket;
	*bucket = e;
	return e;
}

static EmbedImage *embed_entry(const char *embedName)
{
	return embed_lookup(embedName, true);
}

/* the time spent reading files of the game (pictures, fonts) and how many (flash.h Flash_fileUs) */
uint64_t Flash_fileUs;
uint32_t Flash_fileReads;
uint64_t Flash_fileClock(void)
{
	return as3_gc_now_us != NULL ? as3_gc_now_us() : 0;
}
char Flash_slowFiles[160];
void Flash_fileDone(uint64_t since, const char *name)
{
	if (as3_gc_now_us != NULL) {
		const uint64_t took = as3_gc_now_us() - since;
		Flash_fileUs += took;
		if (took >= 20000) {
			const size_t at = strlen(Flash_slowFiles);
			snprintf(Flash_slowFiles + at, sizeof Flash_slowFiles - at, " %s %u,", name, (unsigned)(took / 1000));
		}
	}
	Flash_fileReads++;
}

#ifdef PORT_JOB_LOG
/* what is known of a picture before it is read: the size of its file, and (4) whether the reader has it */
static uint32_t job_known(const char *name, EmbedImage *e)
{
	char path[512];
	as3_embed_path(path, sizeof path, name, ".argb");
	if (e->jobFile == 0) {
		struct stat st;
		e->jobFile = stat(path, &st) == 0 ? (uint32_t)st.st_size : 1;
	}
	return aheadReady(path) ? 4 : 0;
}
#endif
static bool embed_read_file(const char *embedName, EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg, bool readyOnly);
static bool embed_read_mode(const char *embedName, EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg, bool readyOnly)
{
	uint64_t t0 = Flash_fileClock();
	e->reading++;
#ifdef PORT_FRAME_TRACE
	uint32_t hint = e->hintFrame;
#endif
#ifdef PORT_JOB_LOG
	const uint32_t jobReady = job_known(embedName, e);
#endif
	JOB_ENTER(job);
	FT_START(ftRead, FT_READ, e->imageTag, Embed_epoch, 0, 0x80000000u | (e->hintState << 1) | (pixelsFor != NULL));
	bool ok = embed_read_file(embedName, e, pixelsFor, arg, readyOnly);
	FT_STOP(ftRead, ok ? FT_OK : FT_FAILED, hint);
	e->reading--;
	JOB_LEAVE(job, JOB_PICTURE, e->width * e->height * 4, e->jobFile, 0, readyOnly | (!ok || pixelsFor == NULL) << 1 | jobReady);
	Flash_fileDone(t0, embedName);
	return ok;
}

static bool embed_read(const char *embedName, EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg)
{
	return embed_read_mode(embedName, e, pixelsFor, arg, false);
}

/* A picture's file is opened to see what kind it is, and often again at once to read it that way: the second time takes the file
   the first one left (on the console each opening costs a millisecond, and what was read ahead is there only once) */
static FILE *embedLeft;
static char embedLeftPath[512];
static FILE *embed_open(const char *path, bool readyOnly)
{
	FILE *f = embedLeft;
	embedLeft = NULL;
	if (f != NULL) {
		if (strcmp(path, embedLeftPath) == 0) {
			rewind(f);
			return f;
		}
		aheadClose(f);
	}
	return readyOnly ? aheadOpenReady(path) : aheadOpen(path);
}
static void embed_leave(FILE *f, const char *path)
{
	embedLeft = f;
	strcpy(embedLeftPath, path);
}

/* opens the file and reads the size into e; px != NULL: also the pixels (n = width * height of them) */
static bool embed_read_body(FILE *f, const char *path, const uint32_t header[2], EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg);
static bool embed_read_file(const char *embedName, EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg, bool readyOnly)
{
	char path[512];
	as3_embed_path(path, sizeof path, embedName, ".argb");
	FILE *f = embed_open(path, readyOnly);
	if (readyOnly && f == NULL) {
		return false; /* a lost prediction is not evidence of a missing asset */
	}
	uint32_t header[2] = {0, 0};
	if (f == NULL || fread(header, sizeof header, 1, f) != 1) {
		if (f == NULL) {
			as3_report("missing embedded image %s", path);
		} else {
			aheadClose(f);
		}
		e->missing = true;
		return false;
	}
	return embed_read_body(f, path, header, e, pixelsFor, arg);
}

static bool embed_read_body(FILE *f, const char *path, const uint32_t header[2], EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg)
{
	bool rle = (header[0] & EMBED_RLE) != 0, palette = (header[0] & EMBED_PALETTE) != 0;
	bool deflated = (header[0] & EMBED_DEFLATE) != 0;
	if (!embed_size_ok(header[0] & EMBED_WIDTH, header[1])) {
		as3_report("damaged embedded image %s (%ux%u)", path, (unsigned)(header[0] & EMBED_WIDTH), (unsigned)header[1]);
		aheadClose(f);
		e->missing = true;
		return false;
	}
	e->width = header[0] & EMBED_WIDTH, e->height = header[1];
	e->sized = true;
	e->palette = palette;
	e->opaque = (header[0] & EMBED_OPAQUE) != 0;
	uint32_t *px = pixelsFor != NULL ? pixelsFor(e, arg) : NULL;
	if (px == NULL) {
		aheadClose(f);
		return true;
	}
	size_t n = (size_t)e->width * e->height, o = 0;
	if (palette) {
		/* 32-bit pixels asked for (packing off: FLASH_NO_PACK, the translator tests): made from the palette */
		uint32_t count = 0;
		if (fread(&count, sizeof count, 1, f) != 1) {
			count = UINT32_MAX;
		}
		if (rle && count <= n) { /* a palette for each square */
			size_t bytes = squares_bytes(e->width, e->height, count);
			uint32_t *block = embed_scratch(bytes);
			if (block != NULL && embed_data(f, deflated, (uint8_t *)block, bytes)) {
				unpack_into(px, block, (int32_t)e->width, (int32_t)e->height);
				o = n;
			}
			embed_scratch_done(block);
		} else if (count <= 256) {
			uint32_t *block = embed_scratch((1 + (size_t)count) * sizeof(uint32_t) + n);
			if (block != NULL) {
				block[0] = count;
				if (fread(block + 1, sizeof(uint32_t), count, f) == count &&
					embed_data(f, deflated, (uint8_t *)(block + 1 + count), n)) {
					unpack_into(px, block, (int32_t)e->width, (int32_t)e->height);
					o = n;
				}
				embed_scratch_done(block);
			}
		}
	} else if (!rle) {
		o = embed_data(f, deflated, (uint8_t *)px, n * sizeof(uint32_t)) ? n : 0;
	} else {
		size_t bytes = 0;
		uint32_t *code = (uint32_t *)embed_rest(f, deflated, &bytes);
		size_t got = code != NULL ? bytes / 4 : 0, k = 0;
		while (k < got && o < n) {
			uint32_t t = code[k++];
			size_t cnt = t & 0x7FFFFFFFu;
			if (cnt > n - o) {
				cnt = n - o;
			}
			if (t & 0x80000000u) {
				uint32_t v = k < got ? code[k++] : 0;
				uint32_t *d = px + o;
				for (size_t j = 0; j < cnt; j++)
					d[j] = v;
			} else {
				if (cnt > got - k) {
					cnt = got - k;
				}
				memcpy(px + o, code + k, cnt * sizeof *px);
				k += cnt;
			}
			o += cnt;
		}
		embed_scratch_done(code);
	}
	if (o < n) {
		/* (where the reading ended, for the log: a whole file came out short with the memory full, Hack Slash Crawl, 2026-12-23) */
		as3_report("truncated embedded image %s: %lu of %lu pixels, the file at %ld%s%s, error %d", path, (unsigned long)o, (unsigned long)n,
			ftell(f), feof(f) ? ", its end" : "", ferror(f) ? ", it cannot be read" : "", errno);
		memset(px + o, 0, (n - o) * sizeof *px);
	}
	aheadClose(f);
	return true;
}

/* the pixels of bd, about to be replaced by an image (not one colour any more) */
static uint32_t *pixels_to_replace(BitmapData *bd)
{
	bd->solid = false;
	if (bd->pixelsShared) { /* views look at the old pixels: they keep them, these are new */
		bd->pixelsShared = false;
		bd->pixels = NULL;
	}
	bd->viewPixels = NULL;
	bd->viewOf = NULL;
	bd->viewPacked = false;
	bd->packed = NULL;
	return BitmapData_pixelsNow(bd);
}

static uint32_t *pixels_new_bitmap(EmbedImage *e, void *arg)
{
	BitmapData **out = arg;
	*out = BitmapData_new((int32_t)e->width, (int32_t)e->height, !e->opaque, 0);
	return *out != NULL ? pixels_to_replace(*out) : NULL;
}

/* into a BitmapData already made at the image's size */
static uint32_t *pixels_into(EmbedImage *e, void *arg)
{
	BitmapData *bd = arg;
	return bd->width == (int32_t)e->width && bd->height == (int32_t)e->height ? pixels_to_replace(bd) : NULL;
}

/* Decide before opening the file. A refused cache read would discard
   the ready stream and immediately reopen it for the live bitmap. */
static bool can_cache_pixels(const EmbedImage *e)
{
	size_t bytes = (size_t)e->width * e->height * sizeof(uint32_t);
	return !embedCacheOff && bytes <= EMBED_CACHE_ONE && embedCacheBytes + bytes <= Embed_cacheBytes;
}

static uint32_t *pixels_cache(EmbedImage *e, void *arg)
{
	(void)arg;
	size_t bytes = (size_t)e->width * e->height * sizeof(uint32_t);
	if (!can_cache_pixels(e)) {
		return NULL;
	}
	as3_gc_squeeze_hook = embed_cache_drop;
	e->pixels = malloc(bytes);
	if (e->pixels != NULL) {
		embedCacheBytes += bytes;
	}
	return e->pixels;
}

/* reads a palette image's packed block ([colours][the colours][a byte a pixel], flash.h) into `into` (bytes
   of it), or into a malloc block when into == NULL; e gets its size. Only a cold draw supplies raw, to
   take a non-palette picture immediately when there is no space in the image cache. */
static uint32_t *embed_read_packed_file(const char *embedName, EmbedImage *e, uint32_t *into, size_t intoBytes, BitmapData **raw, bool readyOnly);
static uint32_t *embed_read_packed_mode(const char *embedName, EmbedImage *e, uint32_t *into, size_t intoBytes, BitmapData **raw, bool readyOnly)
{
	uint64_t t0 = Flash_fileClock();
#ifdef PORT_FRAME_TRACE
	uint32_t hint = e->hintFrame;
#endif
#ifdef PORT_JOB_LOG
	const uint32_t jobReady = job_known(embedName, e);
#endif
	JOB_ENTER(job);
	FT_START(ftPacked, FT_PACKED, e->imageTag, Embed_epoch, intoBytes, 0x80000000u | (e->hintState << 1) | (into != NULL));
	uint32_t *block = embed_read_packed_file(embedName, e, into, intoBytes, raw, readyOnly);
	FT_STOP(ftPacked, block || (raw && *raw) ? FT_OK : FT_UNKNOWN, hint);
	JOB_LEAVE(job, JOB_PICTURE, e->packedBytes, e->jobFile, 1, readyOnly | (block == NULL) << 1 | jobReady);
	Flash_fileDone(t0, embedName);
	return block;
}
static uint32_t *embed_read_packed(const char *embedName, EmbedImage *e, uint32_t *into, size_t intoBytes, BitmapData **raw)
{
	return embed_read_packed_mode(embedName, e, into, intoBytes, raw, false);
}

static uint32_t *embed_read_packed_file(const char *embedName, EmbedImage *e, uint32_t *into, size_t intoBytes, BitmapData **raw, bool readyOnly)
{
	char path[512];
	as3_embed_path(path, sizeof path, embedName, ".argb");
	FILE *f = embed_open(path, readyOnly);
	uint32_t header[3] = {0, 0, 0};
	if (f == NULL || fread(header, sizeof(uint32_t), 2, f) != 2) {
		if (f != NULL) {
			aheadClose(f);
		}
		return NULL;
	}
	if (!embed_size_ok(header[0] & EMBED_WIDTH, header[1])) { /* (KS-61) */
		aheadClose(f);
		return NULL;
	}
	e->width = header[0] & EMBED_WIDTH, e->height = header[1];
	e->sized = true;
	e->palette = (header[0] & EMBED_PALETTE) != 0;
	e->opaque = (header[0] & EMBED_OPAQUE) != 0;
	bool deflated = (header[0] & EMBED_DEFLATE) != 0;
	bool squares = (header[0] & EMBED_SQUARES) == EMBED_SQUARES;
	size_t n = (size_t)e->width * e->height;
	/* A cold draw can discover a non-palette image here. If the cache
	   cannot take it, decode straight from the current stream position.
	   Seeking back to probe the header again can refill the SD buffer. */
	if (!e->palette && raw != NULL && !can_cache_pixels(e)) {
		e->reading++;
		embed_read_body(f, path, header, e, pixels_new_bitmap, raw);
		e->reading--;
		return NULL;
	}
	if (!e->palette || fread(&header[2], sizeof(uint32_t), 1, f) != 1 || header[2] > (squares ? n : 256)) {
		e->palette = false;
		embed_leave(f, path);
		return NULL;
	}
	size_t bytes = squares ? squares_bytes(e->width, e->height, header[2]) : (1 + (size_t)header[2]) * sizeof(uint32_t) + n;
	if (into == NULL && bytes > (e->soon == SOON_ASKED ? EMBED_SOON_ONE : EMBED_CACHE_ONE)) { /* not kept: read straight into its bitmap (embed_packed) */
		e->packedBytes = bytes;
		embed_leave(f, path);
		return NULL;
	}
	uint32_t *block = into != NULL ? (intoBytes == bytes ? into : NULL) : malloc(bytes);
	if (block != NULL && squares) {
		if (!embed_data(f, deflated, (uint8_t *)block, bytes) || block[0] != (PACKED_SQUARES | header[2]) ||
			block[1] != e->width || block[2] != e->height) {
			if (into == NULL) {
				free(block);
			}
			block = NULL;
		}
	} else if (block != NULL) {
		block[0] = header[2];
		if (fread(block + 1, sizeof(uint32_t), header[2], f) != header[2] || !embed_data(f, deflated, (uint8_t *)(block + 1 + header[2]), n)) {
			if (into == NULL) {
				free(block);
			}
			block = NULL;
		}
	}
	e->packedBytes = bytes;
	aheadClose(f);
	return block;
}

/* ONE BLOCK FOR ALL BITMAPS OF A PICTURE. A program makes a new BitmapData of an embedded class for each thing that shows it;
   Big Pixel Racing's 35 trees and 15 houses held the same few blocks 50 times, 5.4 MB of a console's 64 (Azahar, 2026-12-22),
   and as many textures. A packed block is never written (flash.h), so the next bitmap takes the block of one that still
   lives. Held by weak cells (as3.h AS3_GC_WEAK): a picture nobody shows any more is freed as before. */
static void ***embedLive; /* a block of the collector: a cell for each picture seen */
static uint32_t embedLiveCount, embedLiveCap;

static const BitmapData *embed_live(const EmbedImage *e)
{
	const BitmapData *of = e->live != 0 && embedLive[e->live - 1] != NULL ? *embedLive[e->live - 1] : NULL;
	return of != NULL && !of->disposed && !of->ctPending && of->packed != NULL && of->gen == of->embedGen ? of : NULL;
}

static void embed_live_set(EmbedImage *e, BitmapData *bd)
{
	if (e->live == 0) {
		if (embedLiveCount == embedLiveCap) {
			uint32_t cap = embedLiveCap ? embedLiveCap * 2 : 64;
			void ***grown = as3_alloc(cap * sizeof *grown);
			for (uint32_t i = 0; i < embedLiveCount; i++) {
				as3_store_ptr((void **)&grown[i], (void *)embedLive[i]);
			}
			embedLive = grown, embedLiveCap = cap;
		}
		e->live = ++embedLiveCount;
	}
	void **cell = as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
	*cell = bd;
	as3_store_ptr((void **)&embedLive[e->live - 1], (void *)cell);
}

static void embed_live_named(const char *embedName, BitmapData *bd)
{
	EmbedImage *e = embed_entry(embedName);
	if (e != NULL) {
		embed_live_set(e, bd);
	}
}

static size_t soon_bytes(const EmbedImage *e)
{
	return e->packed != NULL ? e->packedBytes : (size_t)e->width * e->height * sizeof(uint32_t);
}

/* The file worker has already inflated this image. Its payload is in
   the exact memory layout used by BitmapData, apart from its header.
   Validate before taking ownership. No calls into the allocator here. */
bool Embed_accept(const char *name, void *data, size_t bytes)
{
	if (!data || !name || bytes < 12 || bytes > EMBED_SOON_ONE + 12) {
		return false;
	}
	uint32_t *p = data;
	const uint32_t w = p[0] & EMBED_WIDTH, h = p[1], count = p[2];
	const bool palette = (p[0] & EMBED_PALETTE) != 0, squares = (p[0] & EMBED_RLE) != 0;
	if (!embed_size_ok(w, h) || (p[0] & EMBED_DEFLATE) || (squares && !palette)) {
		return false;
	}
	size_t n = (size_t)w * h;
	if (palette && (count == 0 || count > (squares ? n : 256))) {
		return false;
	}
	size_t need = squares ? squares_bytes(w, h, count) : palette ? (1 + count) * 4 + n : n * 4;
	if (need > EMBED_SOON_ONE || bytes != need + (squares ? 12 : 8) ||
		(squares && (p[3] != (PACKED_SQUARES | count) || p[4] != w || p[5] != h))) {
		return false;
	}
	for (int i = 0; i < soonCount; i++) {
		EmbedImage *e = soonList[i];
		if (e->soon != SOON_ASKED || e->pixels || e->packed || strcmp(name, e->name) != 0) {
			continue;
		}
		e->width = w, e->height = h, e->sized = true;
		e->palette = palette, e->opaque = (p[0] & EMBED_OPAQUE) != 0;
		e->file = data;
		if (palette) {
			e->packed = p + (squares ? 3 : 2);
			e->packedBytes = need;
		} else {
			e->pixels = p + 2;
		}
		e->soon = SOON_READY;
		soonBytes += need;
		as3_gc_squeeze_hook = embed_cache_drop;
		return true;
	}
	return false;
}

bool Embed_pending(int index, BitmapData *view)
{
	if (index < 0 || index >= soonCount || soonList[index]->likely) {
		return false;
	}
	EmbedImage *e = soonList[index];
	if (e->soon != SOON_READY) {
		return false;
	}
	memset(view, 0, sizeof *view);
	view->width = (int32_t)e->width, view->height = (int32_t)e->height;
	view->transparent = !e->opaque;
	view->embedName = e->name;
	view->pixels = e->pixels;
	view->packed = e->packed;
	return true;
}

static uint32_t *pixels_soon(EmbedImage *e, void *arg)
{
	(void)arg;
	size_t bytes = (size_t)e->width * e->height * sizeof(uint32_t);
	return e->pixels = bytes <= EMBED_SOON_ONE ? malloc(bytes) : NULL;
}

/* place i of the list goes (its block too, if it was not taken) */
static void soon_drop(int i, uint32_t reason)
{
	EmbedImage *e = soonList[i];
	(void)reason;
	image_hint(e, reason);
	JOB_NOTE(JOB_DROP, JobLog_name(e->name), e->soon == SOON_READY ? soon_bytes(e) : 0, reason, 0);
	if (e->soon == SOON_READY) {
		soonBytes -= soon_bytes(e);
		embed_release(e);
	}
	e->soon = 0;
	soonCount--;
	memmove(&soonList[i], &soonList[i + 1], (size_t)(soonCount - i) * sizeof *soonList);
	memmove(&soonSince[i], &soonSince[i + 1], (size_t)(soonCount - i) * sizeof *soonSince);
}

static void soon_shown(EmbedImage *e)
{
	for (int i = 0; e->soon != 0 && i < soonCount; i++) {
		if (soonList[i] == e) {
			soon_drop(i, HINT_SHOWN);
			return;
		}
	}
}

/* A PALETTE image (tools/port.py) as a PACKED bitmap (flash.h): its 32-bit pixels are made only if something
   needs them (a CPU write, a read of the whole picture). Small ones are kept packed (the cache, as the
   32-bit ones before). NULL: not a palette image, or packing off (BitmapData_packing): read as 32-bit pixels */
static BitmapData *embed_packed(const char *embedName, EmbedImage *e)
{
#ifdef FLASH_NO_PALETTE_LOAD /* diagnosis: palette images read as 32-bit pixels (to compare) */
	return NULL;
#endif
	if (!BitmapData_packing || (e->sized && !e->palette)) {
		return NULL;
	}
	const BitmapData *of = as3_gc_enabled ? embed_live(e) : NULL;
	if (of != NULL && (uint32_t)of->width == e->width && (uint32_t)of->height == e->height) {
		/* (taken before the new one is made: that can need room, and then of's block goes back to its file, @embed_second) */
		uint32_t *const packed = of->packed;
		BitmapData *bd = BitmapData_new(of->width, of->height, of->transparent, 0);
		bd->solid = false;
		as3_store_ptr(&bd->packed, packed);
		as3_store_ptr((void **)&bd->packedOf, (void *)of);
		bd->embedName = e->name;
		bd->embedGen = bd->gen;
		return bd;
	}
	uint32_t *fresh = NULL; /* read now (malloc), not kept: copied into the bitmap, then freed */
	if (e->packed == NULL && !e->sized) {
		BitmapData *raw = NULL;
		fresh = embed_read_packed(embedName, e, NULL, 0, &raw);
		if (raw != NULL) {
			raw->embedName = e->name;
			raw->embedGen = raw->gen;
			soon_shown(e);
			return raw;
		}
		if (fresh == NULL && !(e->sized && e->palette)) {
			return NULL; /* (a large palette image: only its size is known now) */
		}
	}
	if (e->packed == NULL && !embedCacheOff && e->packedBytes <= EMBED_CACHE_ONE &&
		embedCacheBytes + e->packedBytes <= Embed_cacheBytes) {
		if (fresh == NULL) {
			fresh = embed_read_packed(embedName, e, NULL, 0, NULL);
		}
		if (fresh != NULL) {
			as3_gc_squeeze_hook = embed_cache_drop;
			e->packed = fresh; /* kept from now on */
			embedCacheBytes += e->packedBytes;
			fresh = NULL;
		}
	}
	BitmapData *bd = BitmapData_new((int32_t)e->width, (int32_t)e->height, !e->opaque, 0);
	uint32_t *copy = as3_alloc_atomic(e->packedBytes);
	if (fresh != NULL) {
		memcpy(copy, fresh, e->packedBytes);
	} else if (e->packed != NULL) { /* making bd may have run out of memory and dropped the kept block */
		memcpy(copy, e->packed, e->packedBytes);
	} else if (embed_read_packed(embedName, e, copy, e->packedBytes, NULL) == NULL) {
		return NULL;
	}
	free(fresh);
	bd->solid = false;
	as3_store_ptr(&bd->packed, copy);
	bd->embedName = e->name;
	bd->embedGen = bd->gen;
	if (as3_gc_enabled) {
		embed_live_set(e, bd);
	}
	soon_shown(e);
	return bd;
}

BitmapData *Embed_bitmapData(const char *embedName)
{
	Foresee_picture(embedName);
#ifdef PORT_JOB_LOG
	{
		const EmbedImage *j = embed_entry(embedName);
		if (j != NULL) {
			char jobPath[512];
			as3_embed_path(jobPath, sizeof jobPath, embedName, ".argb");
			JOB_NOTE(JOB_NEED, JobLog_name(embedName), j->packedBytes, j->soon | aheadState(jobPath) << 4, j->packed != NULL || j->pixels != NULL || (as3_gc_enabled && embed_live(j) != NULL));
		}
	}
#endif
	/* "/assets/gfx/bunny.png" -> <root>/assets/gfx/bunny.png.argb */
	EmbedImage *e = embed_entry(embedName);
	if (e == NULL || e->missing) {
		return BitmapData_new(1, 1, true, 0xFFFF00FFu);
	}
	BitmapData *packed = embed_packed(embedName, e);
	if (packed != NULL) {
		return packed;
	}
	if (e->pixels == NULL && e->sized && can_cache_pixels(e)) {
		embed_read(embedName, e, pixels_cache, NULL); /* the second time: kept from now on */
	}
	if (e->pixels != NULL) {
		BitmapData *bd = BitmapData_new((int32_t)e->width, (int32_t)e->height, !e->opaque, 0);
		pixels_to_replace(bd);
		/* making it may have run out of memory and dropped the kept pixels (embed_cache_drop) */
		if (e->pixels != NULL) {
			memcpy(bd->pixels, e->pixels, (size_t)e->width * e->height * sizeof(uint32_t));
			bd->embedName = e->name;
			bd->embedGen = bd->gen;
			soon_shown(e);
			return bd;
		}
		embed_read(embedName, e, pixels_into, bd); /* read again from the file */
		bd->embedName = e->name;
		bd->embedGen = bd->gen;
		return bd;
	}
	BitmapData *bd = NULL;
	if (!embed_read(embedName, e, pixels_new_bitmap, &bd) || bd == NULL) {
		return BitmapData_new(1, 1, true, 0xFFFF00FFu);
	}
	bd->embedName = e->name;
	bd->embedGen = bd->gen;
	soon_shown(e);
	return bd;
}

#include "jpeg_decode.inc"
#include "png_rows.inc"

BitmapData *NativePicture_decodeJpeg(const As3Bytes *bytes)
{
	if (bytes == NULL || bytes->length < 4) {
		return NULL;
	}
	if (bytes->pages == NULL) {
		if (bytes->data == NULL) {
			return NULL;
		}
		return jpg_decode_bytes((const uint8_t *)bytes->data, (size_t)bytes->length);
	}
	FlashWork work;
	uint8_t *tmp = FlashWork_take(&work, (size_t)bytes->length);
	if (tmp == NULL) {
		return NULL;
	}
	As3Bytes_copyOut(bytes, 0, tmp, bytes->length);
	BitmapData *bd = jpg_decode_bytes(tmp, (size_t)bytes->length);
	FlashWork_give(&work);
	return bd;
}

/* One bit per pixel, contiguous across rows, least significant bit first.
   Callers cache only immutable SWF assets. Read the same alpha as getPixel32. */
As3Bytes *NativePicture_alphaMask(const BitmapData *bd)
{
	As3Bytes *bits = As3Bytes_new();
	if (bd == NULL || bd->width <= 0 || bd->height <= 0) {
		return bits;
	}
	uint32_t count = (uint32_t)bd->width * (uint32_t)bd->height;
	As3Bytes_set_length(bits, (count + 7) / 8);
	BITMAP_PIXELS(bd);
	for (uint32_t i = 0; i < count; i += 8) {
		unsigned byte = 0;
		for (uint32_t j = 0; j < 8 && i + j < count; j++) {
			if (bd->pixels[i + j] >> 24) {
				byte |= 1u << j;
			}
		}
		As3Bytes_set(bits, (int32_t)(i >> 3), (int32_t)byte);
	}
	return bits;
}

/* flash.h Embed_ahead / Embed_readAhead: the names told, read one by one in frames with time to spare */
static char **aheadNames;
static int aheadCount, aheadRoom, aheadNext;

void Embed_ahead(const char *embedName)
{
	if (aheadCount == aheadRoom) {
		int room = aheadRoom > 0 ? aheadRoom * 2 : 64;
		char **more = realloc(aheadNames, (size_t)room * sizeof *more);
		if (more == NULL) {
			return;
		}
		aheadNames = more;
		aheadRoom = room;
	}
	size_t n = strlen(embedName) + 1;
	char *name = malloc(n);
	if (name != NULL) {
		memcpy(name, embedName, n);
		aheadNames[aheadCount++] = name;
	}
	if (aheadRunning()) {
		EmbedImage *e = embed_entry(embedName);
		if (e != NULL && !e->missing && e->pixels == NULL && e->packed == NULL) {
			char path[512];
			as3_embed_path(path, sizeof path, embedName, ".argb");
			aheadWant(path, LOAD_SOON);
		}
	}
}

uint32_t NativePicture_hintStamp(uint32_t previous, uint32_t evictions)
{
	/* One tick per recorded frame. A display eviction advances past the
	   entire coalescing window even within a frame. Reserve zero for an
	   unseen character. At wrap, err toward one earlier notification. */
	enum { SLACK = 64 - 50 }; /* soon_expire pressure age minus SwfClip.AHEAD */
	uint32_t stamp = Gpu_frameNo + evictions * (SLACK + 2u);
	if (previous && stamp - previous <= SLACK) {
		return 0;
	}
	return stamp ? stamp : UINT32_MAX;
}

bool NativePicture_visibleAhead(void)
{
#ifdef PORT_VISIBLE_AHEAD
	return aheadRunning();
#else
	return false;
#endif
}

void NativePicture_promote(const char *name)
{
	if (NativePicture_visibleAhead()) {
		char path[512];
		as3_embed_path(path, sizeof path, name, ".argb");
		aheadPromote(path);
	}
}

static void soon_confirm(EmbedImage *e)
{
	bool likely = e->likely;
	for (int i = likely ? soonCount - 1 : 0; i >= 0 && i < soonCount && soonList[i]->likely == likely;
			i += likely ? -1 : 1) {
		if (soonList[i] == e) {
			soonSince[i] = Gpu_frameNo;
			image_hint(e, likely ? HINT_LIKELY :
				(e->soon == SOON_READY ? HINT_RENEWED_READY : HINT_RENEWED_PENDING));
			break;
		}
	}
}

void Embed_now(const char *embedName)
{
	bool worker = aheadRunning();
	if (!worker && !soonCount) {
		return;
	}
	EmbedImage *e = embed_lookup(embedName, worker);
	/* First visible use can occur well after placement. Confirm before the ready-buffer and worker early returns.
	   A grid also reports optional tiles here. Do not promote those. */
	if (e && e->soon && !e->likely) {
		soon_confirm(e);
	}
	if (!worker || e == NULL || e->missing || e->pixels != NULL || e->packed != NULL || (as3_gc_enabled && embed_live(e) != NULL)) {
		return;
	}
	char path[512];
	as3_embed_path(path, sizeof path, embedName, ".argb");
	aheadWant(path, LOAD_FRAME);
}

/* every name read (or no room left): the list goes */
static void ahead_done(void)
{
	for (int i = 0; i < aheadCount; i++) {
		free(aheadNames[i]);
	}
	free(aheadNames);
	aheadNames = NULL;
	aheadCount = aheadRoom = aheadNext = 0;
}

/* where the likely ones begin */
static int soon_likely(void)
{
	int i = soonCount;
	while (i > 0 && soonList[i - 1]->likely) {
		i--;
	}
	return i;
}

/* A skipped scene can fill even the unread part of the queue. Allow a
   little more than the timeline's 50 frames before reclaiming slots. */
static void soon_expire(uint32_t age)
{
	/* Renewing the first entry does not move it. A later entry can now
	   be older. Track the next idle sweep here, without polling every slot
	   on every frame. Removal or renewal may cause an early sweep only. */
	soonOldest = Gpu_frameNo;
	for (int i = soonCount - 1; i >= 0; i--) {
		if (soonList[i]->likely) {
			continue;
		}
		uint32_t elapsed = Gpu_frameNo - soonSince[i];
		if (elapsed > age) {
			soon_drop(i, soonList[i]->soon == SOON_READY ? HINT_EXPIRED_READY : HINT_EXPIRED_PENDING);
		} else if (elapsed > Gpu_frameNo - soonOldest) {
			soonOldest = soonSince[i];
		}
	}
}

void Embed_soon(const char *embedName, bool likely)
{
	/* A squeeze disables long-lived copies. Short-lived timeline requests
	   can still be queued: soon_read checks headroom before loading. */
	EmbedImage *e = !BitmapData_packing || (embedCacheOff && as3_gc_free_kb == NULL) ? NULL : embed_entry(embedName);
	if (e != NULL && e->soon && e->likely == likely) {
		/* Keep the original queue position and buffer. A fresh imminent
		   placement can renew a waiting or ready page. A guess cannot
		   extend an imminent request or retain a speculative ready page. */
		if (!likely || e->soon == SOON_ASKED) {
			soon_confirm(e);
		}
		return;
	}
	if (e != NULL && e->soon != 0 && e->likely && !likely) { /* it comes now */
		int i = soon_likely(), k = i;
		while (soonList[k] != e) {
			k++;
		}
		memmove(&soonList[i + 1], &soonList[i], (size_t)(k - i) * sizeof *soonList);
		memmove(&soonSince[i + 1], &soonSince[i], (size_t)(k - i) * sizeof *soonSince);
		image_hint(e, HINT_ASKED);
		soonList[i] = e, soonSince[i] = Gpu_frameNo, e->likely = false, e->told = 0;
		return;
	}
	if (e == NULL || e->soon != 0 || e->missing || e->pixels != NULL || e->packed != NULL ||
		(as3_gc_enabled && embed_live(e) != NULL)) {
		return;
	}
	if (soonCount == SOON) {
		/* Reclaim only abandoned, unread guesses here. Ready data still
		   belongs to its consumer. The worker has its own expiry policy. */
		for (int k = soonCount - 1; k >= 0 && soonList[k]->likely; k--) {
			if (soonList[k]->soon == SOON_ASKED && Gpu_frameNo - soonSince[k] > 64) {
				soon_drop(k, HINT_STALE);
			}
		}
		if (!likely) {
			soon_expire(64);
		}
	}
	int i = likely ? soonCount : soon_likely();
	if (soonCount == SOON) {
		if (i == soonCount) {
			image_hint(e, HINT_REFUSED);
			JOB_NOTE(JOB_DROP, JobLog_name(e->name), 0, HINT_REFUSED, 0);
			return;
		}
		soon_drop(soonCount - 1, HINT_SUPERSEDED);
	}
	memmove(&soonList[i + 1], &soonList[i], (size_t)(soonCount - i) * sizeof *soonList);
	memmove(&soonSince[i + 1], &soonSince[i], (size_t)(soonCount - i) * sizeof *soonSince);
	image_hint(e, likely ? HINT_LIKELY : HINT_ASKED);
	if (soonCount == 0) {
		soonOldest = Gpu_frameNo;
	}
	e->soon = SOON_ASKED, e->likely = likely;
	soonList[i] = e, soonSince[i] = Gpu_frameNo, e->told = 0;
	soonCount++;
#ifdef PORT_JOB_LOG
	char jobPath[512];
	as3_embed_path(jobPath, sizeof jobPath, e->name, ".argb");
	JOB_NOTE(JOB_ASK, JobLog_name(e->name), JobLog_name(jobPath), 0, !likely);
#endif
}

/* no room: the likely ones that were read go, the last first, for one that comes now (or for the game) */
static void soon_makeRoom(size_t room, bool comes)
{
	for (int i = soonCount - 1; i >= 0 && soonBytes >= room && soonList[i]->likely && (soonBytes > room + EMBED_SOON_ONE || comes); i--) {
		if (soonList[i]->soon == SOON_READY) {
			soon_drop(i, HINT_BUDGET);
		}
	}
}

/* its file is read into memory that waits for its show. word: the first of the file */
static void soon_fill(EmbedImage *e, uint32_t word, bool readyOnly)
{
	as3_gc_squeeze_hook = embed_cache_drop;
	if (word & EMBED_PALETTE) {
		e->packed = embed_read_packed_mode(e->name, e, NULL, 0, NULL, readyOnly);
	} else if (word != 0) {
		embed_read_mode(e->name, e, pixels_soon, NULL, readyOnly);
	}
	if (e->soon != SOON_ASKED) {
		return; /* memory ran out: the list went (embed_cache_drop); what was read is kept as any other */
	}
	if (e->packed != NULL || e->pixels != NULL) {
		e->soon = SOON_READY;
		soonBytes += soon_bytes(e);
		return;
	}
	for (int i = 0; i < soonCount; i++) {
		if (soonList[i] == e) {
			soon_drop(i, HINT_CACHE_MISS);
			return;
		}
	}
}

/* WITH THE READER ON THE OTHER CORE it is told every name at once, and what is there is taken in whatever order it comes. It was told the first six, and the list
   went on only when the first of them was there: of the pictures that were missing when a film drew them, two thirds were on this list, asked for ten frames and
   more before, while the reader had nothing to do in 95 % of its time (Azahar, three films, 2027-01-01, platform/common/joblog.h). True: some were taken */
static bool soon_deliver(size_t room)
{
	enum { AGAIN = 16, TAKE = 24 }; /* frames until the reader is told once more that it is wanted (readahead.c KEEP_FRAMES); pictures in a frame */
	char path[512];
	for (int i = 0; i < soonCount; i++) {
		EmbedImage *e = soonList[i];
		if (e->soon != SOON_ASKED || (e->told != 0 && Gpu_frameNo + 1 - e->told < AGAIN) || (e->likely && soonBytes >= room)) {
			continue;
		}
		as3_embed_path(path, sizeof path, e->name, ".argb");
		if (e->told != 0 && aheadState(path) == 4) { /* (no such file: the program finds out by itself) */
			soon_drop(i--, HINT_UNAVAILABLE);
			continue;
		}
		aheadWantFor(path, e->likely ? LOAD_SOON : LOAD_NOW, e);
		e->told = Gpu_frameNo + 1;
	}
	int took = 0, at = -1;
	void *of = NULL;
	while (took < TAKE && (at = aheadNextReady(at, &of)) >= 0) {
		EmbedImage *e = of;
		if (e->soon != SOON_ASKED || e->packed != NULL || e->pixels != NULL) {
			aheadLeave(at);
			continue;
		}
		soon_makeRoom(room, !e->likely);
		if (soonBytes >= room) {
			break; /* (they wait in the reader, which has room of its own) */
		}
		as3_embed_path(path, sizeof path, e->name, ".argb");
		uint32_t word = 0;
		if (aheadOffer(path, e->name)) {
			Embed_delivered++;
			took++;
		} else if (!aheadPeek(path, &word, sizeof word) || (word & EMBED_DEFLATE)) {
			/* There was no room to unpack it: it stays in the reader as it is, a few KB, and is unpacked when it is shown. To try here took the file, found no
			   room either and lost it */
			aheadLeave(at);
		} else {
			soon_fill(e, word, true);
			took++;
		}
	}
	return took > 0;
}

/* the next picture of Embed_soon that is not read yet. True: one was read */
static bool soon_read(void)
{
	/* a painted room is 5 MB and more (Lume): up to a quarter of what is free now */
	size_t most = (size_t)16 << 20, room = as3_gc_free_kb != NULL ? (size_t)as3_gc_free_kb() * 256 + soonBytes / 4 : Embed_cacheBytes;
	if (embedCacheOff) {
		/* After a squeeze leave 8 MiB free and spend at most a quarter
		   of the excess on the next scene. Keep the permanent cache off. */
		const size_t reserve = ((size_t)8 << 20) / 4;
		room = room > reserve ? room - reserve : 0;
		most = (size_t)2 << 20;
	}
	room = room < most ? room : most;
	JOB_NOTE(JOB_ROOM, soonBytes / 1024, room / 1024, soonCount, embedCacheOff);
	if (soonBytes >= room || Gpu_frameNo - soonOldest > 3600) {
		soon_expire(soonBytes >= room ? 64 : 3600);
	}
	if (aheadRunning()) {
		return soon_deliver(room);
	}
	int next = 0;
	while (next < soonCount && soonList[next]->soon == SOON_READY) {
		next++;
	}
	soon_makeRoom(room, next < soonCount && !soonList[next]->likely);
	if (next >= soonCount || soonBytes >= room) {
		return false;
	}
	EmbedImage *e = soonList[next];
	if (e->packed != NULL || e->pixels != NULL) { /* (it was read by itself in the meantime) */
		soon_drop(next, HINT_CACHE_MISS);
		return true;
	}
	char path[512];
	as3_embed_path(path, sizeof path, e->name, ".argb");
	uint32_t word = 0;
	FILE *f = fopen(path, "rb");
	if (f != NULL && fread(&word, sizeof word, 1, f) != 1) {
		word = 0;
	}
	if (f != NULL) {
		fclose(f);
	}
	soon_fill(e, word, false);
	return true;
}

/* A ready raw stream is consumable once. Check the half-cache bound
   after reading its header without opening it again for the pixels. */
static uint32_t *pixels_idle(EmbedImage *e, void *arg)
{
	size_t bytes = (size_t)e->width * e->height * sizeof(uint32_t);
	return embedCacheBytes + bytes <= Embed_cacheBytes / 2 ? pixels_cache(e, arg) : NULL;
}

bool Embed_readAhead(void)
{
	TextField_fontTick();
	if (soonCount > 0 && soon_read()) {
		return true;
	}
	while (aheadNext < aheadCount) {
		/* half of the cache at most: what the game loads by itself keeps its room */
		if (embedCacheOff || embedCacheBytes >= Embed_cacheBytes / 2) {
			ahead_done();
			return false;
		}
		const char *name = aheadNames[aheadNext++];
		EmbedImage *e = embed_entry(name);
		if (e == NULL || e->missing || e->pixels != NULL || e->packed != NULL) {
			continue;
		}
		const bool readyOnly = aheadRunning();
		if (readyOnly) { /* the workers read it: leave it for a frame when it is ready */
			char path[512];
			as3_embed_path(path, sizeof path, name, ".argb");
			if (!aheadSettled(path)) {
				aheadNext--;
				return false;
			}
			if (!aheadReady(path)) {
				return false; /* expired, refused or failed. Demand can retry. */
			}
		}
		/* as Embed_bitmapData keeps it: a palette image packed, another one as its pixels */
		if (BitmapData_packing && !(e->sized && !e->palette)) {
			uint32_t *fresh = embed_read_packed_mode(name, e, NULL, 0, NULL, readyOnly);
			if (fresh != NULL) {
				if (e->packedBytes <= EMBED_CACHE_ONE && embedCacheBytes + e->packedBytes <= Embed_cacheBytes / 2) {
					as3_gc_squeeze_hook = embed_cache_drop;
					e->packed = fresh;
					embedCacheBytes += e->packedBytes;
				} else {
					free(fresh);
				}
				return true;
			}
			if (e->palette || !e->sized) {
				return true; /* (a broken file: Embed_bitmapData tells) */
			}
		}
		if (!e->sized) {
			if (readyOnly) {
				return embed_read_mode(name, e, pixels_idle, NULL, true);
			}
			embed_read(name, e, NULL, NULL);
		}
		if (e->sized && !e->missing && (size_t)e->width * e->height * 4u <= EMBED_CACHE_ONE &&
			embedCacheBytes + (size_t)e->width * e->height * 4u <= Embed_cacheBytes / 2) {
			embed_read_mode(name, e, pixels_cache, NULL, readyOnly);
		}
		return true;
	}
	if (aheadNames != NULL) {
		ahead_done();
	}
	return false;
}

bool Embed_exists(const char *embedName)
{
	EmbedImage *e = embed_entry(embedName);
	if (e != NULL && !e->sized && !e->missing) {
		embed_read(embedName, e, NULL, NULL);
	}
	return e != NULL && !e->missing;
}

int32_t Embed_bitmapWidth(const char *embedName)
{
	EmbedImage *e = embed_entry(embedName);
	if (e != NULL && !e->sized && !e->missing) {
		embed_read(embedName, e, NULL, NULL);
	}
	return e == NULL || e->missing ? 1 : (int32_t)e->width;
}

/* ---- Stereo mirror ---------------------------------------------------------
 * ADAPTATION (3DS only, off unless Stereo_right is set): every write into
 * Stereo_left (the camera buffer) is repeated into Stereo_right, shifted by
 * Stereo_dx pixels. The flixel draw adapters set Stereo_dx per object from its
 * depth. One draw pass feeds both eyes, so no game state is touched twice. */
BitmapData *Stereo_left, *Stereo_right;
int32_t Stereo_dx;
int32_t Stereo_maxShift;
bool Stereo_twins;
bool Stereo_wanted;

int32_t Stereo_enter(float depth)
{
	int32_t was = Stereo_dx;
	Stereo_wanted = true;
	if (depth > 1) {
		depth = 1;
	}
	if (depth < -1) {
		depth = -1;
	}
	Stereo_dx = Stereo_maxShift > 0 ? (int32_t)floorf(depth * (float)Stereo_maxShift + 0.5f) : 0;
	return was;
}

void Stereo_leave(int32_t was)
{
	Stereo_dx = was;
}

int32_t NativePicture_stereoEnter(double depth)
{
	return Stereo_enter((float)depth);
}

void NativePicture_stereoLeave(int32_t was)
{
	Stereo_leave(was);
}

static struct { bool on; float plane[3]; } face;

void Stereo_face(const float *c)
{
	face.on = c != NULL && Stereo_maxShift > 0;
	if (c == NULL) {
		return;
	}
	Stereo_wanted = true;
	if (!face.on) {
		return;
	}
	float x1 = c[3] - c[0], y1 = c[4] - c[1], s1 = c[5] - c[2], x2 = c[6] - c[0], y2 = c[7] - c[1], s2 = c[8] - c[2];
	float det = x1 * y2 - x2 * y1, gx = 0, gy = 0;
	if (fabsf(det) > 1e-3f) {
		gx = (s1 * y2 - s2 * y1) / det, gy = (x1 * s2 - x2 * s1) / det;
	}
	if (!(fabsf(gx) < 0.5f && fabsf(gy) < 0.5f)) { /* seen from its edge, or no number: nothing of it is seen, but its picture must not fold */
		gx = gy = 0;
	}
	face.plane[0] = gx, face.plane[1] = gy;
	face.plane[2] = (c[2] + c[5] + c[8] - gx * (c[0] + c[3] + c[6]) - gy * (c[1] + c[4] + c[7])) / 3;
	face.on = isfinite(face.plane[2]);
}

bool Stereo_faceNow(float plane[3])
{
	if (face.on) {
		memcpy(plane, face.plane, sizeof face.plane);
	}
	return face.on;
}

static struct { bool on; StereoField f; } field;

void Stereo_field(const StereoField *f)
{
	field.on = f != NULL && Stereo_maxShift > 0;
	if (f != NULL) {
		Stereo_wanted = true;
		field.f = *f;
	}
}

const StereoField *Stereo_fieldNow(void)
{
	return field.on ? &field.f : NULL;
}

static struct { bool on; Number ground, rise; float nearest; } standing;

void Stereo_stand(Number ground, Number rise, float nearest)
{
	standing.on = Stereo_maxShift > 0;
	standing.ground = ground, standing.rise = rise, standing.nearest = nearest;
}

static struct { bool on; StereoDepth d; } relief;

void Stereo_lie(void)
{
	standing.on = false;
	relief.on = false;
}

void Stereo_picture(const StereoDepth *depth)
{
	relief.on = Stereo_maxShift > 0 && depth->w > 0 && depth->h > 0 && depth->values != NULL;
	relief.d = *depth;
}

bool Stereo_hasPicture(void)
{
	return relief.on;
}

void Stereo_pictureEnd(void)
{
	relief.on = false;
}

/* THE RIGHT EYE'S PICTURES of the last pictures in relief. A frame of an animation comes back, a fade changes only the tint:
   the key is the part of the sheet that the sprite's frame looks at (a view), else the bitmap and its gen */
enum { RELIEF_KEPT = 64, RELIEF_PIXELS = 900 * 1024 }; /* (so many of any size, but not more pixels than twelve big ones have) */
static int32_t reliefPixels;
static struct ReliefKept {
	StereoDepth depth;
	int32_t max;
	bool left, right;
	uintptr_t block; /* hidden: it must not keep the block alive */
	uint32_t serial, gen;
	int32_t x, y;
	BitmapData *made;
	uint32_t asked;
} reliefKept[RELIEF_KEPT];
static uint32_t reliefAsks;

static void relief_row(const BitmapData *s, int32_t y, uint32_t *out)
{
	if (s->pixels != NULL) {
		memcpy(out, s->pixels + (size_t)y * (size_t)s->width, (size_t)s->width * sizeof *out);
		return;
	}
	size_t at = (size_t)(s->viewY + y) * (size_t)s->viewStride + (size_t)s->viewX;
	if (!s->viewPacked) {
		memcpy(out, s->viewPixels + at, (size_t)s->width * sizeof *out);
		return;
	}
	PackedPixels from = Packed_open(s->viewPixels, s->viewStride);
	Packed_read(&from, s->viewX, s->viewY + y, s->width, 1, out, s->width);
}

/* t / 256 of the way from a to b. What is empty has no colour of its own */
static inline uint32_t relief_mix(uint32_t a, uint32_t b, uint32_t t)
{
	if (a == b || t == 0) {
		return a;
	}
	if (a >> 24 == 0) {
		a = b & 0xFFFFFFu;
	} else if (b >> 24 == 0) {
		b = a & 0xFFFFFFu;
	}
	uint32_t rb = (((a & 0xFF00FFu) * (256 - t) + (b & 0xFF00FFu) * t) >> 8) & 0xFF00FFu;
	uint32_t ag = ((a >> 8 & 0xFF00FFu) * (256 - t) + (b >> 8 & 0xFF00FFu) * t) & 0xFF00FF00u;
	return rb | ag;
}

/* ONE ROW FOR THE RIGHT EYE. The row is a line of pixels, c[x] at the place x + shift[x] (in 1/256 of a pixel), and the line has
   no gap: a pixel of the new row is the mix of the two it lies between, so a slope in the depth is a slope in the picture and
   not a row of steps. (Until 2026-12-05 every pixel had one of 8 levels and moved by whole pixels: the edges of the levels
   were to be seen.) Where the line goes back (the left side of something near) the nearer part wins. Where it is torn (the
   right side of something near, if the depth has a hard edge there) the farther side goes on in the hole, mirrored */
static void relief_shift(const uint32_t *c, const int16_t *shift, int32_t w, bool left, bool right, uint32_t *out, int16_t *near)
{
	enum { ONE = 256, TORN = 3 * ONE, NONE = INT16_MAX };
	int32_t full = w + 2 * STEREO_MARGIN, first = full, last = -1;
	for (int32_t i = 0; i < full; i++)
		near[i] = NONE;
	for (int32_t x = 0; x < w; x++) {
		int32_t s = shift[x], a = (STEREO_MARGIN + x) * ONE + s, to = x + 1 < w ? shift[x + 1] : s;
		int32_t wide = x + 1 < w ? ONE + to - s : 1; /* (the last one: where it lies itself) */
		if (wide <= 0) {
			continue;
		}
		for (int32_t u = (a + ONE - 1) >> 8, end = a + wide; u * ONE < end; u++) {
			if (u < 0 || u >= full) {
				continue;
			}
			int32_t on = u * ONE - a, z = s;
			uint32_t colour = c[x];
			if (on != 0 && wide >= TORN) { /* (the line goes ahead: the farther side is the right one) */
				int32_t back = x + 1 + ((end - u * ONE) >> 8);
				back = back < w && shift[back] > to - ONE / 2 && shift[back] < to + ONE / 2 ? back : x + 1;
				colour = c[back], z = to;
			} else if (on != 0) {
				int32_t t = wide == ONE ? on : on * ONE / wide;
				colour = relief_mix(c[x], c[x + 1], (uint32_t)t), z = s + (((to - s) * t) >> 8);
			}
			if (z < near[u]) {
				out[u] = colour, near[u] = (int16_t)z;
			}
			first = u < first ? u : first, last = u > last ? u : last;
		}
	}
	if (last < 0) {
		memset(out, 0, (size_t)full * sizeof *out);
		return;
	}
	for (int32_t x = first + 1; x < last; x++) /* (a place that only the empty side of a fold reached) */
		if (near[x] == NONE) {
			out[x] = out[x - 1], near[x] = near[x - 1];
		}
	/* beyond its sides the ground goes on, mirrored too, but not what stands near the side before it. Where the side is of one colour
	   that goes on: mirrored, a thing a few pixels from the side was there twice */
	int32_t side = near[first], other = near[last];
	bool plain = first == last || out[first] == out[first + 1], plainToo = first == last || out[last] == out[last - 1];
	for (int32_t k = 0; k < first; k++)
		out[first - 1 - k] = !left ? 0 : !plain && first + k <= last && near[first + k] > side - ONE / 2 ? out[first + k] : out[first];
	for (int32_t k = 0; last + 1 + k < full; k++)
		out[last + 1 + k] = !right ? 0 : !plainToo && last - k >= first && near[last - k] > other - ONE / 2 ? out[last - k] : out[last];
}

/* the shift of each value 0 (far) .. 255 (near), in 1/256 of a pixel */
static void relief_values(int32_t *shift)
{
	const StereoDepth *d = &relief.d;
	float scale = (float)Stereo_maxShift / 8.0f, level = floorf(d->level * scale + 0.5f);
	for (int i = 0; i < 256; i++) {
		float px = level + (d->farthest + (d->nearest - d->farthest) * (float)i / 255.0f - d->level) * scale;
		px = px < -STEREO_MARGIN ? -STEREO_MARGIN : px > STEREO_MARGIN ? STEREO_MARGIN : px;
		shift[i] = (int32_t)floorf(px * 256.0f + 0.5f);
	}
}

static bool relief_make(const BitmapData *source, struct ReliefKept *k)
{
	const StereoDepth *d = &relief.d;
	int32_t w = source->width, h = source->height, full = w + 2 * STEREO_MARGIN, of[256];
	const uint8_t *values = d->values(d->key);
	uint32_t *row = values != NULL ? malloc((size_t)w * (sizeof *row + sizeof(int16_t)) + (size_t)full * sizeof(int16_t)) : NULL;
	if (row == NULL) {
		return false;
	}
	relief_values(of);
	int16_t *shift = (int16_t *)(row + w), *near = shift + w;
	if (k->made == NULL || k->made->width != full || k->made->height != h) {
		k->made = BitmapData_new(full, h, true, 0);
	}
	BITMAP_PIXELS(k->made);
	BITMAP_WRITTEN(k->made);
	k->made->solid = false;
	int32_t across = d->across > 0 ? d->across : w, down = d->across > 0 ? d->down : h;
	for (int32_t y = 0; y < h; y++) {
		int32_t vy = d->y + y;
		const uint8_t *v = values + (size_t)(vy < 0 ? 0 : vy >= down ? down - 1 : vy) * (size_t)across;
		for (int32_t x = 0; x < w; x++) {
			int32_t vx = d->x + x;
			shift[x] = (int16_t)of[v[vx < 0 ? 0 : vx >= across ? across - 1 : vx]];
		}
		relief_row(source, y, row);
		for (int32_t x = 0; !source->transparent && x < w; x++)
			row[x] |= 0xFF000000u;
		uint32_t *out = k->made->pixels + (size_t)y * (size_t)full;
		relief_shift(row, shift, w, k->left || d->block, k->right || d->block, out, near);
		if (d->block) {
			memset(out, 0, STEREO_MARGIN * sizeof *out);
			memset(out + STEREO_MARGIN + w, 0, STEREO_MARGIN * sizeof *out);
		}
	}
	free(row);
	return true;
}

static bool relief_same(const struct ReliefKept *k, const struct ReliefKept *l)
{
	const StereoDepth *a = &k->depth, *b = &l->depth;
	return a->values == b->values && a->key == b->key && a->farthest == b->farthest && a->nearest == b->nearest && a->level == b->level &&
		a->across == b->across && a->down == b->down && a->x == b->x && a->y == b->y && a->block == b->block &&
		(a->block || (k->left == l->left && k->right == l->right)) && k->max == l->max && k->block == l->block && k->serial == l->serial &&
		k->gen == l->gen && k->x == l->x && k->y == l->y;
}

int32_t Stereo_flatShift(void)
{
	return relief.on ? (int32_t)floorf(relief.d.level * (float)Stereo_maxShift / 8.0f + 0.5f) : 0;
}

/* a place for a new picture of w x h pixels: the one that was not asked for the longest time, or an empty one while there are few. NULL: this frame's
   commands read all of them, and none of those may be painted over */
static struct ReliefKept *relief_place(int32_t w, int32_t h)
{
	for (;;) {
		struct ReliefKept *old = NULL, *empty = NULL;
		for (int i = 0; i < RELIEF_KEPT; i++) {
			struct ReliefKept *k = &reliefKept[i];
			if (k->made == NULL) {
				empty = k;
			} else if (k->made->gpuReadFrame != Gpu_frameNo && (old == NULL || k->asked < old->asked)) {
				old = k;
			}
		}
		if (empty != NULL && (old == NULL || reliefPixels + w * h <= RELIEF_PIXELS)) {
			reliefPixels += w * h;
			return empty;
		}
		if (old == NULL || (old->made->width == w && old->made->height == h)) {
			return old;
		}
		reliefPixels -= old->made->width * old->made->height;
		old->made = NULL;
	}
}

BitmapData *Stereo_rightPicture(const BitmapData *source, bool left, bool right)
{
	if (!relief.on || source == NULL || source->width != relief.d.w || source->height != relief.d.h || source->gpuSurface || source->gpuView ||
		source->solid) {
		return NULL;
	}
	if (source->pixels == NULL && source->viewPixels == NULL) {
		BITMAP_PIXELS(source);
	}
	struct ReliefKept want = {.depth = relief.d, .max = Stereo_maxShift, .left = left, .right = right};
	if (source->pixels == NULL) {
		want.block = ~(uintptr_t)source->viewPixels, want.x = source->viewX, want.y = source->viewY;
		want.serial = source->viewOf != NULL ? ((const BitmapData *)source->viewOf)->serial : 0;
	} else {
		want.serial = source->serial, want.gen = source->gen;
	}
	for (int i = 0; i < RELIEF_KEPT; i++) {
		struct ReliefKept *k = &reliefKept[i];
		if (k->made != NULL && relief_same(k, &want)) {
			k->asked = ++reliefAsks;
			return k->made;
		}
	}
	if (relief.d.values(relief.d.key) == NULL) { /* (before another one loses its place) */
		return NULL;
	}
	struct ReliefKept *old = relief_place(source->width + 2 * STEREO_MARGIN, source->height);
	if (old == NULL) {
		return NULL;
	}
	want.made = old->made;
	*old = want;
	if (!relief_make(source, old)) {
		old->depth.values = NULL;
		old->made = NULL, reliefPixels -= (source->width + 2 * STEREO_MARGIN) * source->height;
		return NULL;
	}
	old->asked = ++reliefAsks;
	return old->made;
}

/* the shift of a row of the picture; feet: the shift at the ground */
static int32_t stand_dx(int32_t feet, Number row)
{
	Number up = standing.ground - row;
	int32_t dx = feet - (up > 0 ? (int32_t)as3_floor(up * standing.rise * Stereo_maxShift / 8 + 0.5) : 0);
	int32_t nearest = (int32_t)floorf(standing.nearest * (float)Stereo_maxShift + 0.5f);
	return dx < nearest ? (nearest < feet ? nearest : feet) : dx;
}

/* is this the picture the player sees (not a bitmap on the way there)? */
static bool stand_into(const BitmapData *self)
{
	return standing.on && (self->stageCanvas || self->gpuView || self == Gpu_screen || (Stereo_twins && self->stereoTwin != NULL));
}

/* copyPixels of something that stands: bands of rows that share one shift */
static bool stand_copy(BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha)
{
	if (!stand_into(self) || !mergeAlpha || r.height < 1) {
		return false;
	}
	int32_t feet = Stereo_dx, h = (int32_t)r.height;
	Number top = trunc(p.y);
	standing.on = false;
	for (int32_t y0 = 0; y0 < h;) {
		int32_t dx = stand_dx(feet, top + y0 + 0.5), y1 = y0 + 1;
		while (y1 < h && stand_dx(feet, top + y1 + 0.5) == dx)
			y1++;
		Stereo_dx = dx;
		BitmapData_copyPixels(self, source, Rectangle_new(r.x, r.y + y0, r.width, y1 == h ? r.height - y0 : y1 - y0), Point_new(p.x, p.y + y0), mergeAlpha);
		y0 = y1;
	}
	Stereo_dx = feet;
	standing.on = true;
	return true;
}

/* the right-eye bitmap that mirrors writes into `self` (NULL = none) */
/* Speed diagnosis on the PC: FLASH_CPU_CALLS=1 (2: with the calls that led to it) prints every drawing call that the GPU did not take
   (it runs on the CPU, pixel by pixel, on the 3DS too): kind, source size -> target size, and whether
   the target is a GPU surface / camera view. Count them with sort | uniq -c. */
static void cpu_call(const char *kind, const BitmapData *source, const BitmapData *self)
{
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("FLASH_CPU_CALLS");
		on = e != NULL ? atoi(e) : 0;
	}
	if (!on || !Gpu_recording) { /* the game's frame, not the PC's reference player */
		return;
	}
	/* why the target is not a GPU surface: noauto (demoted for good), shown = how often it was seen new */
	fprintf(stderr, "CPUCALL %s %dx%d -> %dx%d%s%s%s shown%d %p\n", kind, source ? (int)source->width : 0,
		source ? (int)source->height : 0, (int)self->width, (int)self->height, self->gpuSurface ? " surface" : "",
		self->gpuView ? " view" : "", self->gpuNoAuto ? " noauto" : "", (int)self->shownChanged, (const void *)self);
	if (on >= 2 && as3_gc_stackHook != NULL) { /* 2: who asked for it */
		as3_gc_stackHook();
	}
}

static BitmapData *stereo_target(BitmapData *self)
{
	BitmapData *right = Stereo_twins && self->stereoTwin != NULL ? self->stereoTwin : self == Stereo_left ? Stereo_right : NULL;
	BITMAP_PIXELS(right);
	return right;
}

/* the bitmap the right eye reads instead of `source` (NULL = do not mirror this call) */
static const BitmapData *stereo_source(const BitmapData *source)
{
	if (Stereo_twins && source->stereoTwin != NULL) {
		BITMAP_PIXELS(source->stereoTwin);
		return source->stereoTwin;
	}
	if (source == Stereo_left) {
		return NULL;
	}
	return source;
}

/* a bitmap without pixels yet (flash.h BITMAP_PIXELS) that a whole fill, colour transform or copy can
   just give a new colour: not one the GPU draws into, not a stereo eye (each write is mirrored there).
   Flixel's createGraphic boxes, fades and flashes (Snailiad: full-screen ones, each with a frame bitmap
   that calcFrame copies and fades every frame) stay one colour and need no pixels. */
static bool lazy_whole(const BitmapData *self)
{
	return BITMAP_ONE_COLOUR(self) && !self->gpuSurface && !self->gpuView && self != Gpu_screen &&
		!(Stereo_twins && self->stereoTwin != NULL) && self != Stereo_left && self != Stereo_right;
}

static void lazy_recolour(BitmapData *self, uint32_t color)
{
	if (self->solid && self->solidColor == color) {
		return; /* already this colour everywhere: nothing changes */
	}
	BITMAP_WRITTEN(self);
	self->recGen++;
	self->lazyColor = self->solidColor = color;
	self->solid = true;
	self->copyFrom = 0;
}

#include "bitmap_sheet.h"

void BitmapData_fillRect(BitmapData *self, Rectangle rect, uint32_t color)
{
	FLASH_PROF(FLASH_PROF_FILL, self, NULL);
	if (lazy_whole(self) && covers(self, rect)) {
		lazy_recolour(self, self->transparent ? color : (color | 0xFF000000u));
		return;
	}
	if (!covers(self, rect) && BitmapData_inParts(self) && sheet_fill(self, rect, color)) {
		return;
	}
	/* a view (flash.h) filled all over: its pixels were never made and are not needed now. Made for the fill, the
	   bitmap could not be a view again: a letter cleared and stamped anew was copied pixel by pixel every time.
	   The same for a small bitmap with pixels cleared to nothing while a frame is recorded (the next stamp makes
	   it a view again) */
	if (self != NULL && covers(self, rect) &&
		(((self->viewPixels != NULL || self->packed != NULL || self->away) && self->pixels == NULL) ||
			(self->pixels != NULL && BitmapData_lazyPixels && as3_gc_enabled &&
				!(Gpu_recording && self->stageCanvas) && /* the GPU's own path has to see a canvas (tests @gfx_canvas_room_late) */
				(self->pixelsShared ||
					(Gpu_recording && self->transparent && (color >> 24) == 0 && self->width * self->height <= 4096) ||
					(self->gpuReadFrame == 0 && (size_t)self->width * (size_t)self->height >= 16384u)))) &&
		!self->gpuSurface && !self->gpuView && !self->gpuAuto && !self->disposed && self != Gpu_screen &&
		!(Stereo_twins && self->stereoTwin != NULL) && self != Stereo_left && self != Stereo_right) {
		const uint32_t shown = self->gpuReadFrame;
		const bool held = self->packed != NULL || self->away;
		settle_drop(self);
		if (shown != 0) {
			Gpu_sourceWritten(self);
			if (held && self->gpuReadFrame == 0) {
				self->gpuReadFrame = shown; /* (not new because of that: a canvas cleared in each frame is not drawn in parts, BITMAP_SHEET) */
			}
		}
		if (self->pixels != NULL && !self->pixelsShared && self->gpuReadFrame == 0 &&
			(size_t)self->width * (size_t)self->height >= 16384u) {
			size_t oldBytes = (size_t)self->width * (size_t)self->height * sizeof(uint32_t);
			uint32_t *oldPx = self->pixels;
			if (!recycle_put(oldPx, oldBytes)) {
				as3_gc_drop(oldPx);
			}
		}
		self->pixelsShared = false;
		self->gen++;
		self->gpuAlias = NULL;
		self->recGen++;
		self->pixels = NULL;
		self->packed = NULL;
		self->packedOf = NULL;
		self->pack.old = NULL;
		self->viewPixels = NULL;
		self->viewOf = NULL;
		self->viewPacked = false;
		self->lazyColor = self->solidColor = self->transparent ? color : (color | 0xFF000000u);
		self->solid = true;
		self->copyFrom = 0;
		return;
	}
	if (recipe_rect(self, STEP_FILL, rect, &(Number){color}, 1)) {
		return;
	}
	/* a recorded fill needs no CPU pixels (the GPU stage picture: they were never more than the first fill:
	   800x480, 1.5 MB on the 3DS for nothing, Snailiad 2026-11-22) */
	if (Gpu_fillRect(self, rect, color)) {
		return;
	}
	BITMAP_PIXELS(self);
	if (covers(self, rect)) {
		settle_drop(self);
	} else {
		BITMAP_SETTLE(self);
	}
	cpu_call("fill", NULL, self);
	uint32_t g0 = self->gen;
	BitmapData_fillRect_impl(self, rect, color);
	self->recGen += self->gen - g0;
	BitmapData *right = stereo_target(self);
	if (right) {
		rect.x += Stereo_dx;
		BitmapData_fillRect_impl(right, rect, color);
	}
}

static void settle_drop(BitmapData *bd);

/* flash.h VIEWS: a copy of a part of `source` over the whole of `self`, a bitmap without pixels yet, is
   made a view of the source's pixels instead. Not for GPU-drawn bitmaps or stereo eyes (their CPU pixels
   are not the picture), nor when the copy would change the pixels (an opaque target drops the alpha,
   mergeAlpha blends, a rectangle not on whole pixels) */
static bool copy_as_view(BitmapData *self, const BitmapData *source, Rectangle r, Point at, bool mergeAlpha)
{
#ifdef FLASH_NO_VIEWS
	return false; /* diagnosis: build without views (PORT_CFLAGS=-DFLASH_NO_VIEWS) */
#endif
	if (!BitmapData_lazyPixels || !as3_gc_enabled || mergeAlpha || source == self) {
		return false;
	}
	/* without pixels: never used, or already a view (lazy_whole without the view test) */
	if (self->pixels != NULL || self->gpuSurface || self->gpuView || self == Gpu_screen ||
		(Stereo_twins && self->stereoTwin != NULL) || self == Stereo_left || self == Stereo_right) {
		return false;
	}
	if (source->gpuSurface || source->gpuView || source->gpuAuto || source == Gpu_screen || source->ctPending ||
		(Stereo_twins && source->stereoTwin != NULL) || source == Stereo_left || source == Stereo_right ||
		(!self->transparent && source->transparent) || source->disposed || source->viewUnshares >= 4 /* written often: copies */) {
		return false;
	}
	if (at.x != 0 || at.y != 0 || r.width != self->width || r.height != self->height || r.x != as3_floor(r.x) || r.y != as3_floor(r.y) ||
		r.x < 0 || r.y < 0 || r.x + r.width > source->width || r.y + r.height > source->height || self->width <= 0 || self->height <= 0) {
		return false;
	}
	/* A SMALL PART OF A MUCH LARGER PICTURE (a quarter of it or less): a view keeps the whole of that picture's pixels for
	   as long as the part lives, though the program may drop the picture at once. Naya's Quest makes each letter of its
	   big fonts from a 96x96 picture made for it: as views its 512 letters held 50 MB of dropped pictures, and the game
	   ran out of memory at its first frame on a console with 64 MB (2026-12-19, tests @view_temp). So the first such
	   part is copied; a picture asked for a second part (a sprite sheet and its frames) is kept anyway, and its parts
	   are views from then on. Only a picture with pixels of its own (made and drawn by the program): a packed or
	   embedded one would have to be unpacked whole for the copy (Naya's 1280x960 sprite sheet: 4.8 MB at once). */
	if (source->pixels != NULL && !source->viewAsked &&
		(int64_t)self->width * self->height * 4 <= (int64_t)source->width * source->height) {
		((BitmapData *)source)->viewAsked = true;
		return false;
	}
	uint32_t *block;
	bool packedBlock = false;
	const void *of = source;
	int32_t stride, x = (int32_t)r.x, y = (int32_t)r.y;
	if (source->pixels != NULL) {
		block = source->pixels, stride = source->width;
		((BitmapData *)source)->pixelsShared = true; /* its next write copies first (BITMAP_OWN) */
	} else if (source->packed != NULL) { /* packed: a view of the packed block (never written) */
		block = source->packed, stride = source->width, packedBlock = true;
		packed_held(block);
	} else if (source->viewPixels != NULL) { /* a view of a view: the same block */
		block = source->viewPixels, stride = source->viewStride, x += source->viewX, y += source->viewY, packedBlock = source->viewPacked;
		of = source->viewOf;
	} else {
		return false; /* one colour: copyPixels made it a fill above */
	}
	const Number key[6] = {r.x, r.y, r.width, r.height, at.x, at.y};
	if (self->viewPixels == block && self->viewX == x && self->viewY == y && self->viewStride == stride && !self->ctPending &&
		self->viewPacked == packedBlock) {
		return true; /* the same view again (calcFrame every frame): nothing changed */
	}
	settle_drop(self); /* a pending tint: every pixel is replaced */
	BITMAP_WRITTEN(self);
	self->pixels = NULL; /* (made just now for a command that still draws the old picture: they would win over the view) */
	self->recGen++;
	self->solid = false;
	/* a PACKED bitmap has no pixels either: its packed block goes, every pixel is replaced. Kept, it won
	   over the view (BitmapData_pixelsNow unpacks first, a GPU copy draws the packed texture): Kingdom's
	   horse, whose framePixels was packed while it stood, galloped in its standing frame for ever, on the
	   PC and the 3DS (2026-11-25; tests @pack_view) */
	self->packed = NULL;
	self->pack.old = NULL;
	as3_store_ptr(&self->viewPixels, block); /* the barrier (as3.h): the block may be young, self old */
	as3_store_ptr((void **)&self->viewOf, (void *)of);
	self->viewStride = stride, self->viewX = x, self->viewY = y;
	self->viewPacked = packedBlock;
	view_note(self);
	self->copyFrom = source->serial;
	self->copyFromGen = source->gen;
	self->copyGen = self->gen;
	memcpy(self->copyKey, key, sizeof key);
	return true;
}

/* the bitmap a view looks at, while that one still has the view's pixels (its block was not replaced
   by a write since): NULL otherwise */
static const BitmapData *view_root(const BitmapData *v)
{
	const BitmapData *of = v->viewOf;
	if (v->pixels != NULL || v->viewPixels == NULL || of == NULL || of->disposed) {
		return NULL;
	}
	if (v->viewPacked ? of->packed != v->viewPixels : of->pixels != v->viewPixels) {
		return NULL;
	}
	return of;
}

/* A PICTURE STAMPED INTO THE CORNER OF A CLEAR BITMAP, while a GPU frame is recorded: a letter into the larger
   bitmap it is painted in (Naya's Quest). Copied there pixel by pixel and uploaded at every letter, it is instead
   a view of a bitmap of that size with the part in its corner, made once per part and kept on the source. */
static bool copy_as_stamp(BitmapData *self, const BitmapData *source, Rectangle r, Point at, bool mergeAlpha)
{
#ifdef FLASH_NO_VIEWS
	return false; /* diagnosis: build without views */
#endif
	if (!Gpu_recording || !BitmapData_lazyPixels || !as3_gc_enabled || mergeAlpha || source == self || !self->transparent ||
		!source->transparent || source->disposed || self->disposed) {
		return false;
	}
	/* a small clear bitmap without pixels */
	if (!BITMAP_ONE_COLOUR(self) || (self->lazyColor >> 24) != 0 || self->ctPending || self->gpuSurface || self->gpuView ||
		self == Gpu_screen || (Stereo_twins && self->stereoTwin != NULL) || self == Stereo_left || self == Stereo_right ||
		self->width <= 0 || self->height <= 0 || self->width * self->height > 4096) {
		return false;
	}
	if (source->gpuSurface || source->gpuView || source->gpuAuto || source == Gpu_screen || source->ctPending ||
		(Stereo_twins && source->stereoTwin != NULL) || source == Stereo_left || source == Stereo_right) {
		return false;
	}
	if (at.x != 0 || at.y != 0 || r.x != as3_floor(r.x) || r.y != as3_floor(r.y) || r.width != as3_floor(r.width) ||
		r.height != as3_floor(r.height) || r.x < 0 || r.y < 0 || r.width <= 0 || r.height <= 0 || r.x + r.width > source->width ||
		r.y + r.height > source->height || r.width > self->width || r.height > self->height) {
		return false;
	}
	int32_t x = (int32_t)r.x, y = (int32_t)r.y, w = (int32_t)r.width, h = (int32_t)r.height;
	const BitmapData *root = source;
	if (source->pixels == NULL) {
		root = view_root(source);
		if (root == NULL || source->viewPacked) {
			return false;
		}
		x += source->viewX, y += source->viewY;
	}
	if (root->pixels == NULL || !root->transparent || root->ctPending || root->gpuSurface || root->gpuView) {
		return false;
	}
	BitmapData *of = (BitmapData *)root;
	const int32_t key[6] = {x, y, w, h, self->width, self->height};
	if (of->stamped == NULL || of->stampGen != of->gen || memcmp(of->stampAt, key, sizeof key) != 0) {
		BitmapData *made = BitmapData_new(self->width, self->height, true, 0);
		BitmapData_pixelsNow(made);
		for (int32_t row = 0; row < h; row++) {
			memcpy(made->pixels + (size_t)row * (size_t)made->width, root->pixels + (size_t)(y + row) * (size_t)root->width + x,
				(size_t)w * sizeof *made->pixels);
		}
		made->solid = false;
		made->inkW = w, made->inkH = h;
		as3_store_ptr(&of->stamped, made);
		memcpy(of->stampAt, key, sizeof key);
		of->stampGen = of->gen;
	}
	BitmapData *made = of->stamped;
	BITMAP_PIXELS(made); /* packed while idle: a view needs the pixel block */
	BITMAP_WRITTEN(self);
	self->recGen++;
	self->solid = false;
	self->copyFrom = 0;
	as3_store_ptr(&self->viewPixels, made->pixels);
	as3_store_ptr((void **)&self->viewOf, (void *)made);
	self->viewStride = made->width, self->viewX = 0, self->viewY = 0;
	self->viewPacked = false;
	made->pixelsShared = true;
	view_note(self);
	return true;
}

/* A view (a sprite's frame: Flixel's calcFrame copies it from the sheet every frame) copied into a picture
   the GPU records: drawn from the sheet's texture at the view's place, the view keeps no pixels. Made, its
   pixels were copied on the CPU again at the next frame and uploaded as a texture of their own, one per
   sprite: Mode's 650 title particles took 12 ms of copies and 35-46 ms of GPU play a frame (Azahar,
   2026-11-28; tests @gfx_frame_view). Its source rectangle is cut to the view as copyPixels_impl cuts it. */
/* a small copy into a large picture packed by squares (or a whole copy of one): only the squares under it are unpacked
   and packed again. Big Pixel Racing copies the start line into a clone of its track: 25.5 MB at 4 bytes a pixel */
static bool copy_into_squares(BitmapData *self, const BitmapData *source, Rectangle r, Point at, bool mergeAlpha)
{
	const uint32_t *block = self->packed;
	if (self->pixels == NULL && self->viewPixels != NULL && self->viewPacked && self->viewX == 0 && self->viewY == 0 &&
		self->viewStride == self->width) {
		block = self->viewPixels; /* a clone */
	}
	if (block == NULL || self->pixels != NULL || (block[0] & PACKED_SQUARES) == 0 || (block[0] & PACKED_FINE) != 0 || (int32_t)block[2] != self->height || self == source ||
		self->ctPending || self->gpuSurface || self->gpuView || self->gpuAuto || self->gpuAlias != NULL || self == Gpu_screen ||
		stereo_target(self) != NULL) {
		return false;
	}
	const int32_t mask = (1 << PACKED_SHIFT) - 1;
	double wide = r.width < source->width ? r.width : source->width, high = r.height < source->height ? r.height : source->height;
	double left = at.x + (r.x < 0 ? -r.x : 0), top = at.y + (r.y < 0 ? -r.y : 0);
	double x0 = left - 1 > 0 ? left - 1 : 0, y0 = top - 1 > 0 ? top - 1 : 0;
	double x1 = left + wide + 1 < self->width ? left + wide + 1 : self->width, y1 = top + high + 1 < self->height ? top + high + 1 : self->height;
	if (!(x0 < x1 && y0 < y1)) {
		return x0 >= x1 || y0 >= y1; /* all of it outside (or no numbers: not here) */
	}
	int32_t x = (int32_t)x0 & ~mask, y = (int32_t)y0 & ~mask;
	int32_t toX = ((int32_t)ceil(x1) + mask) & ~mask, toY = ((int32_t)ceil(y1) + mask) & ~mask;
	toX = toX < self->width ? toX : self->width, toY = toY < self->height ? toY : self->height;
	if ((int64_t)(toX - x) * (toY - y) * 4 > (int64_t)self->width * self->height) {
		return false;
	}
	BitmapData *part = BitmapData_new(toX - x, toY - y, self->transparent, 0);
	uint32_t *px = pixels_to_replace(part);
	PackedPixels from = Packed_open(block, self->width);
	Packed_read(&from, x, y, part->width, part->height, px, part->width);
	BitmapData_copyPixels(part, source, r, Point_new(at.x - x, at.y - y), mergeAlpha);
	BITMAP_PIXELS(part);
	BITMAP_SETTLE(part);
	uint32_t *changed = squares_changed(block, part, x, y);
	if (changed == NULL) {
		return false;
	}
	BITMAP_WRITTEN(self);
	self->viewPixels = NULL;
	self->viewOf = NULL;
	self->viewPacked = false;
	as3_store_ptr(&self->packed, changed); /* the views of the old block keep it */
	self->packedOf = NULL;
	self->pack.old = NULL;
	self->solid = false;
	self->copyFrom = 0;
	return true;
}

static bool view_copy_gpu(BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha)
{
	if (!Gpu_records(self) || source == self) {
		return false;
	}
	/* with a shape (Stereo_field) the right eye's picture is smoothed between pixels, and at the edge of a part of a sheet the
	   part beside it came in: an empty tile drew a few pixels of its neighbour (Naya's Quest; @stereo_sheet). The view
	   gets its own pixels there, once, and the platform puts its edge round them */
	if (Stereo_fieldNow() != NULL) {
		return false;
	}
	const BitmapData *of = view_root(source);
	if (of == NULL || of->gpuSurface || of->gpuView || of == Gpu_screen) {
		return false;
	}
	/* a view with a tint (a letter painted with ct.color, below): the root is drawn and the tint goes into the
	   command. A root of one colour would be recorded as a fill, which takes no tint */
	if (of->ctPending || (source->ctPending && of->solid)) { /* (the kept tint of the bitmap is not of the view: @draw_orders) */
		return false;
	}
	int32_t sx0 = (int32_t)as3_floor(r.x), sy0 = (int32_t)as3_floor(r.y);
	int32_t w = (int32_t)as3_floor(r.x + r.width) - sx0, h = (int32_t)as3_floor(r.y + r.height) - sy0;
	Number px = trunc(p.x), py = trunc(p.y);
	if (sx0 < 0) { w += sx0; px -= sx0; sx0 = 0; }
	if (sy0 < 0) { h += sy0; py -= sy0; sy0 = 0; }
	if (sx0 + w > source->width) { w = source->width - sx0; }
	if (sy0 + h > source->height) { h = source->height - sy0; }
	if (w <= 0 || h <= 0) {
		return true; /* nothing of the view is copied */
	}
	BITMAP_PIXELS(self);
	int first = Gpu_list.count;
	bool done = Gpu_copyPixels(self, of, Rectangle_new(sx0 + source->viewX, sy0 + source->viewY, w, h), Point_new(px, py), mergeAlpha);
	if (done && source->ctPending) {
		Gpu_tintFrom(first, of, source->ctMul);
	}
	return done;
}

/* the alpha of `of` with white colours, made once while `of` stays as it is: what a view of it painted one
   colour is drawn from (the colour is the tint), so it is uploaded once whatever the colour */
#define WHITE_MASK_MOST (128 * 128) /* pixels: a larger picture drawn in one colour has none */
static BitmapData *white_mask(BitmapData *of)
{
	if (of->whiteMask != NULL && of->whiteGen == of->gen) {
		BITMAP_PIXELS(of->whiteMask); /* packed while idle: a view needs the pixel block */
		return of->whiteMask;
	}
	BitmapData *mask = BitmapData_new(of->width, of->height, true, 0);
	BitmapData_pixelsNow(mask);
	for (int32_t i = 0; i < of->width * of->height; i++) {
		mask->pixels[i] = (of->transparent ? of->pixels[i] & 0xFF000000u : 0xFF000000u) | 0x00FFFFFFu;
	}
	mask->solid = false;
	as3_store_ptr(&of->whiteMask, mask);
	of->whiteGen = of->gen;
	return mask;
}

/* ct.color: every pixel gets one colour (the offsets) and keeps its alpha. An alphaOffset of up to 1 counts as
   none (paint_view's ADAPTATION) */
static bool one_colour_transform(const ColorTransform *ct)
{
	return ct->redMultiplier == 0 && ct->greenMultiplier == 0 && ct->blueMultiplier == 0 && ct->alphaMultiplier >= 0 &&
		ct->alphaMultiplier <= 1 && ct->alphaOffset >= 0 && ct->alphaOffset <= 1 && ct->redOffset >= 0 && ct->redOffset <= 255 &&
		ct->greenOffset >= 0 && ct->greenOffset <= 255 && ct->blueOffset >= 0 && ct->blueOffset <= 255;
}

/* ct.color on a view while a GPU frame is recorded (multipliers 0, offsets the colour): every pixel gets that
   colour and keeps its alpha. The view then looks at the white copy of its root and the colour is its pending
   tint: no pixels made, nothing new to upload. Naya's Quest stamped each letter into a small bitmap, painted it
   and copied it on: ~60 letters a frame coloured on the CPU, each a texture of its own (T: @gfx_glyph_tint).
   ADAPTATION: an alphaOffset of up to 1 (new ColorTransform(0,0,0,1,255,255,255,1)) is left out: Flash gives the
   clear pixels around a letter an alpha of 1 in 255. */
static bool paint_view(BitmapData *self, Rectangle rect, const ColorTransform *ct)
{
	if (!Gpu_recording || self == NULL || self->viewPixels == NULL || self->pixels != NULL || self->ctPending || self->disposed ||
		self->viewPacked || stereo_target(self) != NULL) {
		return false;
	}
	if (!one_colour_transform(ct)) {
		return false;
	}
	const BitmapData *of = view_root(self);
	if (of == NULL || of->pixels == NULL || of->ctPending || of->gpuSurface || of->gpuView || of->solid) {
		return false;
	}
	/* the whole bitmap, or at least everything in it that is not clear (a stamped letter's own rectangle): a clear
	   pixel stays as it is either way */
	if (!covers(self, rect) && !(of->inkW > 0 && self->viewX == 0 && self->viewY == 0 && rect.x <= 0 && rect.y <= 0 &&
			rect.x + rect.width >= of->inkW && rect.y + rect.height >= of->inkH)) {
		return false;
	}
	BitmapData *mask = white_mask((BitmapData *)of);
	BITMAP_WRITTEN(self);
	self->recGen++;
	self->copyFrom = 0;
	as3_store_ptr(&self->viewPixels, mask->pixels);
	as3_store_ptr((void **)&self->viewOf, (void *)mask);
	mask->pixelsShared = true;
	self->ctMul[0] = self->transparent ? (float)ct->alphaMultiplier : 1;
	self->ctMul[1] = (float)(ct->redOffset / 255.0);
	self->ctMul[2] = (float)(ct->greenOffset / 255.0);
	self->ctMul[3] = (float)(ct->blueOffset / 255.0);
	self->ctPending = true;
	return true;
}

/* large packed pictures are read in strips (draw_in_strips, BitmapData_copyPixels) */
#define STRIPS_FROM ((size_t)512 << 10) /* unpacked bytes: a smaller picture is unpacked and stays so, faster when drawn again */
#define STRIP_BYTES ((size_t)96 << 10)

void BitmapData_copyPixels(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint, bool mergeAlpha)
{
	/* a transparent source on an opaque target is blended with or without mergeAlpha, as in Flash: the
	   target has no alpha to take, so a copy turned the clear pixels around Naya's Quest's letters into
	   their colour (white blocks; T_CopyPixelsOpaque) */
	if (self != NULL && source != NULL && source->transparent && !self->transparent) {
		mergeAlpha = true;
	}
	if (standing.on && stand_copy(self, source, sourceRect, destPoint, mergeAlpha)) {
		return;
	}
	if (Gpu_copyOutside(self, &sourceRect, &destPoint)) {
		return;
	}
	if (recipe_copy(self, source, sourceRect, destPoint, mergeAlpha) || recipe_copyStep(self, source, sourceRect, destPoint, mergeAlpha)) {
		return;
	}
	FLASH_PROF(FLASH_PROF_COPY, self, source);
	if (Gpu_copyJoins(self, source, &sourceRect, &destPoint, mergeAlpha)) {
		return;
	}
	if (source == self && destPoint.x == sourceRect.x && destPoint.y == sourceRect.y) {
		return; /* a bitmap copied onto itself in place: nothing changes */
	}
	if (BITMAP_ONE_COLOUR(source) && source != self && !(Stereo_twins && source->stereoTwin != NULL) && source != Stereo_left &&
		!source->gpuSurface && !source->gpuView && source->gpuAlias == NULL && source != Gpu_screen) {
		/* a source of one colour (no pixels yet): the copied part is a fill of that colour. Not a GPU picture
		   (a surface, a view, a copy of a surface): its pixels are on the GPU (tests @gfx_surface_alias). With mergeAlpha
		   a transparent colour changes nothing; a translucent one blends (pixels needed, below) */
		uint32_t c = source->lazyColor, a = c >> 24;
		if (mergeAlpha && a == 0) {
			return;
		}
		if (!mergeAlpha || a == 255) {
			/* the part of sourceRect inside the source, as copyPixels_impl cuts it */
			int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
			int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx0;
			int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy0;
			int32_t dx0 = (int32_t)trunc(destPoint.x), dy0 = (int32_t)trunc(destPoint.y);
			if (sx0 < 0) { w += sx0; dx0 -= sx0; sx0 = 0; }
			if (sy0 < 0) { h += sy0; dy0 -= sy0; sy0 = 0; }
			if (sx0 + w > source->width) { w = source->width - sx0; }
			if (sy0 + h > source->height) { h = source->height - sy0; }
			if (w <= 0 || h <= 0) {
				return;
			}
			BitmapData_fillRect(self, Rectangle_new(dx0, dy0, w, h), c);
			self->copyFrom = 0;
			return;
		}
	}
	if (source->small != NULL) {
		Embed_back((BitmapData *)source);
	}
	const bool own = source->gpuAlias == NULL; /* a copy of a surface has only old pixels to look at (@draw_orders) */
	/* A large buffer painted pixel by pixel, copied for display and then cleared
	   (Waterlollies). A view forces a copy on clear. Promoting only the destination
	   makes Gpu_sourceWritten take a full snapshot instead. Keep the two CPU
	   buffers for copy_changed while those pixel writes continue. */
	/* After a pair ran out of video memory the displayed member can qualify
	   for a surface again on its own. If the source is still CPU-only, the
	   next clear would snapshot the entire source (1.3 MB every frame,
	   Waterlollies, Azahar 64 MB, 2026-12-26). Keep repeated full copies on
	   the CPU together until either the source or the way it is drawn changes. */
	const bool cpuPair = self->gpuLostTimes > 0 && source->gpuNoAuto && source->backTimes > 0 &&
		source->pixels != NULL && self->pixels != NULL && self->copyFrom == source->serial && source->serial != 0;
	const bool pixelCopy = own && Gpu_recording && Gpu_autoSurfaces && (source->pixelFrame == Gpu_frameNo || cpuPair) &&
		!source->gpuSurface && !self->gpuSurface && !self->gpuView && self != Gpu_screen && self != source &&
		!mergeAlpha && destPoint.x == 0 && destPoint.y == 0 && sourceRect.x == 0 && sourceRect.y == 0 &&
		sourceRect.width == self->width && sourceRect.height == self->height &&
		self->width == source->width && self->height == source->height && (int64_t)self->width * self->height >= 65536;
	if (pixelCopy) {
		self->shownChanged = 0;
		if (source->pixelFrame == Gpu_frameNo) {
			self->backQuiet = 0;
		}
		self->gpuRoomWait = false;
	}
	if (own && !pixelCopy && (copy_as_view(self, source, sourceRect, destPoint, mergeAlpha) ||
		copy_as_stamp(self, source, sourceRect, destPoint, mergeAlpha))) {
		return;
	}
	/* a view drawn: its pixels are made (BITMAP_PIXELS below). Drawing it from the bitmap it looks at instead
	   (no pixels, that one's texture) showed no tiles and no water on the 3DS, though the PC pictures were
	   right (2026-11-22): not done. The views that matter are the ones never drawn (pooled objects). */
	if (own && (view_copy_gpu(self, source, sourceRect, destPoint, mergeAlpha) || copy_into_squares(self, source, sourceRect, destPoint, mergeAlpha) ||
		(BitmapData_inParts(self) && sheet_copy(self, source, sourceRect, destPoint, mergeAlpha)))) {
		return;
	}
	if (!(self == Gpu_screen || self->gpuView || self->gpuSurface)) {
		BITMAP_PIXELS(self);
	}
	if (!(source == Gpu_screen || source->gpuView || source->gpuSurface || source->packed != NULL || source->away || source->gpuAlias != NULL)) {
		BITMAP_PIXELS(source); /* packed: a GPU copy needs no pixels (its texture is there); an alias of a surface neither */
	}
	if (self->ctPending) {
		/* the picture goes on as something else from here (a surface, a copy of one): its old tint goes with the pixels it was
		   for, or into them. It stayed and was applied to the new picture (@draw_orders) */
		if (!mergeAlpha && covers(self, Rectangle_new(destPoint.x, destPoint.y, sourceRect.width, sourceRect.height)) && sourceRect.x >= 0 && sourceRect.y >= 0 &&
			sourceRect.x + sourceRect.width <= source->width && sourceRect.y + sourceRect.height <= source->height && stereo_target(self) == NULL) {
			settle_drop(self);
		} else {
			BitmapData_settleNow(self);
		}
	}
	if (Gpu_copyPixels(self, source, sourceRect, destPoint, mergeAlpha)) {
		return;
	}
	BITMAP_PIXELS(self);
	Embed_back((BitmapData *)source);
	if (source->packed == NULL || source == self) {
		/* a packed source: below, only the part asked for. Made whole here, the branch below never ran: Naya's
		   1280x960 sprite sheet, cut into frames half past its edge, was unpacked whole (4.8 MB, no such piece in a
		   console's 64 MB, 2026-12-19, tests @pack_part) */
		BITMAP_PIXELS(source);
	}
	if (source->pixels == NULL && source->packed != NULL && source != self) {
		/* a PACKED source (flash.h): only the part asked for is unpacked, into a bitmap of its own. Making the
		   whole sheet's pixels for one frame unpacked Snailiad's 1280x256 player sheet (1.25 MB) at every
		   animation frame after it was packed, again and again, until no 1.25 MB block was left: OUT OF
		   MEMORY on the 3DS with 25 MB free (2026-11-23). The part is cut as copyPixels_impl cuts it. */
		int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
		int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx0;
		int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy0;
		int32_t dx0 = (int32_t)trunc(destPoint.x), dy0 = (int32_t)trunc(destPoint.y);
		if (sx0 < 0) { w += sx0; dx0 -= sx0; sx0 = 0; }
		if (sy0 < 0) { h += sy0; dy0 -= sy0; sy0 = 0; }
		if (sx0 + w > source->width) { w = source->width - sx0; }
		if (sy0 + h > source->height) { h = source->height - sy0; }
		if (w <= 0 || h <= 0) {
			return;
		}
		/* the very same whole copy again (calcFrame of an unchanged frame), as below for a source with pixels:
		   the part is a new bitmap every time, so the check is made against the packed source itself. Kingdom's
		   light beams (64x64, packed while idle) flicker: drawFrame every frame unpacked and copied 16 KB each,
		   ~16 a frame, 3 ms a frame on the 3DS (runtime.log drawing by site, 2026-11-27) */
		const Number pkey[6] = {sourceRect.x, sourceRect.y, sourceRect.width, sourceRect.height, destPoint.x, destPoint.y};
		bool pwhole = !mergeAlpha && covers(self, Rectangle_new(destPoint.x, destPoint.y, sourceRect.width, sourceRect.height)) &&
			sourceRect.x >= 0 && sourceRect.y >= 0 && sourceRect.x + sourceRect.width <= source->width &&
			sourceRect.y + sourceRect.height <= source->height && !self->gpuSurface && !self->gpuView && self != Gpu_screen &&
			stereo_target(self) == NULL; /* a CPU bitmap: its pixels are the picture */
		if (pwhole) {
			settle_drop(self);
			if (self->copyFrom == source->serial && source->serial != 0 && self->copyFromGen == source->gen &&
				self->copyGen == self->gen && memcmp(self->copyKey, pkey, sizeof pkey) == 0) {
				return;
			}
		}
		/* (a large part goes in strips: Battle Panic copies its 800x600 background to its canvas every frame, a second block of 1.9 MB,
		   and ended there: Azahar, 64 MB, 2026-12-24, @pack_part) */
		const size_t whole = (size_t)w * (size_t)h * 4;
		bool strips = whole >= STRIPS_FROM;
		if (!strips && whole > STRIP_BYTES && as3_gc_enabled) { /* (one of 419 KB ended that game too: whole only where there is room) */
			strips = !as3_gc_room(whole);
		}
		const int32_t high = strips ? (int32_t)(STRIP_BYTES / 4 / (size_t)w) + 1 : h;
		for (int32_t y = 0; y < h; y += high) {
			const int32_t rows = h - y < high ? h - y : high;
			BitmapData *part = BitmapData_new(w, rows, source->transparent, 0);
			uint32_t *out = pixels_to_replace(part); /* not one colour any more: a light beam was taken for a fill (2026-12-03) */
			PackedPixels from = Packed_open(source->packed, source->width);
			Packed_read(&from, sx0, sy0 + y, w, rows, out, w);
			BitmapData_copyPixels(self, part, Rectangle_new(0, 0, w, rows), Point_new(dx0, dy0 + y), mergeAlpha);
			if (high < h) {
				BitmapData_dispose(part);
			}
		}
		if (pwhole && self->pixels != NULL) { /* copied on the CPU (not a view of the part): remember the source */
			self->copyFrom = source->serial;
			self->copyFromGen = source->gen;
			self->copyGen = self->gen;
			memcpy(self->copyKey, pkey, sizeof pkey);
		}
		return;
	}
	BITMAP_PIXELS(source);
	BITMAP_SETTLE(source);
	/* Flixel's calcFrame: the whole frame copied again, its old transform is gone */
	bool whole = !mergeAlpha && source != self && covers(self, Rectangle_new(destPoint.x, destPoint.y, sourceRect.width, sourceRect.height)) &&
		sourceRect.x >= 0 && sourceRect.y >= 0 && sourceRect.x + sourceRect.width <= source->width &&
		sourceRect.y + sourceRect.height <= source->height && stereo_target(self) == NULL;
	const Number key[6] = {sourceRect.x, sourceRect.y, sourceRect.width, sourceRect.height, destPoint.x, destPoint.y};
	if (whole) {
		settle_drop(self);
		/* the very same copy again, neither bitmap changed since: the pixels would be the same. Flixel
		   copies a sprite's frame into framePixels every frame (calcFrame); the new gen made the 3DS hash
		   (or upload) the texture again at every draw: 10 % of Level Up!'s frame (2026-11-21) */
		if (self->copyFrom == source->serial && source->serial != 0 && self->copyGen == self->gen &&
			memcmp(self->copyKey, key, sizeof key) == 0) {
			if (self->copyFromGen == source->gen) {
				return;
			}
			/* Same full-size pixel buffer, same destination contents. Its last
			   clear and the new dots are both in the box. A missing generation
			   (or another reader having consumed the box) means a full copy. */
			int32_t box[4];
			if (pixelCopy && BitmapData_changedSince(source, self->copyFromGen, box) &&
				box[2] > box[0] && box[3] > box[1]) {
				sourceRect = Rectangle_new(box[0], box[1], box[2] - box[0], box[3] - box[1]);
				destPoint = Point_new(box[0], box[1]);
			}
		}
	} else {
		BITMAP_SETTLE(self);
	}
	cpu_call("copy", source, self);
	uint32_t g0 = self->gen;
	BitmapData_copyPixels_impl(self, source, sourceRect, destPoint, mergeAlpha);
	self->recGen += self->gen - g0;
	if (whole) {
		self->copyFrom = source->serial;
		self->copyFromGen = source->gen;
		self->copyGen = self->gen;
		memcpy(self->copyKey, key, sizeof key);
		if (pixelCopy && source->gpu == NULL && source->gpuHalf == NULL) {
			BitmapData_boxSeen((BitmapData *)source); /* start tracking the next copy */
		}
	} else {
		self->copyFrom = 0;
	}
	BitmapData *right = stereo_target(self);
	const BitmapData *rightSource = right ? stereo_source(source) : NULL;
	if (right && rightSource) {
		destPoint.x += Stereo_dx;
		BitmapData_copyPixels_impl(right, rightSource, sourceRect, destPoint, mergeAlpha);
	}
}

/* copyPixels with an alphaBitmapData (Flash's 4th and 5th arguments): the alpha of each copied pixel is
   multiplied by the alpha of the mask pixel at alphaPoint + (the pixel's place in sourceRect). Only the
   part of sourceRect that the mask covers is copied. On the CPU (no game draws with it every frame; the
   converter used to drop the mask without a word: FlxFlectrum's bars were drawn unmasked). */
static inline uint32_t merge_channel(uint32_t src, uint32_t dst, int shift, uint32_t mult)
{
	return ((((src >> shift) & 255u) * mult + ((dst >> shift) & 255u) * (256u - mult)) >> 8) << shift;
}

uint32_t BitmapData_threshold(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	const char *operation, uint32_t threshold, uint32_t color, uint32_t mask, bool copySource)
{
	if (self == NULL || source == NULL || operation == NULL) {
		return 0;
	}
	int op;
	if (strcmp(operation, "<") == 0) {
		op = 0;
	} else if (strcmp(operation, "<=") == 0) {
		op = 1;
	} else if (strcmp(operation, ">") == 0) {
		op = 2;
	} else if (strcmp(operation, ">=") == 0) {
		op = 3;
	} else if (strcmp(operation, "==") == 0) {
		op = 4;
	} else if (strcmp(operation, "!=") == 0) {
		op = 5;
	} else {
		return 0; /* Flash throws ArgumentError #2004 for another operation */
	}
	threshold &= mask; /* both sides are masked: "==" with bits outside the mask never hit (Flash Player 32, T_ThresholdMask) */
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx0;
	int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy0;
	int32_t dx0 = (int32_t)trunc(destPoint.x), dy0 = (int32_t)trunc(destPoint.y);
	uint32_t count = 0;
	/* the pixels one by one through the accessors, which settle a lazy or packed bitmap and tell the GPU that the CPU
	   changed it (the car colours of Big Pixel Racing: a few small pictures, once each) */
	for (int32_t y = 0; y < h; y++) {
		for (int32_t x = 0; x < w; x++) {
			int32_t sx = sx0 + x, sy = sy0 + y;
			if (sx < 0 || sy < 0 || sx >= source->width || sy >= source->height) {
				continue;
			}
			int32_t tx = dx0 + x, ty = dy0 + y;
			if (tx < 0 || ty < 0 || tx >= self->width || ty >= self->height) {
				continue;
			}
			uint32_t pixel = BitmapData_getPixel32(source, sx, sy);
			uint32_t value = pixel & mask;
			bool hit = op == 0 ? value < threshold : op == 1 ? value <= threshold : op == 2 ? value > threshold :
				op == 3 ? value >= threshold : op == 4 ? value == threshold : value != threshold;
			if (hit) {
				BitmapData_setPixel32(self, tx, ty, color);
				count++;
			} else if (copySource) {
				BitmapData_setPixel32(self, tx, ty, pixel);
			}
		}
	}
	return count;
}

void BitmapData_merge(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	uint32_t redMultiplier, uint32_t greenMultiplier, uint32_t blueMultiplier, uint32_t alphaMultiplier)
{
	if (self == NULL || source == NULL) {
		return;
	}
	/* 0..256 */
	uint32_t r = redMultiplier < 256u ? redMultiplier : 256u;
	uint32_t g = greenMultiplier < 256u ? greenMultiplier : 256u;
	uint32_t b = blueMultiplier < 256u ? blueMultiplier : 256u;
	uint32_t a = alphaMultiplier < 256u ? alphaMultiplier : 256u;
	/* An opaque picture merged into an opaque one with one multiplier for the three colours is that picture
	   drawn over it with this alpha: the GPU does it where the target is its picture (Naya's Quest merges its
	   fades and text boxes into the canvas it paints every frame; read back for this, the canvas went to the
	   CPU). ADAPTATION: the GPU's rounding can differ by one in a channel. */
	bool lerp = !self->transparent && r == g && g == b &&
		(!source->transparent || (source->solid && (source->solidColor >> 24) == 255));
	if (lerp && r == 0) {
		return; /* the target's colours as they are */
	}
	if (lerp && source != self && Gpu_records(self)) {
		Number sx = as3_floor(sourceRect.x), sy = as3_floor(sourceRect.y);
		Number dx = trunc(destPoint.x), dy = trunc(destPoint.y);
		Matrix m = {1, 0, 0, 1, dx - sx, dy - sy};
		ColorTransform ct = {1, 1, 1, r / 256.0, 0, 0, 0, 0};
		Rectangle to = Rectangle_new(dx, dy, as3_floor(sourceRect.x + sourceRect.width) - sx,
			as3_floor(sourceRect.y + sourceRect.height) - sy);
		BitmapData_draw(self, source, &m, &ct, NULL, &to, false);
		return;
	}
	FLASH_PROF(FLASH_PROF_COPY, self, source);
	BITMAP_READ(source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(self);
	cpu_call("merge", source, self);
	BITMAP_WRITTEN(self);
	if (lerp) {
		self->recGen++; /* the GPU could have done this: it does not keep the bitmap on the CPU (gpu.c shown) */
	}
	self->solid = false;
	self->copyFrom = 0;
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx0;
	int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy0;
	int32_t dx0 = (int32_t)trunc(destPoint.x), dy0 = (int32_t)trunc(destPoint.y);
	/* the same cut against the source and the target */
	if (sx0 < 0) { w += sx0; dx0 -= sx0; sx0 = 0; }
	if (sy0 < 0) { h += sy0; dy0 -= sy0; sy0 = 0; }
	if (dx0 < 0) { w += dx0; sx0 -= dx0; dx0 = 0; }
	if (dy0 < 0) { h += dy0; sy0 -= dy0; dy0 = 0; }
	if (w > source->width - sx0) { w = source->width - sx0; }
	if (h > source->height - sy0) { h = source->height - sy0; }
	if (w > self->width - dx0) { w = self->width - dx0; }
	if (h > self->height - dy0) { h = self->height - dy0; }
	if (w <= 0 || h <= 0) {
		return;
	}
	/* a bitmap merged into itself: the rows from the bottom when they move down, so none is read after it is
	   written */
	bool up = source == self && dy0 > sy0;
	bool left = source == self && dx0 > sx0;
	for (int32_t row = 0; row < h; row++) {
		int32_t y = up ? h - 1 - row : row;
		const uint32_t *from = &source->pixels[(sy0 + y) * source->width + sx0];
		uint32_t *to = &self->pixels[(dy0 + y) * self->width + dx0];
		for (int32_t col = 0; col < w; col++) {
			int32_t x = left ? w - 1 - col : col;
			uint32_t src = from[x], dst = to[x];
			uint32_t alpha = self->transparent ? merge_channel(src, dst, 24, a) : 0xFF000000u;
			to[x] = alpha | merge_channel(src, dst, 16, r) | merge_channel(src, dst, 8, g) | merge_channel(src, dst, 0, b);
		}
	}
}

static int channel_shift(uint32_t ch)
{
	switch (ch) {
	case 1: return 16; /* BitmapDataChannel.RED */
	case 2: return 8;  /* BitmapDataChannel.GREEN */
	case 4: return 0;  /* BitmapDataChannel.BLUE */
	case 8: return 24; /* BitmapDataChannel.ALPHA */
	default: return -1;
	}
}

void BitmapData_copyChannel(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	uint32_t sourceChannel, uint32_t destChannel)
{
	if (self == NULL || source == NULL) {
		return;
	}
	int srcShift = channel_shift(sourceChannel);
	int dstShift = channel_shift(destChannel);
	if (srcShift < 0 || dstShift < 0) {
		return;
	}
	if (dstShift == 24 && !self->transparent) {
		return;
	}
	FLASH_PROF(FLASH_PROF_COPY, self, source);
	BITMAP_READ(source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(self);
	cpu_call("copyChannel", source, self);
	BITMAP_WRITTEN(self);
	self->solid = false;
	self->copyFrom = 0;
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx0;
	int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy0;
	int32_t dx0 = (int32_t)trunc(destPoint.x), dy0 = (int32_t)trunc(destPoint.y);
	if (sx0 < 0) { w += sx0; dx0 -= sx0; sx0 = 0; }
	if (sy0 < 0) { h += sy0; dy0 -= sy0; sy0 = 0; }
	if (dx0 < 0) { w += dx0; sx0 -= dx0; dx0 = 0; }
	if (dy0 < 0) { h += dy0; sy0 -= dy0; dy0 = 0; }
	if (w > source->width - sx0) { w = source->width - sx0; }
	if (h > source->height - sy0) { h = source->height - sy0; }
	if (w > self->width - dx0) { w = self->width - dx0; }
	if (h > self->height - dy0) { h = self->height - dy0; }
	if (w <= 0 || h <= 0) {
		return;
	}
	uint32_t dstMask = ~(0xFFu << dstShift);
	bool up = source == self && dy0 > sy0;
	bool left = source == self && dx0 > sx0;
	for (int32_t row = 0; row < h; row++) {
		int32_t y = up ? h - 1 - row : row;
		const uint32_t *from = &source->pixels[(sy0 + y) * source->width + sx0];
		uint32_t *to = &self->pixels[(dy0 + y) * self->width + dx0];
		for (int32_t col = 0; col < w; col++) {
			int32_t x = left ? w - 1 - col : col;
			uint32_t v = (from[x] >> srcShift) & 0xFFu;
			to[x] = (to[x] & dstMask) | (v << dstShift);
		}
	}
}

void BitmapData_copyPixelsMasked(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	const BitmapData *alphaBitmap, Point alphaPoint, bool mergeAlpha)
{
	if (alphaBitmap == NULL) {
		BitmapData_copyPixels(self, source, sourceRect, destPoint, mergeAlpha);
		return;
	}
	if (recipe_masked(self, source, sourceRect, destPoint, alphaBitmap, alphaPoint, mergeAlpha)) {
		return;
	}
	BITMAP_READ(source);
	BITMAP_READ(alphaBitmap);
	if (source != self && alphaBitmap != self && Gpu_drawsInto(self)) { /* (a layer of DisplayObject.renderClipped is none: it was made twice) */
		/* a GPU target: make only the rectangle the CPU path would actually copy (clipped to source,
		   target and mask), then record a copy of that piece. */
		int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
		int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx0;
		int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy0;
		int32_t dx0 = (int32_t)trunc(destPoint.x), dy0 = (int32_t)trunc(destPoint.y);
		int32_t ax0 = (int32_t)trunc(alphaPoint.x), ay0 = (int32_t)trunc(alphaPoint.y);
		if (sx0 < 0) { w += sx0; dx0 -= sx0; ax0 -= sx0; sx0 = 0; }
		if (sy0 < 0) { h += sy0; dy0 -= sy0; ay0 -= sy0; sy0 = 0; }
		if (dx0 < 0) { w += dx0; sx0 -= dx0; ax0 -= dx0; dx0 = 0; }
		if (dy0 < 0) { h += dy0; sy0 -= dy0; ay0 -= dy0; dy0 = 0; }
		if (ax0 < 0) { w += ax0; sx0 -= ax0; dx0 -= ax0; ax0 = 0; }
		if (ay0 < 0) { h += ay0; sy0 -= ay0; dy0 -= ay0; ay0 = 0; }
		if (sx0 + w > source->width) { w = source->width - sx0; }
		if (sy0 + h > source->height) { h = source->height - sy0; }
		if (dx0 + w > self->width) { w = self->width - dx0; }
		if (dy0 + h > self->height) { h = self->height - dy0; }
		if (ax0 + w > alphaBitmap->width) { w = alphaBitmap->width - ax0; }
		if (ay0 + h > alphaBitmap->height) { h = alphaBitmap->height - ay0; }
		if (w > 0 && h > 0 && w <= 4096 && h <= 4096) {
			BitmapData *part = BitmapData_new(w, h, true, 0);
			BitmapData_pixelsNow(part);
			bool was = Gpu_recording;
			Gpu_recording = false; /* part is a CPU bitmap */
			BitmapData_copyPixelsMasked(part, source, Rectangle_new(sx0, sy0, w, h), Point_new(0, 0),
				alphaBitmap, Point_new(ax0, ay0), false);
			Gpu_recording = was;
			if (Gpu_copyPixels(self, part, Rectangle_new(0, 0, w, h), Point_new(dx0, dy0), mergeAlpha)) {
				BitmapData_dispose(part);
				return;
			}
			BitmapData_dispose(part);
		}
	}
	FLASH_PROF(FLASH_PROF_COPY, self, source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(alphaBitmap);
	BITMAP_SETTLE(self);
	cpu_call("copymask", source, self);
	BITMAP_WRITTEN(self);
	self->solid = false;
	self->copyFrom = 0;
	int32_t sx0 = (int32_t)as3_floor(sourceRect.x), sy0 = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx0;
	int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy0;
	int32_t dx0 = (int32_t)trunc(destPoint.x), dy0 = (int32_t)trunc(destPoint.y);
	int32_t ax0 = (int32_t)trunc(alphaPoint.x), ay0 = (int32_t)trunc(alphaPoint.y);
	/* the same cut against the source, the target and the mask */
	if (sx0 < 0) { w += sx0; dx0 -= sx0; ax0 -= sx0; sx0 = 0; }
	if (sy0 < 0) { h += sy0; dy0 -= sy0; ay0 -= sy0; sy0 = 0; }
	if (dx0 < 0) { w += dx0; sx0 -= dx0; ax0 -= dx0; dx0 = 0; }
	if (dy0 < 0) { h += dy0; sy0 -= dy0; ay0 -= dy0; dy0 = 0; }
	if (ax0 < 0) { w += ax0; sx0 -= ax0; dx0 -= ax0; ax0 = 0; }
	if (ay0 < 0) { h += ay0; sy0 -= ay0; dy0 -= ay0; ay0 = 0; }
	if (sx0 + w > source->width) { w = source->width - sx0; }
	if (sy0 + h > source->height) { h = source->height - sy0; }
	if (dx0 + w > self->width) { w = self->width - dx0; }
	if (dy0 + h > self->height) { h = self->height - dy0; }
	if (ax0 + w > alphaBitmap->width) { w = alphaBitmap->width - ax0; }
	if (ay0 + h > alphaBitmap->height) { h = alphaBitmap->height - ay0; }
	if (w <= 0 || h <= 0) {
		return;
	}
	/* within one bitmap: the order that reads each source pixel before it is written (GFX-01) */
	bool same = self == source;
	bool upward = same && dy0 > sy0, leftward = same && dy0 == sy0 && dx0 > sx0;
	/* the target as its own mask: its alphas read before any is written (a copy of them), else a pixel
	   read the alpha this copy had just written there (audit DS-06, 2026-11-26) */
	FlashWork maskWork = {NULL, false};
	uint8_t *maskCopy = NULL;
	if (alphaBitmap == self && alphaBitmap->transparent) {
		maskCopy = FlashWork_take(&maskWork, (size_t)w * (size_t)h);
		if (maskCopy != NULL) {
			for (int32_t j = 0; j < h; j++)
				for (int32_t i = 0; i < w; i++)
					maskCopy[j * w + i] = (uint8_t)(alphaBitmap->pixels[(ay0 + j) * alphaBitmap->width + ax0 + i] >> 24);
		}
	}
	for (int32_t jj = 0; jj < h; jj++) {
		int32_t j = upward ? h - 1 - jj : jj;
		const uint32_t *srow = &source->pixels[(sy0 + j) * source->width + sx0];
		const uint32_t *arow = &alphaBitmap->pixels[(ay0 + j) * alphaBitmap->width + ax0];
		uint32_t *drow = &self->pixels[(dy0 + j) * self->width + dx0];
		if (!mergeAlpha && !same && alphaBitmap != self && source->transparent && alphaBitmap->transparent && self->transparent) {
			/* a masked picture (DisplayObject.renderClipped): where one of the two is nothing or all, no product */
			for (int32_t i = 0; i < w; i++) {
				uint32_t sp = srow[i], ma = arow[i] >> 24;
				if (ma != 255) {
					uint32_t sa = sp >> 24;
					sp = (sp & 0x00FFFFFFu) | (sa == 255 ? ma : ma == 0 || sa == 0 ? 0 : (sa * ma + 127) / 255) << 24;
				}
				drow[i] = sp;
			}
			continue;
		}
		for (int32_t ii = 0; ii < w; ii++) {
			int32_t i = leftward ? w - 1 - ii : ii;
			uint32_t sp = srow[i], sa = source->transparent ? sp >> 24 : 255;
			uint32_t ma = maskCopy != NULL ? maskCopy[j * w + i] : alphaBitmap->transparent ? arow[i] >> 24 : 255;
			uint32_t a = (sa * ma + 127) / 255;
			uint32_t px = (sp & 0x00FFFFFFu) | (a << 24);
			if (!mergeAlpha) {
				drow[i] = self->transparent ? px : (px | 0xFF000000u);
			} else if (a == 255) {
				drow[i] = px;
			} else if (a != 0) {
				drow[i] = over(px, drow[i], self->transparent);
			}
		}
	}
	FlashWork_give(&maskWork);
}

void BitmapData_settleNow(BitmapData *bd)
{
	if (bd->gpuAlias != NULL) {
		Gpu_cpuReads(bd); /* the tint is for the copy's picture, not for the pixels of long ago; it goes with it (gpu.c alias_own) */
	}
	BITMAP_PIXELS(bd);
	if (!bd->ctPending) {
		return;
	}
	/* this frame's commands that draw bd get a copy of its pixels as they are (untinted) and keep their
	   tints. Gpu_settleTint took the tints out first and the write below then copied the untinted pixels for
	   them: what was drawn before lost its colour transform (code scan KS-52) */
	if (bd->gpuReadFrame != 0) {
		Gpu_sourceWritten(bd);
	}
	Gpu_settleTint(bd);
	bd->ctPending = false;
	ColorTransform t = {bd->ctMul[1], bd->ctMul[2], bd->ctMul[3], bd->ctMul[0], 0, 0, 0, 0};
	bd->ctMul[0] = bd->ctMul[1] = bd->ctMul[2] = bd->ctMul[3] = 1;
	BitmapData_colorTransform_impl(bd, Rectangle_new(0, 0, bd->width, bd->height), &t);
}

/* the pending transform is dropped: every pixel is replaced */
static void settle_drop(BitmapData *bd)
{
	if (bd->inRecipes != NULL) {
		BitmapData_recipeSource(bd);
	}
	bd->gpuAlias = NULL; /* nothing is left of the surface it is a copy of */
	if (bd->away) { /* nobody reads its pixels again: read later they would lie over the new ones */
		if (bd->gpuReadFrame != 0) {
			Gpu_sourceWritten(bd); /* (a command of this frame may still draw it) */
		}
		bd->away = false;
		bd->small = NULL;
		store_release(bd);
	}
	if (!bd->ctPending) {
		return;
	}
	if (bd->gpuReadFrame != 0) {
		Gpu_sourceWritten(bd); /* as BitmapData_settleNow (code scan KS-52) */
	}
	Gpu_settleTint(bd);
	bd->ctPending = false;
	bd->ctMul[0] = bd->ctMul[1] = bd->ctMul[2] = bd->ctMul[3] = 1;
}

static bool covers(const BitmapData *bd, Rectangle r)
{
	return r.x <= 0 && r.y <= 0 && r.x + r.width >= bd->width && r.y + r.height >= bd->height;
}

static uint32_t palette_entry(const uint32_t *table, uint32_t count, uint32_t v, int shift)
{
	return table == NULL || count == 0 ? v << shift : v < count ? table[v] : 0u;
}

/* On the CPU, pixel by pixel through getPixel32 / setPixel32 (unmultiplied, as Flash's arrays are): games
   call it for a palette swap now and then, not every frame. */
void BitmapData_paletteMap(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	const uint32_t *redArray, uint32_t redCount, const uint32_t *greenArray, uint32_t greenCount,
	const uint32_t *blueArray, uint32_t blueCount, const uint32_t *alphaArray, uint32_t alphaCount)
{
	if (self == NULL || source == NULL) {
		return;
	}
	int32_t sx = (int32_t)as3_floor(sourceRect.x), sy = (int32_t)as3_floor(sourceRect.y);
	int32_t w = (int32_t)as3_floor(sourceRect.x + sourceRect.width) - sx;
	int32_t h = (int32_t)as3_floor(sourceRect.y + sourceRect.height) - sy;
	int32_t dx = (int32_t)trunc(destPoint.x), dy = (int32_t)trunc(destPoint.y);
	/* the part inside both bitmaps */
	if (sx < 0) {
		w += sx, dx -= sx, sx = 0;
	}
	if (sy < 0) {
		h += sy, dy -= sy, sy = 0;
	}
	if (dx < 0) {
		w += dx, sx -= dx, dx = 0;
	}
	if (dy < 0) {
		h += dy, sy -= dy, dy = 0;
	}
	if (w > source->width - sx) {
		w = source->width - sx;
	}
	if (h > source->height - sy) {
		h = source->height - sy;
	}
	if (w > self->width - dx) {
		w = self->width - dx;
	}
	if (h > self->height - dy) {
		h = self->height - dy;
	}
	if (w <= 0 || h <= 0) {
		return;
	}
	/* read the whole part first: source can be self, and the parts can overlap */
	uint32_t *from = as3_alloc_atomic((size_t)w * (size_t)h * sizeof *from);
	for (int32_t y = 0; y < h; y++)
		for (int32_t x = 0; x < w; x++)
			from[y * w + x] = BitmapData_getPixel32(source, sx + x, sy + y);
	for (int32_t y = 0; y < h; y++)
		for (int32_t x = 0; x < w; x++) {
			uint32_t c = from[y * w + x];
			uint32_t out = palette_entry(redArray, redCount, (c >> 16) & 255u, 16) +
				palette_entry(greenArray, greenCount, (c >> 8) & 255u, 8) +
				palette_entry(blueArray, blueCount, c & 255u, 0) +
				palette_entry(alphaArray, alphaCount, c >> 24, 24);
			BitmapData_setPixel32(self, dx + x, dy + y, out);
		}
}

void BitmapData_colorTransform(BitmapData *self, Rectangle rect, const ColorTransform *colorTransform)
{
	FLASH_PROF(FLASH_PROF_COLOR, self, NULL);
	if (self != NULL && lazy_whole(self) && covers(self, rect)) {
		/* one colour: the transform of that colour (as colorTransform_impl's tables compute it) */
		uint32_t c = self->transparent && self->lazyColor >> 24 == 0 ? 0 : apply_ct(self->lazyColor, colorTransform);
		lazy_recolour(self, self->transparent ? c : (c | 0xFF000000u));
		return;
	}
	if (recipe_rect(self, STEP_COLOUR, rect, (const Number *)colorTransform, 8)) {
		return;
	}
	/* a view (flash.h) stays one: its pixels are made only if the tint below cannot be kept */
	if (self == NULL || self->viewPixels == NULL) {
		BITMAP_PIXELS(self);
	}
	/* A whole bitmap, multipliers 0..1 only, while a GPU frame is recorded: kept as a tint for its GPU
	   draws instead of changing its pixels (flash.h ctPending). A CPU bitmap the game draws as a picture
	   (Flixel's framePixels); not a GPU surface, camera picture or one-colour bitmap (drawn as a fill) */
	const ColorTransform *ct0 = colorTransform;
	static int noDefer = -1; /* FLASH_NO_CT_DEFER=1: never defer (to compare pictures) */
	if (noDefer < 0) {
		noDefer = getenv("FLASH_NO_CT_DEFER") != NULL;
	}
	if (!noDefer && paint_view(self, rect, colorTransform)) {
		return;
	}
	if (!noDefer && Gpu_recording && self != NULL && (self->pixels != NULL || self->viewPixels != NULL) && !self->gpuSurface &&
		!self->gpuView && self != Gpu_screen &&
		!self->solid && !self->disposed && covers(self, rect) && stereo_target(self) == NULL && ct0->redOffset == 0 &&
		ct0->greenOffset == 0 && ct0->blueOffset == 0 && ct0->alphaOffset == 0) {
		const Number mul[4] = {self->transparent ? ct0->alphaMultiplier : 1, ct0->redMultiplier, ct0->greenMultiplier,
			ct0->blueMultiplier};
		bool ok = true;
		for (int k = 0; k < 4; k++)
			ok = ok && mul[k] >= 0 && mul[k] <= 1 && self->ctMul[k] * mul[k] <= 1;
		if (ok) {
			if (!self->ctPending) {
				self->ctMul[0] = self->ctMul[1] = self->ctMul[2] = self->ctMul[3] = 1;
			} else if (self->ctFrame == Gpu_frameNumber()) {
				BitmapData_settleNow(self); /* already drawn with the old tint this frame */
			}
			for (int k = 0; k < 4; k++)
				self->ctMul[k] *= (float)mul[k];
			self->ctPending = true;
			return;
		}
	}
	BITMAP_SETTLE(self);
	/* a camera picture: the same as a colour matrix with multipliers on the diagonal */
	const ColorTransform *t = colorTransform;
	const Number m[20] = {t->redMultiplier, 0, 0, 0, t->redOffset, 0, t->greenMultiplier, 0, 0, t->greenOffset,
		0, 0, t->blueMultiplier, 0, t->blueOffset, 0, 0, 0, t->alphaMultiplier, t->alphaOffset};
	if (Gpu_colorMatrix(self, rect, m)) {
		return;
	}
	if (Gpu_screenFilter(self)) {
		return;
	}
	cpu_call("colour", NULL, self);
	BitmapData_colorTransform_impl(self, rect, colorTransform);
	BitmapData *right = stereo_target(self);
	if (right) {
		rect.x += Stereo_dx;
		BitmapData_colorTransform_impl(right, rect, colorTransform);
	}
}

/* A LARGE PACKED PICTURE DRAWN SMALLER OR LARGER BY THE CPU, without unpacking it: the part that shows is read in strips of the
   target's rows and each strip drawn as a picture of its own. Unpacked it is one block of 4 bytes a pixel (Big Pixel Racing's
   map page for the lower screen: 1.1 MB, and the program ended there on a console of 64 MB; Azahar, 2026-12-22). False: not such a
   draw, nothing is done. */
static bool draw_in_strips(BitmapData *self, const BitmapData *source, const Matrix *m, const ColorTransform *ct, const char *blendMode,
	const Rectangle *clipRect, bool smoothing)
{
	if (source->packed == NULL || source->pixels != NULL || source->ctPending || source == self || m == NULL || m->b != 0 || m->c != 0 ||
		!(m->a > 0.01) || !(m->d > 0.01) || !isfinite(m->a) || !isfinite(m->d) || !(fabs(m->tx) < 1e6) || !(fabs(m->ty) < 1e6) ||
		((size_t)source->width * (size_t)source->height * 4 < STRIPS_FROM && self != BitmapData_sheetWork) || stereo_target(self) != NULL) {
		return false;
	}
	/* (a part of a sheet shows a few rows of each picture, once: Happy Wheels unpacked its level's pictures, 256 KB each, for each of
	   some hundred strips) */
	/* the target's pixels it shows on */
	double x0 = floor(m->tx), y0 = floor(m->ty), x1 = ceil(m->tx + m->a * source->width), y1 = ceil(m->ty + m->d * source->height);
	x0 = x0 > 0 ? x0 : 0, y0 = y0 > 0 ? y0 : 0, x1 = x1 < self->width ? x1 : self->width, y1 = y1 < self->height ? y1 : self->height;
	if (clipRect != NULL) {
		x0 = fmax(x0, floor(clipRect->x)), y0 = fmax(y0, floor(clipRect->y));
		x1 = fmin(x1, ceil(clipRect->x + clipRect->width)), y1 = fmin(y1, ceil(clipRect->y + clipRect->height));
	}
	if (!(x1 > x0) || !(y1 > y0)) {
		return true;
	}
	/* the columns of the picture they read (two more at each side: smoothing reads the neighbours) */
	int32_t sx0 = (int32_t)floor((x0 - m->tx) / m->a) - 2, sx1 = (int32_t)ceil((x1 - m->tx) / m->a) + 2;
	sx0 = sx0 > 0 ? sx0 : 0, sx1 = sx1 < source->width ? sx1 : source->width;
	int32_t rows = (int32_t)(STRIP_BYTES / 4 / (size_t)(sx1 - sx0)), high = (int32_t)((rows - 6) * m->d);
	if (high < 1) {
		high = 1;
	}
	PackedPixels packed = Packed_open(source->packed, source->width);
	for (int32_t y = (int32_t)y0; y < (int32_t)y1; y += high) {
		int32_t end = y + high < (int32_t)y1 ? y + high : (int32_t)y1;
		int32_t sy0 = (int32_t)floor((y - m->ty) / m->d) - 2, sy1 = (int32_t)ceil((end - m->ty) / m->d) + 2;
		sy0 = sy0 > 0 ? sy0 : 0, sy1 = sy1 < source->height ? sy1 : source->height;
		if (sy1 <= sy0) {
			continue;
		}
		BitmapData *strip = BitmapData_new(sx1 - sx0, sy1 - sy0, source->transparent, 0);
		BITMAP_PIXELS(strip);
		BITMAP_WRITTEN(strip);
		strip->solid = false;
		Packed_read(&packed, sx0, sy0, sx1 - sx0, sy1 - sy0, strip->pixels, sx1 - sx0);
		Matrix at = {m->a, 0, 0, m->d, m->tx + m->a * sx0, m->ty + m->d * sy0};
		Rectangle part = Rectangle_new(x0, y, x1 - x0, end - y);
		if (clipRect != NULL) { /* (its own edges: they may lie inside a pixel) */
			double cx = fmax(part.x, clipRect->x), cy = fmax(part.y, clipRect->y);
			part = Rectangle_new(cx, cy, fmin(part.x + part.width, clipRect->x + clipRect->width) - cx,
				fmin(part.y + part.height, clipRect->y + clipRect->height) - cy);
		}
		BitmapData_draw_impl(self, strip, &at, ct, BlendMode_fromString(blendMode), &part, smoothing);
		BitmapData_dispose(strip);
	}
	return true;
}

void BitmapData_draw(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, const char *blendMode, const Rectangle *clipRect, bool smoothing)
{
	if (standing.on && stand_into(self)) {
		int32_t feet = Stereo_dx;
		Number w = source->width / 2.0, h = source->height / 2.0;
		Stereo_dx = stand_dx(feet, matrix != NULL ? matrix->b * w + matrix->d * h + matrix->ty : h);
		standing.on = false;
		BitmapData_draw(self, source, matrix, colorTransform, blendMode, clipRect, smoothing);
		standing.on = true;
		Stereo_dx = feet;
		return;
	}
	if (recipe_take(self, (BitmapData *)source, matrix, colorTransform, blendMode, clipRect, smoothing)) {
		return;
	}
	FLASH_PROF(FLASH_PROF_DRAW, self, source);
	Matrix fromSmall;
	if (source != NULL && source->small != NULL && source != self) {
		Number m[6] = {1, 0, 0, 1, 0, 0};
		if (matrix != NULL) {
			m[0] = matrix->a, m[1] = matrix->b, m[2] = matrix->c, m[3] = matrix->d, m[4] = matrix->tx, m[5] = matrix->ty;
		}
		source = BitmapData_smallFill(source, m);
		fromSmall = (Matrix){m[0], m[1], m[2], m[3], m[4], m[5]};
		matrix = &fromSmall;
	}
	/* draw() with ct.color in a recorded frame: the white copy of the source with the colour as the tint (paint_view
	   does the same for copies). The GPU has no colour offsets, so the whole picture went through a layer made on the
	   CPU: 4 ms a frame for one turned 60x56 key hint (Naya's Quest; T: @gfx_glyph_tint). ADAPTATION: as
	   paint_view, an alphaOffset of up to 1 is left out. The copy is for small pictures: a large one keeps its own texture and has the
	   colour as its command's offset (T: @gfx_one_colour) */
	ColorTransform tint;
	if (colorTransform != NULL && colorTransform != &tint && Gpu_records(self) && one_colour_transform(colorTransform) &&
		source != NULL && source != self && source != Gpu_screen && !source->gpuView && !source->gpuSurface && !source->gpuAuto &&
		source->gpuAlias == NULL && !source->disposed && source->width > 0 && source->height > 0 &&
		!(Stereo_twins && source->stereoTwin != NULL) && source != Stereo_left && source != Stereo_right) {
		tint = *colorTransform;
		tint.alphaOffset = 0;
		if ((int64_t)source->width * source->height <= WHITE_MASK_MOST || !Gpu_offsetsDrawn(&tint, blendMode)) {
			BITMAP_PIXELS(source);
			BITMAP_SETTLE(source);
			tint = ColorTransform_new(colorTransform->redOffset / 255.0, colorTransform->greenOffset / 255.0,
				colorTransform->blueOffset / 255.0, colorTransform->alphaMultiplier, 0, 0, 0, 0);
			source = white_mask((BitmapData *)source);
		}
		colorTransform = &tint;
	}
	/* Drawing a solid opaque bitmap with an axis-aligned positive scale is a fillRect: keeps lazy
	   solid bitmaps (e.g. RenderTexture placeholders) from materializing full-res CPU buffers and
	   skips sampling identical pixels. */
	if (source != NULL && source != self && !source->disposed && !self->disposed &&
		!(Gpu_recording && (self == Gpu_screen || self->gpuView || self->gpuSurface)) && /* recorded: one draw either way, and Gpu_draw has to see a canvas (tests @gfx_canvas_back) */
		source->solid && source->width > 0 && source->height > 0 &&
		colorTransform == NULL && (blendMode == NULL || strcmp(blendMode, "normal") == 0) &&
		(!source->transparent || (source->solidColor >> 24) == 0xFFu) &&
		!source->gpuView && !source->gpuSurface && !source->gpuAuto && source->gpuAlias == NULL &&
		source != Gpu_screen && !(Stereo_twins && source->stereoTwin != NULL) &&
		source != Stereo_left && source != Stereo_right) {
		Matrix m = matrix != NULL ? *matrix : Matrix_new();
		if (m.b == 0 && m.c == 0 && m.a > 0 && m.d > 0) {
			Number dw = source->width * m.a, dh = source->height * m.d;
			if (m.tx == as3_floor(m.tx) && m.ty == as3_floor(m.ty) &&
				dw == as3_floor(dw) && dh == as3_floor(dh)) {
				Rectangle dest = Rectangle_new(m.tx, m.ty, dw, dh);
				if (clipRect != NULL) {
					Number x0 = dest.x > clipRect->x ? dest.x : clipRect->x;
					Number y0 = dest.y > clipRect->y ? dest.y : clipRect->y;
					Number x1 = (dest.x + dest.width) < (clipRect->x + clipRect->width) ?
						(dest.x + dest.width) : (clipRect->x + clipRect->width);
					Number y1 = (dest.y + dest.height) < (clipRect->y + clipRect->height) ?
						(dest.y + dest.height) : (clipRect->y + clipRect->height);
					dest = Rectangle_new(x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0);
				}
				uint32_t col = source->transparent ? source->solidColor : (source->solidColor | 0xFF000000u);
				BitmapData_fillRect(self, dest, col);
				return;
			}
		}
	}
	/* Full-frame identity draw of an opaque source (or onto a cleared bitmap) is a copyPixels,
	   which reuses the existing zero-copy viewPixels COW path (e.g. MipmapGenerator level 0). */
	if (source != NULL && source != self && !source->disposed && !self->disposed &&
		source->width > 0 && source->height > 0 &&
		source->width == self->width && source->height == self->height &&
		colorTransform == NULL && clipRect == NULL &&
		(blendMode == NULL || strcmp(blendMode, "normal") == 0) &&
		(!source->transparent || (self->solid && self->solidColor == 0)) &&
		!source->gpuView && !source->gpuSurface && !source->gpuAuto && source->gpuAlias == NULL &&
		!self->gpuView && !self->gpuSurface && !self->gpuAuto && self->gpuAlias == NULL &&
		source != Gpu_screen && self != Gpu_screen &&
		!(Stereo_twins && (source->stereoTwin != NULL || self->stereoTwin != NULL)) &&
		source != Stereo_left && source != Stereo_right && self != Stereo_left && self != Stereo_right) {
		if (matrix == NULL || (matrix->a == 1 && matrix->b == 0 && matrix->c == 0 && matrix->d == 1 &&
			matrix->tx == 0 && matrix->ty == 0)) {
			if (BitmapData_lazyPixels && self->pixels != NULL && !self->pixelsShared && self->gpuReadFrame == 0 &&
				(size_t)self->width * (size_t)self->height >= 16384u &&
				(source->pixels != NULL || source->packed != NULL || source->viewPixels != NULL)) {
				size_t oldBytes = (size_t)self->width * (size_t)self->height * sizeof(uint32_t);
				uint32_t *oldPx = self->pixels;
				settle_drop(self);
				BITMAP_WRITTEN(self);
				self->recGen++;
				self->pixels = NULL;
				self->viewPixels = NULL;
				self->viewOf = NULL;
				self->viewPacked = false;
				self->solid = false;
				self->copyFrom = 0;
				if (!recycle_put(oldPx, oldBytes)) {
					as3_gc_drop(oldPx);
				}
			}
			BitmapData_copyPixels(self, source, Rectangle_new(0, 0, source->width, source->height),
				Point_new(0, 0), false);
			return;
		}
	}
	/* the GPU's own pictures (the stage picture, a camera view, a GPU surface): their CPU pixels are not
	   the picture, a recorded draw needs none (Snailiad: 800x480 and 400x240 made for nothing, 2026-11-22) */
	if (!(self == Gpu_screen || self->gpuView || self->gpuSurface)) {
		BITMAP_PIXELS(self);
	}
	if (source->away && !Gpu_records(self)) {
		Embed_back((BitmapData *)source); /* (a recorded draw needs its texture only) */
	}
	if (!Gpu_records(self) && !source->gpuView && !source->gpuSurface && source->gpuAlias == NULL && source != Gpu_screen && source->packed != NULL && source->pixels == NULL) {
		BITMAP_SETTLE(self);
		BITMAP_PIXELS(self);
		uint32_t was = self->gen;
		if (draw_in_strips(self, source, matrix, colorTransform, blendMode, clipRect, smoothing)) {
			self->recGen += self->gen - was;
			return;
		}
	}
	if (!(source == Gpu_screen || source->gpuView || source->gpuSurface || source->gpuAlias != NULL || ((source->packed != NULL || source->away) && clipRect == NULL))) {
		BITMAP_PIXELS(source);
	}
	if (Gpu_draw(self, source, matrix, colorTransform, blendMode, clipRect, smoothing)) {
		return;
	}
	BITMAP_PIXELS(self);
	BITMAP_PIXELS(source);
	BITMAP_SETTLE(source);
	BITMAP_SETTLE(self);
	cpu_call("draw", source, self);
	uint32_t g0 = self->gen;
	BitmapData_draw_impl(self, source, matrix, colorTransform, BlendMode_fromString(blendMode), clipRect, smoothing);
	self->recGen += self->gen - g0;
	BitmapData *right = stereo_target(self);
	const BitmapData *rightSource = right ? stereo_source(source) : NULL;
	if (right && rightSource) {
		Matrix m = matrix ? *matrix : Matrix_new();
		m.tx += Stereo_dx;
		BitmapData_draw_impl(right, rightSource, &m, colorTransform, BlendMode_fromString(blendMode), clipRect, smoothing);
	}
}

/* ---- embedded text files ------------------------------------------------------ */

typedef struct EmbedText {
	char *name;
	char *text;
	struct EmbedText *next;
} EmbedText;
static EmbedText *embed_texts;

const char *(*as3_embed_string)(const char *embedName) = Embed_string; /* as3/bytes.c */
const char *Embed_string(const char *embedName) /* as3/bytes.c reads an embedded text file through this */
{
	for (EmbedText *e = embed_texts; e != NULL; e = e->next)
		if (strcmp(e->name, embedName) == 0) {
			return e->text;
		}
	char path[512];
	as3_embed_path(path, sizeof path, embedName, "");
	EmbedText *e = as3_alloc(sizeof *e);
	e->name = as3_strdup(embedName);
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		as3_report("Embed_string: missing %s", path);
		e->text = as3_strdup("");
	} else {
		fseek(f, 0, SEEK_END);
		long size = ftell(f);
		fseek(f, 0, SEEK_SET);
		e->text = as3_alloc_atomic((size_t)size + 1);
		if (fread(e->text, 1, (size_t)size, f) != (size_t)size) {
			e->text[0] = 0;
		}
		fclose(f);
		/* text files are read as Flash reads them: CR LF -> LF */
		char *w = e->text;
		for (char *r = e->text; *r; r++)
			if (*r != '\r') {
				*w++ = *r;
			}
		*w = 0;
	}
	e->next = embed_texts;
	embed_texts = e;
	return e->text;
}

/* flash.h Embed_letGo: the pictures whose pixels went, and the cells that say whether they are really gone */
typedef struct {
	void **bitmap, **pixels; /* cells of the collector (AS3_GC_WEAK): NULL when what they name is freed */
	EmbedImage *e;
	bool packed;
} LetGo;
/* in small pieces of the collector's, each asked for with a try: this runs because there is no room (@let_go_pieces) */
enum { LET_GO_PIECE = 120 };
typedef struct LetGoPiece {
	struct LetGoPiece *next;
	uint32_t count;
	LetGo entry[LET_GO_PIECE];
} LetGoPiece;
static LetGoPiece *letGo; /* NULL outside Embed_letGo */

static bool may_let_go(const BitmapData *bd)
{
	return bd != NULL && !as3_gc_doomed(bd) && bd->embedName != NULL && bd->gen == bd->embedGen && !bd->disposed && !bd->ctPending &&
		bd->viewPixels == NULL && !bd->pixelsShared && !bd->gpuSurface && !bd->gpuView && !bd->gpuAuto && bd != Gpu_screen && bd->etc == NULL &&
		bd->stereoTwin == NULL && bd != Stereo_left && bd != Stereo_right && (bd->pixels != NULL || bd->packed != NULL);
}

static void **weak_cell(void *p)
{
	void **cell = as3_gc_tryAs(sizeof(void *), AS3_GC_WEAK);
	if (cell != NULL) {
		*cell = p;
	}
	return cell;
}

/* false: no room for one more in the list, the rest stay as they are */
static bool let_go(BitmapData *bd)
{
	EmbedImage *e = may_let_go(bd) ? embed_entry(bd->embedName) : NULL;
	if (e == NULL || e->missing || !e->sized || (int32_t)e->width != bd->width || (int32_t)e->height != bd->height ||
		(bd->packed != NULL && !e->palette)) {
		return true;
	}
	/* (one that is worked on was read again at once, with every way to make room shut: Battle Panic let the same picture of 161 KB go again
	   and again and ended for 1560 bytes while it was read: Azahar, 2026-12-24, @embed_in_work) */
	if (as3_gc_on_stack(bd, bd + 1)) {
		return true;
	}
	if (letGo->count == LET_GO_PIECE) {
		LetGoPiece *more = as3_gc_try(sizeof *more, false);
		if (more == NULL) {
			return false;
		}
		as3_store_ptr((void **)&more->next, letGo);
		letGo = more;
	}
	const bool packed = bd->packed != NULL;
	void **bitmap = weak_cell(bd), **pixels = weak_cell(packed ? bd->packed : bd->pixels);
	if (bitmap == NULL || pixels == NULL) {
		return false;
	}
	LetGo *g = &letGo->entry[letGo->count++];
	as3_store_ptr((void **)&g->bitmap, (void *)bitmap);
	as3_store_ptr((void **)&g->pixels, (void *)pixels);
	g->e = e;
	g->packed = packed;
	bd->packed = NULL;
	bd->pixels = NULL;
	bd->pack.old = NULL;
	return true;
}

bool Embed_rest(BitmapData *bd)
{
	if (bd != NULL && bd->away) {
		return true;
	}
	EmbedImage *e = letGo == NULL && as3_gc_enabled && may_let_go(bd) && (bd->gpu != NULL || bd->gpuHalf != NULL) ? embed_entry(bd->embedName) : NULL;
	if (e == NULL || e->missing || !e->sized || (int32_t)e->width != bd->width || (int32_t)e->height != bd->height) {
		return false;
	}
	if (as3_gc_on_stack(bd, bd + 1)) { /* (somebody at work on it asked for the room: as let_go, @embed_second) */
		return false;
	}
	bd->packed = NULL;
	bd->pixels = NULL;
	bd->pack.old = NULL;
	bd->away = true;
	return true;
}

void Embed_back(BitmapData *bd)
{
	if (!bd->away) {
		return;
	}
	bd->away = false;
	if (bd->small != NULL) {
		BitmapData_smallBack(bd);
		return;
	}
	if (recipe_valid(bd) && !(bd->store != 0 && bd->storeGen == bd->gen)) {
		recipe_back(bd);
		return;
	}
	if (bd->store != 0 && !(bd->embedName != NULL && bd->gen == bd->embedGen)) {
		store_back(bd);
		return;
	}
	EmbedImage *e = embed_entry(bd->embedName);
	uint32_t gen = bd->gen;
#ifdef PORT_JOB_LOG
	if (e != NULL) {
		char jobPath[512];
		as3_embed_path(jobPath, sizeof jobPath, e->name, ".argb");
		JOB_NOTE(JOB_NEED, JobLog_name(e->name), e->packedBytes, e->soon | aheadState(jobPath) << 4, 2 | (e->packed != NULL || e->pixels != NULL));
	}
#endif
	if (e != NULL && BitmapData_packing && e->palette && e->packedBytes != 0) {
		uint32_t *block = as3_alloc_atomic(e->packedBytes);
		/* A texture can outlive its CPU copy. Check the file cache after
		   allocating, since a squeeze during allocation can empty it. */
		if (e->packed != NULL) {
			memcpy(block, e->packed, e->packedBytes);
			as3_store_ptr((void **)&bd->packed, block);
			soon_shown(e);
		} else if (embed_read_packed(e->name, e, block, e->packedBytes, NULL) != NULL) {
			as3_store_ptr((void **)&bd->packed, block);
		}
	}
	if (e != NULL && bd->packed == NULL) {
		uint32_t *dst = e->pixels != NULL ? pixels_into(e, bd) : NULL;
		if (dst != NULL && e->pixels != NULL) {
			memcpy(dst, e->pixels, (size_t)e->width * e->height * sizeof *dst);
			soon_shown(e);
		} else {
			embed_read(e->name, e, pixels_into, bd);
		}
	}
	bd->gen = bd->embedGen = gen; /* the same picture: its texture is still right */
}

uint32_t Embed_letGo(void)
{
	if (!as3_gc_enabled || letGo != NULL || embedLiveCount + packCount == 0) {
		return 0;
	}
	uint32_t live = embedLiveCount, listed = packCount;
	letGo = as3_gc_try(sizeof *letGo, false);
	if (letGo == NULL) {
		return 0;
	}
	bool more = true;
	for (uint32_t i = 0; i < live && more; i++) {
		more = let_go(embedLive[i] != NULL ? *embedLive[i] : NULL);
	}
	for (uint32_t i = 0; i < listed && i < packCount && more; i++) {
		more = let_go(PACK_LIST(i));
	}
	const char *const cause = as3_gc_cause;
	as3_gc_cause = "which of the SWF's pictures does nobody look at";
	as3_gc_collect();
	as3_gc_cause = cause;
	uint32_t gone = 0, tried = 0;
	size_t given = 0;
	for (const LetGoPiece *p = letGo; p != NULL; p = p->next) {
		for (uint32_t i = 0; i < p->count; i++) {
			const LetGo *g = &p->entry[i];
			BitmapData *bd = *g->bitmap;
			tried++;
			if (bd != NULL && *g->pixels != NULL) { /* still looked at: it is that bitmap's again */
				as3_store_ptr((void **)(g->packed ? &bd->packed : &bd->pixels), *g->pixels);
				*g->bitmap = NULL;
			} else if (bd != NULL) {
				bd->away = true; /* read when its pixels are asked for (Embed_back): most of a game's pictures are not, this level */
				gone++;
				given += g->packed ? g->e->packedBytes : (size_t)bd->width * bd->height * sizeof(uint32_t);
			}
		}
	}
	letGo = NULL;
	if (as3_gc_tell) {
		fprintf(stderr, "pictures let go: %u of %u, %lu KB\n", (unsigned)gone, (unsigned)tried, (unsigned long)(given / 1024));
	}
	return gone;
}

void Bitmap_report(void (*say)(const char *line))
{
	enum { FILES, CHANGED, SHARED, SURFACE, VIDEO, MADE, KINDS };
	static const char *const kinds[KINDS] = {"as in their files", "read from files, then changed", "looked at by views", "GPU surfaces",
		"kept for a video", "made by the program"};
	uint32_t count[KINDS] = {0};
	size_t bytes[KINDS] = {0}, size[8] = {0};
	const BitmapData *large[8] = {NULL};
	int of[8] = {0};
	for (uint32_t i = 0; i < packCount + embedLiveCount; i++) {
		const BitmapData *bd = i < packCount ? PACK_LIST(i) : embedLive[i - packCount] != NULL ? *embedLive[i - packCount] : NULL;
		if (bd == NULL || as3_gc_doomed(bd) || (bd->pixels == NULL && bd->packed == NULL) || (i >= packCount && bd->pack.slot != 0)) {
			continue;
		}
		size_t own = bd->pixels != NULL ? (size_t)bd->width * bd->height * 4u : Packed_bytes(bd->packed, bd->width, bd->height);
		if (bd->pack.old != NULL) {
			own += Packed_bytes(bd->pack.old, bd->width, bd->height); /* (kept beside the pixels) */
		}
		int kind = bd->pixelsShared ? SHARED : bd->gpuSurface || bd->gpuView || bd->gpuAuto ? SURFACE : bd->pack.keep ? VIDEO :
			bd->embedName == NULL ? MADE : bd->gen == bd->embedGen ? FILES : CHANGED;
		count[kind]++, bytes[kind] += own;
		if (kind != FILES) {
			for (int k = 0; k < 8; k++) {
				if (own > size[k]) {
					memmove(&size[k + 1], &size[k], (size_t)(7 - k) * sizeof *size);
					memmove(&large[k + 1], &large[k], (size_t)(7 - k) * sizeof *large);
					memmove(&of[k + 1], &of[k], (size_t)(7 - k) * sizeof *of);
					size[k] = own, large[k] = bd, of[k] = kind;
					break;
				}
			}
		}
	}
	char line[200];
	for (int k = 0; k < KINDS; k++) {
		if (count[k] != 0) {
			snprintf(line, sizeof line, "   pictures %s: %u, %u KB", kinds[k], (unsigned)count[k], (unsigned)(bytes[k] / 1024u));
			say(line);
		}
	}
	for (int k = 0; k < 8 && large[k] != NULL; k++) {
		const BitmapData *bd = large[k];
		snprintf(line, sizeof line, "      %dx%d%s, %u KB, %s %s%s%s%s%s%s%s", (int)bd->width, (int)bd->height,
			bd->pixels == NULL ? " packed" : bd->pack.old != NULL ? " and packed" : "", (unsigned)(size[k] / 1024u), kinds[of[k]],
			bd->embedName != NULL ? bd->embedName : "", bd->ctPending ? ", a tint waits" : "", bd->gpuAlias != NULL ? ", an alias" : "",
			bd->stereoTwin != NULL ? ", two eyes" : "", bd->small != NULL ? ", at half its size" : "", bd->viewPixels != NULL ? ", a view" : "",
			bd->disposed ? ", disposed" : "");
		say(line);
	}
}

/* (tests) the records of pictures that can be found by name */
uint32_t Embed_kept(void)
{
	uint32_t n = 0;
	for (int i = 0; i < EMBED_BUCKETS; i++) {
		for (const EmbedImage *e = embedBuckets[i]; e != NULL; e = e->bucket) {
			n++;
		}
	}
	return n;
}

void Embed_forget(void)
{
	Embed_epoch++;
	/* a bitmap made from a kept image has its own copy of the pixels (embed_packed, Embed_bitmapData): no one points into these */
	for (EmbedImage *e = embedImages, *next; e != NULL; e = next) {
		next = e->next;
		embed_release(e);
		free(e->name);
		free(e);
	}
	embedImages = NULL;
	embedCacheBytes = 0;
	memset(embedBuckets, 0, sizeof embedBuckets); /* what finds them by name, and the ones read ahead */
	aheadForgetTokens();
	memset(soonList, 0, sizeof soonList);
	soonCount = 0, soonBytes = 0;
	/* the texts are the collector's (as3_alloc): an object of the old start that still has one keeps it */
	embed_texts = NULL;
}


/* the pixels of a row that are at least as opaque as `least`; a picture without alpha is solid */
static inline bool hit_pixel(const BitmapData *b, int32_t x, int32_t y, uint32_t least)
{
	return !b->transparent || b->pixels[(size_t)y * b->width + x] >> 24 >= least;
}

/* BitmapData.hitTest(firstPoint, firstAlphaThreshold, secondObject, secondPoint, secondAlphaThreshold): does the picture, its corner at firstPoint,
   have a pixel at least as opaque as the threshold under a Point, in a Rectangle, or where another picture (a BitmapData or a Bitmap, its corner at
   secondPoint) has one. ADAPTATION: a second threshold of 0 (also one left out) is 1, Flash's own default */
bool BitmapData_hitTest(const BitmapData *self, Point firstPoint, uint32_t firstAlphaThreshold, Any second, Point secondPoint, uint32_t secondAlphaThreshold)
{
	if (self == NULL || self->width <= 0 || self->height <= 0) {
		return false;
	}
	const BitmapData *other = NULL;
	Number left, top, right, bottom;
	secondAlphaThreshold = secondAlphaThreshold == 0 ? 1 : secondAlphaThreshold;
	if (second.tag == ANY_T_POINT) {
		left = as3_floor(((const Point *)second.u.p)->x - firstPoint.x);
		top = as3_floor(((const Point *)second.u.p)->y - firstPoint.y);
		right = left + 1;
		bottom = top + 1;
	} else if (second.tag == ANY_T_RECT) {
		const Rectangle *r = second.u.p;
		left = as3_floor(r->x - firstPoint.x);
		top = as3_floor(r->y - firstPoint.y);
		right = -as3_floor(-(r->x + r->width - firstPoint.x));
		bottom = -as3_floor(-(r->y + r->height - firstPoint.y));
	} else {
		if (second.tag == ANY_T_OBJ && second.u.p != NULL && ((const As3Object *)second.u.p)->klass != &BitmapData_class) {
			second = dyn_get(second, "bitmapData");
		}
		if (second.tag != ANY_T_OBJ || second.u.p == NULL || ((const As3Object *)second.u.p)->klass != &BitmapData_class) {
			return false;
		}
		other = second.u.p;
		left = as3_floor(secondPoint.x - firstPoint.x);
		top = as3_floor(secondPoint.y - firstPoint.y);
		right = left + other->width;
		bottom = top + other->height;
	}
	Number ox = left, oy = top;
	left = left < 0 ? 0 : left;
	top = top < 0 ? 0 : top;
	right = right > self->width ? self->width : right;
	bottom = bottom > self->height ? self->height : bottom;
	if (!(left < right && top < bottom)) {
		return false; /* they do not meet: no pixel is read (a picture on the GPU stays there) */
	}
	BITMAP_SETTLE(self);
	BITMAP_READ(self);
	if (other != NULL) {
		BITMAP_SETTLE(other);
		BITMAP_READ(other);
	}
	for (int32_t y = (int32_t)top; y < (int32_t)bottom; y++) {
		for (int32_t x = (int32_t)left; x < (int32_t)right; x++) {
			if (hit_pixel(self, x, y, firstAlphaThreshold) && (other == NULL || hit_pixel(other, x - (int32_t)ox, y - (int32_t)oy, secondAlphaThreshold))) {
				return true;
			}
		}
	}
	return false;
}

/* getColorBoundsRect: the first pixel of row[from..to) that counts (to: none), and the last one (from - 1: none). What is looked for is
   mostly "anything but the empty colour", in pictures that are mostly empty: eight pixels in one question */
typedef struct {
	uint32_t always, mask, color;
	bool find;
} BoundsAsk;
static inline bool bounds_counts(const BoundsAsk *q, uint32_t p)
{
	return (((p | q->always) & q->mask) == q->color) == q->find;
}
static inline uint32_t bounds_eight(const BoundsAsk *q, const uint32_t *p)
{
	const uint32_t A = q->always, M = q->mask, C = q->color;
	if (C == 0) { /* Empty alpha: test the mask once for the entire group. */
		return ((p[0] | p[1] | p[2] | p[3] | p[4] | p[5] | p[6] | p[7]) | A) & M;
	}
	return (((p[0] | A) & M) ^ C) | (((p[1] | A) & M) ^ C) | (((p[2] | A) & M) ^ C) | (((p[3] | A) & M) ^ C) |
		(((p[4] | A) & M) ^ C) | (((p[5] | A) & M) ^ C) | (((p[6] | A) & M) ^ C) | (((p[7] | A) & M) ^ C);
}
static int32_t bounds_first(const BoundsAsk *q, const uint32_t *row, int32_t from, int32_t to)
{
	while (!q->find && from + 8 <= to && bounds_eight(q, row + from) == 0) {
		from += 8;
	}
	while (from < to && !bounds_counts(q, row[from])) {
		from++;
	}
	return from;
}
static int32_t bounds_last(const BoundsAsk *q, const uint32_t *row, int32_t from, int32_t to)
{
	while (!q->find && from + 8 <= to && bounds_eight(q, row + to - 8) == 0) {
		to -= 8;
	}
	while (to > from && !bounds_counts(q, row[to - 1])) {
		to--;
	}
	return to - 1;
}

/* The first row and the last row with something, then of the rows between them only what is left and right of the box so far: Battle
   Panic asks it of a large picture for every frame of every creature, 13 % of the opening of a level (Azahar, 2026-12-24, @colour_bounds) */
static Rectangle bounds_look(const BitmapData *self, uint32_t mask, uint32_t color, bool findColor)
{
	if (self == NULL || self->width <= 0 || self->height <= 0) {
		return Rectangle_new(0, 0, 0, 0);
	}
	FT_START(trace, FT_COLOUR_BOUNDS, self->serial, self->gen, 0, 0);
	const bool ink = mask == 0xFF000000u && color == 0 && !findColor && self->transparent; /* where is anything at all? */
	Rectangle known;
	if (ink && Gpu_inkBounds(self, &known)) {
		FT_STOP(trace, FT_OK, 0);
		return known;
	}
	const BoundsAsk ask = {self->transparent ? 0 : 0xFF000000u, mask, color, findColor};
	if (lazy_whole(self) && !self->ctPending) { /* one colour: all of it or nothing, and no pixels for the answer (@recipe_ways) */
		FT_STOP(trace, FT_OK, 0);
		/* (nothing but the first pixel is nothing for Flash, T_ThresholdMask: a picture of 1x1) */
		return bounds_counts(&ask, self->lazyColor) && (self->width > 1 || self->height > 1) ? Rectangle_new(0, 0, self->width, self->height) : Rectangle_new(0, 0, 0, 0);
	}
	BITMAP_SETTLE(self);
	BITMAP_READ(self);
	const int32_t w = self->width;
	int32_t top = 0, bottom = self->height - 1, left = w;
	while (top < self->height && (left = bounds_first(&ask, self->pixels + (size_t)top * (size_t)w, 0, w)) == w) {
		top++;
	}
	if (top == self->height) {
		FT_STOP(trace, FT_OK, 0);
		if (ink) {
			Gpu_inkRead(self, Rectangle_new(0, 0, 0, 0));
		}
		return Rectangle_new(0, 0, 0, 0);
	}
	int32_t right = bounds_last(&ask, self->pixels + (size_t)top * (size_t)w, left, w);
	while (bottom > top && bounds_first(&ask, self->pixels + (size_t)bottom * (size_t)w, 0, w) == w) {
		bottom--;
	}
	for (int32_t y = top + 1; y <= bottom; y++) {
		const uint32_t *row = self->pixels + (size_t)y * (size_t)w;
		left = bounds_first(&ask, row, 0, left);
		right = bounds_last(&ask, row, right + 1, w);
	}
	FT_STOP(trace, FT_OK, 0);
	if (right == 0 && bottom == 0) {
		return Rectangle_new(0, 0, 0, 0); /* the one pixel at the origin alone: Flash gives nothing (Flash Player 32) */
	}
	if (ink) {
		Gpu_inkRead(self, Rectangle_new(left, top, right - left + 1, bottom - top + 1));
	}
	return Rectangle_new(left, top, right - left + 1, bottom - top + 1);
}

/* one row of a picture as Flash reads it: unpremultiplied ARGB, 0 where it is wholly transparent, opaque without an alpha channel */
static inline uint32_t pixel_seen(const BitmapData *self, uint32_t c)
{
	return !self->transparent ? c | 0xFF000000u : c >> 24 == 0 ? 0 : c;
}

/* compare, histogram: the cases and their order are OpenFL's (openfl.display.BitmapData, MIT, docs/OPENFL_LICENSE.txt); a difference
   is self - other in 8 bits, as Adobe's reference says (OpenFL takes its size without the sign), and red comes first in a histogram */
Any BitmapData_compare(BitmapData *self, BitmapData *other)
{
	if (other == NULL) {
		as3_throw(as3_make_error("TypeError", "Error #2007: Parameter otherBitmapData must be non-null.", 2007));
	}
	if (self->width != other->width) {
		return any_num(-3);
	}
	if (self->height != other->height) {
		return any_num(-4);
	}
	if (self == other) {
		return any_num(0);
	}
	BITMAP_READ(self);
	BITMAP_SETTLE(self);
	BITMAP_READ(other);
	BITMAP_SETTLE(other);
	const size_t n = (size_t)self->width * (size_t)self->height;
	size_t i = 0;
	while (i < n && pixel_seen(self, self->pixels[i]) == pixel_seen(other, other->pixels[i])) {
		i++;
	}
	if (i == n) {
		return any_num(0);
	}
	BitmapData *out = BitmapData_new(self->width, self->height, true, 0);
	BITMAP_PIXELS(out);
	BITMAP_WRITTEN(out);
	out->solid = false;
	out->rowsGen = 0;
	/* (asked for again: making `out` can pack a picture that was not used for a while) */
	BITMAP_SETTLE(self);
	BITMAP_SETTLE(other);
	for (; i < n; i++) {
		const uint32_t a = pixel_seen(self, self->pixels[i]), b = pixel_seen(other, other->pixels[i]);
		if (((a ^ b) & 0xFFFFFFu) != 0) {
			out->pixels[i] = 0xFF000000u | (((a >> 16) - (b >> 16)) & 255u) << 16 | (((a >> 8) - (b >> 8)) & 255u) << 8 | ((a - b) & 255u);
		} else if (a != b) {
			out->pixels[i] = ((a >> 24) - (b >> 24)) << 24 | 0xFFFFFFu;
		}
	}
	return any_obj(out);
}

As3List *BitmapData_histogram(BitmapData *self, const Rectangle *hRect)
{
	BITMAP_READ(self);
	BITMAP_SETTLE(self);
	const IRect r = clip(hRect != NULL ? *hRect : Rectangle_new(0, 0, self->width, self->height), self->width, self->height);
	uint32_t count[4][256] = {{0}};
	for (int32_t y = r.y0; y < r.y1; y++) {
		const uint32_t *from = pixels_row(self, r, y);
		for (int32_t x = 0; x < r.x1 - r.x0; x++) {
			const uint32_t c = pixel_seen(self, from[x]);
			count[0][(c >> 16) & 255u]++;
			count[1][(c >> 8) & 255u]++;
			count[2][c & 255u]++;
			count[3][c >> 24]++;
		}
	}
	As3List *out = List_filled(4, any_obj(NULL));
	for (int32_t k = 0; k < 4; k++) {
		As3List *channel = List_filled(256, any_num(0));
		List_set(out, k, any_obj(channel));
		for (int32_t v = 0; v < 256; v++) {
			List_set(channel, v, any_num(count[k][v]));
		}
	}
	return out;
}

void BitmapData_floodFill(BitmapData *self, int32_t x, int32_t y, uint32_t color)
{
	if (self == NULL || x < 0 || y < 0 || x >= self->width || y >= self->height) {
		return;
	}
	BITMAP_READ(self);
	BITMAP_SETTLE(self);
	const int32_t w = self->width, h = self->height;
	const uint32_t was = self->pixels[(size_t)y * w + x];
	const uint32_t now = !self->transparent ? color | 0xFF000000u : color >> 24 == 0 ? 0 : color;
	if (was == now) {
		return;
	}
	BITMAP_PIXELS(self);
	BITMAP_WRITTEN(self);
	self->solid = false;
	self->rowsGen = 0;
	/* runs of a row, each filled at once; the first pixel of every run above and below it is kept for later. A run is filled
	   before it is looked at again, so a pixel is kept at most twice (from above and from below): the list never grows past that,
	   but it starts small (a block of the picture's size is a lot on the console) */
	uint32_t room = 256, kept = 0;
	uint32_t *todo = as3_alloc_atomic(room * sizeof *todo);
	todo[kept++] = (uint32_t)y * (uint32_t)w + (uint32_t)x;
	while (kept > 0) {
		const uint32_t at = todo[--kept];
		const int32_t row = (int32_t)(at / (uint32_t)w);
		uint32_t *line = self->pixels + (size_t)row * w;
		int32_t l = (int32_t)(at % (uint32_t)w), r = l;
		if (line[l] != was) {
			continue;
		}
		while (l > 0 && line[l - 1] == was) {
			l--;
		}
		while (r < w - 1 && line[r + 1] == was) {
			r++;
		}
		for (int32_t i = l; i <= r; i++) {
			line[i] = now;
		}
		for (int32_t next = row - 1; next <= row + 1; next += 2) {
			if (next < 0 || next >= h) {
				continue;
			}
			const uint32_t *other = self->pixels + (size_t)next * w;
			for (int32_t i = l; i <= r; i++) {
				if (other[i] != was || (i > l && other[i - 1] == was)) {
					continue;
				}
				if (kept == room) {
					uint32_t *more = as3_alloc_atomic((size_t)room * 2 * sizeof *more);
					memcpy(more, todo, (size_t)kept * sizeof *todo);
					todo = more, room *= 2;
				}
				todo[kept++] = (uint32_t)next * (uint32_t)w + (uint32_t)i;
			}
		}
	}
}

Point *Point_alloc(Number x, Number y)
{
	Point *p = as3_alloc_atomic_young(sizeof *p); /* numbers only: the collector does not scan it */
	p->x = x;
	p->y = y;
	return p;
}

Rectangle *Rectangle_alloc(Number x, Number y, Number w, Number h)
{
	/* numbers only: not scanned (Snailiad keeps 248 000 tile rectangles, a large part of each collection) */
	Rectangle *r = as3_alloc_atomic_young(sizeof *r);
	*r = Rectangle_new(x, y, w, h);
	return r;
}

const As3Class NativeBitmap_class = {"Bitmap", NULL, NULL, .qualified = "flash.display::Bitmap"};
/* Every pointer of BITMAPDATA_FIELDS (tools/tests/test_bitmap_refs.py compares the two): the collector looks at these, not at all 470
   bytes. Battle Panic holds 10900 pictures: a third of what a collection read (Azahar, 64 MB, 2026-12-24) */
#define BITMAP_REF(field) {(uint16_t)offsetof(BitmapData, field), 0}
static const As3GcRef bitmapRefs[] = {
	BITMAP_REF(pixels), BITMAP_REF(gpu), BITMAP_REF(gpuHalf), BITMAP_REF(stereoTwin), BITMAP_REF(embedName), BITMAP_REF(small),
	BITMAP_REF(viewPixels), BITMAP_REF(packed), BITMAP_REF(pack.old), BITMAP_REF(etc), BITMAP_REF(viewOf), BITMAP_REF(packedOf),
	BITMAP_REF(gpuAlias), BITMAP_REF(cpuPatch), BITMAP_REF(whiteMask), BITMAP_REF(quarter), BITMAP_REF(stamped), BITMAP_REF(recipe),
	BITMAP_REF(inRecipes),
};
const As3Class BitmapData_class = {"BitmapData", NULL, NULL, .gcRefs = bitmapRefs, .gcRefCount = sizeof bitmapRefs / sizeof bitmapRefs[0],
	.qualified = "flash.display::BitmapData"};
const As3Class Point_class = {"Point", NULL, NULL, .qualified = "flash.geom::Point"};
const As3Class Rectangle_class = {"Rectangle", NULL, NULL, .qualified = "flash.geom::Rectangle"};
const As3Class Matrix_class = {"Matrix", NULL, NULL, .qualified = "flash.geom::Matrix"};
const As3Class ColorTransform_class = {"ColorTransform", NULL, NULL, .qualified = "flash.geom::ColorTransform"};

/* members of the engine's own classes read by name (dyn_get: an untyped `bitmap.width`); the game's
   classes are in game/gen/reflect.c */
#include <stddef.h>
static const As3FieldInfo bitmapDataFields[] = {
	{"width", 'i', 0, offsetof(BitmapData, width), NULL},
	{"height", 'i', 0, offsetof(BitmapData, height), NULL},
	{"transparent", 'b', 0, offsetof(BitmapData, transparent), NULL},
};

/* BitmapData's `rect` and methods on an untyped value (`letters[i].rect`, `images[i].colorTransform(..)`: Naya's
   Quest's bitmap fonts). Typed code calls the C functions directly; these are the same ones behind Any arguments. */
static Any arg(int argc, const Any *argv, int i)
{
	return i < argc ? argv[i] : ANY_UNDEF;
}

static void *arg_object(int argc, const Any *argv, int i, const char *name)
{
	void *p = any_to_obj(arg(argc, argv, i));
	if (p == NULL) {
		as3_throw(as3_make_error("TypeError", AS3_CAT("Error #2007: Parameter ", name, " must be non-null."), 2007));
	}
	return p;
}

static int32_t arg_int(int argc, const Any *argv, int i)
{
	return AS3_INT(any_to_num(arg(argc, argv, i)));
}

static uint32_t arg_uint(int argc, const Any *argv, int i)
{
	return AS3_UINT(any_to_num(arg(argc, argv, i)));
}

static Any dyn_get_rect(void *self, int argc, const Any *argv)
{
	(void)argc, (void)argv;
	const BitmapData *bd = self;
	return any_rect(Rectangle_alloc(0, 0, bd->width, bd->height));
}

static Any dyn_clone(void *self, int argc, const Any *argv)
{
	(void)argc, (void)argv;
	return any_obj(BitmapData_clone(self));
}

static Any dyn_dispose(void *self, int argc, const Any *argv)
{
	(void)argc, (void)argv;
	BitmapData_dispose(self);
	return ANY_UNDEF;
}

static Any dyn_getPixel(void *self, int argc, const Any *argv)
{
	return any_num(BitmapData_getPixel(self, arg_int(argc, argv, 0), arg_int(argc, argv, 1)));
}

static Any dyn_getPixel32(void *self, int argc, const Any *argv)
{
	return any_num(BitmapData_getPixel32(self, arg_int(argc, argv, 0), arg_int(argc, argv, 1)));
}

static Any dyn_setPixel(void *self, int argc, const Any *argv)
{
	BitmapData_setPixel(self, arg_int(argc, argv, 0), arg_int(argc, argv, 1), arg_uint(argc, argv, 2));
	return ANY_UNDEF;
}

static Any dyn_setPixel32(void *self, int argc, const Any *argv)
{
	BitmapData_setPixel32(self, arg_int(argc, argv, 0), arg_int(argc, argv, 1), arg_uint(argc, argv, 2));
	return ANY_UNDEF;
}

void BitmapData_scroll(BitmapData *self, int32_t x, int32_t y)
{
	if (self == NULL || (x == 0 && y == 0) || self->width <= 0 || self->height <= 0) {
		return;
	}
	int32_t w = self->width, h = self->height;
	if (x <= -w || x >= w || y <= -h || y >= h) {
		return;
	}
	BITMAP_READ(self);
	BITMAP_SETTLE(self);
	BITMAP_PIXELS(self);
	BITMAP_WRITTEN(self);
	self->solid = false;
	self->rowsGen = 0;
	int32_t copyW = w - (x < 0 ? -x : x);
	int32_t copyH = h - (y < 0 ? -y : y);
	int32_t srcX = x < 0 ? -x : 0;
	int32_t dstX = x > 0 ? x : 0;
	int32_t srcY = y < 0 ? -y : 0;
	int32_t dstY = y > 0 ? y : 0;
	if (dstY > srcY) {
		for (int32_t row = copyH - 1; row >= 0; row--) {
			memmove(self->pixels + (dstY + row) * w + dstX, self->pixels + (srcY + row) * w + srcX, (size_t)copyW * sizeof(uint32_t));
		}
	} else {
		for (int32_t row = 0; row < copyH; row++) {
			memmove(self->pixels + (dstY + row) * w + dstX, self->pixels + (srcY + row) * w + srcX, (size_t)copyW * sizeof(uint32_t));
		}
	}
}

static Any dyn_scroll(void *self, int argc, const Any *argv)
{
	BitmapData_scroll(self, arg_int(argc, argv, 0), arg_int(argc, argv, 1));
	return ANY_UNDEF;
}

static Any dyn_getPixels(void *self, int argc, const Any *argv)
{
	return any_obj(BitmapData_getPixels(self, *(Rectangle *)arg_object(argc, argv, 0, "rect")));
}

static Any dyn_setPixels(void *self, int argc, const Any *argv)
{
	BitmapData_setPixels(self, *(Rectangle *)arg_object(argc, argv, 0, "rect"), arg_object(argc, argv, 1, "data"));
	return ANY_UNDEF;
}

static Any dyn_getVector(void *self, int argc, const Any *argv)
{
	return any_obj(BitmapData_getVector(self, *(Rectangle *)arg_object(argc, argv, 0, "rect")));
}

static Any dyn_setVector(void *self, int argc, const Any *argv)
{
	BitmapData_setVector(self, *(Rectangle *)arg_object(argc, argv, 0, "rect"), arg_object(argc, argv, 1, "data"));
	return ANY_UNDEF;
}

static Any dyn_fillRect(void *self, int argc, const Any *argv)
{
	BitmapData_fillRect(self, *(Rectangle *)arg_object(argc, argv, 0, "rect"), arg_uint(argc, argv, 1));
	return ANY_UNDEF;
}

static Any dyn_copyPixels(void *self, int argc, const Any *argv)
{
	const BitmapData *source = arg_object(argc, argv, 0, "sourceBitmapData");
	const Rectangle *rect = arg_object(argc, argv, 1, "sourceRect");
	const Point *dest = arg_object(argc, argv, 2, "destPoint");
	const BitmapData *alphaBitmap = any_to_obj(arg(argc, argv, 3));
	bool merge = any_to_bool(arg(argc, argv, 5));
	if (alphaBitmap != NULL) {
		const Point *at = any_to_obj(arg(argc, argv, 4));
		Point origin = {0, 0};
		BitmapData_copyPixelsMasked(self, source, *rect, *dest, alphaBitmap, at != NULL ? *at : origin, merge);
	} else {
		BitmapData_copyPixels(self, source, *rect, *dest, merge);
	}
	return ANY_UNDEF;
}

static Any dyn_colorTransform(void *self, int argc, const Any *argv)
{
	const Rectangle *rect = arg_object(argc, argv, 0, "rect");
	BitmapData_colorTransform(self, *rect, arg_object(argc, argv, 1, "colorTransform"));
	return ANY_UNDEF;
}

static Any dyn_merge(void *self, int argc, const Any *argv)
{
	const BitmapData *source = arg_object(argc, argv, 0, "sourceBitmapData");
	const Rectangle *rect = arg_object(argc, argv, 1, "sourceRect");
	const Point *dest = arg_object(argc, argv, 2, "destPoint");
	BitmapData_merge(self, source, *rect, *dest, arg_uint(argc, argv, 3), arg_uint(argc, argv, 4),
		arg_uint(argc, argv, 5), arg_uint(argc, argv, 6));
	return ANY_UNDEF;
}

static Any dyn_copyChannel(void *self, int argc, const Any *argv)
{
	const BitmapData *source = arg_object(argc, argv, 0, "sourceBitmapData");
	const Rectangle *rect = arg_object(argc, argv, 1, "sourceRect");
	const Point *dest = arg_object(argc, argv, 2, "destPoint");
	BitmapData_copyChannel(self, source, *rect, *dest, arg_uint(argc, argv, 3), arg_uint(argc, argv, 4));
	return ANY_UNDEF;
}

static Any dyn_generateFilterRect(void *self, int argc, const Any *argv)
{
	const Rectangle *rect = arg_object(argc, argv, 0, "sourceRect");
	Rectangle out = BitmapData_generateFilterRect(self, *rect, arg(argc, argv, 1));
	return any_rect(Rectangle_alloc(out.x, out.y, out.width, out.height)); /* (not &out: it is gone after the return) */
}

static Any dyn_threshold(void *self, int argc, const Any *argv)
{
	const BitmapData *source = arg_object(argc, argv, 0, "sourceBitmapData");
	const Rectangle *rect = arg_object(argc, argv, 1, "sourceRect");
	const Point *dest = arg_object(argc, argv, 2, "destPoint");
	const char *operation = any_to_str(arg(argc, argv, 3));
	uint32_t mask = argc > 6 ? arg_uint(argc, argv, 6) : 0xFFFFFFFFu;
	uint32_t n = BitmapData_threshold(self, source, *rect, *dest, operation, arg_uint(argc, argv, 4),
		argc > 5 ? arg_uint(argc, argv, 5) : 0, mask, argc > 7 && any_to_bool(arg(argc, argv, 7)));
	return any_num((Number)n);
}

static Any dyn_paletteMap(void *self, int argc, const Any *argv)
{
	const BitmapData *source = arg_object(argc, argv, 0, "sourceBitmapData");
	const Rectangle *rect = arg_object(argc, argv, 1, "sourceRect");
	const Point *dest = arg_object(argc, argv, 2, "destPoint");
	const As3List *table[4];
	for (int k = 0; k < 4; k++) {
		Any a = arg(argc, argv, 3 + k);
		table[k] = a.tag == ANY_T_OBJ && as3_is(a.u.p, &As3List_class) ? a.u.p : NULL;
	}
	BitmapData_paletteMap(self, source, *rect, *dest,
		List_c_uints(table[0]), table[0] != NULL ? table[0]->length : 0, List_c_uints(table[1]), table[1] != NULL ? table[1]->length : 0,
		List_c_uints(table[2]), table[2] != NULL ? table[2]->length : 0, List_c_uints(table[3]), table[3] != NULL ? table[3]->length : 0);
	return ANY_UNDEF;
}

static Any dyn_getColorBoundsRect(void *self, int argc, const Any *argv)
{
	Rectangle out = BitmapData_getColorBoundsRect(self, arg_uint(argc, argv, 0), arg_uint(argc, argv, 1),
		argc < 3 || any_to_bool(arg(argc, argv, 2)));
	return any_rect(Rectangle_alloc(out.x, out.y, out.width, out.height)); /* (not &out: it is gone after the return) */
}

static Any dyn_compare(void *self, int argc, const Any *argv)
{
	return BitmapData_compare(self, arg_object(argc, argv, 0, "otherBitmapData"));
}

static Any dyn_histogram(void *self, int argc, const Any *argv)
{
	return any_obj(BitmapData_histogram(self, any_to_obj(arg(argc, argv, 0))));
}

static Any dyn_floodFill(void *self, int argc, const Any *argv)
{
	BitmapData_floodFill(self, arg_int(argc, argv, 0), arg_int(argc, argv, 1), arg_uint(argc, argv, 2));
	return ANY_UNDEF;
}

static Any dyn_hitTest(void *self, int argc, const Any *argv)
{
	const Point *first = arg_object(argc, argv, 0, "firstPoint"), *second = any_to_obj(arg(argc, argv, 3));
	return any_bool(BitmapData_hitTest(self, *first, arg_uint(argc, argv, 1), arg(argc, argv, 2), second != NULL ? *second : (Point){0, 0},
		argc > 4 ? arg_uint(argc, argv, 4) : 1));
}

static Any dyn_applyFilter(void *self, int argc, const Any *argv)
{
	const BitmapData *source = arg_object(argc, argv, 0, "sourceBitmapData");
	const Rectangle *rect = arg_object(argc, argv, 1, "sourceRect");
	const Point *dest = arg_object(argc, argv, 2, "destPoint");
	BitmapData_applyFilter(self, source, *rect, *dest, arg(argc, argv, 3));
	return ANY_UNDEF;
}

static Any dyn_noise(void *self, int argc, const Any *argv)
{
	BitmapData_noise(self, arg_int(argc, argv, 0), argc > 1 ? arg_uint(argc, argv, 1) : 0, argc > 2 ? arg_uint(argc, argv, 2) : 255,
		argc > 3 ? arg_uint(argc, argv, 3) : 7, argc > 4 && any_to_bool(arg(argc, argv, 4)));
	return ANY_UNDEF;
}

/* lock, unlock */
static Any dyn_nothing(void *self, int argc, const Any *argv)
{
	(void)self, (void)argc, (void)argv;
	return ANY_UNDEF;
}

static const As3MethodInfo bitmapDataMethods[] = {
	{"hitTest", (void *)BitmapData_hitTest, dyn_hitTest, false, 5, 0},
	{"applyFilter", (void *)BitmapData_applyFilter, dyn_applyFilter, false, 4, 0},
	{"noise", (void *)BitmapData_noise, dyn_noise, false, 5, 0},
	{"lock", (void *)dyn_nothing, dyn_nothing, false, 0, 0},
	{"unlock", (void *)dyn_nothing, dyn_nothing, false, 1, 0},
	{"getColorBoundsRect", (void *)BitmapData_getColorBoundsRect, dyn_getColorBoundsRect, false, 3, 0},
	{"compare", (void *)BitmapData_compare, dyn_compare, false, 1, 0},
	{"histogram", (void *)BitmapData_histogram, dyn_histogram, false, 1, 0},
	{"floodFill", (void *)BitmapData_floodFill, dyn_floodFill, false, 3, 0},
	{"threshold", (void *)BitmapData_threshold, dyn_threshold, false, 8, 0},
	{"paletteMap", (void *)BitmapData_paletteMap, dyn_paletteMap, false, 7, 0},
	{"merge", (void *)BitmapData_merge, dyn_merge, false, 7, 0},
	{"copyChannel", (void *)BitmapData_copyChannel, dyn_copyChannel, false, 5, 0},
	{"generateFilterRect", (void *)BitmapData_generateFilterRect, dyn_generateFilterRect, false, 2, 0},
	{"get_rect", (void *)dyn_get_rect, dyn_get_rect, false, 0, 0},
	{"clone", (void *)BitmapData_clone, dyn_clone, false, 0, 0},
	{"dispose", (void *)BitmapData_dispose, dyn_dispose, false, 0, 0},
	{"getPixel", (void *)BitmapData_getPixel, dyn_getPixel, false, 2, 0},
	{"getPixel32", (void *)BitmapData_getPixel32, dyn_getPixel32, false, 2, 0},
	{"setPixel", (void *)BitmapData_setPixel, dyn_setPixel, false, 3, 0},
	{"setPixel32", (void *)BitmapData_setPixel32, dyn_setPixel32, false, 3, 0},
	{"getPixels", (void *)BitmapData_getPixels, dyn_getPixels, false, 1, 0},
	{"setPixels", (void *)BitmapData_setPixels, dyn_setPixels, false, 2, 0},
	{"getVector", (void *)BitmapData_getVector, dyn_getVector, false, 1, 0},
	{"setVector", (void *)BitmapData_setVector, dyn_setVector, false, 2, 0},
	{"scroll", (void *)BitmapData_scroll, dyn_scroll, false, 2, 0},
	{"fillRect", (void *)BitmapData_fillRect, dyn_fillRect, false, 2, 0},
	{"copyPixels", (void *)BitmapData_copyPixels, dyn_copyPixels, false, 6, 0},
	{"colorTransform", (void *)BitmapData_colorTransform, dyn_colorTransform, false, 2, 0},
};
static const As3ClassInfo engineReflect[] = {
	{&BitmapData_class, bitmapDataFields, 3, bitmapDataMethods,
	 sizeof bitmapDataMethods / sizeof bitmapDataMethods[0], 0},
	{NULL, NULL, 0, NULL, 0, 0},
};
const As3ClassInfo *const As3_engineReflectTable = engineReflect;

/* as3rt.c dyn_get: the properties of a native class that have no field in the reflection table */
static Any native_bitmap_get(const void *object, const char *name)
{
	if (strcmp(name, "bitmapData") == 0) {
		return any_raw(((const NativeBitmap *)object)->bitmapData);
	}
	return ANY_UNDEF;
}

NativeBitmap *NativeBitmap_new(BitmapData *bitmapData)
{
	static bool registered;
	if (!registered) {
		registered = true;
		as3_native_class(&NativeBitmap_class, native_bitmap_get); /* as3rt.c plain_instance / dyn_get */
		as3_gc_register_kind(&NativeBitmap_class);
	}
	NativeBitmap *b = as3_alloc(sizeof *b);
	b->klass = &NativeBitmap_class;
	b->bitmapData = bitmapData;
	return b;
}

/* as3rt.c Embed_object: what an embedded file gives - a picture: Bitmap; a sound: Sound; any other file
   (mimeType="application/octet-stream": csv, xml, txt...) a ByteArray, whose String() is the text. Before,
   every embed was taken for a picture: Anodyne's minimaps loaded nothing (width 0, then a division by zero
   in arrayToCSV). */
static bool embed_is_picture(const char *path)
{
	const char *dot = strrchr(path, '.');
	if (dot == NULL) {
		return false;
	}
	char ext[8] = {0};
	for (int i = 0; i < 7 && dot[i + 1]; i++)
		ext[i] = (char)((dot[i + 1] >= 'A' && dot[i + 1] <= 'Z') ? dot[i + 1] + 32 : dot[i + 1]);
	return !strcmp(ext, "png") || !strcmp(ext, "jpg") || !strcmp(ext, "jpeg") || !strcmp(ext, "gif");
}

Any Flash_embed_object(const char *embedName)
{
	if (embedName != NULL && !embed_is_picture(embedName)) {
		/* a sound ([Embed] mp3 / wav): flash.media.Sound of the AS3 library when the program has it */
		const char *dot = strrchr(embedName, '.');
		const As3Class *sound = as3_class_named("Sound");
		if (sound != NULL && dot != NULL && (!strcmp(dot, ".mp3") || !strcmp(dot, ".wav") || !strcmp(dot, ".MP3") || !strcmp(dot, ".WAV"))) {
			Any s = as3_newv(sound, 0, NULL);
			dyn_callv(s, "loadEmbedded", 1, (Any[]){any_str(embedName)});
			return s;
		}
		/* an embedded SWF whose symbol the asset step packed as a picture (port.py
		   extract_swf_symbol): "path.swf" or "path.swf#Symbol" -> the Sprite the AS3 code casts it to */
		const char *hash = strchr(embedName, '#');
		char symBuf[512];
		const char *picName = NULL;
		if (hash != NULL) {
			size_t baseLen = (size_t)(hash - embedName);
			size_t symLen = strlen(hash + 1);
			if (baseLen >= 4 && (!strncmp(embedName + baseLen - 4, ".swf", 4) || !strncmp(embedName + baseLen - 4, ".SWF", 4))) {
				if (baseLen + 2 + symLen < sizeof symBuf) {
					memcpy(symBuf, embedName, baseLen);
					symBuf[baseLen] = '_';
					symBuf[baseLen + 1] = '_';
					memcpy(symBuf + baseLen + 2, hash + 1, symLen + 1);
					if (Embed_exists(symBuf)) {
						picName = symBuf;
					}
				}
				if (picName == NULL && baseLen < sizeof symBuf) {
					memcpy(symBuf, embedName, baseLen);
					symBuf[baseLen] = '\0';
					if (Embed_exists(symBuf)) {
						picName = symBuf;
					}
				}
			}
		} else if (dot != NULL && (!strcmp(dot, ".swf") || !strcmp(dot, ".SWF")) && Embed_exists(embedName)) {
			picName = embedName;
		}
		if (picName != NULL) {
			const As3Class *sprite = as3_class_named("Sprite");
			const As3Class *bitmap = as3_class_named("Bitmap");
			if (sprite != NULL && bitmap != NULL) {
				Any picture = as3_newv(bitmap, 1, (Any[]){any_raw(Embed_bitmapData(picName))});
				Any container = as3_newv(sprite, 0, NULL);
				dyn_callv(container, "addChild", 1, (Any[]){picture});
				return container;
			}
		}
		return any_obj(Embed_bytes(embedName));
	}
	/* translated Flixel: flash.display.Bitmap of the AS3 library (a DisplayObject), else the engine's holder */
	const As3Class *bitmap = as3_class_named("Bitmap");
	if (bitmap != NULL && bitmap != (const As3Class *)&NativeBitmap_class) {
		return as3_newv(bitmap, 1, (Any[]){any_raw(Embed_bitmapData(embedName))});
	}
	return any_obj(NativeBitmap_new(Embed_bitmapData(embedName)));
}

Any (*as3_embed_object)(const char *embedName) = Flash_embed_object; /* as3rt.c Embed_object */

Rectangle BitmapData_get_rect(const BitmapData *self)
{
	return Rectangle_new(0, 0, self->width, self->height);
}

/* ---- the value structs as text (flash.h) ---- */

const char *Point_toString(const Point *p)
{
	if (p == NULL) {
		return NULL;
	}
	return AS3_CAT("(x=", as3_num_str(p->x), ", y=", as3_num_str(p->y), ")");
}

const char *Rectangle_toString(const Rectangle *r)
{
	if (r == NULL) {
		return NULL;
	}
	return AS3_CAT("(x=", as3_num_str(r->x), ", y=", as3_num_str(r->y), ", w=", as3_num_str(r->width), ", h=",
		as3_num_str(r->height), ")");
}

const char *Matrix_toString(const Matrix *m)
{
	if (m == NULL) {
		return NULL;
	}
	return AS3_CAT("(a=", as3_num_str(m->a), ", b=", as3_num_str(m->b), ", c=", as3_num_str(m->c), ", d=",
		as3_num_str(m->d), ", tx=", as3_num_str(m->tx), ", ty=", as3_num_str(m->ty), ")");
}

const char *ColorTransform_toString(const ColorTransform *c)
{
	if (c == NULL) {
		return NULL;
	}
	return AS3_CAT("(redMultiplier=", as3_num_str(c->redMultiplier), ", greenMultiplier=", as3_num_str(c->greenMultiplier),
		", blueMultiplier=", as3_num_str(c->blueMultiplier), ", alphaMultiplier=", as3_num_str(c->alphaMultiplier),
		", redOffset=", as3_num_str(c->redOffset), ", greenOffset=", as3_num_str(c->greenOffset), ", blueOffset=",
		as3_num_str(c->blueOffset), ", alphaOffset=", as3_num_str(c->alphaOffset), ")");
}
