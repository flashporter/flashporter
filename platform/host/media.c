/* Silent audio backend for host runs, with the 3DS backend's limits (platform/3ds/media.c): MAX_VOICES
   voices (a stereo .dsp takes two of the 24 NDSP channels), a sound lasts as long as its .dsp file says
   (or its .pcm file: 22050 Hz mono 16-bit) on the game's clock (getTimer),
   a voice is busy until it ends or is stopped. A play with every voice busy takes the oldest voice that
   is neither music nor a loop (platform/3ds/media.c, sm63_3ds sfx.c); handles carry a generation so a
   SoundChannel that still holds a taken voice stops nothing and sees it finished. Before this sounds
   never ended here and voices were unlimited: the 3DS bug "every sound that ended kept its voice, after
   24 no sound played" (2026-11-21) could not show on the PC. Plays are counted per embed name so
   scenario tests can observe FlxG.play / Sound.play calls.
   A host that plays the sounds aloud (the web build: platform/web/web_audio.c) sets the HostMedia_out functions: it is
   told of every sound and of what its voices do, and this file stays the clock (when a sound ends, its position). */
#include "media.h"
#include "../../as3/as3rt.h"
#include <stdio.h>
#include <string.h>

#define MAX_HOST_SOUNDS 512
#define MAX_VOICES 24
#define RATE 22050
#define LOOP_FOREVER 9999
#define MADE_IS_MUSIC_MS 10000 /* platform/3ds/media.c */

static char names[MAX_HOST_SOUNDS][96];
static Number lengths[MAX_HOST_SOUNDS]; /* ms */
static int channelsOf[MAX_HOST_SOUNDS]; /* 2: a stereo .dsp takes two of the 3DS's 24 NDSP channels */
static bool musicOf[MAX_HOST_SOUNDS];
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
	uint32_t gen;
	uint32_t seq;
} voices[MAX_VOICES];
static uint32_t playSeq;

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
	musicOf[count] = strstr(embedName, "/music/") != NULL;
	char path[512];
	const char *rel = as3_embed_rel(embedName); /* as3rt.h */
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

/* media.h */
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
	musicOf[id] = *lengthMs >= MADE_IS_MUSIC_MS;
	if (HostMediaOut_sound != NULL) {
		HostMediaOut_sound(id, names[id], read, from, samples, channels, rate);
	}
	return id;
}

static int handle_of(int v)
{
	return (int)((voices[v].gen & 0x00FFFFFFu) * MAX_VOICES + (uint32_t)v);
}

static int slot_of_handle(int handle)
{
	if (handle < 0) {
		return -1;
	}
	int v = handle % MAX_VOICES;
	uint32_t gen = (uint32_t)(handle / MAX_VOICES);
	return voices[v].used && (voices[v].gen & 0x00FFFFFFu) == gen ? v : -1;
}

static int need_channels(int sound)
{
	return channelsOf[sound] == 2 ? 2 : 1;
}

static bool voice_finished(int v)
{
	if (!voices[v].used) {
		return true;
	}
	if (voices[v].loops >= LOOP_FOREVER) {
		return false;
	}
	Number len = lengths[voices[v].sound] * (voices[v].loops + 1);
	return as3_getTimer() - voices[v].startMs >= len;
}

static bool host_room_for(int need, int *slotOut)
{
	int busy = 0; /* NDSP channels in use (platform/3ds/media.c CHANNELS = MAX_VOICES) */
	for (int v = 0; v < MAX_VOICES; v++)
		if (voices[v].used) {
			busy += need_channels(voices[v].sound);
		}
	if (busy + need > MAX_VOICES) {
		return false;
	}
	for (int v = 0; v < MAX_VOICES; v++)
		if (!voices[v].used) {
			*slotOut = v;
			return true;
		}
	return false;
}

static void host_drop_voice(int v)
{
	voices[v].used = false;
	if (HostMediaOut_stop != NULL) {
		HostMediaOut_stop(v);
	}
}

/* music, a loop (loops above 1), or a long sound (> 10 s): never taken for another sound */
static bool host_voice_protected(int v)
{
	return musicOf[voices[v].sound] || voices[v].loops > 1 || lengths[voices[v].sound] >= MADE_IS_MUSIC_MS;
}

static bool host_make_room(int need, int *slotOut)
{
	if (host_room_for(need, slotOut)) {
		return true;
	}
	for (int v = 0; v < MAX_VOICES; v++)
		if (voices[v].used && voice_finished(v)) {
			host_drop_voice(v);
			if (host_room_for(need, slotOut)) {
				return true;
			}
		}
	while (true) {
		int victim = -1;
		for (int v = 0; v < MAX_VOICES; v++)
			if (voices[v].used && !host_voice_protected(v) &&
				(victim < 0 || voices[v].seq < voices[victim].seq)) {
				victim = v;
			}
		if (victim < 0) {
			return false;
		}
		host_drop_voice(victim);
		if (host_room_for(need, slotOut)) {
			return true;
		}
	}
}

int FlashMediaBackend_play(int soundId, Number startTimeMs, int32_t loops, Number volume, Number pan)
{
	if (soundId < 0 || soundId >= count) {
		return -1;
	}
	int v = -1;
	if (!host_make_room(need_channels(soundId), &v)) {
		return -1;
	}
	voices[v].used = true;
	voices[v].sound = soundId;
	voices[v].gen++;
	voices[v].seq = ++playSeq;
	/* play(startTime): the sound starts that far in, as on the 3DS (it was ignored: the position
	   began at 0 and the end came late, audit OT-07); past the end: from the start, as there */
	Number from = startTimeMs > 0 && startTimeMs < lengths[soundId] ? startTimeMs : 0;
	voices[v].startMs = as3_getTimer() - from;
	voices[v].loops = loops;
	plays[soundId]++;
	if (HostMediaOut_play != NULL) {
		HostMediaOut_play(v, soundId, from, loops, volume, pan);
	}
	return handle_of(v);
}

static int stops;
void FlashMediaBackend_stop(int voice)
{
	stops++;
	int v = slot_of_handle(voice);
	if (v >= 0) {
		host_drop_voice(v);
	}
}
void FlashMediaBackend_setTransform(int voice, Number volume, Number pan)
{
	int v = slot_of_handle(voice);
	if (HostMediaOut_transform != NULL && v >= 0) {
		HostMediaOut_transform(v, volume, pan);
	}
}
Number FlashMediaBackend_position(int voice)
{
	int v = slot_of_handle(voice);
	if (v < 0) {
		return 0;
	}
	Number len = lengths[voices[v].sound], t = as3_getTimer() - voices[v].startMs;
	return len > 0 ? fmod(t, len) : 0;
}
bool FlashMediaBackend_finished(int voice)
{
	int v = slot_of_handle(voice);
	return v < 0 || voice_finished(v);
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
