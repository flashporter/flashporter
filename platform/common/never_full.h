/* THE CONSOLE'S LINEAR AND VIDEO MEMORY NEVER GET WHOLLY FULL (platform/flash/main_3ds.c, and the check @never_full).

   libctru sets its two allocators up at the first call, and takes "no free place in my list" for "not set up yet" (linearMemAlign;
   vramMemAlignAt looks at bank A alone). So when the last free byte was given out, the next call declared all of the memory free again:
   textures, the collector's blocks and the screens' own pictures were given out a second time and written over each other.
   Waterlollies stopped or ended in 6 of 30 runs so, each time at another place (Azahar, 64 MB, 2026-12-25).

   16 bytes are taken once and never given back. All other blocks begin at a multiple of 128 bytes, so the 112 bytes behind these
   are a free place that nobody can take, and the list is never empty. */
#pragma once
#include <stddef.h>

#define NEVER_FULL_BYTES 16u
static inline void NeverFull_hold(void *(*take)(size_t size, size_t align))
{
	(void)take(NEVER_FULL_BYTES, NEVER_FULL_BYTES);
}
