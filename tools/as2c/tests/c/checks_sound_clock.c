/* a recorded play on the console: where a sound is and when it ends come from the game's clock, as on the PC (SoundBackend_byGameClock).
   ImmorTall draws a random number when its music comes to its end: the same recording went another way in Azahar than on the PC from
   frame 3600 on, because the sound chip was some frames before or after (2026-12-24). Here the backend's voice is gone early. */
#include "../../../../flash/media.h"
#include "../../../../flash/sound_backend.h"

static int check_sound_clock(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	const int32_t was = As3_fixedClockMs;
	char got[200];
	int n = 0;
	static AS3_PLAIN int16_t samples[22050]; /* one second */
	As3Bytes *b = As3Bytes_new();
	for (int i = 0; i < 22050; i++) {
		As3Bytes_writeShort(b, samples[i]);
	}
	As3_fixedClockMs = 5000;
	SoundBackend_byGameClock = true;
	int32_t sound = SoundBackend_fromBytes(b, 0, b->length, 16, 1, 22050);
	int32_t voice = SoundBackend_play(sound, 200, 1, 1, 0); /* twice, from 200 ms on */
	FlashMediaBackend_stop(voice); /* the chip is through with it */
	const int32_t at[] = {5000, 5500, 5900, 6799, 6800};
	for (int i = 0; i < 5; i++) {
		As3_fixedClockMs = at[i];
		n += snprintf(got + n, sizeof got - (size_t)n, " %d%s", (int)(SoundBackend_position(voice) + 0.5), SoundBackend_finished(voice) ? "e" : "");
	}
	SoundBackend_stop(voice);
	snprintf(got + n, sizeof got - (size_t)n, " stopped %d%s", (int)SoundBackend_position(voice), SoundBackend_finished(voice) ? "e" : "");
	SoundBackend_byGameClock = false;
	As3_fixedClockMs = was;
	const bool ok = strcmp(got, " 200 700 100 999 0e stopped 0e") == 0;
	printf("%s%s\n", ok ? "ok" : "wrong:", ok ? "" : got);
	return ok ? 0 : 1;
}
