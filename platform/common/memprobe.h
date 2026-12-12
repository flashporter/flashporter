/* THE LARGEST BLOCK AN ALLOCATOR GIVES NOW (runtime.log). "Free 9 MB" says nothing when no piece of 2 MB is left: the
   free memory can be cut into holes too small for the block asked (fragmentation). Level Up!'s song asked for 6 MB
   with 46 MB free, Snailiad's world for 2960 KB in a 64 MB console: the logs gave the total only, for the linear
   memory and the video memory. Found by trying: halfway between the size given last and the size refused last, each
   block given back at once. A first-fit allocator (libctru's linear and VRAM heaps) gives every smaller size when it
   gives one, so the answer is exact to `grain` in about log2(upTo / grain) tries.
   Only where nothing else allocates from the same memory meanwhile: a block taken by the search is gone for that
   moment (the sound reader thread takes linear memory: the linear search runs when an allocation has failed). */
#ifndef PLATFORM_COMMON_MEMPROBE_H
#define PLATFORM_COMMON_MEMPROBE_H

#include <stddef.h>

static inline size_t Mem_largest(void *(*take)(size_t bytes), void (*give)(void *block), size_t upTo, size_t grain)
{
	size_t given = 0, refused = upTo + 1;
	if (grain == 0) {
		grain = 1;
	}
	while (refused - given > grain) {
		size_t mid = given + (refused - given) / 2;
		void *block = take(mid);
		if (block != NULL) {
			give(block);
			given = mid;
		} else {
			refused = mid;
		}
	}
	return given;
}

#endif
