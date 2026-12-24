/* malloc and _calloc_r of the whole program, the libraries included, by the rule of platform/common/onepage.h
   (the linker's --wrap: tools/port.py) */
#include <malloc.h>
#include <reent.h>
#include <stdlib.h>
#include <string.h>
#include "../common/onepage.h"

void *__real_malloc(size_t size);
void *__wrap_malloc(size_t size);
void *__real__calloc_r(struct _reent *r, size_t n, size_t size);
void *__wrap__calloc_r(struct _reent *r, size_t n, size_t size);

void *__wrap_malloc(size_t size)
{
	return OnePage_block(__real_malloc(size), size, memalign, free);
}

void *__wrap__calloc_r(struct _reent *r, size_t n, size_t size)
{
	void *p = __real__calloc_r(r, n, size); /* (NULL when n * size is too large a number) */
	void *q = OnePage_block(p, n * size, memalign, free);
	if (q != p) {
		memset(q, 0, n * size);
	}
	return q;
}
