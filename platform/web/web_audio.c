/* The web build's sound: what platform/host/media.c's voices do (it stays the clock: when a sound ends, its position,
 * how many voices) played aloud by the page's Web Audio (an AudioContext).
 *
 * A sound is decoded the first time it plays: its .dsp (DSP-ADPCM, tools/dspadpcm/dspenc.c describes the file) or its
 * .pcm (16-bit mono, 22050 Hz) in the game's assets, into an AudioBuffer kept by the page. A sound the program made
 * (FlashMediaBackend_fromPcm) is copied when it is made.
 *
 * Volume and pan as on the 3DS (platform/3ds/media.c apply_mix): SoundTransform.pan linear, a stereo sound's left
 * channel to the left only; music (an embed name under /music/, or a made sound of 10 s or more) silent while
 * FlashMediaBackend_musicEnabled is false; everything times FlashMediaBackend_masterVolume.
 *
 * A browser starts a page's sound only after the first key, click or touch. Until then a short sound that does not
 * loop is not played (it would sound late, all at once); a long or looping one (music) starts then. While the page is
 * hidden the game does not run and its sound is paused. */
#include "../../flash/media.h"
#include "../../as3/as3rt.h"
#include <emscripten.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void (*HostMediaOut_sound)(int sound, const char *embedName, FlashPcmRead read, void *from, uint32_t samples,
	int channels, uint32_t rate);
extern void (*HostMediaOut_play)(int voice, int sound, Number startMs, int32_t loops, Number volume, Number pan);
extern void (*HostMediaOut_stop)(int voice);
extern void (*HostMediaOut_transform)(int voice, Number volume, Number pan);
extern void (*HostMediaOut_mix)(void);

#define MAX_SOUNDS 512 /* platform/host/media.c MAX_HOST_SOUNDS */
#define MAX_VOICES 24  /* platform/host/media.c MAX_VOICES */
#define LOOP_FOREVER 9999
#define PCM_RATE 22050
#define MADE_IS_MUSIC_MS 10000 /* platform/3ds/media.c */

static struct {
	char *name; /* the embed name; NULL: a made sound (already in the page) */
	bool ready, failed, music;
	Number lengthMs; /* 0: not read yet */
} sounds[MAX_SOUNDS];
static struct {
	bool used;
	int sound;
	Number volume, pan;
} voices[MAX_VOICES];

/* ---- the page's side */

EM_JS(void, web_audio_start, (void), {
	var Context = globalThis.AudioContext || globalThis.webkitAudioContext;
	if (!Context) {
		return; /* no Web Audio: silent */
	}
	var a = {ctx: new Context(), buffers: {}, voices: {}};
	Module['webAudio'] = a;
	var wake = function() {
		if (a.ctx.state == 'suspended' && !document.hidden) {
			a.ctx.resume();
		}
	};
	['keydown', 'mousedown', 'touchstart', 'pointerdown'].forEach(function(type) {
		window.addEventListener(type, wake, true);
	});
	document.addEventListener('visibilitychange', function() {
		if (document.hidden) {
			a.ctx.suspend();
		} else {
			wake();
		}
	});
});

/* channel c of the sound at data + c * samples */
EM_JS(void, web_audio_buffer, (int id, const float *data, int samples, int channels, int rate), {
	var a = Module['webAudio'];
	if (!a || samples <= 0) {
		return;
	}
	var b = a.ctx.createBuffer(channels, samples, rate);
	for (var c = 0; c < channels; c++) {
		b.copyToChannel(HEAPF32.subarray((data >> 2) + c * samples, (data >> 2) + (c + 1) * samples), c);
	}
	a.buffers[id] = b;
});

EM_JS(void, web_audio_stop, (int voice), {
	var a = Module['webAudio'];
	var v = a && a.voices[voice];
	if (!v) {
		return;
	}
	delete a.voices[voice];
	try {
		v.src.stop();
	} catch (e) {
	}
	v.out.disconnect();
});

EM_JS(void, web_audio_gain, (int voice, double left, double right), {
	var a = Module['webAudio'];
	var v = a && a.voices[voice];
	if (v) {
		v.left.gain.value = left;
		v.right.gain.value = right;
	}
});

/* loops: plays after the first (Flash's Sound.play loops; platform/host/media.c: the sound lasts (loops + 1) times),
   forever: LOOP_FOREVER */
EM_JS(void, web_audio_play, (int voice, int id, double fromS, int loops, int forever, double left, double right), {
	var a = Module['webAudio'];
	var b = a && a.buffers[id];
	if (!b) {
		return;
	}
	if (a.ctx.state != 'running' && !forever && loops == 0 && b.duration < 3) {
		return; /* before the page may play: see web_audio.c */
	}
	var ctx = a.ctx;
	var src = ctx.createBufferSource();
	src.buffer = b;
	var l = ctx.createGain(), r = ctx.createGain(), out = ctx.createChannelMerger(2);
	if (b.numberOfChannels == 2) {
		var split = ctx.createChannelSplitter(2);
		src.connect(split);
		split.connect(l, 0);
		split.connect(r, 1);
	} else {
		src.connect(l);
		src.connect(r);
	}
	l.connect(out, 0, 0);
	r.connect(out, 0, 1);
	out.connect(ctx.destination);
	l.gain.value = left;
	r.gain.value = right;
	if (forever || loops > 0) {
		src.loop = true;
	}
	src.start(0, fromS);
	if (!forever && loops > 0) {
		src.stop(ctx.currentTime + b.duration * (loops + 1) - fromS);
	}
	var v = {src: src, out: out, left: l, right: r};
	src.onended = function() {
		if (a.voices[voice] === v) {
			delete a.voices[voice];
			out.disconnect();
		}
	};
	a.voices[voice] = v;
});

/* ---- decoding */

static int clamp16(int v)
{
	return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

static uint32_t u32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static int16_t s16(const uint8_t *p)
{
	return (int16_t)(p[0] | p[1] << 8);
}

static uint8_t *read_file(const char *path, long *size)
{
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	*size = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *all = *size > 0 ? malloc((size_t)*size) : NULL;
	if (all != NULL && fread(all, 1, (size_t)*size, f) != (size_t)*size) {
		free(all);
		all = NULL;
	}
	fclose(f);
	return all;
}

/* a .dsp: the DSP's own decoding, from the start (tools/dspadpcm/test_dspenc.py decode) */
static float *decode_dsp(const uint8_t *b, long size, int *channels, uint32_t *samples, uint32_t *rate)
{
	if (size < 32 || memcmp(b, "DSPA", 4) != 0) {
		return NULL;
	}
	*rate = u32(b + 8), *samples = u32(b + 12), *channels = (int)u32(b + 16);
	const uint32_t ctxCount = u32(b + 24), dataBytes = u32(b + 28);
	const int ch = *channels;
	if (ch < 1 || ch > 2 || *rate == 0 || (uint64_t)*samples > (uint64_t)dataBytes / 8 * 14 ||
		32 + (uint64_t)ch * (32 + ctxCount * 8 + (uint64_t)dataBytes) > (uint64_t)size) {
		return NULL;
	}
	float *out = malloc((size_t)*samples * (size_t)ch * sizeof(float) + 1);
	if (out == NULL) {
		return NULL;
	}
	const uint8_t *data0 = b + 32 + ch * 32 + (size_t)ch * ctxCount * 8;
	for (int c = 0; c < ch; c++) {
		const uint8_t *coefs = b + 32 + c * 32, *data = data0 + (size_t)c * dataBytes;
		float *to = out + (size_t)c * *samples;
		int h1 = 0, h2 = 0;
		uint32_t n = 0;
		for (uint32_t f = 0; f < dataBytes / 8 && n < *samples; f++) {
			const uint8_t ps = data[f * 8];
			const int c1 = s16(coefs + (ps >> 4) * 4), c2 = s16(coefs + (ps >> 4) * 4 + 2);
			const int scale = 1 << (ps & 15);
			for (int k = 0; k < 14 && n < *samples; k++) {
				const uint8_t byte = data[f * 8 + 1 + k / 2];
				int nib = k % 2 == 0 ? byte >> 4 : byte & 15;
				if (nib >= 8) {
					nib -= 16;
				}
				const int v = clamp16((((nib * scale) << 11) + 1024 + c1 * h1 + c2 * h2) >> 11);
				h2 = h1, h1 = v;
				to[n++] = v / 32768.0f;
			}
		}
	}
	return out;
}

/* the sound's file, into the page */
static void prepare(int id)
{
	if (sounds[id].ready || sounds[id].failed || sounds[id].name == NULL) {
		return;
	}
	char path[600];
	const char *name = sounds[id].name, *rel = name[0] == '/' ? name + 1 : name;
	long size = 0;
	int channels = 1;
	uint32_t samples = 0, rate = PCM_RATE;
	float *pcm = NULL;
	snprintf(path, sizeof path, "%s/%s.dsp", Embed_root, rel);
	uint8_t *file = read_file(path, &size);
	if (file != NULL) {
		pcm = decode_dsp(file, size, &channels, &samples, &rate);
	} else {
		snprintf(path, sizeof path, "%s/%s.pcm", Embed_root, rel);
		file = read_file(path, &size);
		if (file != NULL) {
			samples = (uint32_t)(size / 2);
			pcm = malloc((size_t)samples * sizeof(float) + 1);
			for (uint32_t i = 0; pcm != NULL && i < samples; i++)
				pcm[i] = s16(file + i * 2) / 32768.0f;
		}
	}
	free(file);
	if (pcm == NULL || samples == 0) {
		sounds[id].failed = true;
		free(pcm);
		return;
	}
	web_audio_buffer(id, pcm, (int)samples, channels, (int)rate);
	sounds[id].lengthMs = samples * 1000.0 / rate;
	free(pcm);
	sounds[id].ready = true;
}

/* ---- platform/host/media.c's outputs */

static void gains(int voice, double *left, double *right)
{
	Number volume = voices[voice].volume, pan = voices[voice].pan;
	volume *= FlashMediaBackend_kindVolume(sounds[voices[voice].sound].music, sounds[voices[voice].sound].lengthMs);
	pan = pan < -1 ? -1 : pan > 1 ? 1 : pan;
	*left = volume * (pan > 0 ? 1 - pan : 1);
	*right = volume * (pan < 0 ? 1 + pan : 1);
}

static void on_sound(int id, const char *embedName, FlashPcmRead read, void *from, uint32_t samples, int channels,
	uint32_t rate)
{
	if (id < 0 || id >= MAX_SOUNDS) {
		return;
	}
	free(sounds[id].name);
	sounds[id].name = NULL;
	sounds[id].ready = sounds[id].failed = false;
	if (read == NULL) {
		sounds[id].name = strdup(embedName);
		sounds[id].music = strstr(embedName, "/music/") != NULL;
		return;
	}
	sounds[id].music = rate > 0 && samples * 1000.0 / rate >= MADE_IS_MUSIC_MS;
	if (samples == 0 || channels < 1 || channels > 2 || rate == 0) {
		sounds[id].failed = true;
		return;
	}
	/* read gives the channels' samples in turn, a part at a time */
	enum { PART = 4096 };
	int16_t part[PART * 2];
	float *pcm = malloc((size_t)samples * (size_t)channels * sizeof(float) + 1);
	if (pcm == NULL) {
		sounds[id].failed = true;
		return;
	}
	for (uint32_t first = 0; first < samples; first += PART) {
		uint32_t n = samples - first < PART ? samples - first : PART;
		read(from, first, part, n);
		for (uint32_t i = 0; i < n; i++)
			for (int c = 0; c < channels; c++)
				pcm[(size_t)c * samples + first + i] = part[i * (uint32_t)channels + (uint32_t)c] / 32768.0f;
	}
	web_audio_buffer(id, pcm, (int)samples, channels, (int)rate);
	sounds[id].lengthMs = samples * 1000.0 / rate;
	free(pcm);
	sounds[id].ready = true;
}

static void on_play(int voice, int sound, Number startMs, int32_t loops, Number volume, Number pan)
{
	if (voice < 0 || voice >= MAX_VOICES || sound < 0 || sound >= MAX_SOUNDS) {
		return;
	}
	web_audio_stop(voice);
	prepare(sound);
	voices[voice].used = true;
	voices[voice].sound = sound;
	voices[voice].volume = volume, voices[voice].pan = pan;
	double left, right;
	gains(voice, &left, &right);
	const bool forever = loops >= LOOP_FOREVER;
	web_audio_play(voice, sound, startMs / 1000.0, forever || loops < 0 ? 0 : loops, forever, left, right);
}

static void on_stop(int voice)
{
	if (voice >= 0 && voice < MAX_VOICES) {
		voices[voice].used = false;
		web_audio_stop(voice);
	}
}

static void on_transform(int voice, Number volume, Number pan)
{
	if (voice < 0 || voice >= MAX_VOICES || !voices[voice].used) {
		return;
	}
	voices[voice].volume = volume, voices[voice].pan = pan;
	double left, right;
	gains(voice, &left, &right);
	web_audio_gain(voice, left, right);
}

static void on_mix(void)
{
	for (int v = 0; v < MAX_VOICES; v++)
		if (voices[v].used) {
			on_transform(v, voices[v].volume, voices[v].pan);
		}
}

void WebAudio_init(void)
{
	web_audio_start();
	HostMediaOut_sound = on_sound;
	HostMediaOut_play = on_play;
	HostMediaOut_stop = on_stop;
	HostMediaOut_transform = on_transform;
	HostMediaOut_mix = on_mix;
}
