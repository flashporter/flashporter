/* The embedded videos of a SWF (DefineVideoStream): NativePicture.video(name, frame) is the picture of one frame.
   The files are MPEG-1 in short groups that begin wherever the timeline jumps to (tools/swftimeline/video.py describes
   the file). The timeline shows one frame after the other: each costs one picture's decoding, a jump a few. The next
   picture is made ahead, on the 3DS by a thread that works while the game's waits for the screen (15 ms for 360x240 in
   Azahar, 2026-12-22); on the PC when it is asked for. */
#include "flash.h"
#include "gpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A decoder's three pictures are one block (389 KB for 360x240). After an hour's play the heap of a console that gives 64 MB had no
   hole of more than 256 KB: the decoder was not made, and the place of Lume's village and of its closing film stayed empty, without a
   word (Azahar, 2026-12-22). One such block is taken while the heap is whole (NativePicture_videoRoom) and kept from video to
   video; without it one from the heap, or from where the huge blocks go (as3.h as3_gc_spare_alloc). */
#define VIDEO_LARGE 4096
static struct { void *block; size_t bytes; bool used; } kept;
uint32_t Video_noHeap; /* for the checks: so many large blocks find no room in the heap */

static void *video_alloc(size_t bytes)
{
	if (kept.block != NULL && !kept.used && bytes >= VIDEO_LARGE && bytes <= kept.bytes) {
		kept.used = true;
		return kept.block;
	}
	void *p = NULL;
	if (bytes >= VIDEO_LARGE && Video_noHeap > 0) {
		Video_noHeap--;
	} else {
		p = malloc(bytes);
	}
	if (p == NULL && bytes >= VIDEO_LARGE && as3_gc_spare_alloc != NULL) {
		p = as3_gc_spare_alloc(bytes, 0, true);
	}
	if (p == NULL) {
		static uint32_t said;
		if (said++ < 8) {
			as3_report("a video found no room for %u KB: it is not shown", (unsigned)(bytes / 1024));
		}
	}
	return p;
}

static void video_free(void *p)
{
	if (p != NULL && p == kept.block) {
		kept.used = false;
	} else if (p != NULL && as3_gc_spare_has != NULL && as3_gc_spare_has(p)) {
		as3_gc_spare_free(p);
	} else {
		free(p);
	}
}
#define PLM_MALLOC(bytes) video_alloc(bytes)
#define PLM_FREE(p) video_free(p)
#define PLM_REALLOC(p, bytes) realloc(p, bytes) /* (its buffers that grow: none here) */

#define PLM_NO_STDIO
#define PL_MPEG_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "engine/codecs/pl_mpeg.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#if defined(__3DS__) || defined(_3DS)
#include <3ds.h>
#define VIDEO_THREAD
#endif

/* Two frames of one video can be seen at once (two placements), and each needs a picture of its own: the GPU's list
   shows a bitmap changed twice in a frame with its last content in both places. */
#define VIDEOS 4
#define VIDEO_IDLE 300 /* frames: a video not asked for as long gives its memory back at the next one's call */
#define VIDEO_GROUP_MAX (4u << 20)

typedef struct {
	uint32_t first, at; /* its first picture; where its bytes start */
} VideoGroup;

typedef struct {
	char *name;
	FILE *file;
	uint32_t width, height, pictures, groups, frames;
	uint16_t *shown;    /* by frame: the picture it shows */
	VideoGroup *group;  /* groups + 1 */
	uint8_t *bytes;     /* the group being decoded, dataSize bytes of it are room */
	size_t room;
	plm_buffer_t *buffer;
	plm_video_t *decoder;
	int32_t open;       /* which group is in bytes, -1 none */
	uint32_t next;      /* the picture the decoder gives next */
	int32_t picture;    /* the one in bitmap, -1 none */
	uint32_t asked;     /* Gpu_frameNo of the last use */
	BitmapData *bitmap;
	uint32_t *ahead;    /* a picture made ahead */
	int32_t aheadPicture; /* ... which, -1 none */
} Video;
static Video videos[VIDEOS];
static bool videoBusy; /* a call is running: running out of memory in it must not take its video away */

/* the picture being made ahead: until ahead_wait, v belongs to the thread (all but bitmap, picture and asked) */
static struct { Video *v; uint32_t picture; } job;
static void ahead_wait(const Video *v);

/* the pixels of a video that was closed, for the next one of that size: a new block of 337 KB finds no room among the small
   holes of an hour's play (Lume at 64 MB, Azahar, 2026-12-22) */
static struct {
	uint32_t width, height;
	uint32_t *ahead;
	BitmapData *bitmap;
} spare;

static void video_close(Video *v)
{
	ahead_wait(v);
	if (v->bitmap != NULL && Gpu_frameNo - v->asked > 2) { /* (nothing shows it any more) */
		free(spare.ahead);
		spare.width = v->width, spare.height = v->height;
		spare.ahead = v->ahead;
		spare.bitmap = v->bitmap;
		v->ahead = NULL;
	}
	if (v->decoder != NULL) {
		plm_video_destroy(v->decoder); /* (and its buffer) */
	} else if (v->buffer != NULL) {
		plm_buffer_destroy(v->buffer);
	}
	if (v->file != NULL) {
		fclose(v->file);
	}
	free(v->name);
	free(v->shown);
	free(v->group);
	free(v->bytes);
	free(v->ahead);
	memset(v, 0, sizeof *v);
}

/* memory ran out: they are opened again when they are asked for */
void Video_drop(void)
{
	for (int i = 0; i < VIDEOS && !videoBusy; i++) {
		video_close(&videos[i]);
	}
	if (!videoBusy) {
		free(spare.ahead);
		spare.ahead = NULL;
	}
}

static bool video_open(Video *v, const char *name)
{
	char path[512];
	as3_embed_path(path, sizeof path, name, "");
	uint32_t head[6];
	v->open = v->picture = v->aheadPicture = -1;
	v->name = malloc(strlen(name) + 1);
	if (v->name == NULL) {
		return false;
	}
	strcpy(v->name, name);
	v->file = fopen(path, "rb");
	if (v->file == NULL || fread(head, sizeof head, 1, v->file) != 1 || memcmp(head, "SVID", 4) != 0) {
		as3_report("missing or damaged video %s", path);
		return false;
	}
	v->width = head[1], v->height = head[2], v->pictures = head[3], v->groups = head[4], v->frames = head[5];
	if (v->width < 16 || v->width > 1024 || v->height < 16 || v->height > 1024 || v->pictures == 0 || v->pictures > 65536 ||
		v->groups == 0 || v->groups > v->pictures || v->frames == 0 || v->frames > 65536) {
		as3_report("damaged video %s", path);
		return false;
	}
	size_t table = (v->frames * sizeof(uint16_t) + 3) & ~(size_t)3;
	v->shown = malloc(table);
	v->group = malloc((v->groups + 1) * sizeof *v->group);
	if (v->shown == NULL || v->group == NULL || fread(v->shown, table, 1, v->file) != 1 ||
		fread(v->group, sizeof *v->group, v->groups + 1, v->file) != v->groups + 1) {
		as3_report("video %s cannot be read", path);
		return false;
	}
	for (uint32_t i = 0; i < v->groups; i++) {
		const VideoGroup *g = &v->group[i];
		if (g[1].first <= g->first || g[1].at <= g->at || g[1].at - g->at > VIDEO_GROUP_MAX) {
			as3_report("damaged video %s", path);
			return false;
		}
		if (g[1].at - g->at > v->room) {
			v->room = g[1].at - g->at;
		}
	}
	if (v->group[0].first != 0 || v->group[v->groups].first != v->pictures) {
		as3_report("damaged video %s", path);
		return false;
	}
	v->bytes = malloc(v->room);
	return v->bytes != NULL;
}

/* the group's bytes read, the decoder at its first picture */
static bool video_group(Video *v, uint32_t g)
{
	if (v->open == (int32_t)g) { /* a step back in the same group */
		plm_video_rewind(v->decoder);
		v->next = v->group[g].first;
		return true;
	}
	size_t size = v->group[g + 1].at - v->group[g].at;
	bool ok = fseek(v->file, (long)v->group[g].at, SEEK_SET) == 0 && fread(v->bytes, size, 1, v->file) == 1;
	if (!ok) {
		return false;
	}
	if (v->decoder == NULL) {
		if (job.v == v) {
			return false; /* the other thread: room is made by the game's own */
		}
		ahead_wait(NULL);
		for (int i = 0; i < VIDEOS && kept.used; i++) { /* the kept block is with a video that nothing shows any more */
			if (&videos[i] != v && videos[i].decoder != NULL && Gpu_frameNo - videos[i].asked > 2) {
				video_close(&videos[i]);
			}
		}
		v->buffer = plm_buffer_create_with_memory(v->bytes, size, 0);
		if (v->buffer == NULL) {
			return false;
		}
		v->decoder = plm_video_create_with_buffer(v->buffer, 1);
		if (v->decoder == NULL || !plm_video_has_header(v->decoder) || plm_video_get_width(v->decoder) != (int)v->width ||
			plm_video_get_height(v->decoder) != (int)v->height) {
			return false;
		}
		plm_video_set_no_delay(v->decoder, 1); /* no B pictures: each is complete when it is decoded */
	} else { /* every group has the same sequence header: the decoder keeps its three pictures */
		v->buffer->capacity = v->buffer->length = v->buffer->total_size = size;
	}
	plm_video_rewind(v->decoder);
	v->open = (int32_t)g;
	v->next = v->group[g].first;
	return true;
}

/* BT.601, 16..235, as Flash's own video: 16.16 parts of each sample's share, and the clamp as a table */
static int32_t yPart[256], rCr[256], gCr[256], gCb[256], bCb[256];
static uint8_t clampOf[1024]; /* of -384..639 */

static void colour_tables(void)
{
	if (yPart[255] != 0) {
		return;
	}
	for (int i = 0; i < 256; i++) {
		yPart[i] = (int32_t)((i - 16) * 1.164384 * 65536) + 32768;
		rCr[i] = (int32_t)((i - 128) * 1.596027 * 65536);
		gCr[i] = (int32_t)((i - 128) * -0.812968 * 65536);
		gCb[i] = (int32_t)((i - 128) * -0.391762 * 65536);
		bCb[i] = (int32_t)((i - 128) * 2.017232 * 65536);
	}
	for (int i = 0; i < 1024; i++) {
		int v = i - 384;
		clampOf[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
	}
}

static void video_colours(const plm_frame_t *f, uint32_t *out, uint32_t width, uint32_t height)
{
	colour_tables();
	const uint8_t *clamp = clampOf + 384;
	for (uint32_t row = 0; row < height; row++) {
		const uint8_t *y = f->y.data + (size_t)row * f->y.width;
		const uint8_t *cr = f->cr.data + (size_t)(row >> 1) * f->cr.width, *cb = f->cb.data + (size_t)(row >> 1) * f->cb.width;
		for (uint32_t col = 0; col < width; col += 2) {
			int32_t r = rCr[*cr], g = gCr[*cr] + gCb[*cb], b = bCb[*cb];
			cr++, cb++;
			for (uint32_t k = col; k < col + 2 && k < width; k++) {
				int32_t l = yPart[*y++];
				*out++ = 0xFF000000u | (uint32_t)clamp[(l + r) >> 16] << 16 | (uint32_t)clamp[(l + g) >> 16] << 8 | clamp[(l + b) >> 16];
			}
		}
	}
}

/* the colours of one picture. On either thread */
static bool video_make(Video *v, uint32_t picture, uint32_t *out)
{
	uint32_t g = v->open >= 0 ? (uint32_t)v->open : 0;
	if (v->group[g].first > picture) {
		g = 0;
	}
	while (v->group[g + 1].first <= picture) {
		g++;
	}
	if ((v->open != (int32_t)g || v->next > picture) && !video_group(v, g)) {
		return false;
	}
	plm_frame_t *f = NULL;
	while (v->next <= picture) {
		f = plm_video_decode(v->decoder);
		if (f == NULL) {
			v->open = -1;
			return false;
		}
		v->next++;
	}
	if (f == NULL) {
		return false;
	}
	video_colours(f, out, v->width, v->height);
	return true;
}

static void job_run(void)
{
	job.v->aheadPicture = video_make(job.v, job.picture, job.v->ahead) ? (int32_t)job.picture : -1;
}

#ifdef VIDEO_THREAD
static Thread thread;
static LightEvent wanted, done;
static volatile bool quit;

static void thread_main(void *arg)
{
	(void)arg;
	for (;;) {
		LightEvent_Wait(&wanted);
		if (quit) {
			return;
		}
		job_run();
		LightEvent_Signal(&done);
	}
}

/* below the game's thread; on the New 3DS on a core of its own (as readahead.c) */
static bool thread_there(void)
{
	static bool tried;
	if (tried) {
		return thread != NULL;
	}
	tried = true;
	LightEvent_Init(&wanted, RESET_ONESHOT);
	LightEvent_Init(&done, RESET_ONESHOT);
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	s32 low = prio + 1 < 0x3F ? prio + 1 : 0x3F;
	bool isNew = false;
	APT_CheckNew3DS(&isNew);
	if (isNew) {
		thread = threadCreate(thread_main, NULL, 32 * 1024, low, 2, false);
	}
	if (thread == NULL) {
		thread = threadCreate(thread_main, NULL, 32 * 1024, low, 0, false);
	}
	return thread != NULL;
}

void Video_exit(void)
{
	Video_drop();
	if (thread != NULL) {
		quit = true;
		LightEvent_Signal(&wanted);
		threadJoin(thread, U64_MAX);
		threadFree(thread);
		thread = NULL;
	}
}
#else
static bool thread_there(void)
{
	return true;
}
void Video_exit(void)
{
	Video_drop();
}
#endif

/* v is the caller's again (NULL: whichever it is) */
static void ahead_wait(const Video *v)
{
	if (job.v == NULL || (v != NULL && job.v != v)) {
		return;
	}
#ifdef VIDEO_THREAD
	LightEvent_Wait(&done);
#else
	job_run();
#endif
	job.v = NULL;
}

static void ahead_start(Video *v, uint32_t picture)
{
	if (picture >= v->pictures || !thread_there()) {
		return;
	}
	if (v->ahead == NULL && spare.width == v->width && spare.height == v->height) {
		v->ahead = spare.ahead;
		spare.ahead = NULL;
	}
	if (v->ahead == NULL) {
		v->ahead = malloc((size_t)v->width * v->height * sizeof *v->ahead);
		if (v->ahead == NULL) {
			return;
		}
	}
	ahead_wait(NULL); /* (one at a time: another video's) */
	job.picture = picture;
	job.v = v;
#ifdef VIDEO_THREAD
	LightEvent_Signal(&wanted);
#endif
}

/* v needs pixels: those of a video of its size that nothing shows any more, if there is one (it is opened again when it is asked for) */
static void room_from_others(const Video *v)
{
	for (int i = 0; i < VIDEOS && !(spare.bitmap != NULL && spare.width == v->width && spare.height == v->height); i++) {
		Video *w = &videos[i];
		if (w != v && w->bitmap != NULL && w->width == v->width && w->height == v->height && Gpu_frameNo - w->asked > 2) {
			video_close(w);
		}
	}
}

/* The room for a SWF's video, taken when its timeline is read and the heap is whole: later there may be no hole for it */
void NativePicture_videoRoom(const char *name)
{
	char path[512];
	uint32_t head[3] = {0, 0, 0};
	as3_embed_path(path, sizeof path, name, "");
	FILE *f = fopen(path, "rb");
	bool ok = f != NULL && fread(head, sizeof head, 1, f) == 1 && memcmp(head, "SVID", 4) == 0 && head[1] >= 16 && head[1] <= 1024 &&
		head[2] >= 16 && head[2] <= 1024;
	if (f != NULL) {
		fclose(f);
	}
	if (!ok || (spare.bitmap != NULL && spare.width * spare.height >= head[1] * head[2])) {
		return;
	}
	/* (the decoder's: three pictures of whole 16x16 blocks, the colours at half the size) */
	size_t frames = (size_t)((head[1] + 15) / 16) * ((head[2] + 15) / 16) * 256 * 3 / 2 * 3;
	if (!kept.used && kept.bytes < frames) {
		free(kept.block);
		kept.block = malloc(frames);
		kept.bytes = kept.block != NULL ? frames : 0;
	}
	free(spare.ahead);
	spare.width = head[1], spare.height = head[2];
	spare.ahead = malloc((size_t)head[1] * head[2] * sizeof *spare.ahead);
	spare.bitmap = BitmapData_new((int32_t)head[1], (int32_t)head[2], false, 0);
	if (spare.bitmap != NULL) {
		spare.bitmap->pack.keep = true;
		(void)BitmapData_pixelsNow(spare.bitmap); /* (they are made when they are needed: now) */
	}
}

static bool video_show(Video *v, uint32_t picture)
{
	ahead_wait(v);
	if (v->bitmap == NULL) {
		room_from_others(v);
	}
	if (v->bitmap == NULL && spare.width == v->width && spare.height == v->height) {
		v->bitmap = spare.bitmap;
		spare.bitmap = NULL;
	}
	if (v->bitmap == NULL) {
		v->bitmap = BitmapData_new((int32_t)v->width, (int32_t)v->height, false, 0);
		if (v->bitmap == NULL) {
			return false;
		}
		v->bitmap->pack.keep = true;
	}
	BITMAP_SETTLE(v->bitmap);
	BITMAP_WRITTEN(v->bitmap);
	v->bitmap->solid = false;
	if (v->aheadPicture == (int32_t)picture) {
		memcpy(v->bitmap->pixels, v->ahead, (size_t)v->width * v->height * sizeof *v->ahead);
	} else if (!video_make(v, picture, v->bitmap->pixels)) {
		v->picture = -1;
		return false;
	}
	v->picture = (int32_t)picture;
	ahead_start(v, picture + 1);
	return true;
}

/* the video to use for this frame: one that shows it, else one of this name not drawn in this frame (its decoder is
   most likely one picture before), else a free place, else the one not asked for the longest */
static Video *video_for(const char *name, int32_t frame)
{
	Video *same = NULL, *empty = NULL, *oldest = NULL;
	for (int i = 0; i < VIDEOS; i++) {
		Video *v = &videos[i];
		if (v->name != NULL && strcmp(v->name, name) != 0 && Gpu_frameNo - v->asked > VIDEO_IDLE) {
			video_close(v);
		}
		if (v->name == NULL) {
			empty = empty != NULL ? empty : v;
			continue;
		}
		if (strcmp(v->name, name) == 0) {
			uint32_t f = frame < 0 ? 0 : (uint32_t)frame < v->frames ? (uint32_t)frame : v->frames - 1;
			if (v->picture == v->shown[f]) {
				return v;
			}
			if (v->asked != Gpu_frameNo && (same == NULL || v->asked > same->asked)) {
				same = v;
			}
		}
		if (oldest == NULL || v->asked < oldest->asked) {
			oldest = v;
		}
	}
	if (same != NULL) {
		return same;
	}
	Video *v = empty != NULL ? empty : oldest;
	video_close(v);
	return v;
}

/* frame: the timeline's number (a placement's ratio), past the end the last one. NULL: it cannot be shown. The picture is
   the same object from frame to frame, with new pixels. */
BitmapData *NativePicture_video(const char *name, int32_t frame)
{
	if (name == NULL) {
		return NULL;
	}
	videoBusy = true;
	Flash_squeezeVideos();
	Video *v = video_for(name, frame);
	BitmapData *bd = NULL;
	if (v->name != NULL || video_open(v, name)) {
		uint32_t f = frame < 0 ? 0 : (uint32_t)frame < v->frames ? (uint32_t)frame : v->frames - 1;
		uint32_t picture = v->shown[f] < v->pictures ? v->shown[f] : v->pictures - 1;
		if (v->picture == (int32_t)picture || video_show(v, picture)) {
			bd = v->bitmap;
			v->asked = Gpu_frameNo;
		}
	}
	if (bd == NULL) {
		video_close(v);
	}
	videoBusy = false;
	return bd;
}
