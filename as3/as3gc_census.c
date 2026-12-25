/* The collector's census (as3_gc_census) and heap map kinds (as3_gc_memory_kind): split out of
   as3gc.c (2026-12-08). */
#include "as3.h"
#include "as3rt.h"
#include "as3gc_internal.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

/* ---- census: what the live heap is made of (diagnosis; PC FLASH_CENSUS=1, at the end of a run) ------
   Every live block after a collection, grouped by the class of the object in it (its first word), else
   by the runtime kind (Array, Dictionary, XML...), else (-DAS3_ALLOC_STATS builds) by the source line
   that made it. For each group: blocks, bytes asked, bytes taken (header, slot rounding, malloc's own).
   Then, for the classes that take most, how their objects are made: the fields by kind, from the
   reflection tables (a = Any, 16 bytes; n = Number, 8; s/o/p/q/r = a pointer; i/u/b = 4 or 1). */
typedef struct CensusRow {
	const void *key; /* a class, or a site number + 1 (stats builds), or a fixed name */
	const char *name;
	uint32_t count;
	size_t asked, taken;
} CensusRow;

static int census_by_taken(const void *a, const void *b)
{
	const CensusRow *x = a, *y = b;
	return x->taken < y->taken ? 1 : x->taken > y->taken ? -1 : 0;
}

static const As3ClassInfo *class_info(const void *klass)
{
	for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL; ci++)
		if (ci->klass == klass) {
			return ci;
		}
	return NULL;
}

static size_t field_bytes(char type, uint16_t size)
{
	switch (type) {
	case 'i': case 'u': return 4;
	case 'b': return 1;
	case 'n': return 8;
	case 'a': return 16;
	case 'P': return 16;
	case 'R': return 32;
	case 'M': case 'T': case 'v': return size;
	default: return sizeof(void *);
	}
}

void as3_gc_census(void *out)
{
	FILE *f = out ? (FILE *)out : stderr;
	const As3Class *known[] = {&As3List_class, &As3Dict_class, &As3Xml_class, &As3Closure_class, &As3Bytes_class};
	as3_gc_collect();
#ifdef GC_POOL
	finish_sweep();
#endif
	/* the blocks are walked where they are (no list of them: on the 3DS there is no room for one) */
	uint32_t most = 4096;
	CensusRow *rows = NULL;
	while (rows == NULL && most >= 256) { /* (with memory short there was no room for the table, and nothing was said) */
		if ((rows = calloc(most, sizeof *rows)) == NULL) {
			most /= 2;
		}
	}
	if (rows == NULL) {
		fprintf(f, "census: no room for its table\n");
		return;
	}
	uint32_t rowCount = 0, n = 0;
	size_t totalAsked = 0, totalTaken = 0;
	uint32_t bigNext = 0, chunkNext = 0, slotNext = 0;
	for (;;) {
		GcHeader *h = NULL;
		if (bigNext < blockCount) {
			h = BLOCK(bigNext), bigNext++;
		}
#ifdef GC_POOL
		while (h == NULL && chunkNext < chunkCount) {
			Chunk *c = chunks[chunkNext];
			if (slotNext >= c->slots) {
				chunkNext++, slotNext = 0;
				continue;
			}
			GcHeader *t = (GcHeader *)(c->data + (size_t)slotNext++ * c->slot);
			if (t->flags & GC_SLOT_LIVE) {
				h = t;
			}
		}
#endif
		if (h == NULL) {
			break;
		}
		n++;
		size_t taken;
#ifdef GC_POOL
		if (h->flags & GC_SMALL) {
			taken = classSize[(h->flags & CLASS_MASK) >> CLASS_SHIFT];
		} else
#endif
		{
			taken = BIGX + HDR + h->size + TAIL + 8; /* + malloc's own word or two */
		}
		const void *key = NULL;
		const char *name = NULL;
		const void *first = h->size >= sizeof(void *) && !(h->flags & AS3_GC_ATOMIC) ? *(const void *const *)payload(h) : NULL;
		if (first != NULL) {
			for (int k = 0; As3_classTable[k] != NULL && key == NULL; k++)
				if (As3_classTable[k] == first) {
					key = first, name = As3_classTable[k]->name;
				}
			for (unsigned k = 0; k < sizeof known / sizeof known[0] && key == NULL; k++)
				if (known[k] == first) {
					key = first, name = known[k] == &As3List_class ? "Array (the object)" : known[k]->name;
				}
			if (key == NULL) {
				const As3ClassInfo *ci = class_info(first);
				if (ci != NULL) {
					key = first, name = ci->klass->name;
				}
			}
		}
		if (key == NULL && first != NULL && (h->flags & AS3_GC_OBJ)) { /* (a class of the runtime: BitmapData) */
			key = first, name = ((const As3Class *)first)->name;
		}
		if (key == NULL) {
			if (h->flags & AS3_GC_ANYS) {
				key = (const void *)1, name = "Array items (boxed values, 8 bytes each)";
			} else {
#ifdef AS3_ALLOC_STATS
				key = (const void *)(uintptr_t)(16u + h->site);
				name = as3_alloc_site_name(h->site);
#else
				/* (by size: what they are can often be told from it) */
				static const char *const kinds[2][5] = {
					{"other blocks with pointers, <= 16 bytes", "other blocks with pointers, <= 64", "other blocks with pointers, <= 256", "other blocks with pointers, <= 2048", "other blocks with pointers, larger"},
					{"data without pointers (strings, pixels...), <= 16 bytes", "data without pointers, <= 64", "data without pointers, <= 256", "data without pointers, <= 2048", "data without pointers, larger"},
				};
				const int by = h->size <= 16 ? 0 : h->size <= 64 ? 1 : h->size <= 256 ? 2 : h->size <= 2048 ? 3 : 4;
				name = kinds[(h->flags & AS3_GC_ATOMIC) != 0][by];
				key = name;
#endif
			}
		}
		uint32_t r = 0;
		while (r < rowCount && rows[r].key != key)
			r++;
		if (r == rowCount) {
			if (rowCount == most) {
				totalAsked += h->size;
				totalTaken += taken;
				continue;
			}
			rows[rowCount].key = key, rows[rowCount].name = name;
			rowCount++;
		}
		rows[r].count++;
		rows[r].asked += h->size;
		rows[r].taken += taken;
		totalAsked += h->size;
		totalTaken += taken;
	}
	qsort(rows, rowCount, sizeof *rows, census_by_taken);
	fprintf(f, "census: %lu live blocks, %lu KB asked, %lu KB taken (headers, rounding, malloc)\n", (unsigned long)n,
		(unsigned long)(totalAsked / 1024), (unsigned long)(totalTaken / 1024));
	fprintf(f, "  %8s %10s %10s %7s  %s\n", "blocks", "KB asked", "KB taken", "each", "what");
	for (uint32_t r = 0; r < rowCount && r < 45; r++)
		fprintf(f, "  %8lu %10lu %10lu %7lu  %s\n", (unsigned long)rows[r].count, (unsigned long)(rows[r].asked / 1024),
			(unsigned long)(rows[r].taken / 1024), (unsigned long)(rows[r].asked / rows[r].count), rows[r].name);
	/* how the biggest classes' objects are made */
	fprintf(f, "census: the fields of the classes that take most (all their fields, inherited ones too)\n");
	int shown = 0;
	for (uint32_t r = 0; r < rowCount && shown < 14; r++) {
		const As3ClassInfo *ci = class_info(rows[r].key);
		if (ci == NULL) {
			continue;
		}
		shown++;
		size_t byKind[6] = {0}; /* any, number, pointer, int/bool, struct, other */
		uint32_t cntKind[6] = {0};
		for (const As3Class *k = ci->klass; k != NULL; k = k->super) {
			const As3ClassInfo *kc = class_info(k);
			for (uint32_t fi = 0; kc != NULL && fi < kc->fieldCount; fi++) {
				const As3FieldInfo *fd = &kc->fields[fi];
				if (fd->address != NULL) {
					continue; /* static */
				}
				int kind = fd->type == 'a' ? 0 : fd->type == 'n' ? 1 :
					(fd->type == 's' || fd->type == 'o' || fd->type == 'p' || fd->type == 'q' || fd->type == 'm' || fd->type == 't' || fd->type == 'r' || fd->type == 'K') ? 2 :
					(fd->type == 'i' || fd->type == 'u' || fd->type == 'b') ? 3 : (fd->type == 'P' || fd->type == 'R' || fd->type == 'v') ? 4 : 5;
				byKind[kind] += field_bytes(fd->type, fd->size);
				cntKind[kind]++;
			}
		}
		fprintf(f, "  %-28s %6lu objects of %4lu bytes: Any %lu (%lu B), Number %lu (%lu B), pointer %lu (%lu B), int/bool %lu (%lu B), struct %lu (%lu B), other %lu\n",
			ci->klass->name, (unsigned long)rows[r].count, (unsigned long)(rows[r].asked / rows[r].count),
			(unsigned long)cntKind[0], (unsigned long)byKind[0], (unsigned long)cntKind[1], (unsigned long)byKind[1],
			(unsigned long)cntKind[2], (unsigned long)byKind[2], (unsigned long)cntKind[3], (unsigned long)byKind[3],
			(unsigned long)cntKind[4], (unsigned long)byKind[4], (unsigned long)cntKind[5]);
	}
	free(rows);
}

/* diagnosis (the platform's heap map at an OUT OF MEMORY, as3.h): what the malloc'd memory [p, p + n)
   holds: 'P' a pool superblock (or lone chunk), 'B' a large block, '?' neither (the program's own C
   memory: textures' records, sound, the collector's tables) */
char as3_gc_memory_kind(const void *p, size_t n)
{
	uintptr_t lo = (uintptr_t)p, hi = lo + n;
#ifdef GC_POOL
	for (uint32_t i = 0; i < superCount; i++) {
		uintptr_t b = (uintptr_t)supers[i].base;
		if (b < hi && b + SUPER_SIZE(supers[i]) > lo) {
			return 'P';
		}
	}
#endif
	for (uint32_t i = 0; i < blockCount; i++) {
		uintptr_t b = (uintptr_t)big_of(BLOCK(i)), e = (uintptr_t)payload(BLOCK(i)) + BLOCK(i)->size;
		if (b < hi && e > lo) {
			return 'B';
		}
	}
	return '?';
}

#ifndef GC_POOL
/* no pool (the check builds, the address sanitizer): no superblocks, so no region; malloc keeps the whole heap */
void as3_gc_heap_region(char *top, char **mallocLimit, char *(*mallocTop)(void))
{
	(void)top, (void)mallocLimit, (void)mallocTop;
}

size_t as3_gc_region_bytes(void)
{
	return 0;
}

size_t as3_gc_region_free_bytes(void)
{
	return 0;
}
#endif
