/* ROOM IN VIDEO MEMORY THAT WAS SAID YES TO. A bitmap becomes a GPU surface while the game's frame is recorded, when there is room for
 * it (Gpu_surfaceRoom); the surface itself is made when that frame is drawn. The block found for the answer was given back at
 * once, so two surfaces of one frame were promised the same hole: the second could not be made, and what was drawn into it was
 * missing for that frame (Waterlollies' first logo at frame 100: 64, 64 and 48 KB with holes of 88 and 53 KB, Azahar 64 MB,
 * 2026-12-31). So the block is kept until the frame is drawn, or its surface is made.
 *
 * No calls of the console here: how a block is taken and freed is the platform's. */
#ifndef VRAMPROMISE_H
#define VRAMPROMISE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifndef VRAM_PROMISES /* PORT_CFLAGS=-DVRAM_PROMISES=1: next to none is kept, to compare */
#define VRAM_PROMISES 16 /* more in one frame: the later ones are not kept, as before */
#endif

typedef struct VramPromises {
	struct { void *block; uint32_t bytes; } of[VRAM_PROMISES];
	int count;
} VramPromises;

/* the block found for a yes. False: no place in the table, the caller frees it */
static inline bool VramPromises_keep(VramPromises *p, void *block, uint32_t bytes)
{
	if (p->count >= VRAM_PROMISES) {
		return false;
	}
	p->of[p->count].block = block, p->of[p->count].bytes = bytes;
	p->count++;
	return true;
}

/* a surface of this size is made now: the block kept for one is free for it. False: none was */
static inline bool VramPromises_give(VramPromises *p, uint32_t bytes, void (*freeBlock)(void *))
{
	for (int i = 0; i < p->count; i++) {
		if (p->of[i].bytes == bytes) {
			freeBlock(p->of[i].block);
			p->of[i] = p->of[--p->count];
			return true;
		}
	}
	return false;
}

/* all of them: the frame is drawn, or a surface that must exist finds no room. How many there were */
static inline int VramPromises_drop(VramPromises *p, void (*freeBlock)(void *))
{
	const int n = p->count;
	for (int i = 0; i < n; i++) {
		freeBlock(p->of[i].block);
	}
	p->count = 0;
	return n;
}
#endif
