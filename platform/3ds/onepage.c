/* malloc, _calloc_r, _realloc_r and _free_r of the whole program, the libraries included: the large blocks in pages
   (platform/common/pages_malloc.h), the others by the rule of platform/common/onepage.h (the linker's --wrap: tools/port.py) */
#include <3ds.h>
#include <malloc.h>
#include <reent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "onepage.h"
#include "../common/pages_malloc.h"

void *__real_malloc(size_t size);
void *__wrap_malloc(size_t size);
void *__real__calloc_r(struct _reent *r, size_t n, size_t size);
void *__wrap__calloc_r(struct _reent *r, size_t n, size_t size);
void *__real__realloc_r(struct _reent *r, void *p, size_t size);
void *__wrap__realloc_r(struct _reent *r, void *p, size_t size);
void __real__free_r(struct _reent *r, void *p);
void __wrap__free_r(struct _reent *r, void *p);

static void real_free(void *p)
{
	__real__free_r(_REENT, p);
}

static void *real_realloc(void *p, size_t size)
{
	return __real__realloc_r(_REENT, p, size);
}

static void real_lock(bool take)
{
	if (take) {
		__malloc_lock(_REENT);
	} else {
		__malloc_unlock(_REENT);
	}
}

static size_t real_size(void *p)
{
	return malloc_usable_size(p);
}

static PagesReal pagesReal = {__real_malloc, real_free, real_realloc, memalign, real_size, real_lock};

void *__wrap_malloc(size_t size)
{
	return PagesMalloc_malloc(size);
}

void *__wrap__calloc_r(struct _reent *r, size_t n, size_t size)
{
	if (size != 0 && n <= SIZE_MAX / size && n * size >= PAGES_LEAST) {
		return PagesMalloc_calloc(n, size);
	}
	void *p = __real__calloc_r(r, n, size); /* (NULL when n * size is too large a number) */
	if (p == NULL && size != 0 && n <= SIZE_MAX / size && PagesMalloc_room(n * size)) {
		p = __real__calloc_r(r, n, size);
	}
	void *q = OnePage_block(p, n * size, memalign, real_free);
	if (q != p) {
		memset(q, 0, n * size);
	}
	return q;
}

void *__wrap__realloc_r(struct _reent *r, void *p, size_t size)
{
	(void)r;
	return PagesMalloc_realloc(p, size);
}

void __wrap__free_r(struct _reent *r, void *p)
{
	(void)r;
	PagesMalloc_free(p);
}

/* onepage.h (platform/3ds) */
void Heap3ds_pages(const PagesSystem *sys)
{
	Pages_begin(sys);
}

void *Heap3ds_take(size_t bytes)
{
	void *p = PagesMalloc_take(bytes, PAGES_LEAVE);
	if (p != NULL) {
		memset(p, 0, bytes);
	}
	return p;
}

bool Heap3ds_room(size_t bytes)
{
	return PagesMalloc_would(bytes, PAGES_LEAVE);
}

bool Heap3ds_grow(void *p, size_t bytes)
{
	real_lock(true);
	const bool there = Pages_grow(p, bytes);
	real_lock(false);
	return there;
}

bool Heap3ds_has(const void *p)
{
	return Pages_has(p);
}

void Heap3ds_give(void *p)
{
	PagesMalloc_give(p);
}

size_t Heap3ds_open(void)
{
	return pages.count == 0 ? 0 : Pages_freeBytes() + (size_t)pages_gap() * PAGES_PAGE;
}

size_t Heap3ds_held(void)
{
	return (size_t)pages.held * PAGES_PAGE;
}

void Heap3ds_say(char *line, size_t n)
{
	snprintf(line, n, "large blocks in pages: %lu KB, free there %lu KB, %lu KB from under malloc's line, %lu KB left there, %lu system calls", (unsigned long)pages.held * 4,
		(unsigned long)(Pages_freeBytes() / 1024), (unsigned long)pages.taken * 4, pages.count == 0 ? 0ul : (unsigned long)pages_gap() * 4, (unsigned long)pages.moved);
	uint32_t longest = 0;
	for (uint32_t i = 0, e; (i = pages_next(i, pages.count, PAGES_NO_BLOCK, true)) < pages.count; i = e) {
		e = pages_next(i, pages.count, PAGES_NO_BLOCK, false);
		longest = e - i > longest ? e - i : longest;
	}
	const size_t to = strlen(line);
	snprintf(line + to, n - to, "; the longest open addresses %lu KB", (unsigned long)longest * 4);
	if (pages.refused > 0) {
		const size_t at = strlen(line);
		snprintf(line + at, n - at, "; the system said no %lu times, last to the %s of %lu pages at %lx", (unsigned long)pages.refused, pages.noMap ? "map" : "unmap", (unsigned long)pages.noPages, (unsigned long)pages.noAt);
	}
}

/* (--wrap: libctru's last work, on the main thread's own stack) */
void __real___libctru_exit(int rc);
void __wrap___libctru_exit(int rc);
void __wrap___libctru_exit(int rc)
{
	Pages_end();
	__real___libctru_exit(rc);
}
