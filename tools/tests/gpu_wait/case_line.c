/* platform/3ds/gpuwait.h: the line of a game that stands still names the GPU only when a job was handed to it and has not ended */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef struct { void *entries; uint16_t maxEntries, numEntries, curEntry, lastEntry; } gxCmdQueue_s; /* (libctru, 3ds/gpu/gx.h) */
#include "platform/3ds/gpuwait.h"

static int is(gxCmdQueue_s q, int open, const char *line)
{
	char text[140];
	GpuWait_stuckLine(text, sizeof text, &q, 6, 1);
	if (GpuWait_open(&q) != open || strcmp(text, line) != 0) {
		printf("%d open, \"%s\"\n", GpuWait_open(&q), text);
		return 1;
	}
	return 0;
}

int main(void)
{
	int wrong = 0;
	wrong += is((gxCmdQueue_s){NULL, 32, 0, 0, 0}, 0, "no new frame for 6 s after frame 1");
	wrong += is((gxCmdQueue_s){NULL, 32, 4, 4, 4}, 0, "no new frame for 6 s after frame 1"); /* all done: the game loops */
	wrong += is((gxCmdQueue_s){NULL, 32, 2, 0, 0}, 0, "no new frame for 6 s after frame 1"); /* a frame being put together */
	wrong += is((gxCmdQueue_s){NULL, 32, 5, 4, 1}, 3, "no new frame for 6 s after frame 1; THE GPU STANDS STILL: job 2 of 5 is not finished");
	char small[20]; /* cut, and ended */
	GpuWait_stuckLine(small, sizeof small, &(gxCmdQueue_s){NULL, 32, 1, 1, 0}, 6, 1);
	wrong += strlen(small) != 19;
	return wrong != 0;
}
