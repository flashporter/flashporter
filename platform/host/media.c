/* Silent audio backend for host runs, with the 3DS backend's limits (platform/3ds/media.c): MAX_VOICES
   voices (a stereo .dsp takes two of the 24 NDSP channels), a sound lasts as long as its .dsp file says
   (or its .pcm file: 22050 Hz mono 16-bit) on the game's clock (getTimer),
   a voice is busy until it ends or is stopped, and a play without a free voice fails (-1). Before this
   sounds never ended here and voices were unlimited: the 3DS bug "every sound that ended kept its
   voice, after 24 no sound played" (2026-11-21) could not show on the PC. Running out of voices is
   written once to stderr. Plays are counted per embed name so scenario tests can observe FlxG.play /
   Sound.play calls.
   A host that plays the sounds aloud (the web build: platform/web/web_audio.c) sets the HostMedia_out functions: it is
   told of every sound and of what its voices do, and this file stays the clock (when a sound ends, its position). */
#include "../../flash/media.h"
#include "../../as3/as3rt.h"
#include <stdio.h>
#include <string.h>

#define MAX_HOST_SOUNDS 512
#define MAX_VOICES 24
#define RATE 22050
#define LOOP_FOREVER 9999

static char names[MAX_HOST_SOUNDS][96];
static Number lengths[MAX_HOST_SOUNDS]; /* ms */
static int channelsOf[MAX_HOST_SOUNDS]; /* 2: a stereo .dsp takes two of the 3DS's 24 NDSP channels */
static int plays[MAX_HOST_SOUNDS];
static int count;

/* the host that plays the sounds aloud (see above); NULL: silent. A sound: an embed name (read NULL; the host opens
   its .dsp or .pcm itself) or one the program made (read gives its samples, now). */
void (*HostMediaOut_sound)(int sound, const char *embedName, FlashPcmRead read, void *from, uint32_t samples, int channels,
	uint32_t rate);
void (*HostMediaOut_play)(int voice, int sound, Number startMs, int32_t loops, Number volume, Number pan);
void (*HostMediaOut_stop)(int voice);
void (*HostMediaOut_transform)(int voice, Number volume, Number pan);
void (*HostMediaOut_mix)(void); /* FlashMediaBackend_musicEnabled or masterVolume changed */
static struct {
	bool used;
	int sound;
	int32_t startMs;
	int32_t loops;
} voices[MAX_VOICES];

int FlashMediaBackend_load(const char *embedName, Number *lengthMs)
{
	for (int i = 0; i < count; i++)
		if (strcmp(names[i], embedName) == 0) {
			*lengthMs = lengths[i];
			return i;
		}
	if (count >= MAX_HOST_SOUNDS) {
		*lengthMs = 0;
		return -1;
	}
	snprintf(names[count], sizeof names[count], "%s", embedName);
	char path[512];
	const char *rel = embedName[0] == '/' ? embedName + 1 : embedName;
	Number ms = 0;
	/* a .dsp (translated games, tools/dspadpcm/dspenc.c): its header gives rate and samples */
	snprintf(path, sizeof path, "%s/%s.dsp", Embed_root, rel);
	FILE *f = fopen(path, "rb");
	if (f != NULL) {
		unsigned char h[32];
		if (fread(h, 1, 32, f) == 32 && memcmp(h, "DSPA", 4) == 0) {
			uint32_t rate = h[8] | h[9] << 8 | h[10] << 16 | (uint32_t)h[11] << 24;
			uint32_t samples = h[12] | h[13] << 8 | h[14] << 16 | (uint32_t)h[15] << 24;
			if (rate > 0) {
				ms = samples * 1000.0 / rate;
			}
			channelsOf[count] = h[16] == 2 ? 2 : 1;
		}
		fclose(f);
	} else {
		snprintf(path, sizeof path, "%s/%s.pcm", Embed_root, rel);
		f = fopen(path, "rb");
		if (f != NULL) {
			fseek(f, 0, SEEK_END);
			long size = ftell(f);
			fclose(f);
			ms = size > 0 ? size / 2 * 1000.0 / RATE : 0;
		}
	}
	/* a sound without its file still takes a moment (tests without converted audio) */
	lengths[count] = ms > 0 ? ms : 100;
	*lengthMs = lengths[count];
	if (HostMediaOut_sound != NULL) {
		HostMediaOut_sound(count, embedName, NULL, NULL, 0, 0, 0);
	}
	return count++;
}

/* every sound the program makes goes here too (platform/flash/host_main.c --songs) */
void (*HostMedia_made)(FlashPcmRead read, void *from, uint32_t samples, int channels, uint32_t rate);

int FlashMediaBackend_fromPcm(FlashPcmRead read, void *from, uint32_t samples, int channels, uint32_t rate, Number *lengthMs)
{
	if (HostMedia_made != NULL) {
		HostMedia_made(read, from, samples, channels, rate);
	}
	*lengthMs = samples * 1000.0 / rate;
	int id = 0; /* a made sound that plays no more is this one (on the 3DS its memory too) */
	for (; id < count; id++) {
		bool playing = strcmp(names[id], "(made)") != 0;
		for (int v = 0; v < MAX_VOICES && !playing; v++)
			playing = voices[v].used && voices[v].sound == id;
		if (!playing) {
			break;
		}
	}
	if (id >= MAX_HOST_SOUNDS) {
		return -1;
	}
	if (id == count) {
		count++;
	}
	snprintf(names[id], sizeof names[id], "(made)");
	lengths[id] = *lengthMs;
	channelsOf[id] = channels;
	if (HostMediaOut_sound != NULL) {
		HostMediaOut_sound(id, names[id], read, from, samples, channels, rate);
	}
	return id;
}

int FlashMediaBackend_play(int soundId, Number startTimeMs, int32_t loops, Number volume, Number pan)
{
	if (soundId < 0 || soundId >= count) {
		return -1;
	}
	plays[soundId]++;
	int busy = 0; /* NDSP channels in use (platform/3ds/media.c CHANNELS = MAX_VOICES) */
	for (int v = 0; v < MAX_VOICES; v++)
		if (voices[v].used) {
			busy += channelsOf[voices[v].sound] == 2 ? 2 : 1;
		}
	for (int v = 0; v < MAX_VOICES && busy + (channelsOf[soundId] == 2 ? 2 : 1) <= MAX_VOICES; v++)
		if (!voices[v].used) {
			voices[v].used = true;
			voices[v].sound = soundId;
			/* play(startTime): the sound starts that far in, as on the 3DS (it was ignored: the position
			   began at 0 and the end came late, audit OT-07); past the end: from the start, as there */
			Number from = startTimeMs > 0 && startTimeMs < lengths[soundId] ? startTimeMs : 0;
			voices[v].startMs = as3_getTimer() - from;
			voices[v].loops = loops;
			if (HostMediaOut_play != NULL) {
				HostMediaOut_play(v, soundId, from, loops, volume, pan);
			}
			return v;
		}
	/* all busy. Kept although their sound ended more than a second ago: a leak (the voice is never given
	   back); otherwise many sounds really play at once (Flash: null past 32 channels) */
	int stale = 0;
	for (int v = 0; v < MAX_VOICES; v++) {
		Number len = lengths[voices[v].sound] * (voices[v].loops + 1);
		if (voices[v].loops < LOOP_FOREVER && as3_getTimer() - voices[v].startMs >= len + 1000) {
			stale++;
		}
	}
	static int told;
	if (stale > 0 && told++ < 3) {
		fprintf(stderr, "SOUND: no free voice: %d of %d voices kept after their sound ended (never given back)\n", stale, MAX_VOICES);
	}
	return -1;
}

static int stops;
void FlashMediaBackend_stop(int voice)
{
	stops++;
	if (voice >= 0 && voice < MAX_VOICES) {
		voices[voice].used = false;
		if (HostMediaOut_stop != NULL) {
			HostMediaOut_stop(voice);
		}
	}
}
void FlashMediaBackend_setTransform(int voice, Number volume, Number pan)
{
	if (HostMediaOut_transform != NULL && voice >= 0 && voice < MAX_VOICES && voices[voice].used) {
		HostMediaOut_transform(voice, volume, pan);
	}
}
Number FlashMediaBackend_position(int voice)
{
	if (voice < 0 || voice >= MAX_VOICES || !voices[voice].used) {
		return 0;
	}
	Number len = lengths[voices[voice].sound], t = as3_getTimer() - voices[voice].startMs;
	return len > 0 ? fmod(t, len) : 0;
}
bool FlashMediaBackend_finished(int voice)
{
	if (voice < 0 || voice >= MAX_VOICES || !voices[voice].used) {
		return true;
	}
	if (voices[voice].loops >= LOOP_FOREVER) {
		return false;
	}
	Number len = lengths[voices[voice].sound] * (voices[voice].loops + 1);
	return as3_getTimer() - voices[voice].startMs >= len;
}
void FlashMediaBackend_refreshMix(void)
{
	if (HostMediaOut_mix != NULL) {
		HostMediaOut_mix();
	}
}

/* test hooks: plays of sounds whose embed name contains `part` */
int HostMedia_plays(const char *part)
{
	int n = 0;
	for (int i = 0; i < count; i++)
		if (strstr(names[i], part)) {
			n += plays[i];
		}
	return n;
}
void HostMedia_resetPlays(void)
{
	memset(plays, 0, sizeof plays);
	stops = 0;
}
int HostMedia_stops(void)
{
	return stops;
}
