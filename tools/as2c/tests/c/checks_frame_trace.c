/* The same ring used on the console. Time is controlled by the caller. */
#include "platform/common/frame_trace.h"
#include "platform/common/memprobe.h"

static unsigned traceFits, traceFaults;

static void *trace_take(size_t n)
{
	if (n > traceFits) {
		return NULL;
	}
	if (traceFaults) {
		traceFaults--;
		return NULL;
	}
	return &traceFits;
}

static void trace_give(void *p)
{
	(void)p;
}

static int check_frame_trace(int argc, char **argv)
{
	(void)argc, (void)argv;
	/* Two bookkeeping failures in an intact span can look identical to a split. */
	traceFits = 252 * 1024;
	traceFaults = 0;
	size_t split = Mem_largest(trace_take, trace_give, 512 * 1024, 4096);
	traceFits = 512 * 1024;
	traceFaults = 2;
	if (trace_take(traceFits) || split != 252 * 1024 ||
		Mem_largest(trace_take, trace_give, traceFits, 4096) != split || !trace_take(traceFits)) {
		return 1;
	}
	FtEvent data[4];
	FtRing r;
	Ft_init(&r, data, 4);
	uint32_t stage = Ft_begin(&r, 1000, 7, FT_STAGE, 0, 0, 0, 0, 0);
	uint32_t read = Ft_begin(&r, 3000, 7, FT_READ, stage, 91, 3, 128, 0);
	Ft_end(&r, 8000, 7, read, FT_OK, 128);
	Ft_end(&r, 13000, 7, stage, FT_OK, 0);
	if (r.lost || r.count != 4 || !stage || read == stage ||
		Ft_at(&r, 1)->parent != stage || Ft_at(&r, 1)->request != 91 ||
		Ft_at(&r, 1)->generation != 3 || Ft_at(&r, 3)->tick - Ft_at(&r, 0)->tick != 12000) {
		return 2;
	}
	uint32_t fail = Ft_begin(&r, 14000, 8, FT_ALLOC, 0, 92, 3, 524288, 128);
	Ft_end(&r, 15000, 8, fail, FT_FAILED, 524288);
	if (r.lost != 2 || r.count != 4 || Ft_at(&r, 0)->seq != 3 ||
		Ft_at(&r, 3)->id != fail || Ft_at(&r, 3)->detail != FT_FAILED || Ft_at(&r, 4)) {
		return 3;
	}
	Ft_init(&r, NULL, 0);
	Ft_begin(&r, 10, 1, FT_STAGE, 0, 0, 0, 0, 0);
	if (r.lost != 1 || r.count || Ft_at(&r, 0)) {
		return 4;
	}
#ifndef PORT_FRAME_TRACE
	int calls = 0;
	FT_START(unusedScope, FT_READ, ++calls, ++calls, ++calls, ++calls);
	FT_STOP(unusedScope, ++calls, ++calls);
	if (calls) {
		return 5;
	}
#endif
	puts("ok");
	return 0;
}
