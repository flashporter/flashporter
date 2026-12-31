/* The time the game's thread spends with the sounds is counted (runtime.log's slow frames name it): each public call once, also
   when one runs inside another, and the guard's turns not at all. */
#include "media3ds.h"

static void silence(void *from, uint32_t first, int16_t *out, uint32_t samples)
{
	(void)from, (void)first;
	memset(out, 0, samples * sizeof *out);
}

int main(void)
{
	int wrong = 0;
	Number ms = 0;
	tickStep = SYSCLOCK_ARM11 / 1000; /* each look at the clock is a millisecond later */
	int sound = FlashMediaBackend_fromPcm(silence, NULL, 100, 1, 1000, &ms);
	if (Media3ds_frameCalls != 1 || Media3ds_frameUs < 900) {
		printf("a load: %u calls, %u us\n", (unsigned)Media3ds_frameCalls, (unsigned)Media3ds_frameUs);
		wrong++;
	}
	uint64_t us = Media3ds_frameUs;
	FlashMediaBackend_stop(FlashMediaBackend_play(sound, 0, 1, 1, 0));
	if (Media3ds_frameCalls != 3 || Media3ds_frameUs <= us) {
		printf("a load, a start and a stop: %u calls\n", (unsigned)Media3ds_frameCalls);
		wrong++;
	}
	game_lock();
	Media3ds_giveOne(); /* room made inside a load */
	game_unlock();
	if (Media3ds_frameCalls != 4 || gameDepth != 0) {
		printf("a call inside a call: %u calls, depth %d\n", (unsigned)Media3ds_frameCalls, gameDepth);
		wrong++;
	}
	us = Media3ds_frameUs;
	media_lock(); /* as the guard */
	media_unlock();
	if (Media3ds_frameCalls != 4 || Media3ds_frameUs != us) {
		printf("the guard's turn was counted\n");
		wrong++;
	}
	return wrong != 0;
}
