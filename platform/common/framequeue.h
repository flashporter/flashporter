/* THE QUEUE OF FINISHED FRAMES: the program runs ahead of the screen, its finished frames wait here, and another
 * thread shows each one at its own time. A frame that takes 200 ms to make is then not seen: the frames made before it
 * are shown meanwhile. Making single operations cheaper never ended the stalls of the films (docs/MIMARI_HEDEFLER.md).
 *
 * Only the order, the times and the use of the buffers are here (no 3DS calls: tools/as2c/tests/c/checks_framequeue.c).
 * platform/3ds/framelead.h does the work with a lock around every call.
 *
 * A SET is one buffer for each screen. One is on the screen, one belongs to the frame that the GPU draws, the others
 * hold the next pictures; what does not fit is packed (framecode.h) and unpacked before its turn. A frame whose
 * picture is the one before it needs no set. */
#ifndef FLASH_FRAMEQUEUE_H
#define FLASH_FRAMEQUEUE_H
#include <stdbool.h>
#include <stdint.h>

enum { FRAMEQUEUE_LENGTH = 256, FRAMEQUEUE_SETS = 5 };
typedef enum { FQ_DRAWING, FQ_PICTURE, FQ_PACKED, FQ_SAME } FrameState; /* the GPU is at it; in its set; packed; as the frame before */
typedef enum { FQ_SLEEP, FQ_SHOW, FQ_PACK, FQ_UNPACK, FQ_DROP } FrameWork;

typedef struct FrameEntry {
	uint32_t frame;
	double ms; /* how long it stays on the screen */
	int set;   /* -1: none */
	FrameState state;
} FrameEntry;

typedef struct FrameQueue {
	FrameEntry entry[FRAMEQUEUE_LENGTH];
	uint32_t head, tail; /* counted on, never wrapped back: entry[n % LENGTH] */
	uint32_t skip;       /* the frames before this one are not shown any more (FrameQueue_skip) */
	int sets, shown;     /* shown: the set on the screen */
	int leaving;         /* the one before it: the screen reads it until its next picture begins (FrameQueue_left). -1: none */
	bool used[FRAMEQUEUE_SETS];
	double due;          /* when the next frame is to be shown */
	double behind;       /* ms that frames came too late in all: what a sound is ahead of the pictures */
	double pace;         /* ms that the program takes for a frame now (an average of the last ones) */
	double more;         /* ms that the frame shown last stays longer than its own time (or less) */
	double madeAt;       /* when it gave the last one, or had room for this one again */
	bool waited;         /* it waits for room */
	bool packing;        /* the picture of the frame `packed` is being packed: it is not shown until that is done */
	uint32_t packed;
	bool full;           /* no memory for another packed picture until one was shown */
	uint32_t late;       /* frames shown too late since the caller cleared it */
	double latest;       /* the longest of them */
} FrameQueue;

#define FRAMEQUEUE_HURRY 24.0 /* ms: the rest of a picture's packing (up to 16) and unpacking the next one (5) */
#define FRAMEQUEUE_JITTER 4.0   /* ms: a thread wakes this much too late without its being a late frame */
#define FRAMEQUEUE_CATCH_UP 0.2 /* the part of a frame's time that is left out while the pictures are behind their sound */
#define FRAMEQUEUE_BEHIND 2000.0
/* While the program needs more than a frame's time for a frame and less than this many ms of pictures wait, each one stays up to a third
   longer: the time that is missing is spread over many frames before the queue is empty, instead of one gap after another when it is */
#define FRAMEQUEUE_LOW 1500.0
#define FRAMEQUEUE_SLOWER (1 / 3.0)
#define FRAMEQUEUE_EASE 0.05 /* ... and from one frame to the next they get faster by this part of its time at most */

/* shown: the set that is on the screen now; due: when the first frame is to be shown */
static inline void FrameQueue_begin(FrameQueue *q, int sets, int shown, double due)
{
	*q = (FrameQueue){0};
	q->sets = sets, q->shown = shown, q->due = due, q->leaving = -1, q->waited = true;
	q->used[shown] = true;
}

static inline uint32_t FrameQueue_count(const FrameQueue *q)
{
	return q->tail - q->head;
}

static inline FrameEntry *FrameQueue_at(FrameQueue *q, uint32_t n)
{
	return &q->entry[n % FRAMEQUEUE_LENGTH];
}

/* the next frame with a picture of its own; q->tail: none */
static inline uint32_t framequeue_next(FrameQueue *q)
{
	uint32_t n = q->head;
	while (n != q->tail && FrameQueue_at(q, n)->state == FQ_SAME) {
		n++;
	}
	return n;
}

static inline int framequeue_free(const FrameQueue *q)
{
	int n = 0;
	for (int i = 0; i < q->sets; i++) {
		n += !q->used[i];
	}
	return n;
}

static inline int framequeue_set(FrameQueue *q)
{
	for (int i = 0; i < q->sets; i++) {
		if (!q->used[i]) {
			q->used[i] = true;
			return i;
		}
	}
	return -1;
}

/* a set for the frame that the program begins now; -1: not now. most: so many frames may wait (at most FRAMEQUEUE_LENGTH).
   The next picture comes first: while it is packed, one set stays free for it */
static inline int FrameQueue_take(FrameQueue *q, uint32_t most, double now)
{
	const uint32_t next = framequeue_next(q);
	const int keep = next != q->tail && FrameQueue_at(q, next)->state == FQ_PACKED ? 1 : 0;
	if (FrameQueue_count(q) >= most || framequeue_free(q) <= keep) {
		q->waited = true;
		return -1;
	}
	if (q->waited) {
		q->waited = false, q->madeAt = now; /* the wait is not the program's own time */
	}
	return framequeue_set(q);
}

/* the frame is made. same: its picture is the one before it, the set is given back */
static inline void FrameQueue_add(FrameQueue *q, uint32_t frame, double ms, int set, bool same, double now)
{
	const double took = now - q->madeAt < 4 * ms ? now - q->madeAt : 4 * ms; /* (one very long frame is a stall, not the pace) */
	q->pace += (took - q->pace) / 8;
	q->madeAt = now;
	*FrameQueue_at(q, q->tail) = (FrameEntry){frame, ms, same ? -1 : set, same ? FQ_SAME : FQ_DRAWING};
	if (same && set >= 0) {
		q->used[set] = false;
	}
	q->tail++;
}

/* the GPU has finished (it draws one frame at a time) */
static inline void FrameQueue_drawn(FrameQueue *q)
{
	for (uint32_t n = q->head; n != q->tail; n++) {
		if (FrameQueue_at(q, n)->state == FQ_DRAWING) {
			FrameQueue_at(q, n)->state = FQ_PICTURE;
		}
	}
}

/* is the first frame to be shown now? The thread asks this between the slices of a picture that it packs or unpacks too */
static inline bool FrameQueue_isDue(FrameQueue *q, double now)
{
	if (q->head == q->tail || (int32_t)(q->skip - q->head) > 0 || now < q->due - 0.5) {
		return false;
	}
	const FrameState first = FrameQueue_at(q, q->head)->state;
	return first == FQ_SAME || (first == FQ_PICTURE && q->leaving < 0 && !(q->packing && q->packed == q->head));
}

/* may a packing that has begun rest now, because the game wants the core? Not when the next picture is packed itself and its time
   is near: the thread must finish, then unpack that one. Before, it rested as long as the game had work for its helper, and
   with 14 frames waiting a picture came 62 ms late (Last of the Dashkin, 2582) */
static inline bool FrameQueue_mayRest(FrameQueue *q, double now)
{
	const uint32_t next = framequeue_next(q);
	return next == q->tail || FrameQueue_at(q, next)->state != FQ_PACKED ||
		q->due + (next - q->head) * FrameQueue_at(q, next)->ms - now > FRAMEQUEUE_HURRY;
}

/* what the showing thread does now, with the frame *n; FQ_SLEEP: nothing for *wait ms (negative: until something changes) */
static inline FrameWork FrameQueue_work(FrameQueue *q, double now, uint32_t *n, double *wait)
{
	*wait = -1;
	if (q->head == q->tail) {
		return FQ_SLEEP;
	}
	const FrameState first = FrameQueue_at(q, q->head)->state;
	if ((int32_t)(q->skip - q->head) > 0) {
		*n = q->head;
		return first == FQ_DRAWING ? FQ_SLEEP : FQ_DROP;
	}
	const uint32_t next = framequeue_next(q);
	if (FrameQueue_isDue(q, now)) {
		*n = q->head;
		return FQ_SHOW;
	}
	if (first == FQ_SAME || (first == FQ_PICTURE && q->leaving < 0)) {
		*wait = q->due - now;
	}
	if (next != q->tail && FrameQueue_at(q, next)->state == FQ_PACKED) {
		if (framequeue_free(q) > 0) {
			*n = next;
			return FQ_UNPACK;
		}
	} else if (framequeue_free(q) > 0) {
		return FQ_SLEEP;
	}
	/* no set for the program's next frame: the last picture is packed, never the next one to be shown */
	if (!q->full) {
		for (uint32_t i = q->tail; i-- != q->head && i != next;) {
			if (FrameQueue_at(q, i)->state == FQ_PICTURE) {
				*n = q->packed = i;
				q->packing = true;
				return FQ_PACK;
			}
		}
	}
	return FQ_SLEEP;
}

/* the picture of n is packed and its set is free; ok false: there was no memory for it, it stays */
static inline void FrameQueue_packed(FrameQueue *q, uint32_t n, bool ok)
{
	FrameEntry *e = FrameQueue_at(q, n);
	q->packing = false;
	if (!ok) {
		q->full = true;
		return;
	}
	q->used[e->set] = false;
	e->set = -1;
	e->state = FQ_PACKED;
}

/* the set that the picture of n is to be unpacked into; then FrameQueue_unpacked */
static inline int FrameQueue_unpackTo(FrameQueue *q, uint32_t n)
{
	return FrameQueue_at(q, n)->set = framequeue_set(q);
}

static inline void FrameQueue_unpacked(FrameQueue *q, uint32_t n)
{
	FrameQueue_at(q, n)->state = FQ_PICTURE;
	q->full = false;
}

/* the first frame goes on the screen now: its set, -1 when the picture stays. A frame that comes too late moves all after
   it; they are shown a little faster until the pictures are again where their sound is */
static inline int FrameQueue_show(FrameQueue *q, double now)
{
	FrameEntry *e = FrameQueue_at(q, q->head);
	const double late = now - q->due;
	double at = q->due;
	if (late >= FRAMEQUEUE_JITTER) {
		at = now;
		q->behind = q->behind + late < FRAMEQUEUE_BEHIND ? q->behind + late : FRAMEQUEUE_BEHIND;
		q->late++;
		q->latest = late > q->latest ? late : q->latest;
	}
	double more = 0;
	if (q->pace > e->ms) {
		const double left = (FrameQueue_count(q) - 1) * e->ms; /* ms of pictures behind this one */
		const double part = left < FRAMEQUEUE_LOW / 2 ? 1 : left < FRAMEQUEUE_LOW ? (FRAMEQUEUE_LOW - left) / (FRAMEQUEUE_LOW / 2) : 0;
		more = q->pace - e->ms < e->ms * FRAMEQUEUE_SLOWER ? q->pace - e->ms : e->ms * FRAMEQUEUE_SLOWER;
		more *= part;
	} else {
		more = -(q->behind < e->ms * FRAMEQUEUE_CATCH_UP ? q->behind : e->ms * FRAMEQUEUE_CATCH_UP);
	}
	more = more < q->more - e->ms * FRAMEQUEUE_EASE ? q->more - e->ms * FRAMEQUEUE_EASE : more;
	q->more = more;
	q->behind = q->behind + more < FRAMEQUEUE_BEHIND ? q->behind + more : FRAMEQUEUE_BEHIND;
	q->due = at + e->ms + more;
	const int set = e->set;
	if (set >= 0) {
		q->leaving = q->shown;
		q->shown = set;
	}
	q->full = false;
	q->head++;
	return set;
}

/* the screen has begun with the picture shown last */
static inline void FrameQueue_left(FrameQueue *q)
{
	if (q->leaving >= 0) {
		q->used[q->leaving] = false;
		q->leaving = -1;
	}
}

/* what waits is of no use any more (the player has gone to another scene): the newest picture is shown next, now */
static inline void FrameQueue_skip(FrameQueue *q, double now)
{
	uint32_t n = q->tail;
	while (n != q->head && FrameQueue_at(q, n - 1)->state == FQ_SAME) {
		n--;
	}
	if (n != q->head) {
		q->skip = n - 1;
		q->due = now, q->behind = 0;
	}
}

/* the first frame is let go without having been shown (its pages are the caller's) */
static inline void FrameQueue_drop(FrameQueue *q)
{
	const FrameEntry *e = FrameQueue_at(q, q->head);
	if (e->set >= 0) {
		q->used[e->set] = false;
	}
	q->full = false;
	q->head++;
}

/* the time stood still (the HOME menu): the next frame is due as long after now as it was after `since` */
static inline void FrameQueue_shift(FrameQueue *q, double ms)
{
	q->due += ms;
}
#endif
