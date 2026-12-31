/* flash.media backend on NDSP.
 *
 * Two kinds of sound files:
 *  - .dsp (tools/port.py): DSP-ADPCM, 1 or 2 channels, up to the DSP's own ~32728 Hz
 *    (tools/dspadpcm/dspenc.c describes the file). The DSP decodes it: no CPU time, 3.5 times smaller
 *    than PCM16. A stereo sound takes two NDSP channels, started together.
 *  - .pcm (the translator tests, tools/as2c/tests/translated_run.py): raw PCM16 mono 22050 Hz.
 * A .dsp is used when there is one.
 *
 * Every playing voice has two wave buffer slots per channel, queued one after the other: when the DSP is
 * done with one, FlashMediaBackend_finished (polled by flash/sound_backend.c every frame) queues the next part
 * of the sound in it. Short sounds are kept in linear memory (a slot points into them; a loop queues the
 * sound again in the other slot, so it repeats without a gap); long ones are streamed from the SD card
 * through two small buffers. An ADPCM buffer starts at one of the decoder states saved in the file
 * (ndspAdpcmData), so it never depends on what the DSP kept from the previous buffer.
 *
 * Loading a .dsp reads nothing: its header and coefficients are in one list (romfs/_made/sounds.idx, tools/port.py
 * sounds_index). The rest of the file is read by the reader thread: a short sound's one after the other while the game goes on
 * (Media3ds_frame), any other's when it is played (sound_ask), and the game goes on then too. Anodyne
 * makes its 147 sounds at the start: reading 5 MB of them took a third of that wait (2026-12-04). */
#include <3ds.h>
#include "platform/3ds/clock3ds.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../flash/media.h"
#include "gpu3ds.h"
#include "../common/frame_trace.h"
void as3_gc_skip_root(const void *start, size_t bytes); /* as3/as3gc.c */

#define MAX_SOUNDS 512 /* distinct sound files (Anodyne has 147; 48 left every later one silent) */
#define MAX_VOICES 24  /* playing sounds (the backend's voice numbers) */
#define CHANNELS 24    /* NDSP channels: a stereo voice takes two */
#define PCM_RATE 22050
#define PCM_IN_MEMORY (512 * 1024)   /* .pcm: larger files are streamed */
#define ADPCM_IN_MEMORY (256 * 1024) /* .dsp (all channels): ~16 s mono at 32728 Hz; longer ones stream */
#define PCM_CHUNK 16384              /* samples per stream buffer (0.74 s) */
#define ADPCM_CHUNK_FRAMES 2304      /* frames per stream buffer: 36 saved states apart, 32256 samples (~1 s) */
#define BUF_BYTES 32768              /* one stream buffer: PCM_CHUNK * 2 >= ADPCM_CHUNK_FRAMES * 8 */
#define LOOP_FOREVER 9999            /* Flixel's "loop forever" loop count */
#define SOUND_FILE_BUFFER (32 * 1024) /* a streamed .dsp's header / state reads, as sm63_3ds music.c's Vorbis setup */

static FILE *sound_fopen(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (f != NULL) {
		setvbuf(f, NULL, _IOFBF, SOUND_FILE_BUFFER);
	}
	return f;
}

typedef struct LoadedSound {
	char name[96];
	char path[256];
	bool adpcm;
	bool music; /* under /assets/music/: silenced by the Music setting */
	bool made;  /* FlashMediaBackend_fromPcm: no file; its place is free once data is NULL */
	uint32_t rate, samples, channels;
	/* .dsp */
	uint32_t ctxStep, ctxCount, dataBytes, dataOffset;
	u16 coefs[2][16];
	uint16_t *ctx[2]; /* ctxCount x {index, history0, history1, 0} (malloc, one block at ctx[0]); NULL: not read yet */
	bool asked;       /* Media3ds_frame had its turn with it */
	/* in linear memory (channel c at data + c * dataBytes for .dsp), NULL when streamed */
	uint8_t *data;
	size_t dataSize;   /* the bytes of data (also after they were given back: Media3ds_giveOne), 0 = always streamed */
	/* what the reader thread reads for it (READ_*), into memory that the game's thread took: the decoder states, and its data */
	volatile int io;
	uint16_t *ioCtx;
	uint8_t *ioData;
	bool wanted;       /* a voice waits for it: before those that are only read ahead */
	u64 usedMs;        /* clock_ms when it was last played or stopped */
} LoadedSound;

typedef struct Voice {
	bool used;
	int sound;
	int32_t loopsLeft;
	Number volume, pan;
	int nch;
	int chn[2];        /* its NDSP channels */
	bool streamed, eof;
	FILE *file;
	uint8_t *buf[2][2]; /* [slot][channel] stream buffers (linear memory, kept for the next stream) */
	ndspWaveBuf wbuf[2][2];
	ndspAdpcmData adp[2][2];
	uint32_t next;     /* the next sample of the sound to queue */
	uint32_t loopFrom; /* where each loop starts again: play()'s start, as Flash's Sound.play(startTime, loops) */
	uint32_t consumed; /* samples played to the end of their buffer (from the start position on) */
	bool queued[2];
	/* a streamed slot read by the reader thread (READ_*): what to read, and how far it is */
	u64 endMs;         /* clock_ms when it was stopped last */
	volatile int io[2];
	uint32_t ioFrame[2], ioFrames[2], ioFirst[2], ioCount[2];
	uint32_t ioSeq[2]; /* the order in which its parts were asked for: they go to the DSP in it */
	bool waits;        /* the sound's file is not read yet: nothing of it is with the DSP */
	bool ready, go;    /* (under cueLock) its first part is with the DSP; it is to be heard */
	bool left;         /* stopped while the reader is at its file: the reader closes it, then the place is free */
	uint32_t gen;      /* a handle is gen * MAX_VOICES + slot: a reused slot leaves old handles stale */
	uint32_t seq;      /* play order: the oldest voice is taken when all are busy */
	uint32_t begun;    /* the frame that began it (cueFrame) */
	bool ending;       /* the program has stopped it in a frame that is not on the screen yet (the cues below) */
	volatile bool over; /* ... and now that frame is: silent, its place is to be given back */
} Voice;

/* THE SOUND FILES ARE THE READER THREAD'S. The game's thread says what is to be heard and goes on; it opens no file, reads nothing and waits for no
   read. The reader reads what is asked for (READ_ASKED -> READ_BUSY), gives it to the DSP itself and starts the sound. Until 2026-11-26 all of it was read on the game's
   thread, until 2026-12-31 what a sound needs to start: one that was played for the first time held Anodyne for 0.6 and 1.4 s (Azahar), and its scene's
   opening took 6.2 s on a real New 3DS. ADAPTATION: a sound whose file was not read yet begins some ms after Flash's; its position counts from then.
   No lock is held while a file is read: mediaLock only while the state changes hands. The reader's priority is below the game's thread for what is read
   ahead, above it while a sound that is to be heard waits for it (reader_wake). */
enum { READ_NONE, READ_ASKED, READ_BUSY };
static Voice voices[MAX_VOICES];
static Thread reader;
static LightEvent readerWake;
static LightLock readerLock;
static volatile bool readerStop;
static void read_slot(Voice *vo, int i);
static bool poll_voice(int voice);
static void stop_now(int voice);
static void media_lock(void);
static void media_unlock(void);
static uint32_t playSeq, ioSeqs;

/* THE CUES: what the program does with a sound in a frame that is made ahead of the screen (framelead.h) is heard when that
   frame is shown. The sound is made ready at once (its file is read, its buffers are with the DSP) and stands still;
   the thread that shows the frame lets it go: a few NDSP calls, no file, no memory, no wait for the game's thread. */
enum { CUE_START, CUE_STOP, CUE_MIX, CUES = 2048, CUES_A_FRAME = 256 };
typedef struct Cue {
	uint32_t frame;
	int kind, voice; /* voice: a handle */
	float volume, pan;
} Cue;
static Cue cues[CUES];
static volatile uint32_t cueHead, cueTail;
static volatile bool cueOn;
static uint32_t cueFrame;
static LightLock cueLock; /* a voice's channels are given back, or a cue is done */

static bool cue(int kind, int voice, Number volume, Number pan)
{
	if (!cueOn || cueTail - cueHead >= CUES) {
		return false;
	}
	cues[cueTail % CUES] = (Cue){cueFrame, kind, voice, (float)volume, (float)pan};
	__dmb();
	cueTail++;
	return true;
}

/* The guard: the sounds go on through a long frame. Every part after a sound's first two is queued by the game's thread,
   when it polls (FlashMediaBackend_finished, every frame). A frame that takes longer than the two queued parts last
   (a streamed sound's: ~0.74 s of PCM, ~1 s of ADPCM; a short looped sound's: its length) left the DSP with nothing to
   play: the music stopped until the frame was over (Snailiad's world set-up frame takes 10 s in Azahar, OPEN_WORK).
   Super Mario 63 3DS (Rena-Studios/sm63_3ds, music.c) refills its music from a thread that the DSP wakes, above the
   game's thread and on a core of its own: the same here, only while the game's thread has not polled for GUARD_AFTER_MS.
   The DSP's callback (every DSP frame, ~5 ms) only looks at the clock; the thread does a poll_voice of every voice, and
   the reader thread reads what they ask for. Every public function below takes mediaLock, so the guard and the game's thread are
   never in this file at once. */
#define GUARD_AFTER_MS 250 /* well inside the shortest queued part (0.74 s) */
#define GUARD_EVERY_MS 100
static RecursiveLock mediaLock;
static Thread guard;
static LightEvent guardWake;
static volatile bool guardStop;
static volatile u64 lastPollMs, lastGuardMs;
uint32_t Media_guardTurns; /* diagnostics for runtime.log: the guard's polls */


/* diagnostics for runtime.log */
uint32_t Media_playCalls, Media_playFailed, Media_playStolen, Media_loadFailed, Media_readAhead, Media_readLate;
int Media_lastFail;
static AS3_PLAIN LoadedSound sounds[MAX_SOUNDS]; /* (malloc's and linear memory) */
static int soundCount;
static bool channelUsed[CHANNELS];

static s32 readerPrio, readerHigh; /* below the game's thread, and above it */
static bool readerRaised; /* under readerLock */

static void read_sound(LoadedSound *s);
static void sound_there(LoadedSound *s);
static void reader_through(int v, int i);

/* what is read next: a sound that a voice waits for, then the parts of the sounds that play, oldest first, then what is only read ahead.
   Under readerLock. -> the sound, or the voice and its slot; false: nothing is asked for. *urgent: something of it is to be heard */
static bool reader_next(LoadedSound **sound, int *voice, int *slot, bool *urgent)
{
	LoadedSound *later = NULL;
	*sound = NULL, *voice = -1, *urgent = true;
	for (int i = 0; i < soundCount; i++) {
		if (sounds[i].io == READ_ASKED) {
			if (sounds[i].wanted) {
				*sound = &sounds[i];
				return true;
			}
			later = later == NULL ? &sounds[i] : later;
		}
	}
	for (int v = 0; v < MAX_VOICES; v++) {
		for (int i = 0; i < 2; i++) {
			if (voices[v].io[i] == READ_ASKED && (*voice < 0 || (int32_t)(voices[v].ioSeq[i] - voices[*voice].ioSeq[*slot]) < 0)) {
				*voice = v, *slot = i;
			}
		}
	}
	*urgent = *voice >= 0;
	*sound = *voice >= 0 ? NULL : later;
	return *voice >= 0 || later != NULL;
}

/* one thing that was asked for. false: nothing was */
static bool reader_step(void)
{
	LoadedSound *s;
	int v, i = 0;
	bool urgent;
	LightLock_Lock(&readerLock);
	const bool any = reader_next(&s, &v, &i, &urgent);
	if (any && s != NULL) {
		s->io = READ_BUSY;
	} else if (any) {
		voices[v].io[i] = READ_BUSY;
	}
	const bool lower = readerRaised && !urgent; /* nothing that is to be heard waits any more: below the game's thread again */
	readerRaised = readerRaised && !lower;
	LightLock_Unlock(&readerLock);
	if (lower) {
		svcSetThreadPriority(CUR_THREAD_HANDLE, readerPrio);
	}
	if (!any) {
		return false;
	}
	if (s != NULL) {
		read_sound(s);
		sound_there(s);
	} else {
		read_slot(&voices[v], i);
		reader_through(v, i);
	}
	return true;
}

static void reader_main(void *arg)
{
	(void)arg;
	while (!readerStop) {
		LightEvent_Wait(&readerWake);
		while (!readerStop && reader_step()) {
		}
	}
}

static bool reader_start(void)
{
	if (reader != NULL) {
		return true;
	}
	LightEvent_Init(&readerWake, RESET_ONESHOT);
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	readerPrio = prio + 1 < 0x3F ? prio + 1 : 0x3F;
	readerHigh = prio - 1 >= 0x18 ? prio - 1 : 0x18;
	reader = threadCreate(reader_main, NULL, 16 * 1024, readerPrio, -2, false);
	return reader != NULL;
}

/* something was asked for. urgent: it is to be heard, and the game's thread may be busy for a long time: the reader goes before it. It mostly
   waits for the card, so it takes little from the game */
static void reader_wake(bool urgent)
{
	LightLock_Lock(&readerLock);
	const bool raise = urgent && !readerRaised;
	readerRaised = readerRaised || urgent;
	LightLock_Unlock(&readerLock);
	if (raise) {
		svcSetThreadPriority(threadGetHandle(reader), readerHigh);
	}
	LightEvent_Signal(&readerWake);
}

static bool voice_busy(const Voice *vo)
{
	return vo->left || vo->io[0] == READ_BUSY || vo->io[1] == READ_BUSY;
}

/* the voice's reads are over: an asked one is dropped. One that goes on is not waited for: the reader closes the file then */
static void reader_forget(Voice *vo)
{
	LightLock_Lock(&readerLock);
	for (int i = 0; i < 2; i++) {
		if (vo->io[i] == READ_BUSY) {
			vo->left = true;
		} else {
			vo->io[i] = READ_NONE;
		}
	}
	LightLock_Unlock(&readerLock);
}


static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

#define DSP_HEAD (32 + 2 * 32) /* a .dsp's header and the coefficients of up to 2 channels */
static const uint8_t *soundsIndex; /* sounds.idx: "DSPX", the number of sounds, then for each the DSP_HEAD, the name, 0 */
static const uint8_t *index_find(const char *name)
{
	static bool looked;
	static size_t size;
	if (!looked) {
		looked = true;
		char path[256];
		snprintf(path, sizeof path, "%s/_made/sounds.idx", Embed_root);
		FILE *f = fopen(path, "rb");
		if (f != NULL) {
			fseek(f, 0, SEEK_END);
			long n = ftell(f);
			fseek(f, 0, SEEK_SET);
			uint8_t *all = n > 8 ? malloc((size_t)n + 1) : NULL;
			if (all != NULL && fread(all, 1, (size_t)n, f) == (size_t)n && memcmp(all, "DSPX", 4) == 0) {
				all[n] = 0;
				soundsIndex = all, size = (size_t)n;
			} else {
				free(all);
			}
			fclose(f);
		}
	}
	const uint8_t *p = soundsIndex, *end = p + size;
	for (uint32_t i = 0, n = p != NULL ? rd32(p + 4) : 0; i < n; i++) {
		const uint8_t *h = i == 0 ? p += 8 : p;
		if ((size_t)(end - h) <= DSP_HEAD) {
			break;
		}
		const char *is = (const char *)h + DSP_HEAD;
		if (strcmp(is, name) == 0) {
			return h;
		}
		p = h + DSP_HEAD + strlen(is) + 1;
	}
	return NULL;
}

/* a .dsp's header and coefficients (the rest: dsp_ready) */
static bool load_dsp(LoadedSound *s, const uint8_t *h, size_t size)
{
	if (size < 32 || memcmp(h, "DSPA", 4) != 0 || rd32(h + 4) != 1) {
		return false;
	}
	s->rate = rd32(h + 8);
	s->samples = rd32(h + 12);
	s->channels = rd32(h + 16);
	s->ctxStep = rd32(h + 20);
	s->ctxCount = rd32(h + 24);
	s->dataBytes = rd32(h + 28);
	if (s->channels < 1 || s->channels > 2 || s->rate == 0 || s->ctxStep == 0) {
		return false;
	}
	if (size < 32 + 32 * (size_t)s->channels) {
		return false;
	}
	uint64_t frames = ((uint64_t)s->samples + 13) / 14;
	uint64_t needCtx = frames == 0 ? 0 : (frames + s->ctxStep - 1) / s->ctxStep;
	uint64_t dataOffset = 32 + 32 * (uint64_t)s->channels + 8 * (uint64_t)s->ctxCount * s->channels;
	if (s->ctxCount < needCtx || dataOffset > 0x7FFFFFFFu ||
		(uint64_t)s->dataBytes < frames * 8 || s->dataBytes > 0x7FFFFFFFu) {
		return false;
	}
	for (uint32_t c = 0; c < s->channels; c++)
		memcpy(s->coefs[c], h + 32 + 32 * c, 32);
	s->dataOffset = (uint32_t)dataOffset;
	size_t total = (size_t)s->dataBytes * s->channels;
	if (total > 0 && total <= ADPCM_IN_MEMORY) {
		s->dataSize = total;
	}
	s->adpcm = true;
	return true;
}

static size_t ctx_bytes(const LoadedSound *s)
{
	return (size_t)s->ctxCount * 8 * s->channels;
}

static void ctx_put(LoadedSound *s, uint16_t *ctx)
{
	s->ctx[0] = ctx;
	s->ctx[1] = ctx + (size_t)s->ctxCount * 4;
}

/* a sound whose data is small enough to keep in linear memory (the rest are streamed) */
static bool wants_data(const LoadedSound *s)
{
	return s->data == NULL && !s->made && s->dataSize != 0 &&
		s->dataSize <= 2 * BUF_BYTES * (size_t)s->channels;
}

/* the reader: a sound's decoder states and its data, one file open for both */
static void read_sound(LoadedSound *s)
{
	FILE *f = sound_fopen(s->path);
	bool ok = f != NULL;
	if (ok && s->ioCtx != NULL) {
		const size_t bytes = ctx_bytes(s);
		ok = fseek(f, (long)(32 + 32 * s->channels), SEEK_SET) == 0 && fread(s->ioCtx, 1, bytes, f) == bytes;
	}
	if (s->ioCtx != NULL && !ok) {
		free(s->ioCtx);
		s->ioCtx = NULL;
	}
	if (s->ioData != NULL) {
		if (ok && fseek(f, s->adpcm ? (long)s->dataOffset : 0, SEEK_SET) == 0 && fread(s->ioData, 1, s->dataSize, f) == s->dataSize) {
			DSP_FlushDataCache(s->ioData, (u32)s->dataSize);
		} else {
			linearFree(s->ioData);
			s->ioData = NULL;
		}
	}
	if (f != NULL) {
		fclose(f);
	}
}

/* what a sound needs before a part of it can be played: nothing more */
static bool sound_here(const LoadedSound *s)
{
	return (!s->adpcm || s->ctx[0] != NULL) && !wants_data(s);
}

/* asks the reader for a sound's file, with memory for it. wanted: a voice waits for it, so room is made in the linear memory; else it is read ahead
   for a sound that may never be played, and takes only what is free. False: no memory for the decoder states (or, read ahead, for all of it) */
static bool sound_ask(LoadedSound *s, bool wanted)
{
	if (s->io != READ_NONE) {
		s->wanted = s->wanted || wanted;
		if (wanted && reader != NULL) {
			reader_wake(true);
		}
		return true;
	}
	if (s->adpcm && s->ctx[0] == NULL && (s->ioCtx = malloc(ctx_bytes(s) + 8)) == NULL) {
		return false;
	}
	if (wants_data(s) || (!wanted && s->data == NULL && s->dataSize != 0)) {
		FT_START(ftBuffer, FT_SOUND_BUFFER, 0, 0, s->dataSize, 0);
		s->ioData = wanted ? Gpu3ds_linearAlloc(s->dataSize) : linearAlloc(s->dataSize);
		FT_STOP(ftBuffer, s->ioData ? FT_OK : FT_FAILED, s->ioData ? s->dataSize : 0);
		if (s->ioData == NULL && !wanted) {
			free(s->ioCtx);
			s->ioCtx = NULL;
			return false;
		}
	}
	s->wanted = wanted;
	const bool thread = reader_start();
	__dmb();
	s->io = READ_ASKED;
	if (thread) {
		reader_wake(wanted);
	} else {
		s->io = READ_BUSY;
		read_sound(s);
		sound_there(s);
	}
	return true;
}

static void guard_stop(void);
void Media3ds_settle(void)
{
	guard_stop();
	for (bool any = reader != NULL; any;) {
		any = false;
		for (int i = 0; i < soundCount; i++) {
			any = any || sounds[i].io != READ_NONE;
		}
		for (int v = 0; v < MAX_VOICES; v++) {
			any = any || voices[v].io[0] == READ_ASKED || voices[v].io[1] == READ_ASKED || voice_busy(&voices[v]);
		}
		if (any) {
			svcSleepThread(100000); /* 0.1 ms */
		}
	}
}

static int aheadNext; /* every sound before it had its turn */
static void frame_now(void)
{
	if (aheadNext > 0 && sounds[aheadNext - 1].io != READ_NONE) {
		return; /* one after the other */
	}
	while (aheadNext < soundCount) {
		LoadedSound *s = &sounds[aheadNext];
		if (!s->adpcm || s->asked || s->io != READ_NONE || s->ctx[0] != NULL || s->dataSize == 0) {
			aheadNext++;
			continue;
		}
		if (!reader_start()) {
			return;
		}
		s->asked = true;
		aheadNext++;
		(void)sound_ask(s, false);
		return;
	}
}

static int load_now(const char *embedName, Number *lengthMs)
{
	for (int i = 0; i < soundCount; i++)
		if (strcmp(sounds[i].name, embedName) == 0) {
			*lengthMs = sounds[i].rate ? sounds[i].samples * 1000.0 / sounds[i].rate : 0;
			return i;
		}
	if (soundCount >= MAX_SOUNDS) {
		return -1;
	}
	LoadedSound *s = &sounds[soundCount];
	memset(s, 0, sizeof *s);
	snprintf(s->name, sizeof s->name, "%s", embedName);
	s->music = strstr(embedName, "/music/") != NULL;
	const char *rel = as3_embed_rel(embedName); /* the index's names: as3rt.h, sound_backend.c SoundBackend_exists */
	/* "/assets/sound/hit.mp3" -> <root>/assets/sound/hit.mp3.dsp, else .pcm (a non-ASCII name under its safe
	   ROMFS name: as3rt.c as3_embed_path, port.py safe_romfs) */
	as3_embed_path(s->path, sizeof s->path, embedName, ".dsp");
	const uint8_t *head = index_find(rel);
	FILE *f = NULL;
	if (head != NULL && load_dsp(s, head, DSP_HEAD)) {
		*lengthMs = s->samples * 1000.0 / s->rate;
		return soundCount++;
	}
	f = sound_fopen(s->path); /* not in the list */
	uint8_t h[DSP_HEAD];
	if (f != NULL && !load_dsp(s, h, fread(h, 1, sizeof h, f))) {
		fclose(f);
		memset(s, 0, sizeof *s);
		snprintf(s->name, sizeof s->name, "%s", embedName);
		s->music = strstr(embedName, "/music/") != NULL;
		f = NULL;
		Media_loadFailed++;
	}
	if (f == NULL) {
		as3_embed_path(s->path, sizeof s->path, embedName, ".pcm");
		f = sound_fopen(s->path);
		if (!f) {
			Media_loadFailed++;
		}
		if (f) {
			fseek(f, 0, SEEK_END);
			long size = ftell(f);
			fseek(f, 0, SEEK_SET);
			s->rate = PCM_RATE;
			s->channels = 1;
			s->samples = (uint32_t)(size / 2);
			if (size > 0 && size <= PCM_IN_MEMORY) {
				s->dataSize = (size_t)size;
				s->data = linearAlloc((size_t)size);
				if (s->data && fread(s->data, 1, (size_t)size, f) == (size_t)size) {
					DSP_FlushDataCache(s->data, (u32)size);
				} else if (s->data) {
					linearFree(s->data);
					s->data = NULL; /* fall back to streaming */
				}
			}
		}
	}
	if (f) {
		fclose(f);
	}
	*lengthMs = s->rate ? s->samples * 1000.0 / s->rate : 0;
	return soundCount++;
}

/* Media3ds_giveOne gives a made sound's memory back like any other's; its entry is then used again */
static bool sound_playing(int sound)
{
	for (int v = 0; v < MAX_VOICES; v++)
		if (voices[v].used && voices[v].sound == sound) {
			return true;
		}
	return false;
}

#define GIVE_AFTER_MS 500 /* after a sound's end the DSP has read its last sample for sure */
#define MADE_IS_MUSIC_MS 10000
static int fromPcm_now(FlashPcmRead read, void *from, uint32_t samples, int channels, uint32_t rate, Number *lengthMs)
{
	*lengthMs = 0;
	if (channels < 1 || channels > 2 || rate == 0 || samples == 0) {
		return -1;
	}
	int id = -1;
	u64 now = clock_ms();
	for (int i = 0; i < soundCount; i++) {
		if (!sounds[i].made || sound_playing(i)) {
			continue;
		}
		if (sounds[i].data != NULL && now - sounds[i].usedMs >= GIVE_AFTER_MS) {
			linearFree(sounds[i].data);
			sounds[i].data = NULL;
		}
		if (sounds[i].data == NULL) {
			id = i;
		}
	}
	if (id < 0) {
		if (soundCount >= MAX_SOUNDS) {
			return -1;
		}
		id = soundCount++;
	}
	LoadedSound *s = &sounds[id];
	memset(s, 0, sizeof *s);
	s->made = true;
	snprintf(s->name, sizeof s->name, "(made)");
	/* all of it in linear memory, a channel after the other; with no room for it half the rate, or a quarter */
	uint32_t step = 1;
	for (; step <= 4; step *= 2) {
		if (rate / step == 0) {
			break;
		}
		s->samples = samples / step;
		s->dataBytes = (s->samples * 2 + 3) & ~3u; /* the DSP reads a buffer from a multiple of 4 (play_now) */
		s->dataSize = (size_t)s->dataBytes * (size_t)channels;
		if (s->samples == 0 || (s->data = Gpu3ds_linearAlloc(s->dataSize)) != NULL) {
			break;
		}
	}
	if (s->data == NULL || rate / step == 0) {
		if (s->data != NULL) {
			linearFree(s->data);
			s->data = NULL;
		}
		Media_loadFailed++;
		s->samples = 0, s->dataSize = 0;
		return -1;
	}
	s->rate = rate / step;
	s->channels = (uint32_t)channels;
	enum { PART = 2048 };
	static int16_t part[2 * PART];
	AS3_SKIP_ROOT_ONCE(part);
	for (uint32_t i = 0, n; i < s->samples; i += n) {
		n = s->samples - i < PART / step ? s->samples - i : PART / step;
		read(from, i * step, part, n * step);
		for (int c = 0; c < channels; c++) {
			int16_t *to = (int16_t *)(void *)(s->data + (size_t)c * s->dataBytes) + i;
			const int16_t *in = part + c;
			for (uint32_t j = 0; j < n; j++) {
				int32_t sum = 0;
				for (uint32_t k = 0; k < step; k++, in += channels)
					sum += *in;
				to[j] = (int16_t)(sum / (int32_t)step);
			}
		}
	}
	DSP_FlushDataCache(s->data, (u32)s->dataSize);
	s->usedMs = now;
	*lengthMs = s->samples * 1000.0 / s->rate;
	s->music = *lengthMs >= MADE_IS_MUSIC_MS;
	return id;
}

/* The DSP goes from the old volume to the new one within a DSP frame, by their difference as a signed 16-bit number with 15
   bits after the point: a rise of exactly 1.0 is -1.0 there, and the sound was up to twice as loud for ~5 ms when a mute was
   switched off (as Azahar's DSP emulation has it). One step below 1 the difference is right. */
static float mix_volume(Number volume)
{
	const float most = 32767.0f / 32768.0f;
	return volume > most && volume <= 1 ? most : (float)volume;
}

static void apply_mix(int voice)
{
	Voice *vo = &voices[voice];
	Number volume = vo->volume, pan = vo->pan;
	const LoadedSound *s = &sounds[vo->sound];
	volume *= FlashMediaBackend_kindVolume(s->music, s->rate > 0 ? s->samples * 1000.0 / s->rate : 0);
	if (pan < -1) { pan = -1; }
	if (pan > 1) { pan = 1; }
	/* SoundTransform.pan: -1 left .. 1 right, linear like Flash */
	float left = mix_volume(volume * (pan > 0 ? 1 - pan : 1)), right = mix_volume(volume * (pan < 0 ? 1 + pan : 1));
	for (int c = 0; c < vo->nch; c++) {
		float mix[12] = {0};
		if (vo->nch == 1) {
			mix[0] = left, mix[1] = right;
		} else if (c == 0) {
			mix[0] = left; /* the left channel of a stereo sound to the left only */
		} else {
			mix[1] = right;
		}
		ndspChnSetMix(vo->chn[c], mix);
	}
}

static void refreshMix_now(void)
{
	for (int v = 0; v < MAX_VOICES; v++)
		if (voices[v].used) {
			apply_mix(v);
		}
}

/* a streamed slot's part of the file into its buffers (the reader thread, or the game's at a start) */
static void read_slot(Voice *vo, int i)
{
	LoadedSound *s = &sounds[vo->sound];
	if (vo->file == NULL && (vo->file = sound_fopen(s->path)) == NULL) { /* silence, and its end */
		for (int c = 0; c < vo->nch; c++) {
			memset(vo->buf[i][c], 0, BUF_BYTES);
			DSP_FlushDataCache(vo->buf[i][c], BUF_BYTES);
		}
		vo->eof = true;
		return;
	}
	if (s->adpcm) {
		for (int c = 0; c < vo->nch; c++) {
			fseek(vo->file, (long)(s->dataOffset + (uint32_t)c * s->dataBytes + vo->ioFrame[i] * 8), SEEK_SET);
			size_t want = (size_t)vo->ioFrames[i] * 8, got = fread(vo->buf[i][c], 1, want, vo->file);
			if (got < want) {
				memset(vo->buf[i][c] + got, 0, want - got); /* a short file: silence */
			}
			DSP_FlushDataCache(vo->buf[i][c], (u32)want);
		}
	} else {
		uint32_t count = vo->ioCount[i];
		fseek(vo->file, (long)vo->ioFirst[i] * 2, SEEK_SET);
		size_t got = fread(vo->buf[i][0], 2, count, vo->file);
		if (got < count) {
			memset(vo->buf[i][0] + got * 2, 0, (count - got) * 2);
		}
		DSP_FlushDataCache(vo->buf[i][0], count * 2);
	}
}

/* slot i's planned part (ioFrame.. / ioFirst, ioCount) to the DSP: from the slot's buffers when streamed,
   else from the sound in memory */
static void queue_slot(Voice *vo, int i)
{
	LoadedSound *s = &sounds[vo->sound];
	uint32_t count = vo->ioCount[i];
	if (s->adpcm) {
		uint32_t frame = vo->ioFrame[i];
		for (int c = 0; c < vo->nch; c++) {
			const uint8_t *data = vo->streamed ? vo->buf[i][c] : s->data + (size_t)c * s->dataBytes + (size_t)frame * 8;
			const uint16_t *at = s->ctx[c] + (frame / s->ctxStep) * 4;
			vo->adp[i][c].index = at[0];
			vo->adp[i][c].history0 = (s16)at[1];
			vo->adp[i][c].history1 = (s16)at[2];
			memset(&vo->wbuf[i][c], 0, sizeof vo->wbuf[i][c]);
			vo->wbuf[i][c].data_vaddr = data;
			vo->wbuf[i][c].nsamples = count;
			vo->wbuf[i][c].adpcm_data = &vo->adp[i][c];
		}
	} else {
		for (int c = 0; c < vo->nch; c++) { /* (a .pcm file has one channel) */
			const void *data = vo->streamed ? (const void *)vo->buf[i][c]
				: (const void *)(s->data + (size_t)c * s->dataBytes + (size_t)vo->ioFirst[i] * 2);
			memset(&vo->wbuf[i][c], 0, sizeof vo->wbuf[i][c]);
			vo->wbuf[i][c].data_vaddr = data;
			vo->wbuf[i][c].nsamples = count;
		}
	}
	for (int c = 0; c < vo->nch; c++)
		ndspChnWaveBufAdd(vo->chn[c], &vo->wbuf[i][c]);
	vo->queued[i] = true;
}

/* the first part of the voice is with the DSP: it is heard now, or when the frame that started it is shown (Media3ds_shown), whatever is later.
   Both channels of a stereo sound start together */
static void voice_ready(Voice *vo)
{
	LightLock_Lock(&cueLock);
	if (!vo->ready) {
		vo->ready = true;
		for (int c = 0; c < vo->nch && vo->go; c++) {
			ndspChnSetPaused(vo->chn[c], false);
		}
	}
	LightLock_Unlock(&cueLock);
}

/* the reader is through with a slot: to the DSP with it. A voice that was stopped meanwhile only gives its place back */
static void reader_through(int v, int i)
{
	media_lock();
	Voice *vo = &voices[v];
	LightLock_Lock(&readerLock);
	vo->io[i] = READ_NONE;
	const bool left = vo->left;
	vo->left = false;
	LightLock_Unlock(&readerLock);
	if (left) {
		if (vo->file != NULL) {
			fclose(vo->file);
			vo->file = NULL;
		}
	} else if (vo->used) {
		queue_slot(vo, i);
		voice_ready(vo);
	}
	media_unlock();
}

/* queues the next part of the sound in slot i (every channel); a streamed part goes over the reader thread, which queues it
   when it is read. false at the end of the sound. */
static bool fill(int v, int i)
{
	Voice *vo = &voices[v];
	LoadedSound *s = &sounds[vo->sound];
	if (vo->eof) {
		return false;
	}
	if (vo->next >= s->samples) {
		if (vo->loopsLeft >= LOOP_FOREVER || vo->loopsLeft > 0) {
			if (vo->loopsLeft < LOOP_FOREVER) {
				vo->loopsLeft--;
			}
			vo->next = vo->loopFrom; /* (0 before: a loop of play(startTime, n) began at the sound's start) */
		} else {
			vo->eof = true;
			return false;
		}
	}
	uint32_t first = vo->next, count;
	if (s->adpcm) {
		uint32_t frame = first / 14; /* first is at a saved state (play, the chunk size, a loop) */
		uint32_t frames = (s->samples + 13) / 14 - frame;
		if (vo->streamed && frames > ADPCM_CHUNK_FRAMES) {
			frames = ADPCM_CHUNK_FRAMES;
		}
		count = frames * 14 < s->samples - first ? frames * 14 : s->samples - first;
		vo->ioFrame[i] = frame, vo->ioFrames[i] = frames;
	} else {
		count = s->samples - first;
		if (vo->streamed && count > PCM_CHUNK) {
			count = PCM_CHUNK;
		}
	}
	vo->ioFirst[i] = first, vo->ioCount[i] = count;
	vo->next = first + count;
	if (vo->streamed && reader_start()) {
		LightLock_Lock(&readerLock);
		vo->ioSeq[i] = ++ioSeqs;
		vo->io[i] = READ_ASKED;
		LightLock_Unlock(&readerLock);
		reader_wake(true);
		return true;
	}
	if (vo->streamed) { /* (no thread) */
		read_slot(vo, i);
	}
	queue_slot(vo, i);
	return true;
}

/* the voice's sound can be played: its first two parts */
static void voice_begin(int v)
{
	Voice *vo = &voices[v];
	const LoadedSound *s = &sounds[vo->sound];
	vo->waits = false;
	vo->streamed = s->data == NULL;
	if ((s->adpcm && s->ctx[0] == NULL) || (s->made && s->data == NULL) || (vo->streamed && vo->buf[0][0] == NULL)) {
		vo->eof = true; /* its file could not be read: over */
		Media_playFailed++;
		Media_lastFail = vo->sound;
		return;
	}
	fill(v, 0);
	if (vo->queued[0]) {
		voice_ready(vo);
	}
	fill(v, 1);
}

/* the reader is through with a sound's file: every voice that waited for it begins */
static void sound_there(LoadedSound *s)
{
	media_lock();
	if (s->ioCtx != NULL) {
		ctx_put(s, s->ioCtx);
	}
	if (s->ioData != NULL) {
		s->data = s->ioData;
	}
	*(s->wanted ? &Media_readLate : &Media_readAhead) += 1;
	s->ioCtx = NULL, s->ioData = NULL;
	s->wanted = false;
	__dmb();
	s->io = READ_NONE;
	for (int v = 0; v < MAX_VOICES; v++) {
		if (voices[v].used && voices[v].waits && &sounds[voices[v].sound] == s) {
			voice_begin(v);
		}
	}
	media_unlock();
}

static void release_channels(Voice *vo)
{
	LightLock_Lock(&cueLock);
	for (int c = 0; c < vo->nch; c++) {
		ndspChnWaveBufClear(vo->chn[c]);
		channelUsed[vo->chn[c]] = false;
	}
	vo->nch = 0;
	LightLock_Unlock(&cueLock);
}

/* linear memory is short (gpu.c linear_give): the memory of the sound played longest ago, or the stream buffers of a
   voice that plays nothing (GIVE_AFTER_MS after its end) */
static bool giveOne_now(void)
{
	u64 now = clock_ms();
	LoadedSound *oldest = NULL;
	for (int i = 0; i < soundCount; i++) {
		LoadedSound *s = &sounds[i];
		if (s->data == NULL || now - s->usedMs < GIVE_AFTER_MS || (oldest != NULL && s->usedMs >= oldest->usedMs)) {
			continue;
		}
		if (!sound_playing(i)) {
			oldest = s;
		}
	}
	if (oldest != NULL) {
		linearFree(oldest->data);
		oldest->data = NULL; /* read again when played (sound_back), or streamed */
		return true;
	}
	for (int v = 0; v < MAX_VOICES; v++) {
		Voice *vo = &voices[v];
		if (vo->used || voice_busy(vo) || now - vo->endMs < GIVE_AFTER_MS) {
			continue;
		}
		bool any = false;
		for (int i = 0; i < 2; i++)
			for (int c = 0; c < 2; c++)
				if (vo->buf[i][c] != NULL) {
					linearFree(vo->buf[i][c]);
					vo->buf[i][c] = NULL;
					any = true;
				}
		if (any) {
			return true;
		}
	}
	return false;
}

/* a voice handle: its slot and the slot's generation (a SoundChannel or a timeline that still holds a
   voice taken for another sound stops nothing and sees it finished) */
static int handle_of(int v)
{
	return (int)((voices[v].gen & 0x00FFFFFFu) * MAX_VOICES + (uint32_t)v);
}

static int slot_of_handle(int voice)
{
	if (voice < 0) {
		return -1;
	}
	int v = voice % MAX_VOICES;
	uint32_t gen = (uint32_t)(voice / MAX_VOICES);
	return voices[v].used && (voices[v].gen & 0x00FFFFFFu) == gen ? v : -1;
}

static bool room_for(int channels, int *slotOut)
{
	int v = 0;
	while (v < MAX_VOICES && (voices[v].used || voice_busy(&voices[v]))) {
		v++;
	}
	if (v == MAX_VOICES) {
		return false;
	}
	int got = 0;
	for (int c = 0; c < CHANNELS; c++)
		if (!channelUsed[c]) {
			got++;
		}
	if (got < channels) {
		return false;
	}
	*slotOut = v;
	return true;
}

/* music and loops (above 1: play(startTime, loops), e.g. 999 or LOOP_FOREVER) or a long sound (> 10 s) */
static bool voice_protected(const Voice *vo)
{
	const LoadedSound *s = &sounds[vo->sound];
	return s->music || vo->loopsLeft > 1 || (s->rate != 0 && (uint64_t)s->samples * 1000 / s->rate >= 10000);
}

static int steal_victim(void)
{
	int best[2] = {-1, -1};
	for (int v = 0; v < MAX_VOICES; v++) {
		Voice *vo = &voices[v];
		if (!vo->used || voice_protected(vo)) {
			continue;
		}
		int tier = vo->streamed ? 1 : 0; /* short effects in memory before streamed ones */
		if (best[tier] < 0 || vo->seq < voices[best[tier]].seq) {
			best[tier] = v;
		}
	}
	return best[0] >= 0 ? best[0] : best[1];
}

/* a free voice and its channels: finished voices first, then the oldest playing sound that is neither
   music nor a loop (sm63_3ds sfx.c: with all voices busy the oldest one is played over). false: only
   music and loops are left, the sound cannot play. */
uint32_t Media3ds_roomWaits;
static bool make_room(int channels, int *slotOut)
{
	if (room_for(channels, slotOut)) {
		return true;
	}
	for (int v = 0; v < MAX_VOICES; v++) {
		if (voices[v].used && (voices[v].over || poll_voice(v))) {
			stop_now(v);
			if (room_for(channels, slotOut)) {
				return true;
			}
		}
	}
	/* one that the program has stopped already, in a frame that is not on the screen yet: it is heard until then. The frames that wait
	   are shown meanwhile, so nobody sees this wait */
	for (int ms = 0; ms < 4000; ms += 2) {
		bool ending = false;
		for (int v = 0; v < MAX_VOICES; v++) {
			if (voices[v].used && voices[v].over) {
				stop_now(v);
				if (room_for(channels, slotOut)) {
					return true;
				}
			}
			ending = ending || (voices[v].used && voices[v].ending);
		}
		if (!ending || !cueOn) {
			break;
		}
		svcSleepThread(2000000);
		Media3ds_roomWaits += 2;
	}
	while (true) {
		int victim = steal_victim();
		if (victim < 0) {
			return false;
		}
		stop_now(victim);
		Media_playStolen++;
		if (room_for(channels, slotOut)) {
			return true;
		}
	}
}

static int play_now(int soundId, Number startTimeMs, int32_t loops, Number volume, Number pan)
{
	Media_playCalls++;
	if (soundId < 0 || soundId >= soundCount || sounds[soundId].samples == 0) {
		Media_playFailed++;
		Media_lastFail = soundId;
		return -1;
	}
	LoadedSound *s = &sounds[soundId];
	AS3_SKIP_ROOT_ONCE(voices);
	if (!sound_here(s) && !sound_ask(s, true)) { /* (without the reader thread it is there now) */
		Media_playFailed++;
		Media_lastFail = soundId;
		return -1;
	}
	if (s->made && s->data == NULL) {
		Media_playFailed++; /* given back before it was played */
		Media_lastFail = soundId;
		return -1;
	}
	int v = -1;
	if (!make_room((int)s->channels, &v)) {
		Media_playFailed++; /* only music and loops are left */
		Media_lastFail = soundId;
		return -1;
	}
	int chn[2] = {-1, -1}, got = 0;
	for (int c = 0; c < CHANNELS && got < (int)s->channels; c++)
		if (!channelUsed[c]) {
			chn[got++] = c;
		}
	Voice *vo = &voices[v];
	s->usedMs = clock_ms();
	vo->streamed = s->data == NULL && s->ioData == NULL;
	if (vo->streamed) {
		vo->endMs = s->usedMs; /* (the room made for its last buffers is not its first ones: giveOne_now) */
		for (int i = 0; i < 2; i++)
			for (uint32_t c = 0; c < s->channels; c++)
				if (vo->buf[i][c] == NULL && (vo->buf[i][c] = Gpu3ds_linearAlloc(BUF_BYTES)) == NULL) {
					Media_playFailed++; /* counted as the other failures are (audit OT-08) */
					Media_lastFail = soundId;
					return -1;
				}
	}
	uint32_t start = 0;
	if (startTimeMs > 0) {
		double count = (double)startTimeMs * (double)s->rate / 1000.0;
		if (count > 0 && count < (double)s->samples) {
			start = (uint32_t)count;
		}
	}
	if (s->adpcm) { /* ADAPTATION: a .dsp starts at a saved decoder state: up to 896 samples (27 ms) early */
		start -= start % (s->ctxStep * 14);
	} else {
		/* the DSP reads a buffer from the multiple of 4 at or below its address: an odd sample would begin there anyway, and
		   the buffer end one sample early (as Azahar's DSP emulation has it) */
		start &= ~1u;
	}
	vo->gen++;
	vo->seq = ++playSeq;
	vo->nch = (int)s->channels;
	for (int c = 0; c < vo->nch; c++) {
		vo->chn[c] = chn[c];
		channelUsed[chn[c]] = true;
		ndspChnReset(chn[c]);
		ndspChnSetInterp(chn[c], NDSP_INTERP_POLYPHASE);
		ndspChnSetRate(chn[c], (float)s->rate);
		ndspChnSetFormat(chn[c], s->adpcm ? NDSP_FORMAT_MONO_ADPCM : NDSP_FORMAT_MONO_PCM16);
		if (s->adpcm) {
			ndspChnSetAdpcmCoefs(chn[c], s->coefs[c]);
		}
		ndspChnSetPaused(chn[c], true); /* both channels of a stereo sound start together */
	}
	vo->sound = soundId;
	vo->volume = volume;
	vo->pan = pan;
	vo->loopsLeft = loops;
	vo->next = start;
	vo->loopFrom = start;
	vo->consumed = start;
	vo->eof = false;
	vo->queued[0] = vo->queued[1] = false;
	vo->io[0] = vo->io[1] = READ_NONE;
	vo->ending = vo->over = false;
	vo->begun = cueFrame;
	vo->used = true;
	vo->waits = s->io != READ_NONE;
	vo->ready = vo->go = false;
	apply_mix(v);
	if (!cue(CUE_START, handle_of(v), 0, 0)) {
		vo->go = true;
	}
	if (!vo->waits) { /* (else the reader begins it: sound_there) */
		voice_begin(v);
	}
	return handle_of(v);
}

static void stop_now(int voice)
{
	if (voice < 0 || voice >= MAX_VOICES) {
		return;
	}
	Voice *vo = &voices[voice];
	reader_forget(vo);
	release_channels(vo);
	if (vo->file != NULL && !vo->left) {
		fclose(vo->file);
		vo->file = NULL;
	}
	if (vo->used) {
		vo->endMs = sounds[vo->sound].usedMs = clock_ms();
	}
	vo->used = false;
}

static void setTransform_now(int voice, Number volume, Number pan)
{
	if (voice >= 0 && voice < MAX_VOICES && voices[voice].used) {
		voices[voice].volume = volume;
		voices[voice].pan = pan;
		apply_mix(voice);
	}
}

static Number position_now(int voice)
{
	if (voice < 0 || voice >= MAX_VOICES || !voices[voice].used || voices[voice].nch == 0) {
		return 0;
	}
	/* the buffers the DSP finished are counted first: right after a buffer change the position read
	   before the frame's poll was one buffer behind (743 ms in a streamed sound: audit OT-06) */
	poll_voice(voice);
	Voice *vo = &voices[voice];
	if (!vo->used || vo->nch == 0) {
		return 0;
	}
	LoadedSound *s = &sounds[vo->sound];
	uint32_t pos = vo->consumed + ndspChnGetSamplePos(vo->chn[0]);
	if (pos >= s->samples && s->samples > vo->loopFrom) { /* a later loop: from loopFrom to the end again */
		pos = vo->loopFrom + (pos - s->samples) % (s->samples - vo->loopFrom);
	}
	return s->samples && s->rate ? (pos % s->samples) * 1000.0 / s->rate : 0;
}


/* the slots the DSP is done with get the next part (both channels of a stereo sound end together): from memory at once, of a file
   over the reader thread. -> the voice has nothing left to play */
static bool poll_voice(int voice)
{
	if (voice < 0 || voice >= MAX_VOICES || !voices[voice].used) {
		return true;
	}
	Voice *vo = &voices[voice];
	if (vo->waits) {
		return false;
	}
	for (int i = 0; i < 2; i++) {
		bool done = vo->queued[i];
		for (int c = 0; c < vo->nch && done; c++)
			done = vo->wbuf[i][c].status == NDSP_WBUF_DONE;
		if (done) {
			vo->consumed += vo->wbuf[i][0].nsamples;
			vo->queued[i] = false;
			fill(voice, i);
		}
	}
	return !vo->queued[0] && !vo->queued[1] && vo->io[0] == READ_NONE && vo->io[1] == READ_NONE;
}

/* runtime.log (platform/flash/main_3ds.c, every ~10 s): plays, failures, and every playing voice: its
   file's kind (ADPCM / PCM), channels, whether the DSP is playing it and where (a position that moves
   between two reports: the DSP decodes it) */
static void report_now(char *out, size_t size)
{
	int n = snprintf(out, size, "sound: %lu plays, %lu failed, %lu played over, %lu files missing, %lu of %d read ahead, %lu when played, %lu guard polls; playing:",
		(unsigned long)Media_playCalls, (unsigned long)Media_playFailed, (unsigned long)Media_playStolen, (unsigned long)Media_loadFailed,
		(unsigned long)Media_readAhead, soundCount, (unsigned long)Media_readLate, (unsigned long)Media_guardTurns);
	for (int v = 0; v < MAX_VOICES && n > 0 && (size_t)n < size; v++) {
		Voice *vo = &voices[v];
		if (!vo->used || vo->nch == 0) {
			continue;
		}
		LoadedSound *s = &sounds[vo->sound];
		const char *base = strrchr(s->name, '/');
		n += snprintf(out + n, size - (size_t)n, " %s(%s%s %u Hz %s %lu)", base ? base + 1 : s->name, s->adpcm ? "adpcm" : "pcm",
			vo->nch == 2 ? " stereo" : "", (unsigned)s->rate, ndspChnIsPlaying(vo->chn[0]) ? "on" : "off",
			(unsigned long)(vo->consumed + ndspChnGetSamplePos(vo->chn[0])));
	}
}

/* ---- the guard (see mediaLock) and the public functions, each under mediaLock ---- */

static bool mediaLockReady;
static void media_lock(void)
{
	if (!mediaLockReady) { /* (the game's thread is the first: the guard starts from play) */
		RecursiveLock_Init(&mediaLock);
		LightLock_Init(&cueLock);
		LightLock_Init(&readerLock);
		mediaLockReady = true;
	}
	RecursiveLock_Lock(&mediaLock);
}

static void media_unlock(void)
{
	RecursiveLock_Unlock(&mediaLock);
}

/* the time the game's thread spent in here, its waits for the lock too (main_3ds.c: the slow frame's line). The files of the
   sounds were in no counter: Anodyne stood still for 6.2 s on a real New 3DS where its scene opens, 0.2 s in Azahar, and the
   log named 0.13 s of it (2026-12-31) */
uint64_t Media3ds_frameUs;
uint32_t Media3ds_frameCalls;
static int gameDepth; /* (making room in the linear memory calls giveOne from inside a load) */
static u64 gameSince;
static void game_lock(void)
{
	u64 since = svcGetSystemTick();
	media_lock();
	if (gameDepth++ == 0) {
		gameSince = since;
		Media3ds_frameCalls++;
	}
}

static void game_unlock(void)
{
	if (--gameDepth == 0) {
		Media3ds_frameUs += (uint64_t)((double)(svcGetSystemTick() - gameSince) * (1000000.0 / SYSCLOCK_ARM11));
	}
	media_unlock();
}

/* the game's thread polled the sounds */
static void polled(void)
{
	lastPollMs = clock_ms();
}

/* NDSP's thread, every DSP frame: only a look at the clock */
static void guard_callback(void *data)
{
	(void)data;
	u64 now = clock_ms();
	if (now - lastPollMs >= GUARD_AFTER_MS && now - lastGuardMs >= GUARD_EVERY_MS) {
		lastGuardMs = now;
		LightEvent_Signal(&guardWake);
	}
}

static void guard_main(void *arg)
{
	(void)arg;
	while (!guardStop) {
		LightEvent_Wait(&guardWake);
		if (guardStop) {
			break;
		}
		media_lock();
		if (clock_ms() - lastPollMs >= GUARD_AFTER_MS) { /* (the game's thread may have polled since the signal) */
			bool any = false;
			for (int v = 0; v < MAX_VOICES; v++)
				if (voices[v].used && voices[v].nch > 0) {
					poll_voice(v);
					any = true;
				}
			if (any) {
				Media_guardTurns++;
			}
		}
		media_unlock();
	}
}

/* a share of the Old 3DS's system core for this program: the 30 % that cia.rsf's MaxCpu allows, and 50 where it may be more
   (.3dsx). Above the program's limit a console refuses and Azahar only says yes; both keep the share from before */
static bool system_core(void)
{
	bool some = R_SUCCEEDED(APT_SetAppCpuTimeLimit(30));
	return R_SUCCEEDED(APT_SetAppCpuTimeLimit(50)) || some;
}

/* at the first play. Above the game's thread, so that it runs while that thread is busy; on the New 3DS on the fourth
   core (cia.rsf CanAccessCore2), where it takes nothing from the game; else on the game's core (it only reads and queues:
   a few ms in a long frame). Without it the sounds behave as before. */
static void guard_start(void)
{
	static bool tried;
	if (tried) {
		return;
	}
	tried = true;
	LightEvent_Init(&guardWake, RESET_ONESHOT);
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	prio = prio - 1 >= 0x18 ? prio - 1 : 0x18;
	bool isNew = false;
	APT_CheckNew3DS(&isNew);
	if (isNew) {
		guard = threadCreate(guard_main, NULL, 16 * 1024, prio, 2, false);
	} else if (system_core()) {
		/* the Old 3DS's system core #1 (sm63_3ds music.c): the guard runs through a long game frame there
		   without taking CPU from the game's own core */
		guard = threadCreate(guard_main, NULL, 16 * 1024, prio, 1, false);
	}
	if (guard == NULL) {
		guard = threadCreate(guard_main, NULL, 16 * 1024, prio, -2, false);
	}
	if (guard != NULL) {
		polled();
		ndspSetCallback(guard_callback, NULL);
	}
}

static void guard_stop(void)
{
	if (guard == NULL) {
		return;
	}
	ndspSetCallback(NULL, NULL);
	guardStop = true;
	LightEvent_Signal(&guardWake);
	threadJoin(guard, U64_MAX);
	threadFree(guard);
	guard = NULL;
}

/* the frames from this one on are made ahead of the screen (on), or shown at once again */
void Media3ds_lead(bool on, uint32_t frame)
{
	AS3_SKIP_ROOT_ONCE(cues);
	cueFrame = frame;
	cueOn = on;
}

/* is there room for the cues of one more frame? */
bool Media3ds_cueRoom(void)
{
	return cueTail - cueHead < CUES - CUES_A_FRAME;
}

/* does a sound from before this frame go on? */
bool Media3ds_goesOn(uint32_t frame)
{
	for (int v = 0; v < MAX_VOICES; v++) {
		if (voices[v].used && !voices[v].ending && !voices[v].over && (int32_t)(voices[v].begun - frame) < 0) {
			return true;
		}
	}
	return false;
}

/* this frame is on the screen: the thread that shows the frames */
void Media3ds_shown(uint32_t frame)
{
	while (cueHead != cueTail) {
		__dmb();
		const Cue *q = &cues[cueHead % CUES];
		if ((int32_t)(q->frame - frame) > 0) {
			break;
		}
		LightLock_Lock(&cueLock);
		const int v = slot_of_handle(q->voice);
		if (v >= 0 && !voices[v].over) {
			Voice *vo = &voices[v];
			if (q->kind == CUE_MIX) {
				vo->volume = q->volume, vo->pan = q->pan;
				apply_mix(v);
			} else {
				vo->go = q->kind == CUE_START;
				for (int c = 0; c < vo->nch && vo->ready; c++) { /* (one that is still read is started by voice_ready) */
					ndspChnSetPaused(vo->chn[c], q->kind == CUE_STOP);
				}
				vo->over = q->kind == CUE_STOP;
			}
		}
		LightLock_Unlock(&cueLock);
		cueHead++;
	}
}

void Media3ds_frame(void)
{
	/* names, paths, malloc and linear memory: no block (as3gc.c). Here, not at the first sound: a program without one had
	   its 240 KB scanned at every minor collection, 1.5 ms of 3 (Azahar, 2026-12-17) */
	game_lock();
	polled();
	for (int v = 0; v < MAX_VOICES; v++)
		if (voices[v].used && voices[v].over) {
			stop_now(v);
		}
	frame_now();
	game_unlock();
}

int FlashMediaBackend_load(const char *embedName, Number *lengthMs)
{
	FT_START(ftLoad, FT_MEDIA_LOAD, 0, 0, 0, 0);
	FT_START(ftLock, FT_MEDIA_LOCK, 0, 0, 0, 0);
	game_lock();
	FT_STOP(ftLock, FT_OK, 0);
	int id = load_now(embedName, lengthMs);
	game_unlock();
	FT_STOP(ftLoad, id < 0 ? FT_FAILED : FT_OK, id < 0 ? 0 : (uint32_t)id);
	return id;
}

int FlashMediaBackend_fromPcm(FlashPcmRead read, void *from, uint32_t samples, int channels, uint32_t rate, Number *lengthMs)
{
	game_lock();
	int id = fromPcm_now(read, from, samples, channels, rate, lengthMs);
	game_unlock();
	return id;
}

void FlashMediaBackend_refreshMix(void)
{
	game_lock();
	refreshMix_now();
	game_unlock();
}

bool Media3ds_giveOne(void)
{
	game_lock();
	bool gave = giveOne_now();
	game_unlock();
	return gave;
}

int FlashMediaBackend_play(int soundId, Number startTimeMs, int32_t loops, Number volume, Number pan)
{
	FT_START(ftPlay, FT_MEDIA_PLAY, (uint32_t)soundId + 1, 0, 0, MAX_VOICES);
	FT_START(ftLock, FT_MEDIA_LOCK, 0, 0, 0, 0);
	game_lock();
	FT_STOP(ftLock, FT_OK, 0);
	polled();
	int v = play_now(soundId, startTimeMs, loops, volume, pan);
	if (v >= 0) {
		guard_start();
	}
	game_unlock();
	FT_STOP(ftPlay, v < 0 ? FT_FAILED : FT_OK, v < 0 ? 0 : (uint32_t)v);
	return v;
}

void FlashMediaBackend_stop(int voice)
{
	game_lock();
	int v = slot_of_handle(voice);
	if (v >= 0) {
		voices[v].ending = cue(CUE_STOP, voice, 0, 0);
		if (!voices[v].ending) {
			stop_now(v);
		}
	}
	game_unlock();
}

void FlashMediaBackend_setTransform(int voice, Number volume, Number pan)
{
	game_lock();
	if (!cue(CUE_MIX, voice, volume, pan)) {
		setTransform_now(slot_of_handle(voice), volume, pan);
	}
	game_unlock();
}

Number FlashMediaBackend_position(int voice)
{
	game_lock();
	polled();
	int v = slot_of_handle(voice);
	Number ms = v >= 0 ? position_now(v) : 0;
	game_unlock();
	return ms;
}

bool FlashMediaBackend_finished(int voice)
{
	game_lock();
	polled();
	int v = slot_of_handle(voice);
	bool over = v < 0 ? true : poll_voice(v);
	game_unlock();
	return over;
}

void Media3ds_report(char *out, size_t size)
{
	game_lock();
	report_now(out, size);
	game_unlock();
}
