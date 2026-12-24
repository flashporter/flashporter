/* The DSP reads a buffer from the multiple of 4 at or below its address. A sample is 2 bytes: a buffer that begins 2 bytes
   past one plays a sample too many at its start (a stereo sound's second channel: the first channel's last one). */
#include "media3ds.h"

static void counting(void *from, uint32_t first, int16_t *out, uint32_t samples)
{
	int channels = *(int *)from;
	for (uint32_t i = 0; i < samples; i++) {
		for (int c = 0; c < channels; c++) {
			*out++ = (int16_t)((c + 1) * 1000 + (int)(first + i));
		}
	}
}

int main(void)
{
	int wrong = 0;
	for (int channels = 1; channels <= 2; channels++) {
		for (uint32_t samples = 20; samples <= 23; samples++) {
			for (int startMs = 0; startMs <= 3; startMs++) { /* 1000 Hz: a sample a millisecond */
				Number ms = 0;
				int sound = FlashMediaBackend_fromPcm(counting, &channels, samples, channels, 1000, &ms);
				int voice = FlashMediaBackend_play(sound, startMs, 1, 1, 0);
				if (sound < 0 || voice < 0) {
					printf("%d channels, %u samples: not played\n", channels, (unsigned)samples);
					return 1;
				}
				uint32_t first[2] = {0, 0};
				for (int c = 0; c < channels; c++) {
					const ndspWaveBuf *b = told[voices[voice % MAX_VOICES].chn[c]].queued[0];
					uintptr_t at = (uintptr_t)b->data_vaddr;
					const int16_t *read = (const int16_t *)(at & ~(uintptr_t)3); /* where the DSP reads */
					first[c] = (uint32_t)(read[0] - (c + 1) * 1000);
					if (first[c] + b->nsamples != samples || first[c] > (uint32_t)startMs || first[c] + 1 < (uint32_t)startMs) {
						printf("%d channels, %u samples from %d ms: channel %d plays %u samples from sample %d (value %d)\n", channels,
							(unsigned)samples, startMs, c, (unsigned)b->nsamples, (int)first[c], read[0]);
						wrong++;
					}
				}
				FlashMediaBackend_stop(voice);
			}
		}
	}
	return wrong != 0;
}
