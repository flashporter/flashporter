/* ONE HEAP OF PAGES (included by platform/common/pages_malloc.h, and with it by platform/3ds/onepage.c and the checks: @pages).

   malloc needs one piece for a block, no block can be moved (translated code holds plain pointers), so after minutes of play the free
   memory is in thousands of holes: Battle Panic had 5.5 MB free, the largest hole of 8 to 32 KB, and collected 5562 times in vain for
   its pictures, 145 ms each (Azahar, 64 MB, 2027-01-01). The pool of small blocks had the same illness a size larger: pieces of 256 KB, each
   kept by the last 16 KB in use.
   So every block of a page or more (the pool's chunks are such blocks) gets addresses of its own, above malloc's, and pages of 4 KB under
   them (svcControlMemory). Any free page does for any block, wherever it was before: nothing can be cut up. malloc has the small blocks
   alone. Between the two is a line, the end of malloc's memory: pages are taken from above it, and go back there when malloc has no room.
   Pages of a block given back stay where they are for the next one; only what does not fit there costs system calls.
   One thread at a time (pages_malloc.h has the lock). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#include "../../as3/plain.h"

#define PAGES_PAGE ((size_t)4096)
#define PAGES_MOST 30720u /* the addresses looked after: 120 MB */
#define PAGES_BATCH 64u   /* so many at a time over the line, and under addresses nobody has asked for yet: a system call each */
#ifndef PAGES_SMALL
#define PAGES_SMALL 16u /* blocks up to so many pages: from the bottom of the addresses, larger ones from the top (pages_place) */
#endif
#define PAGES_LEAVE 64u   /* so many stay with malloc when a block is asked for by somebody who can make room (the collector's blocks) ... */
#define PAGES_LAST 8u     /* ... and by one who cannot: the C library's callers, the collector's own lists */

#include "pages_system.h"

/* A page has no memory (in `none`), is free memory (in `open` alone of these two), or a block's (in neither; its first one in `first`). A bit each: where a
   block fits is looked for 32 pages at a time. One after another it was a tenth of a level's loading (Battle Panic, Azahar, 2027-01-01) */
#define PAGES_WORDS (PAGES_MOST / 32u)

static AS3_PLAIN struct { /* (addresses of blocks: one read here would keep its block for ever) */
	PagesSystem sys;
	uint32_t open[PAGES_WORDS];  /* no block's: free memory, or none */
	uint32_t none[PAGES_WORDS];  /* no memory there */
	uint32_t first[PAGES_WORDS]; /* a block begins */
	uint32_t count; /* the addresses there are, in pages */
	uint32_t held;  /* pages in blocks */
	uint32_t free;  /* pages of free memory */
	uint32_t spare; /* pages that are ours and have no address now */
	uint32_t taken; /* pages from above the line */
	uint32_t moved; /* system calls so far */
	uint32_t refused; /* ... to which it said no: no room for that block, and nothing changed */
	uintptr_t noAt;   /* the last of these */
	uint32_t noPages;
	bool noMap;
} pages;

static inline uint32_t bit_low(uint32_t v) /* the lowest one of v, which is not 0 */
{
#if defined(_MSC_VER)
	unsigned long k;
	_BitScanForward(&k, v);
	return (uint32_t)k;
#else
	return (uint32_t)__builtin_ctz(v);
#endif
}

static inline uint32_t bit_high(uint32_t v)
{
#if defined(_MSC_VER)
	unsigned long k;
	_BitScanReverse(&k, v);
	return (uint32_t)k;
#else
	return 31u - (uint32_t)__builtin_clz(v);
#endif
}

static void bits_put(uint32_t *bits, uint32_t at, uint32_t n, bool on)
{
	while (n > 0) {
		const uint32_t k = at & 31u, here = 32u - k < n ? 32u - k : n;
		const uint32_t mask = (here == 32u ? ~0u : (1u << here) - 1u) << k;
		bits[at >> 5] = on ? bits[at >> 5] | mask : bits[at >> 5] & ~mask;
		at += here, n -= here;
	}
}

static inline bool bit_at(const uint32_t *bits, uint32_t at)
{
	return (bits[at >> 5] >> (at & 31u) & 1u) != 0;
}

enum { PAGES_NO_BLOCK, PAGES_MEMORY, PAGES_NOTHING, PAGES_START }; /* what is looked for: a page that is no block's, free memory, none at all, a block's first */
static inline uint32_t pages_word(uint32_t w, int what)
{
	return what == PAGES_NO_BLOCK ? pages.open[w] : what == PAGES_MEMORY ? pages.open[w] & ~pages.none[w] : what == PAGES_NOTHING ? pages.none[w] : pages.first[w];
}

/* the first page from i on, before `to`, that is one (is: true) or none; `to`: there is none */
static uint32_t pages_next(uint32_t i, uint32_t to, int what, bool is)
{
	while (i < to) {
		const uint32_t v = (is ? pages_word(i >> 5, what) : ~pages_word(i >> 5, what)) >> (i & 31u);
		if (v != 0) {
			i += bit_low(v);
			return i < to ? i : to;
		}
		i = (i | 31u) + 1;
	}
	return to;
}

/* the same downwards: the end (the page after it) of the last one before i, from `from` on; `from`: there is none */
static uint32_t pages_before(uint32_t i, uint32_t from, int what, bool is)
{
	while (i > from) {
		const uint32_t k = (i - 1) & 31u;
		const uint32_t v = (is ? pages_word((i - 1) >> 5, what) : ~pages_word((i - 1) >> 5, what)) << (31u - k);
		if (v != 0) {
			i -= 31u - bit_high(v);
			return i > from ? i : from;
		}
		i = (i - 1) & ~31u;
	}
	return from;
}

static void Pages_begin(const PagesSystem *sys)
{
	memset(&pages, 0, sizeof pages);
	pages.sys = *sys;
	pages.count = sys->to > sys->from ? (uint32_t)((sys->to - sys->from) / PAGES_PAGE) : 0;
	pages.count = pages.count > PAGES_MOST ? PAGES_MOST : pages.count;
	pages.free = sys->there > sys->from ? (uint32_t)((sys->there - sys->from) / PAGES_PAGE) : 0;
	bits_put(pages.open, 0, pages.count, true);
	bits_put(pages.none, pages.free, pages.count - pages.free, true);
}

static bool Pages_has(const void *p)
{
	return (uintptr_t)p >= pages.sys.from && (uintptr_t)p - pages.sys.from < (uintptr_t)pages.count * PAGES_PAGE;
}

/* what is free here */
static size_t Pages_freeBytes(void)
{
	return ((size_t)pages.free + pages.spare) * PAGES_PAGE;
}

static uintptr_t pages_at(uint32_t i)
{
	return pages.sys.from + (uintptr_t)i * PAGES_PAGE;
}

static bool pages_call(bool (*call)(uintptr_t at, size_t bytes), uintptr_t at, uint32_t n)
{
	pages.moved++;
	if (call(at, (size_t)n * PAGES_PAGE)) {
		return true;
	}
	pages.refused++;
	pages.noAt = at, pages.noPages = n, pages.noMap = call == pages.sys.map;
	return false;
}

/* whole pages between malloc's memory and the line */
static uint32_t pages_gap(void)
{
	const uintptr_t line = (uintptr_t)*pages.sys.line, end = (uintptr_t)pages.sys.end();
	return line > end ? (uint32_t)((line - end) / PAGES_PAGE) : 0;
}

/* free pages without an address, until `want` are: the highest ones first, none of [from, to) */
static bool pages_gather(uint32_t want, uint32_t from, uint32_t to)
{
	for (uint32_t end = pages.count; pages.spare < want;) {
		end = pages_before(end, 0, PAGES_MEMORY, true);
		if (end > from && end <= to) {
			end = from;
			continue;
		}
		if (end == 0) {
			return false;
		}
		uint32_t at = pages_before(end, end > to ? to : 0, PAGES_MEMORY, false);
		if (end - at > want - pages.spare) {
			at = end - (want - pages.spare);
		}
		if (!pages_call(pages.sys.unmap, pages_at(at), end - at)) {
			return false;
		}
		bits_put(pages.none, at, end - at, true);
		pages.free -= end - at;
		pages.spare += end - at;
		end = at;
	}
	return true;
}

/* the line up by n pages of ours: malloc's memory can grow there. false: nothing was changed */
static bool pages_lineUp(uint32_t n)
{
	if (n > pages.taken || n > pages.free + pages.spare || !pages_gather(n, 0, 0) ||
		!pages_call(pages.sys.map, (uintptr_t)*pages.sys.line, n)) {
		return false;
	}
	pages.spare -= n;
	pages.taken -= n;
	*pages.sys.line += (size_t)n * PAGES_PAGE;
	return true;
}

/* malloc has no room for `bytes`: pages for it, when there are free ones */
static bool Pages_give(size_t bytes)
{
	const uint32_t n = (uint32_t)(bytes / PAGES_PAGE) + 2; /* (and malloc's own words, and its own rounding) */
	const uint32_t room = pages.free + pages.spare < pages.taken ? pages.free + pages.spare : pages.taken;
	return pages.count != 0 && n <= room && pages_lineUp(room - n < PAGES_BATCH ? room : n + PAGES_BATCH);
}

/* the line down by n pages or more, for blocks here */
static bool pages_lineDown(uint32_t n, uint32_t leave)
{
	const uint32_t gap = pages_gap(), room = gap > PAGES_LEAVE ? gap - PAGES_LEAVE : 0;
	if (n + leave > gap) {
		return false;
	}
	n = n < PAGES_BATCH && n < room ? (room < PAGES_BATCH ? room : PAGES_BATCH) : n;
	char *const line = *pages.sys.line - (size_t)n * PAGES_PAGE;
	*pages.sys.line = line;
	if (!pages_call(pages.sys.unmap, (uintptr_t)line, n)) {
		*pages.sys.line = line + (size_t)n * PAGES_PAGE;
		return false;
	}
	pages.spare += n;
	pages.taken += n;
	return true;
}

/* memory under all of [at, at + n), of which no page is a block's */
static bool pages_fill(uint32_t at, uint32_t n, uint32_t leave)
{
	uint32_t missing = 0;
	for (uint32_t i = at, e; (i = pages_next(i, at + n, PAGES_NOTHING, true)) < at + n; i = e) {
		e = pages_next(i, at + n, PAGES_NOTHING, false);
		missing += e - i;
	}
	const uint32_t ours = pages.spare + pages.free - (n - missing);
	if (missing > ours && !pages_lineDown(missing - ours, leave)) {
		return false;
	}
	if (missing > pages.spare && !pages_gather(missing, at, at + n)) {
		return false;
	}
	/* what has no address anyway comes along, for the blocks after this one */
	uint32_t end = at + n;
	if (missing > 0 && pages.spare > missing) {
		const uint32_t more = pages.spare - missing < PAGES_BATCH ? pages.spare - missing : PAGES_BATCH;
		end = pages_next(end, pages.count - end < more ? pages.count : end + more, PAGES_NOTHING, false);
	}
	for (uint32_t i = at, e; (i = pages_next(i, end, PAGES_NOTHING, true)) < end; i = e) {
		e = pages_next(i, end, PAGES_NOTHING, false);
		if (!pages_call(pages.sys.map, pages_at(i), e - i)) {
			return false;
		}
		bits_put(pages.none, i, e - i, false);
		pages.spare -= e - i;
		pages.free += e - i;
	}
	return true;
}

static uint32_t pages_up(uint32_t i, uintptr_t step)
{
	return (uint32_t)((((pages_at(i) + step - 1) & ~(step - 1)) - pages.sys.from) / PAGES_PAGE);
}

/* the lowest place for n pages in [from, to): on free memory alone (`mapped`), or on any pages that are no block's. UINT32_MAX: none */
static uint32_t pages_lowest(uint32_t n, uintptr_t step, uint32_t from, uint32_t to, bool mapped)
{
	const int what = mapped ? PAGES_MEMORY : PAGES_NO_BLOCK;
	for (uint32_t i = from; (i = pages_next(i, to, what, true)) < to;) {
		const uint32_t at = pages_up(i, step);
		if (at > to || to - at < n) {
			return UINT32_MAX;
		}
		i = pages_next(i, at + n, what, false);
		if (i == at + n) {
			return at;
		}
	}
	return UINT32_MAX;
}

/* the highest one */
static uint32_t pages_highest(uint32_t n, uintptr_t step, uint32_t from, uint32_t to, bool mapped)
{
	const int what = mapped ? PAGES_MEMORY : PAGES_NO_BLOCK;
	for (uint32_t i = to; (i = pages_before(i, from, what, true)) >= from + n;) {
		const uint32_t over = (uint32_t)((pages_at(i - n) & (step - 1)) / PAGES_PAGE);
		if (i - n < from + over) {
			return UINT32_MAX;
		}
		const uint32_t at = i - n - over;
		i = pages_before(i, at, what, false);
		if (i == at) {
			return at;
		}
	}
	return UINT32_MAX;
}

/* Where a block goes. THE ADDRESSES CAN BE CUT UP TOO: there are only two or three for each page of memory. Small blocks live long; in the
   places large ones left they kept 10 MB free from being room for 1.9 (Battle Panic after 20 minutes: no 64 pages side by side). So the small
   ones fill the addresses from the bottom and the large ones from the top, each in its half, and in the other's only when its own is full.
   Where memory lies already first: nothing is asked of the system then */
static uint32_t pages_place(uint32_t n, uintptr_t step)
{
	const uint32_t half = pages.count / 2;
	uint32_t at = UINT32_MAX;
	for (int k = 0; at == UINT32_MAX && k < 4; k++) {
		const bool mapped = (k & 1) == 0;
		if (mapped && pages.free < n) {
			continue;
		}
		if (n <= PAGES_SMALL) {
			at = pages_lowest(n, step, k < 2 ? 0 : half, k < 2 ? half : pages.count, mapped);
		} else {
			at = pages_highest(n, step, k < 2 ? half : 0, pages.count, mapped);
		}
	}
	return at;
}

/* `bytes` at an address of `align` (a power of two), with anything in them; NULL: no room. leave: PAGES_LEAVE or PAGES_LAST */
static void *Pages_take(size_t bytes, size_t align, uint32_t leave)
{
	const uint32_t n = (uint32_t)((bytes + PAGES_PAGE - 1) / PAGES_PAGE);
	if (bytes == 0 || bytes > (size_t)pages.count * PAGES_PAGE) {
		return NULL;
	}
	/* malloc's own room first, when it is used up: this is where somebody can make room (a collection), and a small malloc is not */
	const uint32_t gap = pages_gap();
	if (gap < PAGES_LEAVE / 2 && leave == PAGES_LEAVE && pages.taken > 0) {
		const uint32_t back = PAGES_LEAVE - gap < pages.taken ? PAGES_LEAVE - gap : pages.taken;
		if (pages.free + pages.spare < n + back || !pages_lineUp(back)) {
			return NULL;
		}
	}
	const uint32_t at = pages_place(n, align > PAGES_PAGE ? align : PAGES_PAGE);
	if (at == UINT32_MAX || !pages_fill(at, n, leave)) {
		return NULL;
	}
	bits_put(pages.open, at, n, false);
	bits_put(pages.first, at, 1, true);
	pages.free -= n;
	pages.held += n;
	return (void *)pages_at(at);
}

/* would it get one? The same rules, and nothing is taken or moved (a no of the system itself is not foreseen) */
static bool Pages_room(size_t bytes, size_t align, uint32_t leave)
{
	const uint32_t n = (uint32_t)((bytes + PAGES_PAGE - 1) / PAGES_PAGE);
	if (bytes == 0 || bytes > (size_t)pages.count * PAGES_PAGE) {
		return false;
	}
	uint32_t gap = pages_gap(), ours = pages.free + pages.spare;
	if (gap < PAGES_LEAVE / 2 && leave == PAGES_LEAVE && pages.taken > 0) {
		const uint32_t back = PAGES_LEAVE - gap < pages.taken ? PAGES_LEAVE - gap : pages.taken;
		if (ours < n + back) {
			return false;
		}
		ours -= back, gap += back;
	}
	return (n <= ours || n - ours + leave <= gap) && pages_place(n, align > PAGES_PAGE ? align : PAGES_PAGE) != UINT32_MAX;
}

static uint32_t pages_of(uint32_t first)
{
	return pages_next(first + 1, pages_next(first + 1, pages.count, PAGES_NO_BLOCK, true), PAGES_START, true) - first;
}

static size_t Pages_bytes(const void *p)
{
	return (size_t)pages_of((uint32_t)(((uintptr_t)p - pages.sys.from) / PAGES_PAGE)) * PAGES_PAGE;
}

/* the block at p made `bytes` large (or small) where it is; false: the addresses after it are another one's, or there is no room. What
   comes new is not cleared */
static bool Pages_grow(void *p, size_t bytes)
{
	const uint32_t first = (uint32_t)(((uintptr_t)p - pages.sys.from) / PAGES_PAGE), n = pages_of(first);
	const uint32_t want = bytes > 0 ? (uint32_t)((bytes + PAGES_PAGE - 1) / PAGES_PAGE) : 1;
	if (want <= n) {
		bits_put(pages.open, first + want, n - want, true);
		pages.free += n - want;
		pages.held -= n - want;
		return true;
	}
	if (want > pages.count - first) {
		return false;
	}
	if (pages_next(first + n, first + want, PAGES_NO_BLOCK, false) != first + want || !pages_fill(first + n, want - n, PAGES_LEAVE)) {
		return false;
	}
	bits_put(pages.open, first + n, want - n, false);
	pages.free -= want - n;
	pages.held += want - n;
	return true;
}

static void Pages_free(void *p)
{
	const uint32_t first = (uint32_t)(((uintptr_t)p - pages.sys.from) / PAGES_PAGE), n = pages_of(first);
	bits_put(pages.open, first, n, true);
	bits_put(pages.first, first, 1, false);
	pages.free += n;
	pages.held -= n;
}

/* The program ends: the memory as it was at the start, [from, there) and up to the first line, for libctru gives its heap back in one
   piece, and a .3dsx leaves its process to the next program. What is in the blocks is lost */
static void Pages_end(void)
{
	if (pages.count == 0) {
		return;
	}
	const uint32_t own = (uint32_t)((pages.sys.there - pages.sys.from) / PAGES_PAGE);
	for (int back = 0; back < 2; back++) { /* first what lies elsewhere goes, then it comes back where it was */
		for (uint32_t i = back ? 0 : own, to = back ? own : pages.count, e; (i = pages_next(i, to, PAGES_NOTHING, back != 0)) < to; i = e) {
			e = pages_next(i, to, PAGES_NOTHING, back == 0);
			if (!pages_call(back ? pages.sys.map : pages.sys.unmap, pages_at(i), e - i)) {
				return;
			}
			bits_put(pages.none, i, e - i, back == 0);
		}
	}
	if (pages.taken > 0) {
		(void)pages_call(pages.sys.map, (uintptr_t)*pages.sys.line, pages.taken);
	}
	pages.count = 0;
}
