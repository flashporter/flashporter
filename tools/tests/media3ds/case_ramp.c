/* The DSP goes from one volume to the next over a DSP frame (160 samples), by the difference of the two as a signed 16-bit
   number with 15 bits after the point: a rise of 1.0 is -1.0 there, and the ramp goes from 2.0 down to 1.0. */
#include "media3ds.h"

static void silence(void *from, uint32_t first, int16_t *out, uint32_t samples)
{
	(void)from, (void)first;
	memset(out, 0, samples * sizeof *out);
}

/* the largest volume on the way from one mix to the other */
static double loudest(float from, float to)
{
	uint16_t a = (uint16_t)(from * 32768), b = (uint16_t)(to * 32768);
	int32_t step = (int16_t)(uint16_t)(b - a);
	double most = 0;
	for (int i = 0; i < 160; i++) {
		uint32_t now = (((uint32_t)a << 16) + (uint32_t)(step * 409 * i)) >> 16;
		most = now / 32768.0 > most ? now / 32768.0 : most;
	}
	return most;
}

int main(void)
{
	static const struct { Number volume, pan; } way[] = {{0, 0}, {1, 0}, {0, 0}, {1, -1}, {1, 1}, {1, -1}, {0.5, 0}, {1, 0}, {0, 0}};
	int wrong = 0;
	Number ms;
	int sound = FlashMediaBackend_fromPcm(silence, NULL, 100, 1, 22050, &ms);
	int voice = FlashMediaBackend_play(sound, 0, 0, way[0].volume, way[0].pan);
	const DspTold *channel = &told[voices[voice % MAX_VOICES].chn[0]];
	for (size_t i = 1; i < sizeof way / sizeof way[0]; i++) {
		float before[2] = {channel->mix[0], channel->mix[1]};
		FlashMediaBackend_setTransform(voice, way[i].volume, way[i].pan);
		for (int side = 0; side < 2; side++) {
			float now = channel->mix[side];
			double most = loudest(before[side], now), wanted = way[i].volume * (way[i].pan * (side ? 1 : -1) < 0 ? 0 : 1);
			if (most > 1 || now > wanted + 0.0001 || now < wanted - 0.0001) {
				printf("side %d from %.5f to %.5f: as loud as %.2f on the way\n", side, before[side], now, most);
				wrong++;
			}
		}
	}
	return wrong != 0;
}
