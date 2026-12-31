/* ONE JOB OVER ROWS, SHARED BY THE GAME'S THREAD AND A HELPER ON ANOTHER CORE. The job is cut into parts, and each of the two
 * takes the next part when it has finished one. A helper that comes late, because its core packs finished frames
 * (platform/3ds/framelead.h) or plays a sound, finds nothing left, and the game does not wait for it. Before, the
 * helper had a fixed half and the game waited until its core was free: a filter took 21 ms split and 16 ms alone
 * (littleFoot, Azahar, 2026-12-31).
 *
 * No calls of the console here: how the helper is woken and how the game waits for a part in work is the platform's. */
#ifndef ROWSHARE_H
#define ROWSHARE_H
#include <stdbool.h>
#include <stdint.h>
#ifdef _MSC_VER
#include <intrin.h>
static inline uint32_t rowshare_load(volatile uint32_t *p) { return (uint32_t)_InterlockedOr((volatile long *)p, 0); }
static inline void rowshare_store(volatile uint32_t *p, uint32_t v) { (void)_InterlockedExchange((volatile long *)p, (long)v); }
static inline uint32_t rowshare_add(volatile uint32_t *p) { return (uint32_t)_InterlockedIncrement((volatile long *)p); }
static inline bool rowshare_swap(volatile uint32_t *p, uint32_t was, uint32_t now)
{
	return (uint32_t)_InterlockedCompareExchange((volatile long *)p, (long)now, (long)was) == was;
}
#else
static inline uint32_t rowshare_load(volatile uint32_t *p) { return __atomic_load_n(p, __ATOMIC_SEQ_CST); }
static inline void rowshare_store(volatile uint32_t *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_SEQ_CST); }
static inline uint32_t rowshare_add(volatile uint32_t *p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
static inline bool rowshare_swap(volatile uint32_t *p, uint32_t was, uint32_t now)
{
	return __atomic_compare_exchange_n(p, &was, now, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
#endif

#define ROWSHARE_PARTS 8
#define ROWSHARE_CLOSED 0xFFu

typedef struct RowShare {
	volatile uint32_t word; /* the job's number << 8 | the next part. A part is taken by changing the whole word: a helper that
	                           looked at the job before this one takes nothing of it, and none of this one with its numbers */
	volatile uint32_t parts, finished;
	void (*fn)(void *ctx, int32_t from, int32_t to);
	void *ctx;
	int32_t rows;
} RowShare;

/* the game: a new job. The one before must be finished (RowShare_done) */
static inline void RowShare_open(RowShare *s, void (*fn)(void *, int32_t, int32_t), void *ctx, int32_t rows)
{
	const uint32_t job = ((rowshare_load(&s->word) >> 8) + 1) << 8;
	rowshare_store(&s->word, job | ROWSHARE_CLOSED);
	s->fn = fn, s->ctx = ctx, s->rows = rows;
	rowshare_store(&s->finished, 0);
	rowshare_store(&s->parts, (uint32_t)(rows < ROWSHARE_PARTS ? rows : ROWSHARE_PARTS));
	rowshare_store(&s->word, job);
}

/* takes the next part and does it. False: none is left */
static inline bool RowShare_step(RowShare *s)
{
	for (;;) {
		const uint32_t word = rowshare_load(&s->word), n = word & 0xFFu, parts = rowshare_load(&s->parts);
		if (n >= parts) {
			return false;
		}
		if (rowshare_swap(&s->word, word, word + 1)) {
			/* (the part is ours: the job stays until it is finished) */
			s->fn(s->ctx, (int32_t)((int64_t)s->rows * n / parts), (int32_t)((int64_t)s->rows * (n + 1) / parts));
			(void)rowshare_add(&s->finished);
			return true;
		}
	}
}

/* every part is finished */
static inline bool RowShare_done(RowShare *s)
{
	return rowshare_load(&s->finished) >= rowshare_load(&s->parts);
}
#endif
