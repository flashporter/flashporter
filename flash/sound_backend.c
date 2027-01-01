/* sound_backend.h on top of the platform backend (FlashMediaBackend_*, media.h). Built for every game
   (the AS3 library has Sound / SoundChannel, whose names
   belong to the AS3 library there). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../as3/as3rt.h"
#include "media.h"
#include "sound_backend.h"
#include "../platform/common/frame_trace.h"

/* the backend's settings (media.h): music on, full volume; the platform changes them */
bool FlashMediaBackend_musicEnabled = true;
Number FlashMediaBackend_masterVolume = 1.0;
Number FlashMediaBackend_musicVolume = 1.0, FlashMediaBackend_effectsVolume = 1.0;

Number FlashMediaBackend_kindVolume(bool named, Number lengthMs)
{
	if (named && !FlashMediaBackend_musicEnabled) {
		return 0;
	}
	return FlashMediaBackend_masterVolume *
		(named || lengthMs >= FLASH_MUSIC_FROM_MS ? FlashMediaBackend_musicVolume : FlashMediaBackend_effectsVolume);
}

/* ---- sound_backend.h: the backend for flash.media written in AS3 (tools/as2c/lib/flash/media) ---- */

enum { BACKEND_SOUNDS = 1024 };
static AS3_PLAIN Number backendLength[BACKEND_SOUNDS];

int32_t SoundBackend_load(const char *embedName)
{
	Number length = 0;
#if !defined(__3DS__) && !defined(_3DS)
	FT_START(ftLoad, FT_MEDIA_LOAD, 0, 0, 0, 0);
#endif
	int id = FlashMediaBackend_load(embedName, &length);
#if !defined(__3DS__) && !defined(_3DS)
	FT_STOP(ftLoad, id < 0 ? FT_FAILED : FT_OK, id < 0 ? 0 : (uint32_t)id);
#endif
	if (id >= 0 && id < BACKEND_SOUNDS) {
		backendLength[id] = length;
	}
	return id;
}

typedef struct PcmBytes {
	As3Bytes *b;
	uint32_t at;
	int bits, channels;
} PcmBytes;

static void pcm_of_bytes(void *from, uint32_t first, int16_t *out, uint32_t samples)
{
	const PcmBytes *p = from;
	uint32_t n = samples * (uint32_t)p->channels, at = first * (uint32_t)p->channels;
	if (p->bits == 16) { /* little-endian, as the machines this runs on */
		As3Bytes_copyOut(p->b, p->at + at * 2, out, n * 2);
		return;
	}
	for (uint32_t i = 0; i < n; i++)
		out[i] = (int16_t)((As3Bytes_get(p->b, (int32_t)(p->at + at + i)) - 128) * 256);
}

int32_t SoundBackend_fromBytes(As3Bytes *b, uint32_t at, uint32_t bytes, int32_t bits, int32_t channels, int32_t rate)
{
	if (b == NULL || at > b->length || (bits != 8 && bits != 16) || channels < 1 || channels > 2 || rate <= 0) {
		return -1;
	}
	if (bytes > b->length - at) {
		bytes = b->length - at;
	}
	uint32_t samples = bytes / (uint32_t)(bits / 8 * channels);
	if (samples == 0) {
		return -1;
	}
	PcmBytes from = {b, at, bits, channels};
	Number length = 0;
	int id = FlashMediaBackend_fromPcm(pcm_of_bytes, &from, samples, channels, (uint32_t)rate, &length);
	if (id >= 0 && id < BACKEND_SOUNDS) {
		backendLength[id] = length;
	}
	return id;
}

bool (*SoundBackend_skipSong)(uint32_t crc);

static uint32_t crc_of(As3Bytes *b)
{
	uint32_t table[256], crc = ~0u;
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;
		for (int k = 0; k < 8; k++)
			c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
		table[i] = c;
	}
	uint8_t part[1024];
	for (uint32_t at = 0, n; at < b->length; at += n) {
		n = b->length - at < sizeof part ? b->length - at : (uint32_t)sizeof part;
		As3Bytes_copyOut(b, at, part, n);
		for (uint32_t i = 0; i < n; i++)
			crc = table[(crc ^ part[i]) & 255] ^ (crc >> 8);
	}
	return ~crc;
}

int32_t SoundBackend_prepared(As3Bytes *b)
{
	if (b == NULL || b->length == 0) {
		return -1;
	}
	uint32_t crc = crc_of(b);
	char name[40];
	snprintf(name, sizeof name, "/_made/music/%08lx", (unsigned long)crc); /* "/music/": the Music setting */
	if (SoundBackend_skipSong != NULL ? SoundBackend_skipSong(crc) : SoundBackend_exists(name)) {
		return SoundBackend_load(name);
	}
	/* an MP3 the game holds in memory: its sound from port/files/_made/sounds (port.py port_files) */
	snprintf(name, sizeof name, "/_made/sounds/%08lx.mp3", (unsigned long)crc);
	return SoundBackend_exists(name) ? SoundBackend_load(name) : -1;
}

/* Sound.load(URL): a file the game names that is not there is IOErrorEvent.IO_ERROR, not COMPLETE.
   The backends keep such a sound as a silent one (an [Embed] without converted audio, the tests), so
   load cannot tell (audit EKT-06, 2026-11-25). The converted file (.dsp / .pcm) or the file itself. */
bool SoundBackend_exists(const char *embedName)
{
	static const char *const ext[] = {".dsp", ".pcm", ""};
	if (embedName == NULL) {
		return false;
	}
	for (int i = 0; i < 3; i++) {
		char path[600];
		as3_embed_path(path, sizeof path, embedName, ext[i]);
		FILE *f = fopen(path, "rb");
		if (f != NULL) {
			fclose(f);
			return true;
		}
	}
	return false;
}

Number SoundBackend_length(int32_t sound)
{
	return sound >= 0 && sound < BACKEND_SOUNDS ? backendLength[sound] : 0;
}

/* the voices of a play from a file, or of frames made ahead of the screen (SoundBackend_byGameClock); one that is not here is
   asked of the backend. Written down in any case: it may be turned on while a sound plays */
bool SoundBackend_byGameClock;
enum { CLOCKED = 32, FOR_EVER = 9999 }; /* more than a backend has voices; platform/3ds/media.c LOOP_FOREVER */
typedef struct ClockedVoice {
	int32_t voice; /* + 1; 0: free */
	int32_t loops;
	Number began, length;
} ClockedVoice;
static AS3_PLAIN ClockedVoice clocked[CLOCKED];
static int nextClocked;

static ClockedVoice *clocked_of(int32_t voice)
{
	for (int i = 0; i < CLOCKED; i++) {
		if (clocked[i].voice == voice + 1 && clocked[i].length > 0) {
			return SoundBackend_byGameClock ? &clocked[i] : NULL;
		}
	}
	return NULL;
}

int32_t SoundBackend_play(int32_t sound, Number startTimeMs, int32_t loops, Number volume, Number pan)
{
#if !defined(__3DS__) && !defined(_3DS)
	FT_START(ftPlay, FT_MEDIA_PLAY, (uint32_t)sound + 1, 0, 0, 0);
#endif
	const int32_t voice = sound < 0 ? -1 : FlashMediaBackend_play(sound, startTimeMs, loops, volume, pan);
#if !defined(__3DS__) && !defined(_3DS)
	FT_STOP(ftPlay, voice < 0 ? FT_FAILED : FT_OK, voice < 0 ? 0 : (uint32_t)voice);
#endif
	if (voice >= 0) {
		const Number length = SoundBackend_length(sound), from = startTimeMs > 0 && startTimeMs < length ? startTimeMs : 0;
		clocked[nextClocked] = (ClockedVoice){voice + 1, loops, as3_getTimer() - from, length};
		nextClocked = (nextClocked + 1) % CLOCKED;
	}
	return voice;
}

void SoundBackend_stop(int32_t voice)
{
	if (voice >= 0) {
		ClockedVoice *c = clocked_of(voice);
		if (c != NULL) {
			c->voice = 0;
		}
		FlashMediaBackend_stop(voice);
	}
}

void SoundBackend_setTransform(int32_t voice, Number volume, Number pan)
{
	if (voice >= 0) {
		FlashMediaBackend_setTransform(voice, volume, pan);
	}
}

Number SoundBackend_position(int32_t voice)
{
	const ClockedVoice *c = voice >= 0 ? clocked_of(voice) : NULL;
	if (c != NULL) {
		return fmod(as3_getTimer() - c->began, c->length);
	}
	return voice >= 0 ? FlashMediaBackend_position(voice) : 0;
}

bool SoundBackend_finished(int32_t voice)
{
	const bool over = voice < 0 || FlashMediaBackend_finished(voice); /* (asked in any case: it goes on with the sound's next part) */
	const ClockedVoice *c = voice >= 0 ? clocked_of(voice) : NULL;
	if (c != NULL) {
		return c->loops < FOR_EVER && as3_getTimer() - c->began >= c->length * (c->loops + 1);
	}
	return over;
}

void SoundBackend_setMasterVolume(Number volume)
{
	FlashMediaBackend_masterVolume = volume;
	FlashMediaBackend_refreshMix();
}
