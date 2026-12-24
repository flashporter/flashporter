/* Memory profile of as3_alloc by source line: build with -DAS3_ALLOC_STATS (as3/as3.h).
   In as3/ so that every program has it. */
#include <stdio.h>
#include <stdint.h>
#include "as3.h"

#ifdef AS3_ALLOC_STATS
static struct { const char *file; int line; size_t bytes, count, live, liveCount; } allocSites[4096];
uint32_t as3_alloc_site;

static uint32_t site_of(size_t size, const char *file, int line)
{
	(void)size;
	/* (slot 0 is for blocks asked without a line: it was a game's class by chance, and 11969 other blocks were taken for its
	   objects: Battle Panic, 2026-12-24) */
	uint32_t h = ((uint32_t)(uintptr_t)file * 31u + (uint32_t)line) & 4095u;
	allocSites[0].file = "(asked without a line)";
	for (int n = 0; n < 4096; n++, h = (h + 1) & 4095u) {
		if (h == 0) {
			continue;
		}
		if (allocSites[h].file == NULL || (allocSites[h].file == file && allocSites[h].line == line)) {
			allocSites[h].file = file, allocSites[h].line = line;
			return h;
		}
	}
	return 0;
}

void as3_alloc_site_of(const char *file, int line)
{
	as3_alloc_site = site_of(0, file, line);
}

void as3_alloc_site_added(uint32_t site, size_t size)
{
	site &= 4095u;
	if (allocSites[site].file != NULL) {
		allocSites[site].bytes += size;
		allocSites[site].count++;
	}
}

void *as3_alloc_at(size_t size, const char *file, int line)
{
	as3_alloc_site = site_of(0, file, line);
	return as3_gc_alloc(size, 0);
}

const char *as3_alloc_site_name(uint32_t site)
{
	static char buf[160];
	site &= 4095u;
	if (allocSites[site].file == NULL) {
		return "?";
	}
	snprintf(buf, sizeof buf, "%s:%d", allocSites[site].file, allocSites[site].line);
	return buf;
}

void as3_alloc_live_reset(void)
{
	for (int i = 0; i < 4096; i++)
		allocSites[i].live = allocSites[i].liveCount = 0;
}

void as3_alloc_live_add(uint32_t site, size_t bytes)
{
	allocSites[site & 4095u].live += bytes;
	allocSites[site & 4095u].liveCount++;
}

void as3_alloc_report(void *out)
{
	FILE *f = out ? (FILE *)out : stderr;
	bool printed[4096] = {false};
	fprintf(f, "as3_alloc by source line (bytes, number of blocks), total %zu KB:\n", as3_allocated / 1024);
	for (int k = 0; k < 40; k++) {
		int best = -1;
		for (int i = 0; i < 4096; i++)
			if (!printed[i] && allocSites[i].file && allocSites[i].bytes > 0 &&
				(best < 0 || allocSites[i].bytes > allocSites[best].bytes)) {
				best = i;
			}
		if (best < 0) {
			break;
		}
		fprintf(f, "  %9zu KB %8zu  %s:%d\n", allocSites[best].bytes / 1024, allocSites[best].count, allocSites[best].file, allocSites[best].line);
		printed[best] = true;
	}
	/* the blocks a collection marks one by one (its time goes with their number more than their bytes) */
	fprintf(f, "kept by the last collection, the most blocks:\n");
	bool shown[4096] = {false};
	for (int k = 0; k < 20; k++) {
		int best = -1;
		for (int i = 0; i < 4096; i++)
			if (allocSites[i].file && !shown[i] && (best < 0 || allocSites[i].liveCount > allocSites[best].liveCount)) {
				best = i;
			}
		if (best < 0 || allocSites[best].liveCount == 0) {
			break;
		}
		fprintf(f, "  %9zu blocks %8zu KB  %s:%d\n", allocSites[best].liveCount, allocSites[best].live / 1024,
			allocSites[best].file, allocSites[best].line);
		shown[best] = true;
	}
	fprintf(f, "kept by the last collection, by source line:\n");
	bool liveShown[4096] = {false};
	for (int k = 0; k < 30; k++) {
		int best = -1;
		for (int i = 0; i < 4096; i++)
			if (!liveShown[i] && allocSites[i].file && allocSites[i].live > 0 &&
				(best < 0 || allocSites[i].live > allocSites[best].live)) {
				best = i;
			}
		if (best < 0) {
			break;
		}
		fprintf(f, "  %9zu KB  %s:%d\n", allocSites[best].live / 1024, allocSites[best].file, allocSites[best].line);
		liveShown[best] = true;
	}
}
#else
void as3_alloc_report(void *out)
{
	(void)out;
}
#endif
