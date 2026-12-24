/* A BLOCK MADE OF MANY HOLES (included by platform/flash/main_3ds.c and the checks: @joined).

   After minutes of play the heap's free memory is in hundreds of holes: Hack Slash Crawl ended with 19 MB free because a sheet of
   3.6 MB found no hole larger than 1.8 (Azahar, 64 MB, 2026-12-23), Super Mario 63 with 14 MB free and no 256 KB. No block can be
   moved: translated code holds plain pointers. But the 3DS's heap is mapped in pages of 4 KB, and the system lets a program give
   pages back and take as many again at another address (svcControlMemory). So the holes are taken from malloc, the whole pages
   inside them are given back, and the same number of pages is taken in one piece at an address above the heap. malloc's own words
   (before and after a hole's memory) stay where they are: a taken hole is a block in use for it. When the joined block is given
   back, each hole gets its pages again and goes back to malloc.

   Slower than malloc (its pages change hands twice, and it is cleared): only for a block that found no room.
   Main thread only. The two system calls and malloc come from outside (JoinedSystem), so that the checks can play the system. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../../as3/plain.h"

#define JOINED_PAGE ((size_t)4096)
#define JOINED_BLOCKS 256
#define JOINED_HOLES 2048
#define JOINED_HOLE_LEAST ((size_t)8 * 1024) /* pages of a hole: a smaller one is not worth its two system calls */
#define JOINED_HOLE_FIRST ((size_t)1 << 20)   /* the holes are asked for from this size down */
/* so many pieces of this size stay with malloc: the collector's lists and the C library's files need small blocks at any time, and
   nothing can be joined for them */
#define JOINED_KEEP 16
#define JOINED_KEEP_BYTES ((size_t)8200)

typedef struct JoinedSystem {
	void *(*take)(size_t bytes); /* malloc */
	void (*give)(void *p);       /* free */
	bool (*unmap)(uintptr_t at, size_t bytes); /* the pages go back to the system */
	bool (*map)(uintptr_t at, size_t bytes);   /* pages of the system at this address, with anything in them */
	uintptr_t from, to; /* the addresses nobody uses (whole pages) */
	uint32_t (*read4)(uintptr_t at); /* four bytes at any address with one instruction (Joined_probe); NULL: not looked at */
} JoinedSystem;

typedef struct JoinedHole {
	void *hole; /* malloc's block */
	uintptr_t page;
	size_t bytes;
	int16_t next; /* of the same block, -1: the last */
	bool used;
} JoinedHole;

typedef struct JoinedBlock {
	uintptr_t at; /* 0: a free place in the table */
	size_t bytes;
	int16_t holes;
} JoinedBlock;

static AS3_PLAIN struct { /* (addresses of blocks: one read here would keep its block for ever) */
	JoinedSystem sys;
	JoinedBlock block[JOINED_BLOCKS];
	JoinedHole hole[JOINED_HOLES];
	size_t held;      /* bytes in joined blocks now */
	uint32_t made;    /* blocks made so far */
	bool off;         /* the system said no once: not asked again */
} joined;

static bool Joined_has(const void *p)
{
	return joined.held > 0 && (uintptr_t)p >= joined.sys.from && (uintptr_t)p < joined.sys.to;
}

/* where `bytes` fit between the blocks there are (a page stays free between two: an overrun ends the program at once) */
static uintptr_t joined_place(size_t bytes, size_t align)
{
#ifdef JOINED_FRESH /* to find a write to a block already given back: its address is not used again, the write ends the program there */
	static uintptr_t fresh;
	uintptr_t at = ((fresh > joined.sys.from ? fresh : joined.sys.from) + align - 1) & ~(uintptr_t)(align - 1);
	fresh = at + bytes + JOINED_PAGE;
#else
	uintptr_t at = (joined.sys.from + align - 1) & ~(uintptr_t)(align - 1);
#endif
	for (int i = 0; i < JOINED_BLOCKS;) {
		const JoinedBlock *b = &joined.block[i];
		if (b->at != 0 && at < b->at + b->bytes + JOINED_PAGE && b->at < at + bytes + JOINED_PAGE) {
			at = (b->at + b->bytes + JOINED_PAGE + align - 1) & ~(uintptr_t)(align - 1);
			i = 0; /* the ones before may be in the way of the new place */
			continue;
		}
		i++;
	}
	return at <= joined.sys.to && joined.sys.to - at >= bytes ? at : 0;
}

/* the holes of a list back to malloc; mapped: their pages were given to the system and are taken again first */
static void joined_holes_back(int first, bool mapped)
{
	for (int i = first; i >= 0;) {
		JoinedHole *h = &joined.hole[i];
		int next = h->next;
		if (!mapped || joined.sys.map(h->page, h->bytes)) {
			joined.sys.give(h->hole);
			h->used = false;
		} else {
			joined.off = true; /* this hole is lost: malloc never gets it again, so nothing touches its missing pages */
		}
		i = next;
	}
}

static void *joined_make(size_t bytes, size_t align);
/* `bytes` in one piece at an address of `align` (a power of two, a page or more), cleared; NULL: the holes do not reach. */
static void *Joined_alloc(size_t bytes, size_t align)
{
	if (joined.off || joined.sys.map == NULL) {
		return NULL;
	}
	void *kept[JOINED_KEEP], *made = NULL;
	int n = 0;
	while (n < JOINED_KEEP && (kept[n] = joined.sys.take(JOINED_KEEP_BYTES)) != NULL) {
		n++;
	}
	if (n == JOINED_KEEP) {
		made = joined_make(bytes, align);
	}
	while (n > 0) {
		joined.sys.give(kept[--n]);
	}
	return made;
}

static void *joined_make(size_t bytes, size_t align)
{
	if (bytes == 0 || bytes > joined.sys.to - joined.sys.from) {
		return NULL;
	}
	bytes = (bytes + JOINED_PAGE - 1) & ~(JOINED_PAGE - 1);
	int place = -1;
	for (int i = 0; i < JOINED_BLOCKS && place < 0; i++) {
		place = joined.block[i].at == 0 ? i : -1;
	}
	uintptr_t at = place >= 0 ? joined_place(bytes, align < JOINED_PAGE ? JOINED_PAGE : align) : 0;
	if (at == 0) {
		return NULL;
	}
	/* the holes: from large ones down, so that they are few */
	int first = -1, scan = 0;
	size_t got = 0, ask = JOINED_HOLE_FIRST;
	while (got < bytes) {
		/* (a page and a little more: malloc's address is not a page's, and its first words may be looked at, heap_report) */
		size_t want = bytes - got < JOINED_HOLE_LEAST ? JOINED_HOLE_LEAST : bytes - got;
		if (ask > want) {
			ask = want;
		}
		while (scan < JOINED_HOLES && joined.hole[scan].used) {
			scan++;
		}
		size_t whole = ask + JOINED_PAGE + 64;
		void *p = scan < JOINED_HOLES ? joined.sys.take(whole) : NULL;
		if (p == NULL) {
			ask = scan < JOINED_HOLES ? (ask - ask / 4) & ~(JOINED_PAGE - 1) : 0;
			if (ask < JOINED_HOLE_LEAST) {
				joined_holes_back(first, false);
				return NULL;
			}
			continue;
		}
		uintptr_t page = ((uintptr_t)p + 64 + JOINED_PAGE - 1) & ~(uintptr_t)(JOINED_PAGE - 1);
		size_t inside = ((uintptr_t)p + whole - page) & ~(JOINED_PAGE - 1);
		if (inside > bytes - got) {
			inside = bytes - got;
		}
		joined.hole[scan] = (JoinedHole){p, page, inside, (int16_t)first, true};
		first = scan;
		got += inside;
	}
	/* their pages to the system, and as many in one piece */
	for (int i = first; i >= 0; i = joined.hole[i].next) {
		if (!joined.sys.unmap(joined.hole[i].page, joined.hole[i].bytes)) {
			/* the ones before it get theirs back; this one and the rest have them */
			joined.off = true;
			int rest = i;
			for (int k = first; k != i;) {
				int next = joined.hole[k].next;
				joined.hole[k].next = -1;
				joined_holes_back(k, true);
				k = next;
			}
			joined_holes_back(rest, false);
			return NULL;
		}
	}
	if (!joined.sys.map(at, bytes)) {
		joined.off = true;
		joined_holes_back(first, true);
		return NULL;
	}
	/* cleared here: nobody promises that the system does, and the collector takes the block as clear (@joined) */
	memset((void *)at, 0, bytes);
	joined.block[place] = (JoinedBlock){at, bytes, (int16_t)first};
	joined.held += bytes;
	joined.made++;
	return (void *)at;
}

/* CAN PAGES CHANGE PLACES HERE? Once, before the first block; false: joined.off, no block is ever made.
   Four bytes over the end of a page belong to two pages that need not lie side by side in the real memory. The console's
   processor looks both up; Azahar goes on in the real memory behind the first one, where any other page may be. A write of
   four bytes (as3/bytes.c inflate_quick) then changed the first bytes of a block that had nothing to do with it: a collector's
   header, malloc's lists. Bite Jacker, Hack Slash Crawl, Relic of War and Happy Wheels ended so (64 MB, 2026-12-24, @joined).
   Looked at with reads, which harm nothing, at three pages mapped out of order, so that no two neighbours were given together. */
static bool Joined_probe(void)
{
	enum { PAGES = 3 };
	static const uint8_t order[PAGES] = {0, 2, 1};
	if (joined.off || joined.sys.read4 == NULL) {
		return !joined.off;
	}
	const uintptr_t at = joined.sys.from;
	char *hole = joined.sys.to - at >= PAGES * JOINED_PAGE ? joined.sys.take((PAGES + 1) * JOINED_PAGE + 64) : NULL;
	if (hole == NULL) {
		return true; /* (not known; nothing was changed) */
	}
	const uintptr_t page = ((uintptr_t)hole + 64 + JOINED_PAGE - 1) & ~(uintptr_t)(JOINED_PAGE - 1);
	if (!joined.sys.unmap(page, PAGES * JOINED_PAGE)) {
		joined.sys.give(hole);
		joined.off = true;
		return false;
	}
	bool right = true;
	int mapped = 0;
	while (mapped < PAGES && joined.sys.map(at + order[mapped] * JOINED_PAGE, JOINED_PAGE)) {
		memset((void *)(at + order[mapped] * JOINED_PAGE), 0x11 * (order[mapped] + 1), JOINED_PAGE);
		mapped++;
	}
	for (int i = 1; i < PAGES && mapped == PAGES; i++) {
		const uint32_t before = 0x1111u * (uint32_t)i, after = 0x1111u * (uint32_t)(i + 1);
		right = right && joined.sys.read4(at + (uintptr_t)i * JOINED_PAGE - 2) == (before | after << 16);
	}
	bool back = mapped == PAGES;
	for (int i = 0; i < mapped; i++) {
		back = joined.sys.unmap(at + order[i] * JOINED_PAGE, JOINED_PAGE) && back;
	}
	/* the hole's pages come back in another order: where that matters it is never used again (16 KB) */
	back = joined.sys.map(page, PAGES * JOINED_PAGE) && back;
	if (right && back) {
		joined.sys.give(hole);
	}
	joined.off = !right || !back;
	return !joined.off;
}

static void Joined_free(void *p)
{
	for (int i = 0; i < JOINED_BLOCKS; i++) {
		JoinedBlock *b = &joined.block[i];
		if (b->at != 0 && b->at == (uintptr_t)p) {
			int first = b->holes;
			uintptr_t at = b->at;
			size_t bytes = b->bytes;
			b->at = 0;
			joined.held -= bytes;
			if (joined.sys.unmap(at, bytes)) {
				joined_holes_back(first, true);
			} else {
				joined.off = true; /* its pages stay there, the holes stay malloc's blocks in use: lost, not wrong */
			}
			return;
		}
	}
}
