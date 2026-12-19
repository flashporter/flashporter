#include "flash.h"
#include "../as3/as3rt.h" /* As3FieldInfo: the reflection of BitmapData below */
#include "gpu.h"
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

/* ---- PACKED pixels (flash.h) ---------------------------------------------------------------------------
   The bitmaps that may be packed: every one with at least PACK_MIN pixels made, in a plain malloc list (the
   collector does not see it: the finalizer takes a bitmap out before it is freed). */
bool BitmapData_packing;
#define PACK_MIN 4096          /* pixels: smaller ones are not worth it */
#define PACK_IDLE 30           /* frames without its pixels changed, made or needed before packing */
#define PACK_BUDGET (128u * 1024u) /* pixels BitmapData_packIdle looks at in one frame (one bitmap at least) */
#define PACK_SLICE 64u             /* listed bitmaps BitmapData_packIdle goes over in one frame */
static BitmapData **packList;
static uint32_t packCount, packCap, packCursor;
static uint32_t packFrame; /* BitmapData_packIdle's calls: the frames a bitmap's idle count is measured in */

static void pack_note(BitmapData *bd)
{
	if (!BitmapData_packing || bd->pack.slot != 0 || (int64_t)bd->width * bd->height < PACK_MIN) {
		return;
	}
	if (packCount == packCap) {
		uint32_t cap = packCap ? packCap * 2 : 256;
		BitmapData **grown = realloc(packList, cap * sizeof *grown);
		if (grown == NULL) {
			return;
		}
		packList = grown, packCap = cap;
	}
	packList[packCount++] = bd;
	bd->pack.slot = packCount;
	bd->pack.idle = 0;
	bd->pack.seen = packFrame;
	bd->pack.gen = bd->gen;
}

/* the views (flash.h), so that a bitmap they look at can be packed: they are moved onto the packed block
   and the old one is freed. A plain malloc list, as packList. */
static BitmapData **viewList;
static uint32_t viewCount, viewCap;

static void view_note(BitmapData *bd)
{
	if (bd->viewSlot != 0) {
		return;
	}
	if (viewCount == viewCap) {
		uint32_t cap = viewCap ? viewCap * 2 : 256;
		BitmapData **grown = realloc(viewList, cap * sizeof *grown);
		if (grown == NULL) {
			return;
		}
		viewList = grown, viewCap = cap;
	}
	viewList[viewCount++] = bd;
	bd->viewSlot = viewCount;
}

static void view_forget(BitmapData *bd)
{
	if (bd->viewSlot == 0) {
		return;
	}
	uint32_t i = bd->viewSlot - 1;
	viewList[i] = viewList[--viewCount];
	if (i < viewCount) {
		viewList[i]->viewSlot = i + 1;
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
	packList[i] = packList[--packCount];
	if (i < packCount) {
		packList[i]->pack.slot = i + 1;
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
	} else if (bd->viewPacked && bd->viewPixels == NULL) {
		bad = "viewPacked without a view";
	} else if ((bd->viewOf != NULL) != (bd->viewPixels != NULL)) {
		bad = "viewOf and viewPixels disagree";
	} else if (bd->gpuAuto && bd->cpuState > 2) {
		bad = "cpuState above 2";
	} else if (bd->pack.slot != 0 && (bd->pack.slot > packCount || packList[bd->pack.slot - 1] != bd)) {
		bad = "pack.slot does not name it in the pack list";
	} else if (bd->viewSlot != 0 && (bd->viewSlot > viewCount || viewList[bd->viewSlot - 1] != bd)) {
		bad = "viewSlot does not name it in the view list";
	}
	if (bad != NULL) {
		fprintf(stderr, "BITMAP_CHECK at %s: bitmap %u (%dx%d): %s\n", where, bd->serial, (int)bd->width,
			(int)bd->height, bad);
		abort();
	}
}
#endif

static bool pack_with(BitmapData *bd, uint32_t *block);

/* the pixels from the palette (BitmapData_pixelsNow) */
static void unpack_into(uint32_t *px, const uint32_t *packed, size_t n)
{
	const uint32_t *pal = packed + 1;
	const uint8_t *ix = (const uint8_t *)(pal + packed[0]);
	for (size_t i = 0; i < n; i++)
		px[i] = pal[ix[i]];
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
			BitmapData *v = viewList[k];
			if (v->viewPixels == old && !v->viewPacked && v->viewStride == bd->width) {
				as3_store_ptr(&v->viewPixels, block);
				v->viewPacked = true;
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
		BitmapData *bd = packList[k];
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
		if (bd->pixels == NULL || bd->pack.never || bd->pack.idle < wait || packedNow >= PACK_BUDGET ||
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

/* the memory collector frees a BitmapData nobody references: its GPU texture goes as well */
static void bitmap_finalize(void *p)
{
	BitmapData *bd = p;
	if ((bd->gpu != NULL || bd->gpuSurface) && Gpu_releaseTexture != NULL) {
		Gpu_releaseTexture(bd);
	}
	pack_forget(bd);
}

static void settle_drop(BitmapData *bd);
static bool covers(const BitmapData *bd, Rectangle r);

BitmapData *BitmapData_new(int32_t width, int32_t height, bool transparent, uint32_t fillColor)
{
	/* young (the nursery, as3gc.c): Kingdom makes ~14 bitmaps a frame and drops them (2026-11-27). The engine
	   keeps a new one only in the roots (globals, the GPU's command list) or in a block through the barrier */
	BitmapData *bd = as3_alloc_obj(sizeof *bd);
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

bool BitmapData_lazyPixels; /* flash.h: on in a game's run (platform/flash/main_3ds.c, host_main.c); the tests set it themselves */
void (*BitmapData_viewHook)(const BitmapData *bd);

/* flash.h BITMAP_PIXELS: the pixels made now, every one the fill colour */
uint32_t *BitmapData_pixelsNow(const BitmapData *cbd)
{
	BitmapData *bd = (BitmapData *)cbd; /* making them changes nothing the game can see */
	if (bd->pixels != NULL) {
		return bd->pixels;
	}
	int32_t width = bd->width, height = bd->height;
	/* young: ~400 KB a frame in Kingdom, old at birth they were a major collection every ~60 frames. Every store
	   of a pixel block into a bitmap: as3_store_ptr (it notes the place in an old bitmap) */
	uint32_t *px = as3_alloc_atomic_young((size_t)(width ? width : 1) * (size_t)(height ? height : 1) * sizeof(uint32_t));
	if (bd->packed != NULL) {
		/* packed (flash.h): made again; needed again soon after packing, it waits longer next time */
		unpack_into(px, bd->packed, (size_t)width * (size_t)height);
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
			const uint32_t *pal = bd->viewPixels + 1;
			const uint8_t *ix = (const uint8_t *)(pal + bd->viewPixels[0]);
			for (int32_t y = 0; y < height; y++) {
				const uint8_t *row = ix + (size_t)(bd->viewY + y) * (size_t)bd->viewStride + (size_t)bd->viewX;
				uint32_t *out = px + (size_t)y * (size_t)width;
				for (int32_t x = 0; x < width; x++)
					out[x] = pal[row[x]];
			}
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
		self->gen++;
		self->solid = false;
		return;
	}
	as3_store_ptr(&self->pixels, BitmapData_pixelsNow(src));
	BITMAP_WRITTEN(self);
	self->solid = false;
	pack_note(self);
}

BitmapData *BitmapData_clone(const BitmapData *self)
{
	if (BITMAP_ONE_COLOUR(self) && !self->ctPending) { /* never used: the copy is only its colour as well */
		return BitmapData_new(self->width, self->height, self->transparent, self->lazyColor);
	}
	BITMAP_SETTLE(self);
	BITMAP_READ(self);
	BitmapData *bd = BitmapData_new(self->width, self->height, self->transparent, 0);
	BITMAP_PIXELS(bd);
	memcpy(bd->pixels, self->pixels, (size_t)self->width * (size_t)self->height * sizeof(uint32_t));
	bd->solid = self->solid;
	bd->solidColor = self->solidColor;
	return bd;
}


static void dispose_now(BitmapData *self)
{
	if (self->cpuPatch != NULL && self->cpuPatch->gpu != NULL && Gpu_releaseTexture != NULL) {
		Gpu_releaseTexture(self->cpuPatch); /* (the bitmap itself is the collector's) */
	}
	self->cpuPatch = NULL;
	if ((self->gpu != NULL || self->gpuSurface) && Gpu_releaseTexture != NULL) {
		Gpu_releaseTexture(self);
	}
	if (as3_gc_enabled) {
		/* the game may still hold the bitmap (Flash keeps a disposed BitmapData as an object):
		   it becomes an empty bitmap, its pixels are freed by the collector, the object itself
		   when nobody references it any more */
		self->pixelsShared = false; /* the views of the old pixels keep them */
		self->viewPixels = NULL;
		self->viewOf = NULL;
		self->viewPacked = false;
		self->packed = NULL;
		self->pixels = as3_alloc_atomic(sizeof(uint32_t));
		self->width = self->height = 0;
		BITMAP_WRITTEN(self);
		return;
	}
	as3_free(self->pixels);
	as3_free(self);
}

/* bitmaps disposed while a GPU display list may still reference them are
   freed when the next frame starts (Gpu_beginFrame -> BitmapData_flushDisposed) */
static BitmapData **deferred;
static int deferredCount, deferredCap;

void BitmapData_flushDisposed(void)
{
	for (int i = 0; i < deferredCount; i++)
		dispose_now(deferred[i]);
	deferredCount = 0;
}

void BitmapData_dispose(BitmapData *self)
{
	if (self == NULL || self->disposed) {
		return;
	}
	self->disposed = true;
	if (Gpu_recording) {
		/* a GPU surface gives its video memory back at once: the next state's tile map needs it
		   in this very frame (the bitmap itself may still be in the display list, so it waits) */
		if (self->gpuSurface && Gpu_releaseTexture != NULL) {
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
	uint32_t p = self->pixels != NULL ? self->pixels[y * self->width + x] :
		self->viewPixels != NULL && self->viewPacked ? self->viewPixels[1 + ((const uint8_t *)(self->viewPixels + 1 + self->viewPixels[0]))[(size_t)(self->viewY + y) * (size_t)self->viewStride + (size_t)(self->viewX + x)]] :
		self->viewPixels != NULL ? self->viewPixels[(size_t)(self->viewY + y) * (size_t)self->viewStride + (size_t)(self->viewX + x)] :
		self->packed != NULL ? self->packed[1 + ((const uint8_t *)(self->packed + 1 + self->packed[0]))[(size_t)y * (size_t)self->width + (size_t)x]] :
		self->lazyColor; /* one colour: no pixels made */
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
	BITMAP_SETTLE(self);
	BITMAP_WRITTEN(self);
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
	BITMAP_SETTLE(self);
	BITMAP_WRITTEN(self);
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

static void BitmapData_fillRect_impl(BitmapData *self, Rectangle rect, uint32_t color)
{
	BITMAP_PIXELS(self);
	/* already filled with exactly this colour everywhere: nothing changes */
	if (self->solid && rect.x <= 0 && rect.y <= 0 && rect.x + rect.width >= self->width && rect.y + rect.height >= self->height &&
		self->solidColor == (self->transparent ? color : (color | 0xFF000000u))) {
		return;
	}
	bool rows = BitmapData_rowsUniform(self);
	BITMAP_WRITTEN(self);
	self->solid = rect.x <= 0 && rect.y <= 0 && rect.x + rect.width >= self->width && rect.y + rect.height >= self->height;
	self->solidColor = self->transparent ? color : (color | 0xFF000000u);
	IRect c = clip(rect, self->width, self->height);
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
		ch[i] = div_small(s * sa + d * da * (255 - sa) / 255, oa); /* (...) / oa */
	}
	return argb(dstTransparent ? oa : 255, ch[0], ch[1], ch[2]);
}

uint32_t BitmapData_blendOver(uint32_t src, uint32_t dst, bool dstTransparent)
{
	return over(src, dst, dstTransparent);
}

static void BitmapData_copyPixels_impl(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, bool mergeAlpha)
{
	BITMAP_PIXELS(self);
	BITMAP_PIXELS(source);
	BITMAP_WRITTEN(self);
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

/* n / d rounded down, inv = 0xFFFFFFFF / d: the ARM11 has no divide instruction, three channels share one division.
   n < 2^32: n * inv >> 32 is the quotient or one less */
static inline uint32_t div_by(uint32_t n, uint32_t d, uint32_t inv)
{
	uint32_t q = (uint32_t)(((uint64_t)n * inv) >> 32);
	return n - q * d >= d ? q + 1 : q;
}

static void BitmapData_draw_impl(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, NativeBlendMode mode, const Rectangle *clipRect, bool smoothing)
{
	BITMAP_PIXELS(self);
	BITMAP_PIXELS(source);
	BITMAP_WRITTEN(self);
	self->solid = false;
	Matrix m = matrix ? *matrix : Matrix_new();
	Number det = m.a * m.d - m.b * m.c;
	if (det == 0) {
		return;
	}
	BitmapData *own = NULL;
	if (source == self) { /* drawn onto itself: from a copy, as GFX-01 */
		own = BitmapData_clone(source);
		source = own;
	}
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
					sp = apply_ct(sp, colorTransform);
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
		/* from..to: the pixels that show the source. unit: not scaled, one source pixel to the next (the first and the last
		   one may be held at the edge) */
		int32_t from = c.x0, to = c.x1;
		while (from < to && fxs[from - c.x0] < 0) { from++; }
		while (to > from && fxs[to - 1 - c.x0] < 0) { to--; }
		bool unit = m.a == 1;
		for (int32_t x = from + 2; unit && x < to - 1; x++) { unit = fxs[x - c.x0] - fxs[x - 1 - c.x0] == 65536; }
		for (int32_t y = c.y0; y < c.y1; y++) {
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
						if (unit && x > from && x < to - 1) {
							more = runEnd == lastX || runEnd - x0 > to - 1 - x ? to - 2 - x : runEnd - x0 - 1;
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
				uint32_t w00 = (256 - wx) * (256 - wy), w10 = wx * (256 - wy), w01 = (256 - wx) * wy, w11 = wx * wy; /* sum = 65536 */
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
					uint32_t a00 = p00 >> 24, a10 = p10 >> 24, a01 = p01 >> 24, a11 = p11 >> 24;
					uint32_t aw = (a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11) >> 8; /* alpha * 256 */
					if (aw == 0) {
						if (mode != BLEND_REPLACE) {
							continue;
						}
						sp = 0;
					} else {
						uint32_t k00 = (a00 * w00) >> 8, k10 = (a10 * w10) >> 8, k01 = (a01 * w01) >> 8, k11 = (a11 * w11) >> 8;
						uint32_t r, g, b;
						if ((any ^ all) << 8 == 0 && k00 + k10 + k01 + k11 == aw) { /* one colour, only the alpha differs: an edge */
							r = (p00 >> 16) & 255, g = (p00 >> 8) & 255, b = p00 & 255;
						} else {
							uint32_t inv = 0xFFFFFFFFu / aw;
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
				if (colorTransform) {
					sp = apply_ct(sp, colorTransform);
				}
				drow[x] = blend(mode, sp, drow[x], self->transparent);
			}
		}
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
					sp = apply_ct(sp, colorTransform);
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
				s = apply_ct(s, colorTransform);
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
	uint32_t state = (uint32_t)randomSeed;
	if (state == 0) {
		state = 1;
	}
	uint32_t range = high >= low ? high - low + 1 : 1;
	/* The ARM11 has no divide instruction: the two remainders per channel were library calls (a 64-bit
	   one), ~4 us a pixel, Kingdom's 288x160 noise at the start of PlayState ~190 ms on the 3DS
	   (2026-11-21). The same numbers without dividing: p mod (2^31 - 1) = (p & M) + (p >> 31), once
	   corrected (p < 2^46 here); a power-of-two range (0..255) is a mask. */
	uint32_t mask = (range & (range - 1)) == 0 ? range - 1 : 0;
	for (int32_t i = 0; i < self->width * self->height; i++) {
		uint32_t v[4];
		for (int k = 0; k < 4; k++) {
			uint64_t p = (uint64_t)state * 16807u;
			uint32_t m = (uint32_t)(p & 0x7FFFFFFFu) + (uint32_t)(p >> 31);
			if (m >= 2147483647u) {
				m -= 2147483647u;
			}
			state = m;
			v[k] = low + (mask || range == 1 ? state & mask : state % range);
		}
		uint32_t a = self->transparent && (channelOptions & 8) ? v[3] : 255;
		uint32_t r, g, b;
		if (grayScale) {
			r = g = b = v[0];
		} else {
			r = (channelOptions & 1) ? v[0] : 0;
			g = (channelOptions & 2) ? v[1] : 0;
			b = (channelOptions & 4) ? v[2] : 0;
		}
		self->pixels[i] = argb(a, r, g, b);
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
/* the width word's flags (tools/port.py): run-length coded pixels; a PALETTE image (its colours, then a byte
   a pixel: the PACKED form of flash.h, loaded so when packing is on); written by a converter that tries
   the palette */
#define EMBED_RLE 0x80000000u
#define EMBED_PALETTE 0x40000000u
/* DEFLATE: what follows the header (and the palette) is [u32 deflated bytes][u32 bytes][raw deflate]: the
   palette's index bytes or the run-length codes. Palette files 23.7 -> 1.4 MB over the 23 games: less
   to read from a real SD card at a level start (2026-11-23) */
#define EMBED_DEFLATE 0x10000000u
#define EMBED_WIDTH 0x0FFFFFFFu
/* a size a BitmapData can have (Flash: 8191 a side, 16 777 215 pixels; a little more allowed). A damaged
   .argb's height with bit 31 made width * height wrap, and the pixels were written past their block (code
   scan KS-61): such a file is a missing image */
static bool embed_size_ok(uint32_t w, uint32_t h)
{
	return w >= 1 && h >= 1 && w <= 16384 && h <= 16384 && (uint64_t)w * h <= ((uint64_t)1 << 24);
}

/* zlen deflated bytes from f, inflated into exactly n bytes at dst */
static bool embed_inflate(FILE *f, uint32_t zlen, uint8_t *dst, size_t n)
{
	uint8_t *z = malloc((size_t)zlen + 1);
	bool ok = z != NULL && fread(z, 1, zlen, f) == zlen && as3_inflate_into(z, zlen, dst, n);
	free(z);
	return ok;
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

/* the rest of an image file as one malloc block (the run-length codes), inflated when deflated */
static uint8_t *embed_rest(FILE *f, bool deflated, size_t *bytes)
{
	if (deflated) {
		uint32_t sizes[2];
		if (fread(sizes, sizeof sizes, 1, f) != 1) {
			return NULL;
		}
		uint8_t *out = malloc((size_t)sizes[1] + 4);
		if (out != NULL && !embed_inflate(f, sizes[0], out, sizes[1])) {
			free(out);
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
	uint8_t *out = malloc(*bytes + 4);
	if (out != NULL && fread(out, 1, *bytes, f) != *bytes) {
		free(out);
		out = NULL;
	}
	return out;
}
typedef struct EmbedImage {
	char *name;
	uint32_t width, height;
	uint32_t *pixels; /* kept pixels, or NULL */
	uint32_t *packed; /* a palette image kept packed (malloc), or NULL */
	size_t packedBytes;
	bool missing, sized, palette;
	struct EmbedImage *next;
} EmbedImage;
static EmbedImage *embedImages;
static size_t embedCacheBytes;
static bool embedCacheOff; /* memory ran out once: images are read again each time, not kept */

/* as3_gc_squeeze_hook: memory ran out; the kept pixels go (they are read again from the file) */
static void embed_cache_drop(void)
{
	for (EmbedImage *e = embedImages; e != NULL; e = e->next) {
		free(e->pixels);
		e->pixels = NULL;
		free(e->packed);
		e->packed = NULL;
	}
	embedCacheBytes = 0;
	embedCacheOff = true;
}

static EmbedImage *embed_entry(const char *embedName)
{
	for (EmbedImage *e = embedImages; e != NULL; e = e->next)
		if (strcmp(e->name, embedName) == 0) {
			return e;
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
	strcpy(e->name, embedName);
	e->next = embedImages;
	embedImages = e;
	return e;
}

/* the time spent reading files of the game (pictures, fonts) and how many (flash.h Flash_fileUs) */
uint64_t Flash_fileUs;
uint32_t Flash_fileReads;
uint64_t Flash_fileClock(void)
{
	return as3_gc_now_us != NULL ? as3_gc_now_us() : 0;
}
void Flash_fileDone(uint64_t since)
{
	if (as3_gc_now_us != NULL) {
		Flash_fileUs += as3_gc_now_us() - since;
	}
	Flash_fileReads++;
}

static bool embed_read_file(const char *embedName, EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg);
static bool embed_read(const char *embedName, EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg)
{
	uint64_t t0 = Flash_fileClock();
	bool ok = embed_read_file(embedName, e, pixelsFor, arg);
	Flash_fileDone(t0);
	return ok;
}

/* opens the file and reads the size into e; px != NULL: also the pixels (n = width * height of them) */
static bool embed_read_file(const char *embedName, EmbedImage *e, uint32_t *(*pixelsFor)(EmbedImage *, void *), void *arg)
{
	char path[512];
	as3_embed_path(path, sizeof path, embedName, ".argb");
	FILE *f = fopen(path, "rb");
	uint32_t header[2] = {0, 0};
	if (f == NULL || fread(header, sizeof header, 1, f) != 1) {
		if (f == NULL) {
			as3_report("missing embedded image %s", path);
		} else {
			fclose(f);
		}
		e->missing = true;
		return false;
	}
	bool rle = (header[0] & EMBED_RLE) != 0, palette = (header[0] & EMBED_PALETTE) != 0;
	bool deflated = (header[0] & EMBED_DEFLATE) != 0;
	if (!embed_size_ok(header[0] & EMBED_WIDTH, header[1])) {
		as3_report("damaged embedded image %s (%ux%u)", path, (unsigned)(header[0] & EMBED_WIDTH), (unsigned)header[1]);
		fclose(f);
		e->missing = true;
		return false;
	}
	e->width = header[0] & EMBED_WIDTH, e->height = header[1];
	e->sized = true;
	e->palette = palette;
	uint32_t *px = pixelsFor != NULL ? pixelsFor(e, arg) : NULL;
	if (px == NULL) {
		fclose(f);
		return true;
	}
	size_t n = (size_t)e->width * e->height, o = 0;
	if (palette) {
		/* 32-bit pixels asked for (packing off: FLASH_NO_PACK, the translator tests): made from the palette */
		uint32_t count = 0;
		if (fread(&count, sizeof count, 1, f) == 1 && count <= 256) {
			uint32_t *block = malloc((1 + (size_t)count) * sizeof(uint32_t) + n);
			if (block != NULL) {
				block[0] = count;
				if (fread(block + 1, sizeof(uint32_t), count, f) == count &&
					embed_data(f, deflated, (uint8_t *)(block + 1 + count), n)) {
					unpack_into(px, block, n);
					o = n;
				}
				free(block);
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
		free(code);
	}
	if (o < n) {
		as3_report("truncated embedded image %s", path);
		memset(px + o, 0, (n - o) * sizeof *px);
	}
	fclose(f);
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
	*out = BitmapData_new((int32_t)e->width, (int32_t)e->height, true, 0);
	return *out != NULL ? pixels_to_replace(*out) : NULL;
}

/* into a BitmapData already made at the image's size */
static uint32_t *pixels_into(EmbedImage *e, void *arg)
{
	BitmapData *bd = arg;
	return bd->width == (int32_t)e->width && bd->height == (int32_t)e->height ? pixels_to_replace(bd) : NULL;
}

static uint32_t *pixels_cache(EmbedImage *e, void *arg)
{
	(void)arg;
	size_t bytes = (size_t)e->width * e->height * sizeof(uint32_t);
	if (embedCacheOff || bytes > EMBED_CACHE_ONE || embedCacheBytes + bytes > Embed_cacheBytes) {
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
   of it), or into a malloc block when into == NULL; e gets its size. NULL: not a palette image */
static uint32_t *embed_read_packed_file(const char *embedName, EmbedImage *e, uint32_t *into, size_t intoBytes);
static uint32_t *embed_read_packed(const char *embedName, EmbedImage *e, uint32_t *into, size_t intoBytes)
{
	uint64_t t0 = Flash_fileClock();
	uint32_t *block = embed_read_packed_file(embedName, e, into, intoBytes);
	Flash_fileDone(t0);
	return block;
}
static uint32_t *embed_read_packed_file(const char *embedName, EmbedImage *e, uint32_t *into, size_t intoBytes)
{
	char path[512];
	as3_embed_path(path, sizeof path, embedName, ".argb");
	FILE *f = fopen(path, "rb");
	uint32_t header[3] = {0, 0, 0};
	if (f == NULL || fread(header, sizeof(uint32_t), 2, f) != 2) {
		if (f != NULL) {
			fclose(f);
		}
		return NULL;
	}
	if (!embed_size_ok(header[0] & EMBED_WIDTH, header[1])) { /* (KS-61) */
		fclose(f);
		return NULL;
	}
	e->width = header[0] & EMBED_WIDTH, e->height = header[1];
	e->sized = true;
	e->palette = (header[0] & EMBED_PALETTE) != 0;
	bool deflated = (header[0] & EMBED_DEFLATE) != 0;
	if (!e->palette || fread(&header[2], sizeof(uint32_t), 1, f) != 1 || header[2] > 256) {
		e->palette = false;
		fclose(f);
		return NULL;
	}
	size_t n = (size_t)e->width * e->height, bytes = (1 + (size_t)header[2]) * sizeof(uint32_t) + n;
	uint32_t *block = into != NULL ? (intoBytes == bytes ? into : NULL) : malloc(bytes);
	if (block != NULL) {
		block[0] = header[2];
		if (fread(block + 1, sizeof(uint32_t), header[2], f) != header[2] || !embed_data(f, deflated, (uint8_t *)(block + 1 + header[2]), n)) {
			if (into == NULL) {
				free(block);
			}
			block = NULL;
		}
	}
	e->packedBytes = bytes;
	fclose(f);
	return block;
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
	uint32_t *fresh = NULL; /* read now (malloc), not kept: copied into the bitmap, then freed */
	if (e->packed == NULL && !e->sized) {
		fresh = embed_read_packed(embedName, e, NULL, 0); /* the first time: its size and kind */
		if (fresh == NULL) {
			return NULL;
		}
	}
	if (e->packed == NULL && !embedCacheOff && e->packedBytes <= EMBED_CACHE_ONE &&
		embedCacheBytes + e->packedBytes <= Embed_cacheBytes) {
		if (fresh == NULL) {
			fresh = embed_read_packed(embedName, e, NULL, 0);
		}
		if (fresh != NULL) {
			as3_gc_squeeze_hook = embed_cache_drop;
			e->packed = fresh; /* kept from now on */
			embedCacheBytes += e->packedBytes;
			fresh = NULL;
		}
	}
	BitmapData *bd = BitmapData_new((int32_t)e->width, (int32_t)e->height, true, 0);
	uint32_t *copy = as3_alloc_atomic(e->packedBytes);
	if (fresh != NULL) {
		memcpy(copy, fresh, e->packedBytes);
	} else if (e->packed != NULL) { /* making bd may have run out of memory and dropped the kept block */
		memcpy(copy, e->packed, e->packedBytes);
	} else if (embed_read_packed(embedName, e, copy, e->packedBytes) == NULL) {
		return NULL;
	}
	free(fresh);
	bd->solid = false;
	as3_store_ptr(&bd->packed, copy);
	return bd;
}

BitmapData *Embed_bitmapData(const char *embedName)
{
	/* "/assets/gfx/bunny.png" -> <root>/assets/gfx/bunny.png.argb */
	EmbedImage *e = embed_entry(embedName);
	if (e == NULL || e->missing) {
		return BitmapData_new(1, 1, true, 0xFFFF00FFu);
	}
	BitmapData *packed = embed_packed(embedName, e);
	if (packed != NULL) {
		return packed;
	}
	if (e->pixels == NULL && e->sized && (size_t)e->width * e->height * 4u <= EMBED_CACHE_ONE) {
		embed_read(embedName, e, pixels_cache, NULL); /* the second time: kept from now on */
	}
	if (e->pixels != NULL) {
		BitmapData *bd = BitmapData_new((int32_t)e->width, (int32_t)e->height, true, 0);
		/* making it may have run out of memory and dropped the kept pixels (embed_cache_drop) */
		if (e->pixels != NULL) {
			pixels_to_replace(bd);
			memcpy(bd->pixels, e->pixels, (size_t)e->width * e->height * sizeof(uint32_t));
			return bd;
		}
		embed_read(embedName, e, pixels_into, bd); /* read again from the file */
		return bd;
	}
	BitmapData *bd = NULL;
	if (!embed_read(embedName, e, pixels_new_bitmap, &bd) || bd == NULL) {
		return BitmapData_new(1, 1, true, 0xFFFF00FFu);
	}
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

bool Embed_readAhead(void)
{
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
		/* as Embed_bitmapData keeps it: a palette image packed, another one as its pixels */
		if (BitmapData_packing && !(e->sized && !e->palette)) {
			uint32_t *fresh = embed_read_packed(name, e, NULL, 0);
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
			embed_read(name, e, NULL, NULL);
		}
		if (e->sized && !e->missing && (size_t)e->width * e->height * 4u <= EMBED_CACHE_ONE &&
			embedCacheBytes + (size_t)e->width * e->height * 4u <= Embed_cacheBytes / 2) {
			embed_read(name, e, pixels_cache, NULL);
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
	const uint32_t *pal = s->viewPixels + 1;
	const uint8_t *ix = (const uint8_t *)(pal + s->viewPixels[0]) + at;
	for (int32_t x = 0; x < s->width; x++)
		out[x] = pal[ix[x]];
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
/* Speed diagnosis on the PC: FLASH_CPU_CALLS=1 prints every drawing call that the GPU did not take
   (it runs on the CPU, pixel by pixel, on the 3DS too): kind, source size -> target size, and whether
   the target is a GPU surface / camera view. Count them with sort | uniq -c. */
static void cpu_call(const char *kind, const BitmapData *source, const BitmapData *self)
{
	static int on = -1;
	if (on < 0) {
		on = getenv("FLASH_CPU_CALLS") != NULL;
	}
	if (!on || !Gpu_recording) { /* the game's frame, not the PC's reference player */
		return;
	}
	/* why the target is not a GPU surface: noauto (demoted for good), shown = how often it was seen new */
	fprintf(stderr, "CPUCALL %s %dx%d -> %dx%d%s%s%s shown%d %p\n", kind, source ? (int)source->width : 0,
		source ? (int)source->height : 0, (int)self->width, (int)self->height, self->gpuSurface ? " surface" : "",
		self->gpuView ? " view" : "", self->gpuNoAuto ? " noauto" : "", (int)self->shownChanged, (const void *)self);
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

void BitmapData_fillRect(BitmapData *self, Rectangle rect, uint32_t color)
{
	FLASH_PROF(FLASH_PROF_FILL, self, NULL);
	if (lazy_whole(self) && covers(self, rect)) {
		lazy_recolour(self, self->transparent ? color : (color | 0xFF000000u));
		return;
	}
	/* a view (flash.h) filled all over: its pixels were never made and are not needed now. Made for the fill, the
	   bitmap could not be a view again: a letter cleared and stamped anew was copied pixel by pixel every time.
	   The same for a small bitmap with pixels cleared to nothing while a frame is recorded (the next stamp makes
	   it a view again) */
	if (self != NULL && self->packed == NULL && covers(self, rect) &&
		((self->viewPixels != NULL && self->pixels == NULL) ||
			(self->pixels != NULL && Gpu_recording && BitmapData_lazyPixels && as3_gc_enabled && self->transparent &&
				(color >> 24) == 0 && self->width * self->height <= 4096)) &&
		!self->gpuSurface && !self->gpuView && !self->gpuAuto && !self->disposed && self != Gpu_screen &&
		!(Stereo_twins && self->stereoTwin != NULL) && self != Stereo_left && self != Stereo_right) {
		settle_drop(self);
		BITMAP_WRITTEN(self); /* a command that read the pixels keeps a copy of them */
		self->recGen++;
		self->pixels = NULL;
		self->viewPixels = NULL;
		self->viewOf = NULL;
		self->viewPacked = false;
		self->lazyColor = self->solidColor = self->transparent ? color : (color | 0xFF000000u);
		self->solid = true;
		self->copyFrom = 0;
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
		self->transparent != source->transparent || source->disposed || source->viewUnshares >= 4 /* written often: copies */) {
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
	if (source->ctPending && (of->solid || of->ctPending)) {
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
	if (copy_as_view(self, source, sourceRect, destPoint, mergeAlpha) ||
		copy_as_stamp(self, source, sourceRect, destPoint, mergeAlpha)) {
		return;
	}
	/* a view drawn: its pixels are made (BITMAP_PIXELS below). Drawing it from the bitmap it looks at instead
	   (no pixels, that one's texture) showed no tiles and no water on the 3DS, though the PC pictures were
	   right (2026-11-22): not done. The views that matter are the ones never drawn (pooled objects). */
	if (view_copy_gpu(self, source, sourceRect, destPoint, mergeAlpha)) {
		return;
	}
	if (!(self == Gpu_screen || self->gpuView || self->gpuSurface)) {
		BITMAP_PIXELS(self);
	}
	if (!(source == Gpu_screen || source->gpuView || source->gpuSurface || source->packed != NULL || source->gpuAlias != NULL)) {
		BITMAP_PIXELS(source); /* packed: a GPU copy needs no pixels (its texture is there); an alias of a surface neither */
	}
	if (Gpu_copyPixels(self, source, sourceRect, destPoint, mergeAlpha)) {
		return;
	}
	BITMAP_PIXELS(self);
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
		BitmapData *part = BitmapData_new(w, h, source->transparent, 0);
		uint32_t *out = pixels_to_replace(part); /* not one colour any more: a light beam was taken for a fill (2026-12-03) */
		const uint32_t *pal = source->packed + 1;
		const uint8_t *ix = (const uint8_t *)(pal + source->packed[0]);
		for (int32_t y = 0; y < h; y++) {
			const uint8_t *row = ix + (size_t)(sy0 + y) * (size_t)source->width + (size_t)sx0;
			for (int32_t x = 0; x < w; x++)
				out[(size_t)y * (size_t)w + (size_t)x] = pal[row[x]];
		}
		BitmapData_copyPixels(self, part, Rectangle_new(0, 0, w, h), Point_new(dx0, dy0), mergeAlpha);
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
		if (self->copyFrom == source->serial && source->serial != 0 && self->copyFromGen == source->gen && self->copyGen == self->gen &&
			memcmp(self->copyKey, key, sizeof key) == 0) {
			return;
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

void BitmapData_copyPixelsMasked(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	const BitmapData *alphaBitmap, Point alphaPoint, bool mergeAlpha)
{
	if (alphaBitmap == NULL) {
		BitmapData_copyPixels(self, source, sourceRect, destPoint, mergeAlpha);
		return;
	}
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
	uint8_t *maskCopy = NULL;
	if (alphaBitmap == self && alphaBitmap->transparent) {
		maskCopy = malloc((size_t)w * (size_t)h);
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
	free(maskCopy);
}

void BitmapData_settleNow(BitmapData *bd)
{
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
		uint32_t c = apply_ct(self->lazyColor, colorTransform);
		lazy_recolour(self, self->transparent ? c : (c | 0xFF000000u));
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
	FLASH_PROF(FLASH_PROF_DRAW, self, source);
	/* draw() with ct.color in a recorded frame: the white copy of the source with the colour as the tint (paint_view
	   does the same for copies). The GPU has no colour offsets, so the whole picture went through a layer made on the
	   CPU: 4 ms a frame for one turned 60x56 key hint (Naya's Quest; T: @gfx_glyph_tint). ADAPTATION: as
	   paint_view, an alphaOffset of up to 1 is left out */
	ColorTransform tint;
	if (colorTransform != NULL && colorTransform != &tint && Gpu_records(self) && one_colour_transform(colorTransform) &&
		source != NULL && source != self && source != Gpu_screen && !source->gpuView && !source->gpuSurface && !source->gpuAuto &&
		source->gpuAlias == NULL && !source->disposed && source->width > 0 && source->height > 0 &&
		!(Stereo_twins && source->stereoTwin != NULL) && source != Stereo_left && source != Stereo_right) {
		BITMAP_PIXELS(source);
		BITMAP_SETTLE(source);
		tint = ColorTransform_new(colorTransform->redOffset / 255.0, colorTransform->greenOffset / 255.0,
			colorTransform->blueOffset / 255.0, colorTransform->alphaMultiplier, 0, 0, 0, 0);
		source = white_mask((BitmapData *)source);
		colorTransform = &tint;
	}
	/* the GPU's own pictures (the stage picture, a camera view, a GPU surface): their CPU pixels are not
	   the picture, a recorded draw needs none (Snailiad: 800x480 and 400x240 made for nothing, 2026-11-22) */
	if (!(self == Gpu_screen || self->gpuView || self->gpuSurface)) {
		BITMAP_PIXELS(self);
	}
	if (!(source == Gpu_screen || source->gpuView || source->gpuSurface || source->gpuAlias != NULL || (source->packed != NULL && clipRect == NULL))) {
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

void Embed_forget(void)
{
	/* a bitmap made from a kept image has its own copy of the pixels (embed_packed, Embed_bitmapData): no one points into these */
	for (EmbedImage *e = embedImages, *next; e != NULL; e = next) {
		next = e->next;
		free(e->pixels);
		free(e->packed);
		free(e->name);
		free(e);
	}
	embedImages = NULL;
	embedCacheBytes = 0;
	/* the texts are the collector's (as3_alloc): an object of the old start that still has one keeps it */
	embed_texts = NULL;
}


/* BitmapData.hitTest(firstPoint, firstAlphaThreshold, secondObject:Point): is the
   pixel of the bitmap under secondObject at least as opaque as the threshold */
bool BitmapData_hitTest(const BitmapData *self, Point firstPoint, uint32_t firstAlphaThreshold, Point secondPoint)
{
	BITMAP_SETTLE(self);
	BITMAP_READ(self);
	int32_t x = (int32_t)as3_floor(secondPoint.x - firstPoint.x), y = (int32_t)as3_floor(secondPoint.y - firstPoint.y);
	if (x < 0 || y < 0 || x >= self->width || y >= self->height) {
		return false;
	}
	uint32_t alpha = self->transparent ? self->pixels[y * self->width + x] >> 24 : 255;
	return alpha >= firstAlphaThreshold;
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

const As3Class NativeBitmap_class = {"Bitmap", NULL, NULL};
const As3Class BitmapData_class = {"BitmapData", NULL, NULL};
const As3Class Point_class = {"Point", NULL, NULL};
const As3Class Rectangle_class = {"Rectangle", NULL, NULL};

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

static const As3MethodInfo bitmapDataMethods[] = {
	{"threshold", (void *)BitmapData_threshold, dyn_threshold, false, 8, 0},
	{"paletteMap", (void *)BitmapData_paletteMap, dyn_paletteMap, false, 7, 0},
	{"merge", (void *)BitmapData_merge, dyn_merge, false, 7, 0},
	{"get_rect", (void *)dyn_get_rect, dyn_get_rect, false, 0, 0},
	{"clone", (void *)BitmapData_clone, dyn_clone, false, 0, 0},
	{"dispose", (void *)BitmapData_dispose, dyn_dispose, false, 0, 0},
	{"getPixel", (void *)BitmapData_getPixel, dyn_getPixel, false, 2, 0},
	{"getPixel32", (void *)BitmapData_getPixel32, dyn_getPixel32, false, 2, 0},
	{"setPixel", (void *)BitmapData_setPixel, dyn_setPixel, false, 3, 0},
	{"setPixel32", (void *)BitmapData_setPixel32, dyn_setPixel32, false, 3, 0},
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
		   extract_swf_symbol): the Sprite the AS3 code casts it to */
		if (dot != NULL && (!strcmp(dot, ".swf") || !strcmp(dot, ".SWF")) && Embed_exists(embedName)) {
			const As3Class *sprite = as3_class_named("Sprite");
			const As3Class *bitmap = as3_class_named("Bitmap");
			if (sprite != NULL && bitmap != NULL) {
				Any picture = as3_newv(bitmap, 1, (Any[]){any_raw(Embed_bitmapData(embedName))});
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
