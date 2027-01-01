/* What the GPU still has to do, for the two moments when the program itself stands still (platform/flash/main_3ds.c). Both ideas are
   CitroGX's (EstebanPdN, 2026): the wait before the console sleeps, and a report that names the GPU when it is the one that stopped. */
#ifndef FLASHPORTER_GPUWAIT_H
#define FLASHPORTER_GPUWAIT_H
#include <stdio.h>

/* jobs handed to the GPU that it has not finished. A queue that is being filled has more entries, not handed over yet */
static inline int GpuWait_open(const gxCmdQueue_s *q)
{
	return q->curEntry > q->lastEntry ? q->curEntry - q->lastEntry : 0;
}

/* the problem line of a game that stands still. A list that the GPU does not finish stops it for good, without a message: the next
   C3D_FrameBegin waits for ever, and the log read like a loop in the game */
static inline void GpuWait_stuckLine(char *out, size_t size, const gxCmdQueue_s *q, int seconds, unsigned long frame)
{
	int n = snprintf(out, size, "no new frame for %d s after frame %lu", seconds, frame);
	if (GpuWait_open(q) > 0 && n > 0 && (size_t)n < size) {
		snprintf(out + n, size - (size_t)n, "; THE GPU STANDS STILL: job %u of %u is not finished", q->lastEntry + 1u, (unsigned)q->numEntries);
	}
}
#endif
