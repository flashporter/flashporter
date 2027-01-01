/* Compile in isolation using test_readahead.py. The real worker runs on a
   pthread. File decoding is held until the test releases it or the main
   thread actually waits in aheadTake. No wall time assumptions. */
#define _3DS 1
#include <stdatomic.h>
#include "platform/common/frame_capture.h"
#include "flash/readahead.c"
FtRing Ft_worker;
static FtEvent worker_events[128];
static _Atomic uint32_t ticks;
static uint64_t now(void) { return atomic_fetch_add(&ticks, 1) + 1; }
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int unpacking, release_job, allow_handoff, waited;

size_t as3_inflate_work(void) { return 16; }
bool Embed_accept(const char *name, void *data, size_t size) { return false; }

uint8_t *Embed_unpackFile(uint8_t *file, size_t *size, void *work)
{
	assert(*size == 5 && !memcmp(file, "bytes", 5));
	pthread_mutex_lock(&gate);
	unpacking++;
	pthread_cond_broadcast(&changed);
	while (release_job < unpacking) {
		pthread_cond_wait(&changed, &gate);
	}
	pthread_mutex_unlock(&gate);
	return file;
}

uint8_t *Embed_unpackWith(uint8_t *file, size_t *size, void *work, void *(*take)(size_t), EmbedUnpack *info)
{
	(void)take;
	*info = (EmbedUnpack){UNPACK_NO_ROOM, 262152};
	return Embed_unpackFile(file, size, work);
}

static void wait_for_job(int n)
{
	pthread_mutex_lock(&gate);
	while (unpacking < n) {
		pthread_cond_wait(&changed, &gate);
	}
	pthread_mutex_unlock(&gate);
}

static void publish(int n)
{
	pthread_mutex_lock(&gate);
	release_job = n;
	pthread_cond_broadcast(&changed);
	pthread_mutex_unlock(&gate);
}

static void test_yield(void)
{
	if (!reader_thread) {
		assert(allow_handoff);
		waited = 1;
		publish(allow_handoff);
	}
	sched_yield();
}

/* While a decode holds the reader, fill every other slot. Slot 1 was
   refreshed more recently than slot 2. Slots 3 onward are still wanted. */
static void full_table(void)
{
	aheadInit();
	aheadWant("a.argb", LOAD_NOW);
	wait_for_job(4);
	aheadWant("renewed", LOAD_LATER);
	aheadWant("oldest", LOAD_LATER);
	aheadTick();
	aheadWant("renewed", LOAD_NOW);
	aheadTick();
	for (int i = 3; i < SLOTS; i++) {
		char name[32];
		snprintf(name, sizeof name, "current%d", i);
		aheadWant(name, LOAD_SOON);
	}
	aheadWant("next", LOAD_NOW);
	lockTake(&lock);
	assert(find("a.argb")->state == LOADING && !find("a.argb")->cancel);
	assert(find("renewed") && find("renewed")->prio == LOAD_NOW);
	assert(!find("oldest") && find("next") == &slots[2]);
	lockGive(&lock);
	aheadWant("renewed", LOAD_NOW);
	aheadWant("overflow", LOAD_IDLE);
	lockTake(&lock);
	assert(!find("overflow") && find("current3") && find("renewed"));
	lockGive(&lock);
	aheadWant("current4", LOAD_FRAME);
	aheadWant("current5", LOAD_FRAME);
	lockTake(&lock);
	assert(nextJob() == find("current5"));
	lockGive(&lock);
	assert(!aheadPromote("not_requested") && !aheadPromote("a.argb"));
	assert(aheadPromote("current4"));
	lockTake(&lock);
	assert(nextJob() == find("current4"));
	lockGive(&lock);
	aheadTick();
	lockTake(&lock);
	assert(nextJob() == find("current5"));
	lockGive(&lock);
	aheadTick();
	aheadForget();
	publish(4);
	aheadExit();
}

/* A small file that is ready stays ready for longer than the others: a picture of 3 KB that found no room to be unpacked (200 KB) was let go
   after 45 frames, and the game's thread read it from the card again when it was shown, 16 to 23 ms (littleFoot, Azahar, 2026-12-31) */
static void small_stays(void)
{
	aheadInit();
	aheadWant("a.argb", LOAD_NOW);
	wait_for_job(5);
	publish(5);
	while (!aheadReady("a.argb")) {
		sched_yield();
	}
	for (int i = 0; i < 300; i++) {
		aheadTick();
	}
	assert(aheadReady("a.argb"));
	lockTake(&lock);
	find("a.argb")->size = 100000; /* (as a large one: the bytes are not looked at) */
	held += 100000 - 5;
	lockGive(&lock);
	aheadTick();
	assert(!aheadReady("a.argb"));
	aheadExit();
}

/* The budget is spent: a picture asked for earlier is shown earlier, so it does not go for one that was asked for later with the same priority. It
   did: littleFoot's backdrops were read, thrown away and read again by the game's thread, 25 ms each (11065, 11073, 11106; Azahar, 2027-01-01) */
static void earlier_stays(void)
{
	aheadInit();
	aheadWant("a.argb", LOAD_LATER);
	wait_for_job(6);
	publish(6);
	while (!aheadReady("a.argb")) {
		sched_yield();
	}
	for (int i = 0; i < 10; i++) {
		aheadTick();
	}
	lockTake(&lock);
	Slot later = {.prio = LOAD_LATER, .seen = frameNo}, now = {.prio = LOAD_NOW, .seen = frameNo};
	assert(!makeRoom(&later) && find("a.argb")->state == READY);
	assert(makeRoom(&now) && !find("a.argb"));
	lockGive(&lock);
	aheadExit();
}

int main(void)
{
	Ft_capture(now, 0, 0);
	Ft_init(&Ft_worker, worker_events, 128);
	Ft_frame(0, 1);
	FT_START(frame, FT_FRAME, 0, 0, 0, 0);
	aheadInit();
	assert(aheadRunning());
	void *data = NULL;
	size_t n = 0;
	aheadWant("a.argb", LOAD_SOON);
	wait_for_job(1);
	/* The file exists. Idle work must neither wait for it nor open it
	   from disk when it is missing from the worker table. */
	assert(!aheadOpenReady("a.argb"));
	assert(!aheadOpenReady("b.argb"));
	assert(!waited && !aheadSettled("a.argb"));
	publish(1);
	while (!aheadReady("a.argb")) {
		sched_yield();
	}
	assert(!aheadOffer("a.argb", "a"));
	assert(aheadTake("a.argb", &data, &n) && n == 5 && !waited);
	free(data);
	aheadWant("b.argb", LOAD_LATER);
	wait_for_job(2);
	for (int i = 0; i < 64; i++) { /* (the timeline asks 50 frames before a picture is shown: SwfClip.AHEAD) */
		aheadTick();
	}
	lockTake(&lock);
	assert(find("b.argb") && !find("b.argb")->cancel);
	lockGive(&lock);
	aheadTick();
	lockTake(&lock);
	assert(find("b.argb")->cancel);
	lockGive(&lock);
	aheadWant("b.argb", LOAD_FRAME);
	allow_handoff = 2;
	assert(aheadTake("b.argb", &data, &n) && waited && n == 5);
	allow_handoff = 0;
	free(data);
	aheadWant("c.argb", LOAD_NOW);
	wait_for_job(3);
	aheadTick();
	aheadForget();
	publish(3);
	while (!aheadSettled("c.argb")) {
		sched_yield();
	}
	assert(!aheadTake("c.argb", &data, &n));
	aheadWant("missing.argb", LOAD_NOW);
	while (!aheadSettled("missing.argb")) {
		sched_yield();
	}
	assert(!aheadTake("missing.argb", &data, &n));
	int h, m;
	size_t retained;
	aheadStats(&h, &m, &retained);
	assert(h == 2 && m == 1 && !retained);
	aheadExit();
	FT_STOP(frame, FT_OK, 0);
	assert(Ft_export(&Ft_main.ring, 0, "main.bin", FT_3DS, 4, 5, 0, 0, 2));
	assert(Ft_export(&Ft_worker, 1, "worker.bin", FT_3DS, 4, 5, 0, 0, 2));
	full_table();
	small_stays();
	earlier_stays();
	/* Sparse recovery mode must keep a rare failure even after many
	   thousands of ordinary draw and frame calls. */
	Ft_capture(now, 10, 14700);
	Ft_main.recovery = 1;
	for (uint32_t i = 10; i <= 14700; i++) {
		Ft_frame(i, i + 1);
		FT_START(tick, FT_FRAME, 0, 0, 0, 0);
		FT_START(stage, FT_STAGE, 0, 0, 0, 0);
		if (i == 7401) {
			FT_START(need, FT_HEAP_RECOVERY, 0, 0, 4096, 4056);
			FT_START(retry, FT_HEAP_RETRY, 0, 0, 4096, 0);
			FT_STOP(retry, FT_OK, 4096);
			FT_STOP(need, FT_OK, 4096);
		}
		FT_STOP(stage, FT_OK, 0);
		FT_STOP(tick, FT_OK, 0);
	}
	assert(Ft_export(&Ft_main.ring, 0, "recovery.bin", FT_3DS, 4, 5, 0, 0, 2));
	Ft_capture(now, 1, 14700);
	Ft_peak();
	for (uint32_t i = 1; i <= 14700; ++i) {
		Ft_frame(i, i + 1);
		FT_START(outside, FT_SAFE, 0, 0, 0, 0);
		FT_STOP(outside, FT_OK, 0);
		FT_START(current, FT_FRAME, 0, 0, 0, 0);
		FT_START(stage, FT_STAGE, 0, 0, 0, 0);
		if (i == 100 || i == 7801 || i == 9000) {
			atomic_fetch_add(&ticks, i == 100 ? 100 : 300);
		}
		FT_STOP(stage, FT_OK, 0);
		FT_STOP(current, FT_OK, 0);
	}
	assert(Ft_export(&Ft_main.ring, 0, "peak.bin", FT_3DS, 4, 5, 0, 0, 2));
	Ft_capture(now, 1, 3);
	Ft_peak();
	Ft_frame(2, 1);
	FT_START(missed, FT_FRAME, 0, 0, 0, 0);
	FT_STOP(missed, FT_OK, 0);
	assert(Ft_export(&Ft_main.ring, 0, "gap.bin", FT_3DS, 4, 5, 0, 0, 2));
	/* An overflowing winner is evidence of loss. Do not substitute a
	   shorter frame just because it fits in the other half. */
	Ft_capture(now, 1, 2);
	Ft_peak();
	for (uint32_t i = 1; i <= 2; ++i) {
		Ft_frame(i, i);
		FT_START(root, FT_FRAME, 0, 0, 0, 0);
		for (int k = 0; k < (i == 1 ? 260 : 1); ++k) {
			FT_START(copy, FT_COPY, 0, 0, 0, 42);
			FT_STOP(copy, FT_OK, 0);
		}
		FT_STOP(root, FT_OK, 0);
	}
	assert(Ft_export(&Ft_main.ring, 0, "overflow.bin", FT_3DS, 4, 5, 0, 0, 2));
	return 0;
}
