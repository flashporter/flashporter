/* THE WHOLE PROGRAM'S LARGE BLOCKS IN PAGES (included by platform/3ds/onepage.c and the checks: @pages_malloc).

   One rule for everybody, the libraries and the threads that read pictures ahead too: a block of PAGES_LEAST or more is pages.h's and not
   malloc's. With the collector's blocks alone there, malloc's memory still grew to 17 MB with up to 5 MB of it in holes, cut by the
   pictures the engine keeps and by the large blocks that found no page (Battle Panic, Azahar, 64 MB, 2027-01-01). No page for one: there
   is none. malloc could only take the same memory from above the line, and keeps it: 15 MB lay free inside malloc's 18 after one
   shortage, and no large block found room again.
   Any thread: under the lock of malloc, which may be taken twice by the same thread. */
#pragma once
#include "onepage.h"
#include "pages.h"

#define PAGES_LEAST PAGES_PAGE /* (as as3.h AS3_GC_PAGED_MIN) */

typedef struct PagesReal { /* the C library's own */
	void *(*take)(size_t bytes);
	void (*give)(void *p);
	void *(*resize)(void *p, size_t bytes);
	void *(*aligned)(size_t align, size_t bytes);
	size_t (*size)(void *p);
	void (*lock)(bool take);
} PagesReal;
static PagesReal pagesReal;

/* pages for a block of any thread; not cleared. An address of 16 KB for whole pieces of 16 KB: the pool's small blocks may go there */
static void *PagesMalloc_take(size_t bytes, uint32_t leave)
{
	if (bytes < PAGES_LEAST || pages.count == 0) {
		return NULL;
	}
	pagesReal.lock(true);
	void *p = Pages_take(bytes, (bytes & 16383u) == 0 ? 16384u : PAGES_PAGE, leave);
	pagesReal.lock(false);
	return p;
}

/* would it get them? */
static inline bool PagesMalloc_would(size_t bytes, uint32_t leave)
{
	if (bytes < PAGES_LEAST || pages.count == 0) {
		return false;
	}
	pagesReal.lock(true);
	const bool there = Pages_room(bytes, (bytes & 16383u) == 0 ? 16384u : PAGES_PAGE, leave);
	pagesReal.lock(false);
	return there;
}

static void PagesMalloc_give(void *p)
{
	pagesReal.lock(true);
	Pages_free(p);
	pagesReal.lock(false);
}

/* malloc has no room for `bytes`: free pages for it; false: there are not enough */
static bool PagesMalloc_room(size_t bytes)
{
	pagesReal.lock(true);
	const bool some = Pages_give(bytes);
	pagesReal.lock(false);
	return some;
}

static void *PagesMalloc_malloc(size_t bytes)
{
	void *p = PagesMalloc_take(bytes, bytes <= PAGES_SMALL * PAGES_PAGE ? PAGES_LAST : PAGES_LEAVE);
	if (p != NULL) {
		return p;
	}
	if (bytes >= PAGES_LEAST && pages.count != 0) {
		return NULL;
	}
	p = pagesReal.take(bytes);
	if (p == NULL && PagesMalloc_room(bytes)) {
		p = pagesReal.take(bytes);
	}
	return OnePage_block(p, bytes, pagesReal.aligned, pagesReal.give);
}

static void PagesMalloc_free(void *p)
{
	if (p != NULL && Pages_has(p)) {
		PagesMalloc_give(p);
	} else {
		pagesReal.give(p);
	}
}

static void *PagesMalloc_calloc(size_t n, size_t size)
{
	if (size != 0 && n > SIZE_MAX / size) {
		return NULL;
	}
	void *p = PagesMalloc_malloc(n * size);
	if (p != NULL) {
		memset(p, 0, n * size);
	}
	return p;
}

static void *PagesMalloc_realloc(void *p, size_t bytes)
{
	const bool inPages = p != NULL && Pages_has(p);
	if (!inPages && (p == NULL || bytes < PAGES_LEAST)) {
		void *there = p == NULL ? PagesMalloc_malloc(bytes) : pagesReal.resize(p, bytes);
		if (there == NULL && p != NULL && bytes > 0 && PagesMalloc_room(bytes)) {
			there = pagesReal.resize(p, bytes);
		}
		return there;
	}
	if (bytes == 0) {
		PagesMalloc_free(p);
		return NULL;
	}
	size_t old;
	void *q;
	if (inPages) {
		pagesReal.lock(true);
		old = Pages_bytes(p);
		const bool there = bytes >= PAGES_LEAST && Pages_grow(p, bytes);
		pagesReal.lock(false);
		if (there) {
			return p;
		}
		q = PagesMalloc_malloc(bytes);
	} else {
		old = pagesReal.size(p);
		q = PagesMalloc_malloc(bytes);
	}
	if (q != NULL) {
		memcpy(q, p, old < bytes ? old : bytes);
		PagesMalloc_free(p);
	}
	return q;
}
