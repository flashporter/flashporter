/* ROOM IN ONE PIECE IN VIDEO MEMORY (included by platform/3ds/gpu.c and the check @vram_shift).

   Video memory is two banks of 3 MB and no block spans both. Small targets in the middle of a bank cut it in two: Death vs Monstars had
   4.9 MB free and a scene of 0.5 MB in the middle of bank A, Relic of War 4.1 MB free and its small layers in the middle of bank B.
   The canvas was refused in every frame, drawn on the CPU and uploaded: half the speed (Azahar, 2026-12-24). So the targets move into
   bank B until the canvas fits, and when that did not help, all of them into bank A. (Only the first way was there at first.)
   Which bank it is that gets free does not matter: what else lies there (the screens, textures) cannot move. What found no room in the
   other bank goes towards the start of its own (Waterlollies, 2026-12-25: three layers of 256 KB in the middle of bank A, room for two of
   them in bank B; its canvas was drawn on the CPU for a whole scene, 21 -> 5 fps). */
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct VramShift {
	int count;                                   /* targets */
	bool (*move)(void *with, int target, int bank); /* 0: A, 1: B, 2: nearer to the start of its own; false: it is there already or found no room */
	bool (*fits)(void *with);                    /* is there room now */
	void *with;
} VramShift;

/* MAY A TEXTURE STAY IN VIDEO MEMORY: so much must be left for the canvases and the right eye. In all, not in one piece: a canvas takes
   the textures' room back (sink_free) and moves the targets. Asked in one piece, a bank cut by the screens and the scene kept 2.5 MB
   empty (the largest piece 930 KB of the 1024) while linear memory was full and the sheets were sent again and again, 300 KB a frame:
   Hack Slash Crawl, 28 -> 20 fps (Azahar, 64 MB, 2026-12-24) */
static inline bool VramSink_may(size_t freeAfter, size_t leave)
{
	return freeAfter >= leave;
}

static bool VramShift_run(const VramShift *s)
{
	for (int bank = 1; bank >= 0; bank--) {
		for (int i = 0; i < s->count; i++) {
			if (s->move(s->with, i, bank) && s->fits(s->with)) {
				return true;
			}
		}
		/* (one that moved makes a place for those behind it: again, each at most once for every other) */
		bool moved = true;
		for (int round = 0; moved && round < s->count; round++) {
			moved = false;
			for (int i = 0; i < s->count; i++) {
				if (s->move(s->with, i, 2)) {
					if (s->fits(s->with)) {
						return true;
					}
					moved = true;
				}
			}
		}
	}
	return false;
}
