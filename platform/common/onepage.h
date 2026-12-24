/* THE START OF A BLOCK OF malloc'S LIES IN ONE PAGE (platform/3ds/onepage.c, and the check @one_page).

   The libraries write two words with one instruction (strd) into small records of theirs, also at addresses that 8 does not divide:
   libctru's linearMemAlign its record of a block (address and size, 12 bytes behind the start), the C library's _Balloc and __i2b
   their numbers. Over the end of a page the console looks both pages up; Azahar goes on in the real memory behind the first one, and
   the pages of the heap change places (joined.h). The size of a texture became the first word of a block that had nothing to do with
   it, which the collector took for a function: Battle Panic ended there in one run of 192 (Azahar, 64 MB, 2026-12-24).
   The files' records had the same fault (handles.h). So no block starts within the last bytes of a page and goes on in the next. */
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { ONE_PAGE = 4096, ONE_PAGE_START = 64 }; /* (the libraries' records are smaller; behind them come bytes and words) */

static inline int OnePage_crosses(const void *p, size_t size)
{
	const size_t left = ONE_PAGE - ((uintptr_t)p & (ONE_PAGE - 1));
	return left < ONE_PAGE_START && size > left;
}

/* p: what malloc gave for `size`. The block to use: p, or one at an address that ONE_PAGE_START divides. With no room for that one p
   stays: a block that may do harm in an emulator is better than none */
static inline void *OnePage_block(void *p, size_t size, void *(*aligned)(size_t align, size_t size), void (*give)(void *))
{
	if (p == NULL || !OnePage_crosses(p, size)) {
		return p;
	}
	void *q = aligned(ONE_PAGE_START, size);
	if (q == NULL) {
		return p;
	}
	give(p);
	return q;
}
