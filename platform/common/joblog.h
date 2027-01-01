/* EVERY HEAVY WORK OF A WHOLE PLAY, with its size and its time (PORT_CFLAGS=-DPORT_JOB_LOG, diagnosis only: jobs.bin in the game's data folder,
 * read by tools/jobs.py). The frame trace (frame_trace.h) tells everything about a few frames; here a few words are kept about all of them. The question it is
 * for: can the cost of a work be told from its size before it is done, and how long before its time was it asked for? No decision is made by it.
 *
 * Any thread may write: a place is taken by counting on, and the record counts once its number is in it. The game's thread writes the file between two frames.
 * Without the flag nothing of it is there. */
#ifndef JOBLOG_H
#define JOBLOG_H
#include <stdbool.h>
#include <stdint.h>

/* a, b, n of each */
enum JobKind {
	JOB_FRAME = 1,  /* the game's frame: free KB of the heap, of linear memory; frames that wait in the queue */
	JOB_PLAY,       /* its drawing: commands, KB uploaded */
	JOB_READ,       /* the reader's: file bytes */
	JOB_UNPACK,     /* the reader's: unpacked bytes, file bytes; flags 1: no room */
	JOB_PICTURE,    /* a picture that the game's thread read: unpacked bytes, file bytes; flags 1: only what is ready, 2: nothing came, 4: the reader had it */
	JOB_FONT,       /* the same for a font: size */
	JOB_PAGE,       /* a texture page: texels, bytes made; n: how often halved, | 16: packed source */
	JOB_BLUR, JOB_SHADOW, JOB_GRADIENT, JOB_MATRIX, /* the processor's filters: pixels, passes */
	JOB_KEEP,       /* a copy that is kept: pixels, children or filters; n: which (NativePicture.as) */
	JOB_PACK,       /* a finished frame that is packed */
	JOB_ASK,        /* a picture is told to come: name; flags 1: certain */
	JOB_NEED,       /* a picture is asked for by the program: name, unpacked bytes if known; flags 1: it is there, 2: again, its pixels had gone */
	JOB_HELP,       /* rows that the helper on the other core took from the game's thread */
	JOB_SHOW,       /* a packed frame that is unpacked for the screen */
	JOB_DROP,       /* what was told leaves a list: name (of its path: flags 1), bytes; n: why */
	JOB_ROOM,       /* the list of pictures, each frame: KB held, KB allowed; n: how many, flags 1: memory ran out once */
	JOB_KINDS
};

#ifdef PORT_JOB_LOG
typedef struct JobRecord {
	uint32_t seq, frame, end, us, a, b; /* end: microseconds of the platform's clock, it wraps */
	uint8_t kind, flags;
	uint16_t n;
} JobRecord;
enum { JOB_RING = 4096 };
extern JobRecord JobLog_ring[JOB_RING];
extern uint32_t JobLog_head, JobLog_now, JobLog_depth; /* JobLog_now: the game's frame */
uint64_t JobLog_us(void); /* the platform's clock, the same for every thread */

static inline void JobLog_put(int kind, uint64_t us, uint32_t a, uint32_t b, uint32_t n, uint32_t flags)
{
	const uint32_t at = __atomic_fetch_add(&JobLog_head, 1, __ATOMIC_RELAXED);
	JobRecord *r = &JobLog_ring[at % JOB_RING];
	r->end = (uint32_t)JobLog_us();
	r->frame = JobLog_now, r->us = us < UINT32_MAX ? (uint32_t)us : UINT32_MAX, r->a = a, r->b = b;
	r->kind = (uint8_t)kind, r->flags = (uint8_t)flags, r->n = (uint16_t)n;
	__atomic_store_n(&r->seq, at + 1, __ATOMIC_RELEASE);
}
static inline uint32_t JobLog_name(const char *p)
{
	uint32_t h = 2166136261u;
	while (*p != 0) {
		h = (h ^ (unsigned char)*p++) * 16777619u;
	}
	return h;
}
#define JOB_BEGIN(j) const uint64_t j = JobLog_us()
#define JOB_END(j, kind, a, b, n, flags) JobLog_put(kind, JobLog_us() - (j), (uint32_t)(a), (uint32_t)(b), (uint32_t)(n), (uint32_t)(flags))
/* on the game's thread: what runs inside another one of these has 128 in its flags */
#define JOB_ENTER(j) const uint64_t j = JobLog_us(); JobLog_depth++
#define JOB_LEAVE(j, kind, a, b, n, flags) do { \
	JobLog_depth--; \
	JobLog_put(kind, JobLog_us() - (j), (uint32_t)(a), (uint32_t)(b), (uint32_t)(n), (uint32_t)(flags) | (JobLog_depth > 0 ? 128u : 0u)); \
} while (0)
#define JOB_NOTE(kind, a, b, n, flags) JobLog_put(kind, 0, (uint32_t)(a), (uint32_t)(b), (uint32_t)(n), (uint32_t)(flags))
/* until the block is left (GCC) */
typedef struct { uint64_t since; uint32_t a, b; int kind; } JobScope;
static inline void JobLog_left(JobScope *s)
{
	JOB_LEAVE(s->since, s->kind, s->a, s->b, 0, 0);
}
#define JOB_SCOPE(kind, a, b) JobScope jobScope __attribute__((cleanup(JobLog_left))) = {JobLog_us(), (uint32_t)(a), (uint32_t)(b), (kind)}; JobLog_depth++
/* the library's kept copies (NativePicture.as): one may be made inside another */
extern uint64_t JobLog_keeps[8];
extern int JobLog_keepAt;
static inline void JobLog_keepBegin(void)
{
	JobLog_keeps[JobLog_keepAt++ & 7] = JobLog_us();
	JobLog_depth++;
}
static inline void JobLog_keepEnd(int which, int pixels, int parts)
{
	const uint64_t since = JobLog_keeps[--JobLog_keepAt & 7];
	JOB_LEAVE(since, JOB_KEEP, pixels, parts, which, 0);
}
#else
#define JOB_BEGIN(j) ((void)0)
#define JOB_END(j, kind, a, b, n, flags) ((void)0)
#define JOB_ENTER(j) ((void)0)
#define JOB_LEAVE(j, kind, a, b, n, flags) ((void)0)
#define JOB_NOTE(kind, a, b, n, flags) ((void)0)
#define JOB_SCOPE(kind, a, b) ((void)0)
static inline void JobLog_keepBegin(void) {}
static inline void JobLog_keepEnd(int which, int pixels, int parts) { (void)which, (void)pixels, (void)parts; }
#endif
#endif
