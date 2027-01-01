/* THE GAME NEVER WAITS FOR A SOUND'S FILE. play() opened the file and read the decoder states and the first second of the sound on the game's
   thread, and a stop waited for a read that went on: one sound held Anodyne for 0.6 and 1.4 s (Azahar, 2026-12-31), its scene's opening for
   6.2 s on a real New 3DS. Here the reader is the case itself (reader_step): every file call made meanwhile by a call of the game is counted. */
#include <stdio.h>
#include <stdlib.h>
static int asGame, fileCalls;
static FILE *case_fopen(const char *path, const char *mode)
{
	fileCalls += asGame;
	return fopen(path, mode);
}
static size_t case_fread(void *to, size_t size, size_t n, FILE *f)
{
	fileCalls += asGame;
	return fread(to, size, n, f);
}
static int case_fseek(FILE *f, long at, int from)
{
	fileCalls += asGame;
	return fseek(f, at, from);
}
#define MEDIA3DS_READER_IS_THE_CASE
#include <3ds.h>
#define fopen case_fopen
#define fread case_fread
#define fseek case_fseek
#include "media3ds.h"
#undef fopen
#undef fread
#undef fseek

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

/* a .pcm file of so many samples (load_now reads a small one whole when it is made known: this one is larger) */
static void pcm(const char *name, uint32_t samples)
{
	FILE *f = fopen(name, "wb");
	for (uint32_t i = 0; i < samples; i++) {
		const int16_t v = (int16_t)(i % 1000);
		fwrite(&v, 2, 1, f);
	}
	fclose(f);
}

/* a short stereo .dsp: header, coefficients, two saved states and 100 frames a channel */
static void dsp(const char *name)
{
	uint8_t h[32 + 64 + 32 + 1600] = {0};
	const uint32_t v[7] = {1, 22050, 1400, 2, 64, 2, 800}; /* version, rate, samples, channels, frames a state, states, bytes a channel */
	memcpy(h, "DSPA", 4);
	for (int i = 0; i < 7; i++) {
		put32(h + 4 + 4 * i, v[i]);
	}
	for (int i = 0; i < 1600; i++) {
		h[128 + i] = (uint8_t)(i / 8);
	}
	FILE *f = fopen(name, "wb");
	fwrite(h, 1, sizeof h, f);
	fclose(f);
}

static int wrong;
#define CHECK(what, ...) do { if (!(what)) { printf(__VA_ARGS__), printf("\n"), wrong++; } } while (0)
#define GAME(call) (asGame = 1, call, asGame = 0)

int main(void)
{
	Number ms = 0;
	pcm("long.pcm", 400000), pcm("other.pcm", 400000);
	const int sound = FlashMediaBackend_load("long", &ms), other = FlashMediaBackend_load("other", &ms);
	CHECK(sound >= 0 && other >= 0 && ms > 18000, "the files are not known: %d, %d, %g ms", sound, other, ms);
	int voice = -1;
	fileCalls = 0;
	GAME(voice = FlashMediaBackend_play(sound, 0, 0, 1, 0));
	CHECK(voice >= 0 && fileCalls == 0, "a start: voice %d, %d file calls of the game", voice, fileCalls);
	bool over = true;
	GAME(over = FlashMediaBackend_finished(voice));
	CHECK(!over && fileCalls == 0, "a sound that is still read is over: %d, %d file calls", over, fileCalls);
	const int channel = voices[slot_of_handle(voice)].chn[0];
	CHECK(told[channel].added == 0, "something was played before it was read");
	int steps = 0;
	while (steps < 10 && reader_step()) {
		steps++;
	}
	CHECK(told[channel].added == 2 && !paused[channel], "read: %d parts with the DSP, paused %d", told[channel].added, paused[channel]);
	CHECK(told[channel].queued[0] != NULL && ((const int16_t *)told[channel].queued[0]->data_vaddr)[5] == 5, "the first part is not the sound's first");
	/* the DSP is through with the first part: the next is asked for, in its order */
	told[channel].queued[0]->status = NDSP_WBUF_DONE;
	GAME(over = FlashMediaBackend_finished(voice));
	CHECK(!over && fileCalls == 0, "the next part: %d file calls of the game", fileCalls);
	/* ... and with the second before the reader came: the third part goes to the DSP before the fourth */
	told[channel].queued[1]->status = NDSP_WBUF_DONE;
	GAME(over = FlashMediaBackend_finished(voice));
	CHECK(!over, "over, while two parts are read");
	while (reader_step()) {
	}
	CHECK(told[channel].added == 4 && ((const int16_t *)told[channel].queued[0]->data_vaddr)[0] == 2 * PCM_CHUNK % 1000 &&
		((const int16_t *)told[channel].queued[1]->data_vaddr)[0] == 3 * PCM_CHUNK % 1000, "the parts came in another order");
	/* the second slot is free first, then the first: its part is the older one and goes first */
	told[channel].queued[0]->status = NDSP_WBUF_DONE;
	(void)FlashMediaBackend_finished(voice);
	while (reader_step()) {
	}
	told[channel].queued[1]->status = NDSP_WBUF_DONE;
	(void)FlashMediaBackend_finished(voice);
	told[channel].queued[0]->status = NDSP_WBUF_DONE;
	(void)FlashMediaBackend_finished(voice);
	reader_step();
	CHECK(((const int16_t *)told[channel].queued[1]->data_vaddr)[0] == 5 * PCM_CHUNK % 1000, "the younger part was read first");
	while (reader_step()) {
	}
	/* stopped while the reader is at it: nobody waits, its place is free only when the reader is through */
	const int slot = slot_of_handle(voice);
	told[channel].queued[0]->status = NDSP_WBUF_DONE;
	(void)FlashMediaBackend_finished(voice);
	voices[slot].io[0] = READ_BUSY;
	sleeps = 0;
	GAME(FlashMediaBackend_stop(voice));
	CHECK(sleeps == 0 && fileCalls == 0, "a stop waited %d times", sleeps);
	int next = -1;
	GAME(next = FlashMediaBackend_play(other, 0, 0, 1, 0));
	CHECK(next >= 0 && slot_of_handle(next) != slot, "the place of a file that is still read was taken");
	reader_through(slot, 0);
	CHECK(!voice_busy(&voices[slot]) && voices[slot].file == NULL, "its file is still open");
	while (reader_step()) {
	}
	CHECK(told[voices[slot_of_handle(next)].chn[0]].added == 2, "the other sound did not start");
	/* a start in a frame that is made ahead of the screen: heard when that frame is shown, or when it is read, whatever comes later */
	Media3ds_lead(true, 7);
	int first = FlashMediaBackend_play(sound, 0, 0, 1, 0), second = -1;
	while (reader_step()) {
	}
	CHECK(paused[voices[slot_of_handle(first)].chn[0]], "heard before its frame was shown");
	Media3ds_shown(7);
	CHECK(!paused[voices[slot_of_handle(first)].chn[0]], "not heard with its frame");
	Media3ds_lead(true, 8);
	second = FlashMediaBackend_play(sound, 0, 0, 1, 0);
	Media3ds_shown(8);
	CHECK(told[voices[slot_of_handle(second)].chn[0]].added == 0, "a sound without its file");
	while (reader_step()) {
	}
	CHECK(!paused[voices[slot_of_handle(second)].chn[0]] && told[voices[slot_of_handle(second)].chn[0]].added == 2, "its frame was shown before it was read: never heard");
	/* a short one that is kept whole: played twice before it is read, read once, heard twice; a third time at once */
	Media3ds_lead(false, 0);
	dsp("short.dsp");
	const int small = FlashMediaBackend_load("short", &ms);
	int twice[3] = {-1, -1, -1};
	fileCalls = 0;
	GAME(twice[0] = FlashMediaBackend_play(small, 0, 0, 1, 0));
	GAME(twice[1] = FlashMediaBackend_play(small, 0, 0, 1, 0));
	GAME(over = FlashMediaBackend_finished(twice[0]));
	CHECK(twice[0] >= 0 && twice[1] >= 0 && !over && fileCalls == 0, "a sound that is not read yet: %d, %d, over %d, %d file calls", twice[0], twice[1], over, fileCalls);
	for (steps = 0; steps < 10 && reader_step(); steps++) {
	}
	CHECK(steps == 1, "read %d times", steps);
	GAME(twice[2] = FlashMediaBackend_play(small, 0, 0, 1, 0));
	for (int k = 0; k < 3; k++) {
		const Voice *vo = &voices[slot_of_handle(twice[k])];
		CHECK(vo->nch == 2 && told[vo->chn[0]].added == 1 && told[vo->chn[1]].added == 1 && !paused[vo->chn[0]] && !paused[vo->chn[1]], "play %d of the short one is not heard", k);
	}
	/* a file that is not there any more: over, not for ever silent */
	dsp("gone.dsp");
	const int gone = FlashMediaBackend_load("gone", &ms);
	remove("gone.dsp");
	const int lost = FlashMediaBackend_play(gone, 0, 0, 1, 0);
	while (reader_step()) {
	}
	CHECK(FlashMediaBackend_finished(lost), "a sound without a file goes on for ever");
	remove("short.dsp");
	remove("long.pcm"), remove("other.pcm");
	return wrong != 0;
}
