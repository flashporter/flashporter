/* THE FRAMES ARE MADE AHEAD OF THE SCREEN while the program would not notice anything that the player does
 * (flash_port.h Flash_hears): a film, a scene of a game that only plays. Its frames are made as fast as they go and wait,
 * finished, in the queue of platform/common/framequeue.h; a thread of its own shows each one at its own time, with the
 * sounds that belong to it (media.c, the cues). A frame that takes 200 ms is then not seen. Once the program listens to the
 * player again the queue runs empty first, and its frames go to the screen at once as before: no press is answered later.
 *
 * The screens: citro3d copies a finished picture into libctru's back buffer and swaps. Here the copy (a display
 * transfer in the same GPU queue) goes into one of our sets of buffers, and the thread gives a set to the GSP. The sets are
 * libctru's own buffers (its upper ones have room for two pictures without 3D) and a lower one or two more.
 * The packed pictures are in pages of the ordinary heap, taken only while more than LEAD_LEAVE_KB of it is free.
 *
 * Static functions for platform/flash/main_3ds.c. Lead_* is called by the game's thread. */
#ifndef FRAMELEAD_H
#define FRAMELEAD_H
#include <3ds.h>
#include <citro3d.h>
#include <malloc.h>
#include "../common/framecode.h"
#include "../common/framequeue.h"
#include "clock3ds.h"
#include "gpu3ds.h"

enum {
	LEAD_PAGE_BYTES = 32 * 1024, LEAD_PAGES = 320, /* 10 MB: ~64 frames of both screens of a film */
	LEAD_LEAVE_KB = 6 * 1024,                      /* the program's: no page is taken below this, they are given back */
	LEAD_FEW_PAGES = 160, LEAD_PLENTY_KB = 13 * 1024, /* more than those only while so much stays free. Up to 10 MB at 6 MB free, and counted
	                                                  as free memory: littleFoot wrote 24 pictures to the card, a frame of 1.1 s */
	LEAD_PRESSED = 64, /* so many frames wait at most while there is something to press */
	LEAD_GROW_AGAIN = 5000,                        /* ms after the program needed them itself */
	LEAD_READY = 16,                               /* free pages kept for the next pictures */
	LEAD_LOG = 256,
	LEAD_TOP_WORDS = 400 * FRAMECODE_COLUMN, LEAD_BOTTOM_WORDS = 320 * FRAMECODE_COLUMN,
	LEAD_STRIDE = 720,
	LEAD_SLICE = 40 * FRAMECODE_COLUMN,            /* words packed at once (under 1 ms): then a frame may be due (lead_show) */
	LEAD_RIGHT_AT = 288000 /* the second picture of an upper buffer of libctru */
};
typedef enum { LEAD_OFF, LEAD_MAKE, LEAD_WAIT } LeadStep; /* frames go to the screen at once; make one now; there is no room yet */

typedef struct LeadSet {
	u8 *top, *right, *bottom; /* right: NULL without 3D */
} LeadSet;

static struct {
	LightLock lock; /* the queue, the pages */
	LightEvent wake, moved; /* for the thread; for the game's thread */
	Thread thread;
	bool on, stereo, paused, quit, again;
	volatile bool armed, drawn; /* the GPU has a frame of ours; it has finished it */
	FrameQueue q;
	LeadSet set[FRAMEQUEUE_SETS];
	u8 *extra[3];
	int taken; /* the set of the frame that is made now */
	void (*finished)(gxCmdQueue_s *); /* citro3d's own callback */
	/* the pages: page[i] with the next one of its list, first[entry]: the list of a packed picture */
	u32 *page[LEAD_PAGES];
	s16 next[LEAD_PAGES], first[FRAMEQUEUE_LENGTH], freeList;
	int pages, freePages;
	double growAt; /* no page is taken before this time: the program was short of memory */
	bool single; /* libctru draws into one buffer only (a test's pictures: read_dump_settings) */
	/* what was shown, for the log: written by the thread, read by the game's */
	struct { u32 frame, ms; } shown[LEAD_LOG];
	volatile u32 shownTail;
	u32 shownHead;
	u32 least, most; /* frames that waited, since the last line of the log */
	u32 packs, packTicks, unpacks, unpackTicks;
} lead = {.taken = -1, .freeList = -1};

/* the game waits for its helper on the packing thread's core (main_3ds.c pixel_split): packing stops between two slices until it
   is through, or until the next picture must be unpacked (FrameQueue_mayRest). What is due is still shown */
static volatile bool lead_giveWay;

extern u8 __C3D_Context[]; /* citro3d's own state: its GPU queue is the first thing in it (renderqueue.c) */
#define LEAD_GX ((gxCmdQueue_s *)__C3D_Context)

static double lead_ms(void)
{
	return (double)svcGetSystemTick() / CPU_TICKS_PER_MSEC;
}

/* the GPU has done everything that was asked of it (citro3d's callback, in the GSP's thread) */
static void lead_gpu_done(gxCmdQueue_s *queue)
{
	lead.finished(queue);
	if (lead.armed) {
		lead.armed = false;
		lead.drawn = true;
		LightEvent_Signal(&lead.wake);
	}
}

static void lead_present(const LeadSet *s)
{
	/* the modes: gfxPresentFramebuffer's (BGR8 in linear memory, 2D or two eyes) */
	gspPresentBuffer(GFX_TOP, 0, s->top, s->right != NULL ? s->right : s->top, LEAD_STRIDE,
		GSP_BGR8_OES | (s->right != NULL ? 0x20u : 0x40u) | 0x100u);
	gspPresentBuffer(GFX_BOTTOM, 0, s->bottom, s->bottom, LEAD_STRIDE, GSP_BGR8_OES | 0x100u);
}

/* ---- the pages (under the lock) ---- */

static void lead_pages_free(int entry)
{
	int p = lead.first[entry];
	while (p >= 0) {
		int next = lead.next[p];
		lead.next[p] = lead.freeList;
		lead.freeList = (s16)p;
		lead.freePages++;
		p = next;
	}
	lead.first[entry] = -1;
}

typedef struct LeadPages {
	int entry, last; /* packing: the list so far; unpacking: the page that is read */
} LeadPages;

static bool lead_more_out(FrameCodeOut *o)
{
	LeadPages *w = o->user;
	LightLock_Lock(&lead.lock);
	const int p = lead.freeList;
	if (p >= 0) {
		lead.freeList = lead.next[p];
		lead.freePages--;
		lead.next[p] = -1;
		if (w->last < 0) {
			lead.first[w->entry] = (s16)p;
		} else {
			lead.next[w->last] = (s16)p;
		}
		w->last = p;
	}
	LightLock_Unlock(&lead.lock);
	if (p < 0) {
		return false;
	}
	o->at = lead.page[p], o->end = o->at + LEAD_PAGE_BYTES / 4;
	return true;
}

static bool lead_more_in(FrameCodeIn *i)
{
	LeadPages *r = i->user;
	r->last = r->last < 0 ? lead.first[r->entry] : lead.next[r->last];
	if (r->last < 0) {
		return false;
	}
	i->at = lead.page[r->last], i->end = i->at + LEAD_PAGE_BYTES / 4;
	return true;
}

/* a frame whose time has come goes on the screen. Between the slices of the packing too */
static bool lead_show(void)
{
	LightLock_Lock(&lead.lock);
	if (lead.q.leaving >= 0 && !gspIsPresentPending(GFX_TOP) && !gspIsPresentPending(GFX_BOTTOM)) {
		FrameQueue_left(&lead.q);
		LightEvent_Signal(&lead.moved);
	}
	const double now = lead_ms();
	if (!lead.on || lead.paused || !FrameQueue_isDue(&lead.q, now)) {
		LightLock_Unlock(&lead.lock);
		return false;
	}
	const u32 frame = FrameQueue_at(&lead.q, lead.q.head)->frame;
	const int set = FrameQueue_show(&lead.q, now);
	if (set >= 0) {
		lead_present(&lead.set[set]);
	}
	const u32 waiting = FrameQueue_count(&lead.q);
	lead.least = waiting < lead.least ? waiting : lead.least;
	lead.most = waiting > lead.most ? waiting : lead.most;
	lead.shown[lead.shownTail % LEAD_LOG].frame = frame;
	lead.shown[lead.shownTail % LEAD_LOG].ms = (u32)clock_ms();
	__dmb();
	lead.shownTail++;
	LightLock_Unlock(&lead.lock);
	Media3ds_shown(frame);
	LightEvent_Signal(&lead.moved);
	return true;
}

static bool lead_mayRest(void)
{
	LightLock_Lock(&lead.lock);
	const bool may = FrameQueue_mayRest(&lead.q, lead_ms());
	LightLock_Unlock(&lead.lock);
	return may;
}

static bool lead_pack(const LeadSet *s, int entry)
{
	LeadPages w = {entry, -1};
	FrameCodeOut o = {NULL, NULL, lead_more_out, &w};
	const struct { u8 *at; u32 words; } part[3] = {{s->top, LEAD_TOP_WORDS}, {s->right, LEAD_TOP_WORDS}, {s->bottom, LEAD_BOTTOM_WORDS}};
	for (int i = 0; i < 3; i++) {
		if (part[i].at == NULL) {
			continue;
		}
		GSPGPU_InvalidateDataCache(part[i].at, part[i].words * 4); /* the GPU has written it */
		for (u32 at = 0; at < part[i].words; at += LEAD_SLICE) {
			if (!FrameCode_pack((const u32 *)part[i].at + at, part[i].words - at < LEAD_SLICE ? part[i].words - at : LEAD_SLICE, &o)) {
				return false;
			}
			(void)lead_show();
			while (lead_giveWay && lead_mayRest()) {
				svcSleepThread(200000);
				(void)lead_show();
			}
		}
	}
	return true;
}

static void lead_unpack(const LeadSet *s, int entry)
{
	LeadPages r = {entry, -1};
	FrameCodeIn in = {NULL, NULL, lead_more_in, &r};
	const struct { u8 *at; u32 words; } part[3] = {{s->top, LEAD_TOP_WORDS}, {s->right, LEAD_TOP_WORDS}, {s->bottom, LEAD_BOTTOM_WORDS}};
	for (int i = 0; i < 3; i++) {
		if (part[i].at != NULL) {
			for (u32 at = 0; at < part[i].words; at += LEAD_SLICE) {
				(void)FrameCode_unpack(&in, (u32 *)part[i].at + at, part[i].words - at < LEAD_SLICE ? part[i].words - at : LEAD_SLICE);
				(void)lead_show();
			}
			GSPGPU_FlushDataCache(part[i].at, part[i].words * 4);
		}
	}
}

/* ---- the thread that shows ---- */

static void lead_main(void *arg)
{
	(void)arg;
	for (;;) {
		(void)lead_show();
		LightLock_Lock(&lead.lock);
		if (lead.quit) {
			LightLock_Unlock(&lead.lock);
			return;
		}
#ifdef PORT_GPU_COST
		const double gpuLeft = Gpu3ds_costLeft();
#else
		const double gpuLeft = 0;
#endif
		if (lead.drawn && gpuLeft <= 0) {
			lead.drawn = false;
			FrameQueue_drawn(&lead.q);
		}
		uint32_t n = 0;
		double wait = -1;
		FrameWork work = FQ_SLEEP;
		if (lead.on && !lead.paused) {
			if (lead.again) { /* after the HOME menu */
				lead.again = false;
				lead_present(&lead.set[lead.q.shown]);
			}
			work = FrameQueue_work(&lead.q, lead_ms(), &n, &wait);
			if (work == FQ_SHOW) {
				LightLock_Unlock(&lead.lock);
				continue;
			}
			if (lead.drawn && (wait < 0 || wait > gpuLeft)) {
				wait = gpuLeft; /* (PORT_GPU_COST alone) */
			}
			if (lead.q.leaving >= 0 && (wait < 0 || wait > 1)) {
				wait = 1; /* its set is free as soon as the screen's next picture begins */
			}
		}
		int into = work == FQ_UNPACK ? FrameQueue_unpackTo(&lead.q, n) : -1;
		LightLock_Unlock(&lead.lock);
		const int entry = (int)(n % FRAMEQUEUE_LENGTH);
		const u64 began = svcGetSystemTick();
		if (work == FQ_PACK) {
			JOB_BEGIN(jobPack);
			const bool ok = lead_pack(&lead.set[FrameQueue_at(&lead.q, n)->set], entry);
			JOB_END(jobPack, JOB_PACK, 1, 0, 0, !ok);
			LightLock_Lock(&lead.lock);
			if (!ok) {
				lead_pages_free(entry);
			}
			FrameQueue_packed(&lead.q, n, ok);
			lead.packs++;
			lead.packTicks += (u32)(svcGetSystemTick() - began);
			LightLock_Unlock(&lead.lock);
			LightEvent_Signal(&lead.moved);
		} else if (work == FQ_DROP) {
			LightLock_Lock(&lead.lock);
			lead_pages_free(entry);
			FrameQueue_drop(&lead.q);
			LightLock_Unlock(&lead.lock);
			LightEvent_Signal(&lead.moved);
		} else if (work == FQ_UNPACK) {
			JOB_BEGIN(jobShow);
			lead_unpack(&lead.set[into], entry);
			JOB_END(jobShow, JOB_SHOW, 1, 0, 0, 0);
			LightLock_Lock(&lead.lock);
			lead_pages_free(entry);
			FrameQueue_unpacked(&lead.q, n);
			lead.unpacks++;
			lead.unpackTicks += (u32)(svcGetSystemTick() - began);
			LightLock_Unlock(&lead.lock);
			LightEvent_Signal(&lead.moved);
		} else if (wait < 0) {
			LightEvent_Wait(&lead.wake);
		} else {
			LightEvent_WaitTimeout(&lead.wake, (s64)(wait * 1000000.0) + 1000);
		}
	}
}

/* above the game's thread; on the New 3DS on the core of the pixel helper, so that packing takes nothing from the game */
static bool lead_thread(void)
{
	if (lead.thread != NULL) {
		return true;
	}
	LightLock_Init(&lead.lock);
	LightEvent_Init(&lead.wake, RESET_ONESHOT);
	LightEvent_Init(&lead.moved, RESET_ONESHOT);
	for (int i = 0; i < FRAMEQUEUE_LENGTH; i++) {
		lead.first[i] = -1;
	}
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	prio = prio - 2 >= 0x18 ? prio - 2 : 0x18;
	bool isNew = false;
	APT_CheckNew3DS(&isNew);
	if (isNew) {
		lead.thread = threadCreate(lead_main, NULL, 16 * 1024, prio, 2, false);
	}
	if (lead.thread == NULL) {
		lead.thread = threadCreate(lead_main, NULL, 16 * 1024, prio, -2, false);
	}
	return lead.thread != NULL;
}

/* ---- the game's thread ---- */

static void lead_outputs(C3D_RenderTarget *top, C3D_RenderTarget *right, C3D_RenderTarget *bottom, bool on)
{
	C3D_RenderTarget *t[3] = {top, right, bottom};
	for (int i = 0; i < 3; i++) {
		if (t[i] == NULL) {
			continue;
		}
		if (on) {
			Screen3ds_output(t[i], i == 2 ? GFX_BOTTOM : GFX_TOP, i == 1 ? GFX_RIGHT : GFX_LEFT);
		} else {
			C3D_RenderTargetDetachOutput(t[i]);
			/* citro2d turns what it draws by 90 degrees, as the screens are, only for a target that says it has one
			   (C2D_SceneTarget): without this every picture of the queue lay on its side, and no log said so. citro3d itself
			   goes by its own list of the screens' targets, from which this one is gone */
			t[i]->linked = true;
		}
	}
}

/* libctru's two buffers of a screen: [0] is the one that is shown */
static void lead_buffers(gfxScreen_t screen, u8 *buffer[2])
{
	gfxSetDoubleBuffering(screen, false);
	buffer[0] = gfxGetFramebuffer(screen, GFX_LEFT, NULL, NULL);
	gfxSetDoubleBuffering(screen, true);
	buffer[1] = gfxGetFramebuffer(screen, GFX_LEFT, NULL, NULL);
	gfxSetDoubleBuffering(screen, !lead.single);
}

static void lead_quiet(void) /* nothing is drawn, nothing waits to be shown */
{
	gxCmdQueueWait(LEAD_GX, -1);
	for (int i = 0; i < 200 && (gspIsPresentPending(GFX_TOP) || gspIsPresentPending(GFX_BOTTOM)); i++) {
		svcSleepThread(250000);
	}
}

static u8 *lead_buffer(int i, size_t bytes)
{
	lead.extra[i] = Gpu3ds_linearAlloc(bytes);
	if (lead.extra[i] != NULL) {
		GSPGPU_InvalidateDataCache(lead.extra[i], bytes);
	}
	return lead.extra[i];
}

static void lead_give(void)
{
	for (int i = 0; i < 3; i++) {
		if (lead.extra[i] != NULL) {
			linearFree(lead.extra[i]);
			lead.extra[i] = NULL;
		}
	}
	for (int i = 0; i < LEAD_PAGES; i++) {
		free(lead.page[i]);
		lead.page[i] = NULL;
	}
	lead.pages = lead.freePages = 0;
	lead.freeList = -1;
}

/* due: when the first frame made ahead is to be shown */
static bool lead_begin(C3D_RenderTarget *top, C3D_RenderTarget *right, C3D_RenderTarget *bottom, bool stereo, double due)
{
	if (!lead_thread()) {
		return false;
	}
	lead_quiet();
	u8 *up[2], *low[2];
	lead_buffers(GFX_TOP, up);
	lead_buffers(GFX_BOTTOM, low);
	lead.stereo = stereo;
	lead.set[0] = (LeadSet){up[0], stereo ? up[0] + LEAD_RIGHT_AT : NULL, low[0]};
	lead.set[1] = (LeadSet){up[1], stereo ? up[1] + LEAD_RIGHT_AT : NULL, low[1]};
	int sets = 2;
	const size_t lowBytes = LEAD_BOTTOM_WORDS * 4;
	if (stereo) {
		u8 *t = lead_buffer(0, 2 * LEAD_RIGHT_AT), *b = lead_buffer(1, lowBytes);
		if (t != NULL && b != NULL) {
			lead.set[sets++] = (LeadSet){t, t + LEAD_RIGHT_AT, b};
		}
	} else {
		for (int i = 0; i < 2; i++) {
			u8 *b = lead_buffer(i, lowBytes);
			if (b != NULL) {
				lead.set[sets++] = (LeadSet){up[1 - i] + LEAD_RIGHT_AT, NULL, b};
			}
		}
	}
	if (sets < 3) {
		lead_give();
		return false;
	}
	lead_outputs(top, right, bottom, false);
	if (LEAD_GX->callback != lead_gpu_done) {
		lead.finished = LEAD_GX->callback;
		LEAD_GX->callback = lead_gpu_done;
	}
	LightLock_Lock(&lead.lock);
	FrameQueue_begin(&lead.q, sets, 0, due);
	lead.armed = lead.drawn = lead.paused = lead.again = false;
	lead.least = FRAMEQUEUE_LENGTH, lead.most = 0;
	lead.taken = -1;
	lead.on = true;
	LightLock_Unlock(&lead.lock);
	return true;
}

/* every frame has been shown: the picture on the screen goes into libctru's own buffers, citro3d has the screens again */
static void lead_end(C3D_RenderTarget *top, C3D_RenderTarget *right, C3D_RenderTarget *bottom)
{
	LightLock_Lock(&lead.lock);
	lead.on = false;
	const LeadSet s = lead.set[lead.q.shown];
	LightLock_Unlock(&lead.lock);
	lead_quiet();
	u8 *up[2], *low[2];
	lead_buffers(GFX_TOP, up);
	lead_buffers(GFX_BOTTOM, low);
	LeadSet to = s;
	/* libctru's shown buffer must be the one on the screen: it draws into the other one */
	if (s.top != up[0]) {
		to.top = up[0];
		const size_t half = LEAD_TOP_WORDS * 4;
		GSPGPU_InvalidateDataCache(s.top, half);
		memcpy(to.top, s.top, half);
		GSPGPU_FlushDataCache(to.top, half);
		if (s.right != NULL) {
			to.right = up[0] + LEAD_RIGHT_AT;
			GSPGPU_InvalidateDataCache(s.right, half);
			memcpy(to.right, s.right, half);
			GSPGPU_FlushDataCache(to.right, half);
		}
	}
	if (s.bottom != low[0]) {
		to.bottom = low[0];
		GSPGPU_InvalidateDataCache(s.bottom, LEAD_BOTTOM_WORDS * 4);
		memcpy(to.bottom, s.bottom, LEAD_BOTTOM_WORDS * 4);
		GSPGPU_FlushDataCache(to.bottom, LEAD_BOTTOM_WORDS * 4);
	}
	lead_present(&to);
	lead_quiet();
	lead_give();
	lead_outputs(top, right, bottom, true);
}

/* the free pages go back to the heap */
static bool lead_shrink(int keep)
{
	bool made = false;
	LightLock_Lock(&lead.lock);
	while (lead.freePages > keep) {
		const int p = lead.freeList;
		lead.freeList = lead.next[p];
		free(lead.page[p]);
		lead.page[p] = NULL;
		lead.pages--, lead.freePages--;
		made = true;
	}
	LightLock_Unlock(&lead.lock);
	return made;
}

/* Flash_lentHook. all: waits until the packed frames have been shown: meanwhile the screen goes on */
static bool Lead_lent(bool all)
{
	if (!lead.on) {
		return false;
	}
	lead.growAt = lead_ms() + LEAD_GROW_AGAIN;
	bool made = lead_shrink(0);
	for (int i = 0; all && lead.pages > 0 && i < 1000; i++) {
		LightEvent_WaitTimeout(&lead.moved, 4000000);
		made = lead_shrink(0) || made;
	}
	return made;
}

/* the pages: as many as the next pictures want, as long as the program has enough memory left */
static void lead_grow(uint32_t (*freeKB)(void))
{
	static u32 turn;
	if ((turn++ & 3) != 0) {
		return;
	}
	uint32_t left = freeKB();
	LightLock_Lock(&lead.lock);
	const int ready = lead.freePages;
	LightLock_Unlock(&lead.lock);
	if (left < LEAD_LEAVE_KB / 2) {
		(void)lead_shrink(0);
		return;
	}
	if (ready > 3 * LEAD_READY) { /* nothing is packed now: they are of more use to the program */
		(void)lead_shrink(2 * LEAD_READY);
	}
	if (lead_ms() < lead.growAt) {
		return;
	}
	int slot = 0;
	for (int i = ready; i < LEAD_READY && lead.pages < LEAD_PAGES && left > (lead.pages < LEAD_FEW_PAGES ? LEAD_LEAVE_KB : LEAD_PLENTY_KB); i++) {
		u32 *p = malloc(LEAD_PAGE_BYTES);
		if (p == NULL) {
			return;
		}
		left -= LEAD_PAGE_BYTES / 1024;
		while (lead.page[slot] != NULL) {
			slot++;
		}
		LightLock_Lock(&lead.lock);
		lead.page[slot] = p;
		lead.next[slot] = lead.freeList;
		lead.freeList = (s16)slot;
		lead.pages++, lead.freePages++;
		lead.q.full = false;
		LightLock_Unlock(&lead.lock);
	}
}

/* once a turn of the main loop. allowed: the program notices nothing of the player now; most: so many frames may wait */
static LeadStep Lead_step(bool allowed, bool stereo, uint32_t most, double due, uint32_t (*freeKB)(void), C3D_RenderTarget *top, C3D_RenderTarget *right,
	C3D_RenderTarget *bottom)
{
	static double refused;
	if (!lead.on) {
		if (!allowed || (refused != 0 && lead_ms() < refused)) {
			return LEAD_OFF;
		}
		if (!lead_begin(top, right, bottom, stereo, due)) {
			refused = lead_ms() + 5000; /* no memory for a third picture: asked again later */
			return LEAD_OFF;
		}
		Media3ds_lead(true, 0);
	}
	if (!allowed || stereo != lead.stereo) {
		LightLock_Lock(&lead.lock);
		const bool through = FrameQueue_count(&lead.q) == 0;
		LightLock_Unlock(&lead.lock);
		if (!through) {
			LightEvent_WaitTimeout(&lead.moved, 4000000);
			return LEAD_WAIT;
		}
		Media3ds_shown(0x7FFFFFFF); /* (nothing is left: every frame had its cues) */
		Media3ds_lead(false, 0);
		lead_end(top, right, bottom);
		return LEAD_OFF;
	}
	lead_grow(freeKB);
	if (lead.taken < 0) {
		LightLock_Lock(&lead.lock);
		lead.taken = FrameQueue_take(&lead.q, Media3ds_cueRoom() ? most : 0, lead_ms());
		LightLock_Unlock(&lead.lock);
	}
	if (lead.taken < 0) {
		LightEvent_WaitTimeout(&lead.moved, 4000000);
		return LEAD_WAIT;
	}
	return LEAD_MAKE;
}

/* the frame is recorded in the GPU's commands: its pictures into its set, instead of C3D_FrameEnd. same: nothing was drawn */
static void Lead_submit(uint32_t frame, double ms, bool same, C3D_RenderTarget *top, C3D_RenderTarget *right, C3D_RenderTarget *bottom)
{
	const LeadSet s = lead.set[lead.taken];
	if (!same) {
		const u32 flags = SCREEN3DS_TRANSFER;
		C3D_SyncDisplayTransfer((u32 *)top->frameBuf.colorBuf, GX_BUFFER_DIM(240, 400), (u32 *)s.top, GX_BUFFER_DIM(240, 400), flags);
		if (s.right != NULL) {
			C3D_SyncDisplayTransfer((u32 *)right->frameBuf.colorBuf, GX_BUFFER_DIM(240, 400), (u32 *)s.right, GX_BUFFER_DIM(240, 400), flags);
		}
		C3D_SyncDisplayTransfer((u32 *)bottom->frameBuf.colorBuf, GX_BUFFER_DIM(240, 320), (u32 *)s.bottom, GX_BUFFER_DIM(240, 320), flags);
	}
	LightLock_Lock(&lead.lock);
	FrameQueue_add(&lead.q, frame, ms, lead.taken, same, lead_ms());
	lead.taken = -1;
	LightLock_Unlock(&lead.lock);
	if (!same) {
		lead.armed = true; /* (the GPU begins at C3D_FrameEnd) */
	}
	C3D_FrameEnd(0);
	if (same) {
		LightEvent_Signal(&lead.wake);
	}
}

/* the frames that wait belong to a scene that the player has left */
#ifdef PORT_JOB_LOG
static u32 Lead_waiting(void)
{
	return lead.on ? FrameQueue_count(&lead.q) : 0;
}
#endif

static u32 Lead_skip(void)
{
	LightLock_Lock(&lead.lock);
	FrameQueue_skip(&lead.q, lead_ms());
	const u32 left = lead.q.skip - lead.q.head;
	LightLock_Unlock(&lead.lock);
	LightEvent_Signal(&lead.wake);
	return (int32_t)left > 0 ? left : 0;
}

/* waits until every finished frame has been shown */
static void Lead_drain(void)
{
	for (int i = 0; lead.on && i < 2000; i++) {
		LightLock_Lock(&lead.lock);
		const bool through = FrameQueue_count(&lead.q) == 0 && lead.q.leaving < 0;
		LightLock_Unlock(&lead.lock);
		if (through) {
			return;
		}
		LightEvent_WaitTimeout(&lead.moved, 4000000);
	}
}

/* the framebuffer that is on the screen now (Screen3ds_dump); NULL: libctru's own */
static const u8 *Lead_shown(gfxScreen_t screen, gfx3dSide_t side)
{
	if (!lead.on) {
		return NULL;
	}
	const LeadSet *s = &lead.set[lead.q.shown];
	const u8 *at = screen == GFX_BOTTOM ? s->bottom : side == GFX_RIGHT && s->right != NULL ? s->right : s->top;
	GSPGPU_InvalidateDataCache((void *)at, (screen == GFX_BOTTOM ? LEAD_BOTTOM_WORDS : LEAD_TOP_WORDS) * 4);
	return at;
}

/* the HOME menu and sleep: the time stands still */
static void Lead_pause(bool pause)
{
	static double since;
	if (!lead.on) {
		return;
	}
	LightLock_Lock(&lead.lock);
	if (pause && !lead.paused) {
		since = lead_ms();
	} else if (!pause && lead.paused) {
		FrameQueue_shift(&lead.q, lead_ms() - since);
		lead.again = true;
	}
	lead.paused = pause;
	LightLock_Unlock(&lead.lock);
	LightEvent_Signal(&lead.wake);
}

/* the program ends: what still waits is not shown any more */
static void Lead_exit(void)
{
	if (lead.thread == NULL) {
		return;
	}
	LightLock_Lock(&lead.lock);
	lead.quit = true;
	lead.on = false;
	LightLock_Unlock(&lead.lock);
	LightEvent_Signal(&lead.wake);
	threadJoin(lead.thread, U64_MAX);
	threadFree(lead.thread);
	lead.thread = NULL;
	Media3ds_shown(0x7FFFFFFF);
	Media3ds_lead(false, 0);
}

/* the next frame that was shown; false: none that the log has not */
static bool Lead_next(u32 *frame, u32 *ms)
{
	if (lead.shownHead == lead.shownTail) {
		return false;
	}
	__dmb();
	*frame = lead.shown[lead.shownHead % LEAD_LOG].frame, *ms = lead.shown[lead.shownHead % LEAD_LOG].ms;
	lead.shownHead++;
	return true;
}

static void Lead_report(FILE *log)
{
	if (!lead.on) {
		return;
	}
	LightLock_Lock(&lead.lock);
	const u32 late = lead.q.late, least = lead.least, most = lead.most, packs = lead.packs, pack = lead.packTicks, unpack = lead.unpackTicks, unpacks = lead.unpacks;
	const double latest = lead.q.latest, pace = lead.q.pace, behind = lead.q.behind;
	const int used = lead.pages - lead.freePages, pages = lead.pages;
	lead.q.late = 0, lead.q.latest = 0;
	lead.least = FRAMEQUEUE_LENGTH, lead.most = 0;
	lead.packs = lead.packTicks = lead.unpacks = lead.unpackTicks = 0;
	LightLock_Unlock(&lead.lock);
	fprintf(log, "   made ahead: %lu to %lu frames waiting, %d sets, %lu packed (%.1f ms, unpacked %.1f ms), %lu of %lu KB in use; shown too late %lu, the longest %.0f ms; a frame takes %.0f ms, %.0f ms behind; waited %lu ms for a sound's place\n",
		(unsigned long)least, (unsigned long)most, lead.q.sets, (unsigned long)packs, packs ? pack / CPU_TICKS_PER_MSEC / packs : 0.0,
		unpacks ? unpack / CPU_TICKS_PER_MSEC / unpacks : 0.0, (unsigned long)used * (LEAD_PAGE_BYTES / 1024),
		(unsigned long)pages * (LEAD_PAGE_BYTES / 1024), (unsigned long)late, latest, pace, behind, (unsigned long)Media3ds_roomWaits);
	Media3ds_roomWaits = 0;
}
#endif
