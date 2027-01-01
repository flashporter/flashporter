/* The large blocks of the whole program in pages (onepage.c, platform/common/pages_malloc.h) */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "../common/pages_system.h"

void Heap3ds_pages(const PagesSystem *sys); /* from now on */
void *Heap3ds_take(size_t bytes);           /* cleared; NULL: no page. For as3.h as3_gc_paged_alloc */
bool Heap3ds_room(size_t bytes);            /* would Heap3ds_take get one? */
bool Heap3ds_grow(void *p, size_t bytes);
bool Heap3ds_has(const void *p);
void Heap3ds_give(void *p);
size_t Heap3ds_open(void); /* free and in no hole: there, and between malloc's memory and the line */
size_t Heap3ds_held(void); /* in blocks there */
void Heap3ds_say(char *line, size_t n); /* a line for runtime.log */
