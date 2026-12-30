/* A single producer owns each ring. The reader runs only after its writer stops.
   Ticks are monotonic microseconds. PCs and the 3DS write little-endian records. */
#ifndef PLATFORM_COMMON_FRAME_TRACE_H
#define PLATFORM_COMMON_FRAME_TRACE_H

#include <stddef.h>
#include <stdint.h>

enum FtKind {
	FT_END, FT_STAGE, FT_SAFE, FT_READ, FT_SUBMIT, FT_QUEUE_WAIT, FT_DRAW,
	FT_ALLOC, FT_COMPACT, FT_PREPARE, FT_COLLECT, FT_HANDOFF, FT_UPLOAD, FT_SCREEN_WAIT,
	FT_FRAME, FT_ENTER, FT_AVM1, FT_WINDOW, FT_AFTER, FT_PACKED, FT_READAHEAD,
	FT_OPEN, FT_ALLOC_ATTEMPT, FT_PRESSURE, FT_REQUEST, FT_WORKER, FT_WORKER_IO, FT_UNPACK, FT_DELIVERY,
	FT_MEDIA_LOAD, FT_MEDIA_PLAY, FT_MEDIA_LOCK, FT_HEAP_FALLBACK, FT_SOUND_BUFFER,
	FT_OFFER, FT_RENEW, FT_DISCARD, FT_REJECT,
	FT_HEAP_RECOVERY, FT_HEAP_RETRY, FT_RECLAIM, FT_FORCED_COLLECTION,
	FT_SYNC_COLLECTION, FT_FILTER, FT_COPY, FT_BLIT
};
enum FtResult { FT_OK, FT_FAILED, FT_CANCELLED, FT_UNKNOWN };

typedef struct {
	uint64_t tick;
	uint32_t seq, frame, pass, id, parent, request, generation, kind, bytes, detail;
} FtEvent;

typedef struct {
	FtEvent *data;
	uint32_t capacity, count, next, seq, lost, pass;
} FtRing;

static inline void Ft_init(FtRing *r, FtEvent *data, uint32_t capacity)
{
	r->data = data;
	r->capacity = data ? capacity : 0;
	r->count = r->next = r->seq = r->lost = r->pass = 0;
}

static inline const FtEvent *Ft_at(const FtRing *r, uint32_t index)
{
	if (index >= r->count) {
		return NULL;
	}
	uint32_t pos = r->count == r->capacity ? r->next : 0;
	uint32_t left = r->capacity - pos;
	return &r->data[index < left ? pos + index : index - left];
}

static inline uint32_t Ft_put(FtRing *r, FtEvent event)
{
	/* Stop at exhaustion rather than reusing operation IDs within one capture. */
	if (r->capacity == 0 || r->seq == UINT32_MAX) {
		if (r->lost < UINT32_MAX) {
			r->lost++;
		}
		return 0;
	}
	event.seq = ++r->seq;
	event.pass = r->pass;
	if (event.kind != FT_END) {
		event.id = event.seq;
	}
	r->data[r->next] = event;
	if (++r->next == r->capacity) {
		r->next = 0;
	}
	if (r->count < r->capacity) {
		r->count++;
	} else {
		r->lost++;
	}
	return event.id;
}

static inline uint32_t Ft_begin(FtRing *r, uint64_t tick, uint32_t frame, uint32_t kind,
	uint32_t parent, uint32_t request, uint32_t generation, uint32_t bytes, uint32_t detail)
{
	FtEvent event = {tick, 0, frame, 0, 0, parent, request, generation, kind, bytes, detail};
	return Ft_put(r, event);
}

static inline void Ft_end(FtRing *r, uint64_t tick, uint32_t frame, uint32_t id, uint32_t result, uint32_t bytes)
{
	FtEvent event = {tick, 0, frame, 0, id, 0, 0, 0, FT_END, bytes, result};
	Ft_put(r, event);
}

#ifdef PORT_FRAME_TRACE
/* Only for the frame thread. Workers have their own rings and never touch this stack. */
typedef struct { uint32_t id, parent; } FtScope;
typedef struct {
	FtRing ring;
	uint64_t (*clock)(void);
	uint32_t frame, parent, first, last;
	int active, recovery, gap, peak;
	uint32_t expected;
	FtRing best;
	uint64_t startUs, bestUs;
} FtCapture;
extern FtCapture Ft_main;
extern FtRing Ft_worker;

static inline FtScope Ft_start(uint32_t kind, uint32_t request, uint32_t generation, uint32_t bytes, uint32_t detail)
{
	FtScope scope = {0, Ft_main.parent};
	if (Ft_main.peak && !scope.parent) {
		if (kind != FT_FRAME) {
			return scope;
		}
		if (Ft_main.frame != Ft_main.expected++) {
			Ft_main.gap = 1;
		}
	}
	if (Ft_main.recovery) {
		if (kind == FT_FRAME) {
			if (Ft_main.frame != Ft_main.expected) {
				Ft_main.gap = 1;
			}
			Ft_main.expected++;
			if (Ft_main.frame != Ft_main.first && Ft_main.frame != Ft_main.last) {
				return scope;
			}
		} else if (kind != FT_HEAP_RECOVERY && kind != FT_HEAP_RETRY && kind != FT_RECLAIM &&
			kind != FT_FORCED_COLLECTION && kind != FT_SYNC_COLLECTION &&
			kind != FT_HEAP_FALLBACK && kind != FT_PRESSURE && kind != FT_COMPACT) {
			return scope;
		}
	}
	uint64_t now = Ft_main.clock();
	if (Ft_main.peak && !scope.parent) {
		Ft_main.startUs = now;
	}
	scope.id = Ft_begin(&Ft_main.ring, now, Ft_main.frame, kind, scope.parent,
		request, generation, bytes, detail);
	Ft_main.parent = scope.id;
	return scope;
}

static inline void Ft_stop(FtScope scope, uint32_t result, uint32_t bytes)
{
	uint64_t now = Ft_main.clock();
	Ft_end(&Ft_main.ring, now, Ft_main.frame, scope.id, result, bytes);
	Ft_main.parent = scope.parent;
	if (Ft_main.peak && !scope.parent) {
		if (now < Ft_main.startUs || result != FT_OK) {
			Ft_main.gap = 1;
		}
		/* Swap descriptors, never copy the trace or allocate during playback.
		   Keep the first winner on ties, even when it overflowed. */
		FtEvent *next = Ft_main.ring.data;
		if (!Ft_main.best.count || now - Ft_main.startUs > Ft_main.bestUs) {
			Ft_main.bestUs = now - Ft_main.startUs;
			next = Ft_main.best.data;
			Ft_main.best = Ft_main.ring;
		}
		uint32_t pass = Ft_main.ring.pass;
		Ft_init(&Ft_main.ring, next, Ft_main.ring.capacity);
		Ft_main.ring.pass = pass;
	}
}

#define FT_START(name, kind, request, generation, bytes, detail) \
	FtScope name = {0, 0}; \
	if (Ft_main.active) { name = Ft_start(kind, request, generation, bytes, detail); }
#define FT_STOP(name, result, bytes) do { if ((name).id) { Ft_stop(name, result, bytes); } } while (0)
/* (for __attribute__((cleanup)): flash.h FLASH_FILTER_TRACE) */
static inline void Ft_scope_end(FtScope *scope)
{
	FT_STOP(*scope, FT_OK, 0);
}
#else
#define FT_START(name, kind, request, generation, bytes, detail) ((void)0)
#define FT_STOP(name, result, bytes) ((void)0)
#endif
#endif
