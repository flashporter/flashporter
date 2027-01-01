/* the queue of finished frames (platform/common/framequeue.h) and the pictures packed in it (framecode.h) */
#include "platform/common/framecode.h"
#include "platform/common/framequeue.h"
#include "flash/readahead.h"

typedef struct { uint32_t *data; uint32_t used, room; } CodePieces;
/* pieces of 7 words, so that every kind of run crosses a piece's end */
static bool code_more_out(FrameCodeOut *o)
{
	CodePieces *p = o->user;
	if (p->used + 7 > p->room) {
		return false;
	}
	o->at = p->data + p->used, o->end = o->at + 7;
	p->used += 7;
	return true;
}
static bool code_more_in(FrameCodeIn *i)
{
	CodePieces *p = i->user;
	if (p->used + 7 > p->room) {
		return false;
	}
	i->at = p->data + p->used, i->end = i->at + 7;
	p->used += 7;
	return true;
}

static int check_framecode(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { COLUMNS = 40, COUNT = COLUMNS * FRAMECODE_COLUMN };
	static uint32_t from[COUNT], to[COUNT + 1], code[COUNT * 2];
	uint32_t rnd = 1;
	for (int kind = 0; kind < 6; kind++) {
		for (uint32_t i = 0; i < COUNT; i++) {
			rnd = rnd * 1103515245u + 12345u;
			const uint32_t y = i % FRAMECODE_COLUMN, x = i / FRAMECODE_COLUMN;
			from[i] = kind == 0 ? 0                                       /* one colour */
				: kind == 1 ? rnd                                         /* nothing repeats */
				: kind == 2 ? (y / 20) * 0x01010101u                      /* bands along the columns */
				: kind == 3 ? (x / 5) * 77u + i % 3                       /* flat columns of a 4 pixel pattern */
				: kind == 4 ? ((x / 9 + y / 30) & 1 ? rnd : 0x00FF00FFu)  /* fields of noise in a flat area */
				: (rnd >> 28 ? 5u : rnd);                                 /* short runs */
		}
		CodePieces p = {code, 0, COUNT * 2};
		FrameCodeOut o = {NULL, NULL, code_more_out, &p};
		if (!FrameCode_pack(from, COUNT, &o)) {
			return 10 + kind;
		}
		const uint32_t words = p.used;
		CodePieces r = {code, 0, COUNT * 2};
		FrameCodeIn in = {NULL, NULL, code_more_in, &r};
		to[COUNT] = 0xDEADBEEF;
		memset(to, 0x55, COUNT * 4);
		if (!FrameCode_unpack(&in, to, COUNT) || memcmp(from, to, COUNT * 4) != 0 || to[COUNT] != 0xDEADBEEF || r.used != words) {
			return 20 + kind;
		}
		if ((kind == 0 && words > 14) || (kind == 2 && words > 100) || (kind == 1 && words > COUNT + 14)) {
			return 30 + kind;
		}
		/* no room, and a code that is cut off: refused, nothing written past the end */
		CodePieces small = {code, 0, 7};
		o = (FrameCodeOut){NULL, NULL, code_more_out, &small};
		if (kind == 1 && FrameCode_pack(from, COUNT, &o)) {
			return 40;
		}
		if (kind == 1) {
			CodePieces cut = {code, 0, 7};
			in = (FrameCodeIn){NULL, NULL, code_more_in, &cut};
			if (FrameCode_unpack(&in, to, COUNT) || to[COUNT] != 0xDEADBEEF) {
				return 41;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* a program whose frame n takes cost(n) ms, shown through the queue: the longest time between two pictures. The thread that
   shows works beside the program, as on the console, and packing takes it as long as there (Azahar, two eyes). packs: the packed pictures
   there is memory for */
enum { PACK_MS = 14, UNPACK_MS = 5 };
typedef struct { double jump, longest, end; uint32_t shown, late; int fault; } QueueRun;
static bool queueYields; /* a frame of more than 60 ms is one long job for both cores: the packing gives way to it */
static QueueRun queue_run(const double *cost, uint32_t frames, double period, int sets, uint32_t packs, bool everySecondSame)
{
	QueueRun r = {0};
	FrameQueue q;
	FrameQueue_begin(&q, sets, 0, 40); /* (the last picture before the queue was shown at 0) */
	uint32_t made = 0, packed = 0, holds[FRAMEQUEUE_SETS] = {0};
	double busyUntil = 0, last = -1;
	int set = -1;
	bool making = false;
	FrameWork doing = FQ_SLEEP; /* what the thread is at, with which frame, until when */
	uint32_t with = 0;
	double until = 0, gap = 0;
	double picture = 0; /* the screen's next picture begins (60 a second) */
	for (double now = 0; r.shown < frames && now < 1e6; now += 0.5) {
		if (now >= picture) {
			picture += 1000 / 60.0;
			FrameQueue_left(&q);
		}
		if (making && now >= busyUntil) {
			const bool same = everySecondSame && (made & 1);
			FrameQueue_add(&q, made, period, set, same, now);
			if (!same) {
				holds[set] = made;
			}
			FrameQueue_drawn(&q);
			making = false, made++;
		}
		if (!making && made < frames && (set = FrameQueue_take(&q, FRAMEQUEUE_LENGTH, now)) >= 0) {
			making = true, busyUntil = now + cost[made];
			if (set == q.shown || set == q.leaving) {
				r.fault = 1; /* the picture on the screen is never drawn into */
			}
		}
		for (int again = 0; again < 8; again++) {
			uint32_t n = 0;
			double wait = 0;
			if (queueYields && doing == FQ_PACK && again == 0 && making && cost[made] > 60 && now < until && FrameQueue_mayRest(&q, now)) {
				until += 0.5;
			}
			if (now < until) { /* (between two slices of the picture) */
				if (!FrameQueue_isDue(&q, now)) {
					break;
				}
			} else if (doing == FQ_PACK) {
				const bool ok = packed < packs;
				packed += ok;
				FrameQueue_packed(&q, with, ok);
			} else if (doing == FQ_UNPACK) {
				FrameQueue_unpacked(&q, with);
				packed--;
			}
			doing = now < until ? doing : FQ_SLEEP;
			const FrameWork w = doing != FQ_SLEEP ? FQ_SHOW : FrameQueue_work(&q, now, &n, &wait);
			if (w == FQ_SLEEP) {
				break;
			}
			if (w == FQ_PACK || w == FQ_UNPACK) {
				doing = w, with = n;
				until = now + (w == FQ_PACK ? PACK_MS : UNPACK_MS);
				if (w == FQ_UNPACK) {
					holds[FrameQueue_unpackTo(&q, n)] = FrameQueue_at(&q, n)->frame;
				}
			} else {
				const uint32_t frame = FrameQueue_at(&q, q.head)->frame;
				const int s = FrameQueue_show(&q, now);
				if (frame != r.shown || (s >= 0 && holds[s] != frame)) {
					r.fault = 2; /* every frame once, in order, with its own picture */
				}
				if (last >= 0 && now - last > r.longest) {
					r.longest = now - last;
				}
				if (gap > 0 && now - last < gap - r.jump) {
					r.jump = gap - (now - last);
				}
				gap = last >= 0 ? now - last : 0;
				last = now, r.shown++;
			}
		}
	}
	if (r.shown < frames) {
		r.fault = 3; /* the two wait for each other */
	}
	r.late = q.late, r.end = last;
	return r;
}

/* a scene whose every frame is heavy needs its next pictures most of all */
static int check_read_ahead_heavy(int argc, char **argv)
{
	(void)argc, (void)argv;
	if (!ReadAhead_now(false, 5, 31) || ReadAhead_now(false, 25, 31)) {
		return 1; /* read by the game's own thread: only with time to spare */
	}
	if (!ReadAhead_now(true, 5, 31) || !ReadAhead_now(true, 25, 31) || !ReadAhead_now(true, 200, 31)) {
		return 2;
	}
	printf("ok\n");
	return 0;
}

static int check_framequeue(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { N = 400 };
	static double cost[N];
	for (int i = 0; i < N; i++) {
		cost[i] = i > 60 && i % 100 == 0 ? 250 : 12; /* a film of 25 frames a second, with a stall every 4 s */
	}
	QueueRun r = queue_run(cost, N, 40, 3, 16, false);
	if (r.fault || r.longest > 41 || r.late != 0) { /* not one of the stalls is seen */
		printf("stalls: fault %d longest %.1f late %u\n", r.fault, r.longest, r.late);
		return 1;
	}
	r = queue_run(cost, N, 40, 3, 16, true);
	if (r.fault || r.longest > 41 || r.late != 0) {
		return 2;
	}
	/* the same while the packing gives way to the game's long frames: it stops doing so when the next picture has to be unpacked */
	for (int sets = 3; sets <= FRAMEQUEUE_SETS; sets++) {
		queueYields = true;
		r = queue_run(cost, N, 40, sets, 16, false);
		queueYields = false;
		if (r.fault || r.longest > 41 || r.late != 0) {
			printf("giving way, sets %d: fault %d longest %.1f late %u\n", sets, r.fault, r.longest, r.late);
			return 10;
		}
	}
	for (int sets = 3; sets <= FRAMEQUEUE_SETS; sets++) { /* no memory to pack: fewer frames wait, all are shown */
		for (uint32_t packs = 0; packs < 3; packs++) {
			r = queue_run(cost, N, 40, sets, packs, false);
			if (r.fault || r.longest > 251) {
				printf("sets %d packs %u: fault %d longest %.1f\n", sets, packs, r.fault, r.longest);
				return 3;
			}
		}
	}
	/* frames that are ready at any moment: none is packed so shortly before one is due that this one comes too late */
	for (int i = 0; i < N; i++) {
		cost[i] = 8 + i * 7919 % 27;
	}
	r = queue_run(cost, N, 40, 3, 50, false);
	if (r.fault || r.late != 0) {
		printf("packing: fault %d longest %.1f late %u\n", r.fault, r.longest, r.late);
		return 8;
	}
	/* a long scene that costs more than its time, and more frames than can wait: the pictures go a little slower while there are
	   still some, no gap is seen, and afterwards they catch up (littleFoot: 110 frames of ~45 ms at 32 a second, gaps of 155 ms) */
	for (int i = 0; i < N; i++) {
		cost[i] = i >= 100 && i < 210 ? 28 + i * 7919 % 21 + (i % 10 == 0 ? 60 : 0) : 8;
	}
	r = queue_run(cost, N, 31.25, 4, 26, false);
	if (r.fault || r.longest > 31.25 * 4 / 3 + 1 || r.end > 31.25 * N + 60 || r.jump > 3) { /* (nor do they go fast at once) */
		printf("a slow scene: fault %d longest %.1f late %u end %.1f of %.1f jump %.1f\n", r.fault, r.longest, r.late, r.end, 31.25 * N, r.jump);
		return 9;
	}
	/* a stall longer than what waits: the frames after it are shown faster until they are where they belong */
	for (int i = 0; i < N; i++) {
		cost[i] = i == 100 ? 1500 : 12;
	}
	r = queue_run(cost, N, 40, 3, 16, false);
	const double end = 40.0 * N;
	if (r.fault || r.late != 1 || r.end < end - 1 || r.end > end + 60) {
		printf("catching up: fault %d late %u end %.1f of %.1f\n", r.fault, r.late, r.end, end);
		return 4;
	}
	/* the player goes to another scene: only the newest picture is shown, at once, and every set comes back */
	static FrameQueue q;
	FrameQueue_begin(&q, 4, 0, 0);
	uint32_t n = 0;
	double wait;
	for (uint32_t i = 0; i < 3; i++) {
		FrameQueue_add(&q, i, 40, FrameQueue_take(&q, FRAMEQUEUE_LENGTH, 0), false, 0);
		FrameQueue_drawn(&q);
		if (i == 0) {
			FrameQueue_packed(&q, 0, true);
		}
	}
	FrameQueue_add(&q, 3, 40, FrameQueue_take(&q, FRAMEQUEUE_LENGTH, 0), true, 0);
	q.due = 1000;
	FrameQueue_skip(&q, 100);
	int dropped = 0;
	while (FrameQueue_work(&q, 100, &n, &wait) == FQ_DROP) {
		FrameQueue_drop(&q);
		dropped++;
	}
	if (dropped != 2 || FrameQueue_work(&q, 100, &n, &wait) != FQ_SHOW || FrameQueue_at(&q, n)->frame != 2) {
		return 6;
	}
	FrameQueue_show(&q, 100);
	FrameQueue_left(&q);
	if (framequeue_free(&q) != 3 || FrameQueue_count(&q) != 1 || q.due != 140) {
		return 7;
	}
	/* a program that is always too slow is shown as fast as it goes */
	for (int i = 0; i < N; i++) {
		cost[i] = 60;
	}
	r = queue_run(cost, N, 40, 3, 16, false);
	if (r.fault || r.longest > 62) {
		return 5;
	}
	printf("ok\n");
	return 0;
}
