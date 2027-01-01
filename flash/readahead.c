/* Files read ahead of time (readahead.h): the next pictures of a SWF's timeline and the files a
   game names with NativePicture.ahead, read on threads of their own so that the game's thread
   does not wait on the SD card / romfs. ADAPTATION of Super Mario 63 3DS's source/readahead.c
   (2026-12-19): FlashPorter's pictures are .argb files, opened by embed_read_file /
   embed_read_packed_file through aheadOpen(), and the raw file goes into the slot. */
#include "readahead.h"
#include "../platform/common/joblog.h"
#include "../platform/common/frame_trace.h"
#include "../as3/as3.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(__3DS__) || defined(_3DS)
#include <3ds.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

typedef LightLock Lock;
static void lockInit(Lock *l) { LightLock_Init(l); }
static void lockTake(Lock *l) { LightLock_Lock(l); }
static void lockGive(Lock *l) { LightLock_Unlock(l); }
static void nap(void) { svcSleepThread(1000 * 1000); }

#define SLOTS 224 /* the list of pictures (flash.c SOON, 192) at once, and what else is wanted */
#define PATH_LEN 192
/* what may wait in memory (raw .argb files, usually under 100 KB; the largest in the games 1 MB) */
#define BUDGET (2u << 20)
/* the largest file a worker reads: larger pictures are left to the game's thread */
#define LARGEST (1u << 20)
/* frames a file stays ready without being wanted again: longer than the timeline looks ahead (SwfClip.AHEAD, 50). At 45 each picture that was asked for
   in time was thrown away a few frames before it was shown (littleFoot's backdrops, 2027-01-01) */
#define KEEP_FRAMES 64
/* ... and a small one, which takes next to nothing: mostly a picture that found no room to be unpacked, so it is unpacked where it is shown, and
   must not be read from the card there as well */
#define KEEP_SMALL_FRAMES 900
#define KEEP_SMALL (16u << 10)
/* one worker: it reads a file and unpacks it (Embed_unpackFile: 7 ms of 9 for a page of a large picture, Lume) */
#define WORKERS 1
#if defined(PORT_FRAME_TRACE) && WORKERS != 1
#error Allocate one frame trace ring per reader
#endif
#define WORKER_STACK (32 * 1024)
/* what a LOAD_IDLE file may take of the budget, at most, with what is held */
#define IDLE_ROOM ((256u << 10) + 65536)

typedef enum { FREE, QUEUED, LOADING, READY, FAILED } State;

typedef struct {
	char path[PATH_LEN];
	uint32_t hash; /* of the path */
	void *token;   /* whose it is (aheadWantFor) */
	bool left;     /* that one knows that it is here (aheadLeave) */
	State state;
	bool cancel;   /* let go while a thread was reading it */
	bool visible;
	int prio;
	unsigned order; /* when it was first wanted */
#ifdef PORT_FRAME_TRACE
	/* Published under the queue lock. No worker reads the main ring or its clock state. */
	uint64_t (*traceClock)(void);
	uint32_t traceFrame, tracePass;
#endif
	unsigned seen;  /* the frame it was last wanted */
	void *data;
	size_t size;
} Slot;

static AS3_PLAIN Slot slots[SLOTS]; /* (malloc's memory) */
static Lock lock;
static bool lockReady;
static volatile bool quit, started;
static size_t held; /* bytes of the ready ones */
static unsigned frameNo, orderNo;
static int hits, misses;
static Thread threads[WORKERS];

static bool readFile(const char *path, void **data, size_t *size)
{
	int fd = open(path, O_RDONLY);
	if (fd < 0) {
		return false;
	}
	off_t end = lseek(fd, 0, SEEK_END);
	if (end <= 0 || (uint64_t)end > LARGEST || lseek(fd, 0, SEEK_SET) < 0) {
		close(fd);
		return false;
	}
	size_t n = (size_t)end;
	uint8_t *d = malloc(n);
	if (d == NULL) {
		close(fd);
		return false;
	}
	size_t got = 0;
	while (got < n) {
		ssize_t r = read(fd, d + got, n - got);
		if (r < 0 && errno == EINTR) {
			continue;
		}
		if (r <= 0) {
			break;
		}
		got += (size_t)r;
	}
	close(fd);
	if (got != n) {
		free(d);
		return false;
	}
	*data = d;
	*size = n;
	return true;
}

static void letGo(Slot *s);

#ifdef PORT_FRAME_TRACE
/* The tag groups likely matches only. The slot and order, never this hash,
   identify a specific request. Do not write paths or allocate under lock. */
static uint32_t pathTag(const char *p)
{
	uint32_t tag = 2166136261u;
	while (p && *p) {
		tag = (tag ^ (unsigned char)*p++) * 16777619u;
	}
	return tag ? tag : 1;
}

enum { DROP_AGE = 1, DROP_FORGET, DROP_SLOT, DROP_ROOM };

static void traceDiscard(const Slot *s, unsigned reason)
{
	if (s->state == LOADING && s->cancel) {
		return;
	}
	if (reason == DROP_ROOM) {
		/* makeRoom runs on the reader. No access to main-thread state. */
		if (s->traceClock) {
			Ft_worker.pass = s->tracePass;
			uint64_t tick = s->traceClock();
			uint32_t id = Ft_begin(&Ft_worker, tick, s->traceFrame, FT_DISCARD, 0,
				s->order + 1, (uint32_t)(s - slots) + 1, s->size, reason);
			Ft_end(&Ft_worker, tick, s->traceFrame, id, FT_OK, pathTag(s->path));
		}
		return;
	}
	FT_START(drop, FT_DISCARD, s->order + 1, (uint32_t)(s - slots) + 1, s->size, reason);
	FT_STOP(drop, FT_OK, pathTag(s->path));
}
#else
#define traceDiscard(slot, reason) ((void)0)
#endif

/* the next one to read: the soonest needed, then the first wanted */
static Slot *nextJob(void)
{
	Slot *best = NULL;
	for (int i = 0; i < SLOTS; i++) {
		Slot *s = &slots[i];
		if (s->state == QUEUED && (best == NULL || s->prio < best->prio ||
			(s->prio == best->prio && (s->visible != best->visible ? s->visible :
				s->prio == LOAD_FRAME ? s->order > best->order : s->order < best->order)))) {
			best = s;
		}
	}
	return best;
}

/* the budget is spent: a ready one needed later than s makes room for it. Among equals the one asked for first is shown first: s waits for it
   (what is not wanted any more goes by itself, aheadTick, aheadForget) */
static bool makeRoom(const Slot *s)
{
	Slot *v = NULL;
	for (int i = 0; i < SLOTS; i++) {
		Slot *o = &slots[i];
		if (o->state != READY || o->prio <= s->prio) {
			continue;
		}
		if (v == NULL || o->seen < v->seen || (o->seen == v->seen && o->prio > v->prio)) {
			v = o;
		}
	}
	if (v == NULL) {
		return false;
	}
	traceDiscard(v, DROP_ROOM);
	letGo(v);
	return true;
}

static void worker(void *arg)
{
	(void)arg;
	void *work = malloc(as3_inflate_work());
	while (!quit) {
		lockTake(&lock);
		Slot *s = nextJob();
		if (s != NULL && s->prio == LOAD_IDLE) {
			if (held + IDLE_ROOM > BUDGET) {
				s = NULL;
			}
		} else {
			while (s != NULL && held >= BUDGET && makeRoom(s)) {
			}
			if (held >= BUDGET) {
				s = NULL;
			}
		}
		char path[PATH_LEN];
		if (s != NULL) {
			s->state = LOADING;
			s->cancel = false;
			strcpy(path, s->path);
		}
		lockGive(&lock);
		if (s == NULL) {
			nap();
			continue;
		}
		void *data = NULL;
		size_t size = 0;
#ifdef PORT_FRAME_TRACE
		/* LOADING pins the slot. The queue may change priority or cancel, but never
		   replaces its order, pass, clock or frame until this worker publishes. */
		uint32_t job = 0, io = 0;
		if (s->traceClock) {
			Ft_worker.pass = s->tracePass;
			job = Ft_begin(&Ft_worker, s->traceClock(), s->traceFrame, FT_WORKER, 0,
				s->order + 1, (uint32_t)(s - slots) + 1, 0, 0);
			io = Ft_begin(&Ft_worker, s->traceClock(), s->traceFrame, FT_WORKER_IO,
				job, s->order + 1, (uint32_t)(s - slots) + 1, 0, 0);
		}
#endif
		JOB_BEGIN(jobRead);
		bool ok = readFile(path, &data, &size);
		JOB_END(jobRead, JOB_READ, size, 0, 0, !ok);
#ifdef PORT_FRAME_TRACE
		if (io) {
			Ft_end(&Ft_worker, s->traceClock(), s->traceFrame, io, ok ? FT_OK : FT_FAILED, size);
		}
#endif
		size_t n = strlen(path);
		if (ok && work != NULL && n > 5 && strcmp(path + n - 5, ".argb") == 0) {
#ifdef PORT_FRAME_TRACE
			uint32_t unpack = job ? Ft_begin(&Ft_worker, s->traceClock(), s->traceFrame, FT_UNPACK,
				job, s->order + 1, (uint32_t)(s - slots) + 1, size, 0) : 0;
			EmbedUnpack info;
			data = Embed_unpackWith(data, &size, work, malloc, &info);
			if (unpack) {
				/* A successful read may still deliver compressed bytes. Keep
				   the decode outcome independent of the later file handoff. */
				bool decoded = info.reason == UNPACK_PLAIN || info.reason == UNPACK_DONE;
				FtEvent end = {s->traceClock(), 0, s->traceFrame, 0, unpack, 0,
					info.reason, info.wanted, FT_END, size, decoded ? FT_OK : FT_FAILED};
				Ft_put(&Ft_worker, end);
			}
#else
#ifdef PORT_JOB_LOG
			const size_t jobFile = size;
#endif
			JOB_BEGIN(jobUnpack);
			data = Embed_unpackFile(data, &size, work);
			JOB_END(jobUnpack, JOB_UNPACK, size, jobFile, 0, size == jobFile);
#endif
		}
		lockTake(&lock);
#ifdef PORT_FRAME_TRACE
		if (job) {
			Ft_end(&Ft_worker, s->traceClock(), s->traceFrame, job,
				s->cancel ? FT_CANCELLED : ok ? FT_OK : FT_FAILED, size);
		}
#endif
		if (s->cancel) {
			free(data);
			s->state = FREE;
			s->data = NULL;
			s->size = 0;
		} else if (ok) {
			s->data = data;
			s->size = size;
			s->state = READY;
			held += size;
		} else {
			s->state = FAILED;
		}
		lockGive(&lock);
	}
	free(work);
}

void aheadInit(void)
{
	if (started || !lockReady) {
		if (!lockReady) {
			lockInit(&lock);
			lockReady = true;
		}
		if (started) {
			return;
		}
	}
	quit = false;
	memset(slots, 0, sizeof slots);
	held = 0;
	frameNo = orderNo = 0;
	hits = misses = 0;
	/* below the main thread, on the New 3DS on a core of its own; on the Old 3DS on the game's core
	   (the system core #1 is left to the sound guard thread) */
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	s32 low = prio + 1 < 0x3F ? prio + 1 : 0x3F;
	bool isNew = false;
	APT_CheckNew3DS(&isNew);
	threads[0] = threadCreate(worker, NULL, WORKER_STACK, low, isNew ? 2 : 0, false);
	started = threads[0] != NULL;
}

void aheadExit(void)
{
	if (!started) {
		return;
	}
	quit = true;
	for (int i = 0; i < WORKERS; i++) {
		if (threads[i] != NULL) {
			threadJoin(threads[i], U64_MAX);
			threadFree(threads[i]);
			threads[i] = NULL;
		}
	}
	lockTake(&lock);
	for (int i = 0; i < SLOTS; i++) {
		free(slots[i].data);
		slots[i].data = NULL;
		slots[i].state = FREE;
	}
	held = 0;
	lockGive(&lock);
	started = false;
}

bool aheadRunning(void)
{
	return started;
}

static uint32_t pathHash(const char *p)
{
	uint32_t h = 2166136261u;
	while (*p != 0) {
		h = (h ^ (unsigned char)*p++) * 16777619u;
	}
	return h;
}

static Slot *find(const char *path)
{
	const uint32_t hash = pathHash(path);
	for (int i = 0; i < SLOTS; i++) {
		if (slots[i].state != FREE && slots[i].hash == hash && strcmp(slots[i].path, path) == 0) {
			return &slots[i];
		}
	}
	return NULL;
}

/* with the lock held */
static void letGo(Slot *s)
{
	JOB_NOTE(JOB_DROP, JobLog_name(s->path), s->size, 32 + (int)s->state, 1);
	if (s->state == LOADING) {
		s->cancel = true;
		return;
	}
	if (s->state == READY) {
		held -= s->size;
	}
	free(s->data);
	s->data = NULL;
	s->size = 0;
	s->state = FREE;
	s->cancel = false;
	s->token = NULL;
}

void aheadWant(const char *path, int prio)
{
	aheadWantFor(path, prio, NULL);
}

void aheadWantFor(const char *path, int prio, void *token)
{
	if (!started || path == NULL || strlen(path) >= PATH_LEN) {
		return;
	}
	lockTake(&lock);
	Slot *s = find(path);
	if (s == NULL) {
		/* a free slot, or else the one that has waited longest unwanted */
		unsigned oldest = 0;
		for (int i = 0; i < SLOTS; i++) {
			Slot *o = &slots[i];
			if (o->state == FREE) {
				s = o;
				break;
			}
			/* Do not stop at the first stale slot. Unsigned age also handles wrap. */
			unsigned age = frameNo - o->seen;
			if (o->state != LOADING && age > oldest) {
				s = o;
				oldest = age;
			}
		}
		if (s != NULL && s->state != FREE) {
			traceDiscard(s, DROP_SLOT);
			letGo(s);
		}
		if (s != NULL && s->state == FREE) {
			strcpy(s->path, path);
			s->hash = pathHash(path);
			s->token = NULL;
			s->left = false;
			s->state = QUEUED;
			s->visible = false;
			s->cancel = false;
			s->prio = prio;
			s->order = orderNo++;
#ifdef PORT_FRAME_TRACE
			s->traceClock = Ft_main.active && !Ft_main.recovery && !Ft_main.peak ? Ft_main.clock : NULL;
			s->traceFrame = Ft_main.frame;
			s->tracePass = Ft_main.ring.pass;
			FT_START(ftRequest, FT_REQUEST, s->order + 1, (uint32_t)(s - slots) + 1, 0, prio);
			FT_STOP(ftRequest, FT_OK, pathTag(path));
#endif
			s->data = NULL;
			s->size = 0;
		} else {
			FT_START(reject, FT_REJECT, 0, 0, 0, prio);
			FT_STOP(reject, FT_FAILED, pathTag(path));
			s = NULL;
		}
	}
	if (s != NULL) {
#ifdef PORT_FRAME_TRACE
		if (s->cancel || prio < s->prio) {
			FT_START(renew, FT_RENEW, s->order + 1, (uint32_t)(s - slots) + 1, s->size, prio);
			FT_STOP(renew, FT_OK, pathTag(path));
		}
#endif
		s->seen = frameNo;
		if (token != NULL) {
			s->token = token;
		}
		if (s->state == LOADING && s->cancel) {
			s->cancel = false; /* wanted again while a worker was finishing its old cancellation */
		}
		if (prio < s->prio) {
			s->prio = prio;
		}
	}
	lockGive(&lock);
}

bool aheadPromote(const char *path)
{
	if (!started || path == NULL) {
		return false;
	}
	lockTake(&lock);
	Slot *s = find(path);
	bool queued = s && s->state == QUEUED && s->prio == LOAD_FRAME && s->seen == frameNo;
	if (queued && !s->visible) {
		FT_START(promote, FT_RENEW, s->order + 1, (uint32_t)(s - slots) + 1, 0, 0x80000000u);
		s->visible = true;
		FT_STOP(promote, FT_OK, pathTag(path));
	}
	lockGive(&lock);
	return queued;
}

extern bool Embed_accept(const char *name, void *data, size_t bytes);
bool aheadOffer(const char *path, const char *name)
{
	if (!started) {
		return false;
	}
	lockTake(&lock);
	Slot *s = find(path);
	/* No allocation or I/O while the worker is locked. On rejection the
	   original file stays ready for the normal stream decoder. */
	FT_START(offer, FT_OFFER, s ? s->order + 1 : 0, s ? (uint32_t)(s - slots) + 1 : 0,
		s ? s->size : 0, s ? s->state : FREE);
	bool ok = s && s->state == READY && Embed_accept(name, s->data, s->size);
	FT_STOP(offer, ok ? FT_OK : FT_FAILED, pathTag(path));
	if (ok) {
		held -= s->size;
		s->data = NULL;
		s->size = 0;
		s->state = FREE;
		hits++;
	}
	lockGive(&lock);
	return ok;
}

int aheadNextReady(int from, void **token)
{
	int at = -1;
	if (!started) {
		return at;
	}
	lockTake(&lock);
	for (int i = from + 1; i < SLOTS && at < 0; i++) {
		if (slots[i].state == READY && slots[i].token != NULL && !slots[i].left) {
			*token = slots[i].token;
			at = i;
		}
	}
	lockGive(&lock);
	return at;
}

void aheadLeave(int place)
{
	lockTake(&lock);
	slots[place].left = true;
	lockGive(&lock);
}

void aheadForgetTokens(void)
{
	if (!started) {
		return;
	}
	lockTake(&lock);
	for (int i = 0; i < SLOTS; i++) {
		slots[i].token = NULL;
	}
	lockGive(&lock);
}

int aheadState(const char *path)
{
	if (!started || path == NULL) {
		return 0;
	}
	lockTake(&lock);
	const Slot *s = find(path);
	const int state = s != NULL ? (int)s->state : 0;
	lockGive(&lock);
	return state;
}

bool aheadReady(const char *path)
{
	if (!started || path == NULL) {
		return false;
	}
	lockTake(&lock);
	Slot *s = find(path);
	bool ready = s != NULL && s->state == READY;
	lockGive(&lock);
	return ready;
}

bool aheadSettled(const char *path)
{
	if (!started || path == NULL) {
		return true;
	}
	lockTake(&lock);
	Slot *s = find(path);
	bool settled = s == NULL || s->state == READY || s->state == FAILED;
	lockGive(&lock);
	return settled;
}

bool aheadPeek(const char *path, void *to, size_t n)
{
	if (!started || path == NULL) {
		return false;
	}
	lockTake(&lock);
	Slot *s = find(path);
	bool ready = s != NULL && s->state == READY && s->size >= n;
	if (ready) {
		memcpy(to, s->data, n);
	}
	lockGive(&lock);
	return ready;
}

static bool takeFile(const char *path, void **data, size_t *size, bool readyOnly)
{
	if (!started || path == NULL) {
		return false;
	}
#ifdef PORT_FRAME_TRACE
	FtScope wait = {0, 0};
#endif
	for (;;) {
		lockTake(&lock);
		Slot *s = find(path);
		/* Test and transfer under the same lock. A speculative probe must
		   leave an in-flight, queued or failed request to its owner. */
		if (readyOnly && (s == NULL || s->state != READY)) {
			lockGive(&lock);
			return false;
		}
		if (s != NULL && s->state == LOADING && !s->cancel) {
#ifdef PORT_FRAME_TRACE
			if (Ft_main.active && !Ft_main.recovery && !wait.id) {
				wait = Ft_start(FT_HANDOFF, s->order + 1, (uint32_t)(s - slots) + 1, 0, 0);
			}
#endif
			lockGive(&lock);
			nap();
			continue;
		}
		bool ok = s != NULL && s->state == READY;
		FT_STOP(wait, ok ? FT_OK : FT_FAILED, ok ? s->size : 0);
		FT_START(ftTake, FT_DELIVERY, s ? s->order + 1 : 0, s ? (uint32_t)(s - slots) + 1 : 0, ok ? s->size : 0, s ? s->state : FREE);
		if (ok) {
			*data = s->data;
			*size = s->size;
			held -= s->size;
			s->data = NULL;
			s->size = 0;
			s->state = FREE;
			hits++;
		} else {
			if (s != NULL) {
				letGo(s);
				misses++; /* a file that was wanted ahead was not ready when the game read it */
			}
		}
		lockGive(&lock);
		FT_STOP(ftTake, ok ? FT_OK : FT_FAILED, pathTag(path));
		return ok;
	}
}

bool aheadTake(const char *path, void **data, size_t *size)
{
	return takeFile(path, data, size, false);
}

void aheadTick(void)
{
	if (!started) {
		return;
	}
	lockTake(&lock);
	frameNo++;
	for (int i = 0; i < SLOTS; i++) {
		Slot *s = &slots[i];
		s->visible = false;
		const unsigned keep = s->state == READY && s->size <= KEEP_SMALL ? KEEP_SMALL_FRAMES : KEEP_FRAMES;
		if (s->state != FREE && frameNo - s->seen > keep) {
			traceDiscard(s, DROP_AGE);
			letGo(s);
		}
	}
	lockGive(&lock);
}

void aheadForget(void)
{
	if (!started) {
		return;
	}
	lockTake(&lock);
	for (int i = 0; i < SLOTS; i++) {
		if (slots[i].state != FREE && slots[i].seen != frameNo) {
			traceDiscard(&slots[i], DROP_FORGET);
			letGo(&slots[i]);
		}
	}
	lockGive(&lock);
}

/* --- a file read ahead, as a FILE ----------------------------------------- */

#define OPEN 16
static struct {
	FILE *f;
	void *data;
} open_[OPEN];

static FILE *openFile(const char *path, bool readyOnly)
{
	void *data = NULL;
	size_t size = 0;
	if (path != NULL && takeFile(path, &data, &size, readyOnly)) {
		FILE *f = NULL;
		for (int i = 0; i < OPEN && f == NULL; i++) {
			if (open_[i].f == NULL && (f = fmemopen(data, size, "rb")) != NULL) {
				open_[i].f = f;
				open_[i].data = data;
			}
		}
		if (f != NULL) {
			return f;
		}
		free(data);
	}
	if (readyOnly) {
		return NULL;
	}
	FT_START(ftOpen, FT_OPEN, 0, 0, 0, 0);
	FILE *f = path != NULL ? fopen(path, "rb") : NULL;
	FT_STOP(ftOpen, f ? FT_OK : FT_FAILED, pathTag(path));
	if (f != NULL) {
		/* the C library asks the system for 1 KB at a time, and each question costs as much as some KB more do */
		setvbuf(f, NULL, _IOFBF, 32768);
	}
	return f;
}

FILE *aheadOpen(const char *path)
{
	return openFile(path, false);
}

FILE *aheadOpenReady(const char *path)
{
	return openFile(path, true);
}

void aheadClose(FILE *f)
{
	if (f == NULL) {
		return;
	}
	fclose(f);
	for (int i = 0; i < OPEN; i++) {
		if (open_[i].f == f) {
			free(open_[i].data);
			open_[i].f = NULL;
			open_[i].data = NULL;
		}
	}
}

void aheadStats(int *h, int *m, size_t *b)
{
	lockTake(&lock);
	*h = hits;
	*m = misses;
	*b = held;
	lockGive(&lock);
}

#else /* PC and web: no threads, every open is a plain fopen */

void aheadInit(void) {}
void aheadExit(void) {}
const AheadInstead *aheadInstead;
bool aheadRunning(void) { return aheadInstead != NULL; }
void aheadWantFor(const char *path, int prio, void *token)
{
	if (aheadInstead != NULL) {
		aheadInstead->want(path, prio, token);
	}
}
int aheadNextReady(int from, void **token) { return aheadInstead != NULL ? aheadInstead->nextReady(from, token) : -1; }
void aheadLeave(int place)
{
	if (aheadInstead != NULL) {
		aheadInstead->leave(place);
	}
}
void aheadForgetTokens(void) {}
bool aheadPromote(const char *path) { (void)path; return false; }
void aheadWant(const char *path, int prio) { (void)path, (void)prio; }
bool aheadOffer(const char *path, const char *name) { return aheadInstead != NULL && aheadInstead->offer(path, name); }
bool aheadReady(const char *path) { (void)path; return false; }
int aheadState(const char *path) { return aheadInstead != NULL ? aheadInstead->state(path) : 0; }
bool aheadSettled(const char *path) { (void)path; return true; }
bool aheadPeek(const char *path, void *to, size_t n) { return aheadInstead != NULL && aheadInstead->peek(path, to, n); }
bool aheadTake(const char *path, void **data, size_t *size) { (void)path, (void)data, (void)size; return false; }
void aheadTick(void) {}
void aheadForget(void) {}
FILE *aheadOpenReady(const char *path) { (void)path; return NULL; }
FILE *aheadOpen(const char *path)
{
	FT_START(ftOpen, FT_OPEN, 0, 0, 0, 0);
	FILE *f = path != NULL ? fopen(path, "rb") : NULL;
	FT_STOP(ftOpen, f ? FT_OK : FT_FAILED, 0);
	return f;
}
void aheadClose(FILE *f) { if (f != NULL) { fclose(f); } }
void aheadStats(int *h, int *m, size_t *b) { if (h) { *h = 0; } if (m) { *m = 0; } if (b) { *b = 0; } }

#endif
