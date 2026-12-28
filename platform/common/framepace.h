/* Time between submissions of consecutive Flash frames. The 60 Hz
   refresh loop may present an old image repeatedly between two calls.
   Keep every interval, including the ones missing from the slow log. */
#ifndef FLASH_FRAMEPACE_H
#define FLASH_FRAMEPACE_H
#include <stdbool.h>
#include <stdint.h>

enum { FRAME_PACE_SAMPLES = 60 };
typedef struct {
	uint64_t previous;
	uint32_t ms[FRAME_PACE_SAMPLES];
	unsigned count;
	bool started;
} FramePace;

/* At 25 fps even an ordinary frame can use a slow-log slot. Keep
   the breakdown for a long stall even late in a busy window. */
static inline bool FramePace_detail(uint64_t workMs, unsigned lines)
{
	return workMs >= 100 || (workMs >= 34 && lines < 20);
}

/* A zero entry is a discontinuity (startup, capture, suspend, or a
   reset of the wall clock). Such entries never count as fast frames. */
static inline void FramePace_add(FramePace *p, uint64_t now, bool interrupted)
{
	uint64_t gap = p->started && !interrupted && now > p->previous ? now - p->previous : 0;
	p->previous = now;
	p->started = true;
	if (p->count < FRAME_PACE_SAMPLES) {
		p->ms[p->count++] = gap > UINT32_MAX ? UINT32_MAX : (uint32_t)gap;
	}
}
#endif
