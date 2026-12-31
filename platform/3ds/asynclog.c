#include "asynclog.h"
#include <3ds.h>
#include "platform/3ds/clock3ds.h"
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* one writer (the stream's FILE, under its own lock), one reader (drain, under ioLock): head and tail only grow */
typedef struct {
	int fd;
	char *buf;
	u32 size;
	volatile u32 head, tail;
} Stream;
#define STREAMS 4
static Stream *volatile streams[STREAMS];
static LightLock ioLock, putLock; /* the files; the streams' memory */
static LightEvent wake;
static Thread writer;
static bool tried;
static volatile bool lazy;

static volatile u32 aliveFrame, aliveLoops;
static volatile bool isAway;
static int stuckSeconds;
static void (*stuckHook)(uint32_t frame, int seconds);

/* what the stream holds goes to its file; ioLock is held (or the program is crashing) */
static void drain(Stream *s)
{
	while (s->tail != s->head) {
		u32 at = s->tail & (s->size - 1), n = s->head - s->tail;
		if (n > s->size - at) {
			n = s->size - at;
		}
		ssize_t done = write(s->fd, s->buf + at, n);
		if (done <= 0) { /* a full or missing card: dropped, the game goes on */
			s->tail = s->head;
			return;
		}
		__dmb();
		s->tail += (u32)done;
	}
}

static void drain_all(void)
{
	LightLock_Lock(&ioLock);
	for (int i = 0; i < STREAMS; i++)
		if (streams[i] != NULL) {
			drain(streams[i]);
		}
	LightLock_Unlock(&ioLock);
}

static bool half_full(void)
{
	bool yes = false;
	LightLock_Lock(&ioLock);
	for (int i = 0; i < STREAMS; i++)
		if (streams[i] != NULL && streams[i]->head - streams[i]->tail >= streams[i]->size / 2) {
			yes = true;
		}
	LightLock_Unlock(&ioLock);
	return yes;
}

void AsyncLog_lazy(void)
{
	lazy = true;
}

static void writer_main(void *arg)
{
	(void)arg;
	u32 seen = 0;
	u64 since = clock_ms();
	bool told = false;
	for (;;) {
		LightEvent_WaitTimeout(&wake, 1000000000LL);
		u64 now = clock_ms();
		if (aliveLoops != seen || isAway || aliveLoops == 0) {
			seen = aliveLoops;
			since = now;
			told = false;
		} else if (!told && stuckHook != NULL && now - since >= (u64)stuckSeconds * 1000) {
			told = true;
			stuckHook(aliveFrame, (int)((now - since) / 1000));
		}
		if (!lazy || told || half_full()) {
			drain_all();
		}
	}
}

static bool writer_start(void)
{
	if (tried) {
		return writer != NULL;
	}
	tried = true;
	LightLock_Init(&ioLock);
	LightLock_Init(&putLock);
	LightEvent_Init(&wake, RESET_ONESHOT);
	/* ABOVE the game's thread: below it, a game that hangs in a loop would never let it run and the last lines, the
	   ones about the hang, would be lost. It sleeps or waits for the card nearly all the time. */
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	writer = threadCreate(writer_main, NULL, 16 * 1024, prio > 0x19 ? prio - 1 : prio, -2, true);
	return writer != NULL;
}

static _READ_WRITE_RETURN_TYPE stream_write(void *cookie, const char *data, _READ_WRITE_BUFSIZE_TYPE n)
{
	Stream *s = cookie;
	LightLock_Lock(&putLock);
	for (int left = (int)n; left > 0;) {
		u32 room = s->size - (s->head - s->tail);
		if (room == 0) { /* full: the file waits for nobody, so this thread writes (nothing of a play is lost) */
			LightLock_Lock(&ioLock);
			drain(s);
			LightLock_Unlock(&ioLock);
			continue;
		}
		u32 at = s->head & (s->size - 1), k = (u32)left;
		k = k > room ? room : k;
		k = k > s->size - at ? s->size - at : k;
		memcpy(s->buf + at, data, k);
		__dmb();
		s->head += k;
		data += k;
		left -= (int)k;
	}
	bool much = s->head - s->tail >= s->size / 4;
	LightLock_Unlock(&putLock);
	if (much) {
		LightEvent_Signal(&wake);
	}
	return n;
}

static int stream_close(void *cookie)
{
	Stream *s = cookie;
	LightLock_Lock(&ioLock);
	drain(s);
	for (int i = 0; i < STREAMS; i++)
		if (streams[i] == s) {
			streams[i] = NULL;
		}
	LightLock_Unlock(&ioLock);
	int r = close(s->fd);
	free(s->buf);
	free(s);
	return r;
}

FILE *AsyncLog_open(const char *path, uint32_t bytes)
{
	if (bytes == 0 || (bytes & (bytes - 1)) != 0) {
		return fopen(path, "w");
	}
	int slot = 0;
	while (slot < STREAMS && streams[slot] != NULL)
		slot++;
	Stream *s = slot < STREAMS && writer_start() ? calloc(1, sizeof *s) : NULL;
	char *buf = s != NULL ? malloc(bytes) : NULL;
	int fd = buf != NULL ? open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666) : -1;
	FILE *f = fd >= 0 ? funopen(s, NULL, stream_write, NULL, stream_close) : NULL;
	if (f == NULL) {
		if (fd >= 0) {
			close(fd);
		}
		free(buf);
		free(s);
		return fopen(path, "w");
	}
	s->fd = fd, s->buf = buf, s->size = bytes;
	setvbuf(f, NULL, _IOFBF, 1024);
	streams[slot] = s;
	return f;
}

void AsyncLog_sync(void)
{
	if (writer != NULL) {
		drain_all();
	}
}

void AsyncLog_crash(void)
{
	if (writer == NULL) {
		return;
	}
	lazy = false;
	/* the log's thread first: the file functions of this one may be what broke */
	bool left = true;
	for (int i = 0; i < 20 && left; i++) {
		LightEvent_Signal(&wake);
		svcSleepThread(50000000LL);
		left = false;
		for (int k = 0; k < STREAMS; k++)
			left = left || (streams[k] != NULL && streams[k]->tail != streams[k]->head);
	}
	if (left && LightLock_TryLock(&ioLock) == 0) {
		for (int k = 0; k < STREAMS; k++)
			if (streams[k] != NULL) {
				drain(streams[k]);
			}
		LightLock_Unlock(&ioLock);
	}
}

void AsyncLog_alive(uint32_t frame)
{
	aliveFrame = frame;
	aliveLoops++;
}

void AsyncLog_away(bool away)
{
	isAway = away;
}

void AsyncLog_onStuck(int seconds, void (*stuck)(uint32_t frame, int seconds))
{
	stuckSeconds = seconds;
	stuckHook = stuck;
}
