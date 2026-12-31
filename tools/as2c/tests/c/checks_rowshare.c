/* @rowshare: one job over rows shared by the game's thread and a helper (platform/common/rowshare.h): every row once, whoever takes
   it; a helper that comes late or not at all is not waited for; one that still looks at the job before takes nothing of the next */
#include "platform/common/rowshare.h"
#ifdef _WIN32
#include <process.h>
#endif

typedef struct { volatile uint32_t row[997]; } RowsSeen;
static void rows_seen(void *ctx, int32_t from, int32_t to)
{
	RowsSeen *r = ctx;
	for (int32_t y = from; y < to; y++) {
		(void)rowshare_add(&r->row[y]);
	}
}
static bool rows_once(const RowsSeen *r, int32_t rows)
{
	for (int32_t y = 0; y < 997; y++) {
		if (r->row[y] != (y < rows ? 1u : 0u)) {
			printf("row %d of %d: %u times\n", (int)y, (int)rows, (unsigned)r->row[y]);
			return false;
		}
	}
	return true;
}

static RowShare rowsJob;
#ifdef _WIN32
static volatile uint32_t rowsQuit, rowsGone;
static void rows_helper(void *arg)
{
	(void)arg;
	while (!rowshare_load(&rowsQuit)) {
		(void)RowShare_step(&rowsJob);
	}
	rowshare_store(&rowsGone, 1);
}
#endif

static int check_rowshare(int argc, char **argv)
{
	(void)argc, (void)argv;
	static RowsSeen seen;
	if (RowShare_step(&rowsJob)) {
		printf("a part before the first job\n");
		return 1;
	}
	static const int32_t rows[] = {1, 2, 3, 7, 8, 9, 134, 997};
	for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
		memset(&seen, 0, sizeof seen);
		RowShare_open(&rowsJob, rows_seen, &seen, rows[i]);
		int parts = 0;
		while (RowShare_step(&rowsJob)) { /* alone: the helper never came */
			parts++;
		}
		if (!RowShare_done(&rowsJob) || parts != (rows[i] < ROWSHARE_PARTS ? rows[i] : ROWSHARE_PARTS) || !rows_once(&seen, rows[i])) {
			printf("%d rows alone: %d parts\n", (int)rows[i], parts);
			return 1;
		}
		if (RowShare_step(&rowsJob)) { /* the late helper */
			printf("%d rows: a part after the last\n", (int)rows[i]);
			return 1;
		}
	}
	/* the helper looked at a job, slept, and the next one is open: what it saw is worth nothing */
	const uint32_t old = rowsJob.word;
	RowShare_open(&rowsJob, rows_seen, &seen, 8);
	const uint32_t now = rowsJob.word;
	if (rowshare_swap(&rowsJob.word, old, old + 1) || now >> 8 == old >> 8) {
		printf("a part taken with the number of the job before\n");
		return 1;
	}
	while (RowShare_step(&rowsJob)) {
	}
#ifdef _WIN32
	if (_beginthread(rows_helper, 0, NULL) == (uintptr_t)-1) {
		printf("no thread\n");
		return 1;
	}
	for (int32_t n = 0; n < 20000; n++) {
		const int32_t many = 1 + n * 7 % 97;
		memset(&seen, 0, sizeof seen);
		RowShare_open(&rowsJob, rows_seen, &seen, many);
		while (RowShare_step(&rowsJob)) {
		}
		while (!RowShare_done(&rowsJob)) {
		}
		if (!rows_once(&seen, many)) {
			printf("job %d with a helper\n", (int)n);
			return 1;
		}
	}
	rowshare_store(&rowsQuit, 1);
	while (!rowshare_load(&rowsGone)) {
	}
#endif
	printf("ok\n");
	return 0;
}
