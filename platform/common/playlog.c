#include "playlog.h"
#include "buttons.h"
#include <string.h>

static FILE *file;
static uint32_t lastButtons;
static bool lastTouching;
static int lastX, lastY;
static int lastStickX, lastStickY; /* the Circle Pad, in hundredths */

/* the frames whose clock is not written yet: their steps, as text */
#define STEPS_A_LINE 60
static char steps[STEPS_A_LINE * 7 + 1]; /* a step is at most 5 digits (STEP_MAX), a space before it */
static size_t stepsLen;
static int stepsN;
static uint32_t stepsFrame, nextFrame; /* of the first step; of the next one if the line goes on */
static int32_t lastClock;
static bool clockKnown;
#define STEP_MAX 99999

static size_t put_uint(char *out, uint32_t v)
{
	char d[10];
	size_t n = 0;
	do
		d[n++] = (char)('0' + v % 10);
	while ((v /= 10) != 0);
	for (size_t i = 0; i < n; i++)
		out[i] = d[n - 1 - i];
	return n;
}

static void steps_out(void)
{
	if (stepsN == 0 || file == NULL) {
		return;
	}
	char head[24];
	size_t n = put_uint(head, stepsFrame);
	memcpy(head + n, " steps", 6);
	fwrite(head, 1, n + 6, file);
	steps[stepsLen++] = '\n';
	fwrite(steps, 1, stepsLen, file);
	stepsN = 0, stepsLen = 0;
}

void PlayLog_begin(FILE *f, uint32_t seed, int64_t dateMs, float slider)
{
	file = f;
	lastButtons = 0;
	lastTouching = false;
	lastStickX = lastStickY = 0;
	stepsN = 0, stepsLen = 0;
	clockKnown = false;
	if (f != NULL) {
		fprintf(f, "# a recorded play (platform/common/script.h): tools/plays.py plays it again\nrandom %lu\ndate %lld\nslider %.9g\n",
			(unsigned long)seed, (long long)dateMs, (double)slider);
	}
}

void PlayLog_frame(uint32_t frame, uint32_t buttons, bool touching, int x, int y, int32_t clockMs)
{
	const PortButtonName *names = PORT_BUTTON_NAMES;
	if (file == NULL) {
		return;
	}
	if (!clockKnown || clockMs < lastClock || clockMs - lastClock > STEP_MAX) {
		steps_out();
		fprintf(file, "%lu clock %ld\n", (unsigned long)frame, (long)clockMs);
	} else {
		if (stepsN == STEPS_A_LINE || (stepsN > 0 && frame != nextFrame)) {
			steps_out();
		}
		if (stepsN == 0) {
			stepsFrame = frame;
		}
		steps[stepsLen++] = ' ';
		stepsLen += put_uint(steps + stepsLen, (uint32_t)(clockMs - lastClock));
		stepsN++;
		nextFrame = frame + 1;
	}
	lastClock = clockMs;
	clockKnown = true;
	if (buttons != lastButtons) {
		for (size_t i = 0; i < PORT_BUTTON_NAME_COUNT; i++)
			if ((buttons ^ lastButtons) & names[i].bit) {
				fprintf(file, "%lu btn %s %s\n", (unsigned long)frame, names[i].name, (buttons & names[i].bit) ? "down" : "up");
			}
	}
	lastButtons = buttons;
	if (touching && (!lastTouching || x != lastX || y != lastY)) {
		fprintf(file, "%lu touch %d %d\n", (unsigned long)frame, x, y);
	} else if (!touching && lastTouching) {
		fprintf(file, "%lu touch up\n", (unsigned long)frame);
	}
	lastTouching = touching, lastX = x, lastY = y;
}

void PlayLog_stick(uint32_t frame, float x, float y)
{
	int sx = (int)(x * 100 + (x < 0 ? -0.5f : 0.5f)), sy = (int)(y * 100 + (y < 0 ? -0.5f : 0.5f));
	if (file == NULL || (sx == lastStickX && sy == lastStickY)) {
		return;
	}
	fprintf(file, "%lu stick %.2f %.2f\n", (unsigned long)frame, sx / 100.0, sy / 100.0);
	lastStickX = sx, lastStickY = sy;
}

void PlayLog_check(uint32_t frame, uint32_t state)
{
	if (file != NULL)
	{
		/* once a second: whole lines go to the stream (a copy in memory, platform/3ds/asynclog.h), so that a console
		   switched off loses about two seconds and no half a line */
		steps_out();
		fprintf(file, "%lu check %08lx\n", (unsigned long)frame, (unsigned long)state);
		fflush(file);
	}
}

void PlayLog_away(uint32_t frame, int64_t dateMs)
{
	if (file != NULL) {
		fprintf(file, "%lu away %lld\n", (unsigned long)frame, (long long)dateMs);
	}
}

void PlayLog_line(const char *line)
{
	if (file == NULL) {
		return;
	}
	steps_out();
	fprintf(file, "%s\n", line);
}

void PlayLog_flush(void)
{
	if (file == NULL) {
		return;
	}
	steps_out();
	fflush(file);
}

void PlayLog_end(uint32_t frames)
{
	if (file == NULL) {
		return;
	}
	steps_out();
	fprintf(file, "# end: %lu frames\n", (unsigned long)frames);
	fclose(file);
	file = NULL;
}
