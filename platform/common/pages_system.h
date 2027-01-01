/* What the heap of pages (pages.h) needs of the system: the platform fills it in */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct PagesSystem {
	bool (*unmap)(uintptr_t at, size_t bytes); /* the pages go back to the system */
	bool (*map)(uintptr_t at, size_t bytes);   /* pages of the system at this address, with anything in them */
	uintptr_t from, to;                        /* the addresses for blocks (whole pages) */
	uintptr_t there;                           /* memory lies in [from, there) at the start */
	char **line;                               /* malloc's memory may grow up to here (whole pages, `from` at most) */
	char *(*end)(void);                        /* and ends here now */
} PagesSystem;
