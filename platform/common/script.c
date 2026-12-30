#include "script.h"
#include "buttons.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Event {
	uint32_t frame;
	int kind; /* 0 btn, 1 touch, 2 circle, 3 do, 4 clock, 5 check, 6 away, 7 stick */
	uint32_t order; /* the line's place: events of one frame stay in their order */
	uint32_t button;
	bool down;
	int x, y;
	float cx, cy;
	int64_t date; /* away */
	char *text; /* do: the command */
} Event;

/* grown as needed: a recorded play has a clock line every frame (36 000 in ten minutes) */
static Event *events;
static int eventCount, eventNext, eventCap;

static bool add_event(const Event *e)
{
	if (eventCount == eventCap) {
		int cap = eventCap ? eventCap * 2 : 1024;
		Event *grown = realloc(events, (size_t)cap * sizeof *grown);
		if (grown == NULL) {
			return false;
		}
		events = grown, eventCap = cap;
	}
	events[eventCount] = *e;
	events[eventCount].order = (uint32_t)eventCount;
	eventCount++;
	return true;
}

static int by_frame(const void *a, const void *b)
{
	const Event *x = a, *y = b;
	if (x->frame != y->frame) {
		return x->frame < y->frame ? -1 : 1;
	}
	return x->order < y->order ? -1 : x->order > y->order;
}

/* "<frame> steps 17 16 ...": the rest of the line was read by the caller, in pieces if it is long */
static bool add_steps(uint32_t *frame, int32_t *clock, const char *at)
{
	for (;;) {
		char *end;
		long step = strtol(at, &end, 10);
		if (end == at) {
			return true;
		}
		Event e = {0};
		e.frame = (*frame)++;
		e.kind = 4;
		e.x = *clock += (int32_t)step;
		if (!add_event(&e)) {
			return false;
		}
		at = end;
	}
}

double Script_seed = -1;
float Script_slider = -1;
uint32_t Script_freeze;
int64_t Script_random = -1, Script_date = -1;
uint32_t (*Script_stateFn)(void);
uint32_t Script_checks, Script_differs, Script_differsAt;
bool Script_realtime;
bool Script_gpuProf, Script_record;
#ifdef PORT_FRAME_TRACE
uint32_t Script_traceFirst, Script_traceLast, Script_traceBuild, Script_traceInput, Script_recovery, Script_peak;
#endif
void (*Script_doHook)(const char *command);
void (*Script_clockHook)(int32_t clockMs);

static uint32_t button_bit(const char *name)
{
	for (size_t i = 0; i < PORT_BUTTON_NAME_COUNT; i++) {
		if (strcmp(PORT_BUTTON_NAMES[i].name, name) == 0) {
			return PORT_BUTTON_NAMES[i].bit;
		}
	}
	fprintf(stderr, "script: unknown button %s\n", name);
	return 0;
}

static bool read_line(FILE *f, char **line, size_t *cap)
{
	size_t n = 0;
	int ch;
	for (;;) {
		ch = fgetc(f);
		if (ch == EOF) {
			if (n == 0) {
				return false;
			}
			break;
		}
		if (n + 2 > *cap) {
			size_t grown = *cap ? *cap * 2 : 1024;
			char *p = realloc(*line, grown);
			if (p == NULL) {
				return false;
			}
			*line = p;
			*cap = grown;
		}
		(*line)[n++] = (char)ch;
		if (ch == '\n') {
			break;
		}
	}
	(*line)[n] = 0;
	return true;
}

int Script_load(const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) {
		return -1;
	}
	char *lineBuf = NULL;
	size_t lineCap = 0;
	int32_t clock = 0; /* of the frame before: steps go on from it */
	for (int i = 0; i < eventCount; i++)
		free(events[i].text);
	eventCount = eventNext = 0;
	Script_checks = Script_differs = Script_differsAt = 0;
	Script_seed = -1;
	Script_slider = -1;
	Script_freeze = 0;
	Script_random = -1;
	Script_date = -1;
	Script_realtime = false;
	Script_gpuProf = false;
#ifdef PORT_FRAME_TRACE
	Script_traceFirst = Script_traceLast = Script_traceBuild = Script_traceInput = Script_recovery = Script_peak = 0;
#endif
	Script_record = false;
	bool sorted = true;
	while (read_line(f, &lineBuf, &lineCap)) {
		char *line = lineBuf;
		Event e = {0};
		char kind[16] = "", a[24] = "", b[24] = "";
		double v;
		unsigned u;
		if (line[0] == '#') {
			continue;
		}
		if (sscanf(line, "seed %lf", &v) == 1) {
			Script_seed = v;
			continue;
		}
		if (sscanf(line, "slider %lf", &v) == 1) {
			Script_slider = (float)v;
			continue;
		}
		if (sscanf(line, "freeze %u", &u) == 1) {
			Script_freeze = u;
			continue;
		}
		if (sscanf(line, "random %u", &u) == 1) {
			Script_random = u;
			continue;
		}
		if (sscanf(line, "realtime %u", &u) == 1) {
			Script_realtime = u != 0;
			continue;
		}
		if (sscanf(line, "record %u", &u) == 1) {
			Script_record = u != 0;
			continue;
		}
#ifdef PORT_FRAME_TRACE
		if (!strncmp(line, "frame_trace ", 12) || !strncmp(line, "heap_trace ", 11) || !strncmp(line, "peak_trace ", 11)) {
			unsigned first, last, build, input;
			char extra;
			bool recovery = line[0] == 'h';
			if (sscanf(line + (line[0] == 'f' ? 12 : 11), "%u%u%u%u %c", &first, &last, &build, &input, &extra) == 4 &&
				first <= last && build && input) {
				Script_recovery = recovery;
				Script_peak = line[0] == 'p';
				Script_traceFirst = first;
				Script_traceLast = last;
				Script_traceBuild = build;
				Script_traceInput = input;
			}
			continue;
		}
#endif
		if (sscanf(line, "gpu_prof %u", &u) == 1) {
			Script_gpuProf = u != 0;
			continue;
		}
		long long when;
		if (sscanf(line, "date %lld", &when) == 1) {
			Script_date = when;
			continue;
		}
		int at = 0;
		if (sscanf(line, "%u steps %n", &u, &at) == 1 && at > 0) {
			uint32_t frame = u;
			sorted = false; /* written when the line was full: after the buttons of its frames */
			add_steps(&frame, &clock, line + at);
			continue;
		}
		at = 0;
		if (sscanf(line, "%u do %n", &u, &at) == 1 && at > 0) {
			size_t n = strlen(line + at);
			while (n > 0 && (line[at + n - 1] == '\n' || line[at + n - 1] == '\r'))
				n--;
			e.frame = u;
			e.kind = 3;
			e.text = malloc(n + 1);
			if (e.text == NULL) {
				continue;
			}
			memcpy(e.text, line + at, n);
			e.text[n] = 0;
			if (!add_event(&e)) {
				free(e.text);
			}
			continue;
		}
		int got = sscanf(line, "%u %15s %23s %23s", &u, kind, a, b);
		if (got < 3) {
			continue;
		}
		e.frame = u;
		if (strcmp(kind, "btn") == 0) {
			e.kind = 0;
			e.button = button_bit(a);
			e.down = strcmp(b, "down") == 0;
		} else if (strcmp(kind, "touch") == 0) {
			e.kind = 1;
			e.down = strcmp(a, "up") != 0;
			e.x = atoi(a);
			e.y = atoi(b);
		} else if (strcmp(kind, "circle") == 0) {
			e.kind = 2;
			e.cx = (float)atof(a);
			e.cy = (float)atof(b);
		} else if (strcmp(kind, "stick") == 0) {
			e.kind = 7;
			e.cx = (float)atof(a);
			e.cy = (float)atof(b);
		} else if (strcmp(kind, "clock") == 0) {
			e.kind = 4;
			e.x = clock = atoi(a);
		} else if (strcmp(kind, "check") == 0) {
			e.kind = 5;
			e.button = (uint32_t)strtoul(a, NULL, 16);
		} else if (strcmp(kind, "away") == 0) {
			e.kind = 6;
			e.date = strtoll(a, NULL, 10);
		} else {
			continue;
		}
		add_event(&e);
	}
	free(lineBuf);
	fclose(f);
	if (!sorted && eventCount > 1) {
		qsort(events, (size_t)eventCount, sizeof *events, by_frame);
	}
	return eventCount;
}

void Script_apply(uint32_t frame, ScriptState *state)
{
	/* the frame's clock events are applied before its `do` commands, whichever order the lines came in */
	for (int i = eventNext; i < eventCount && events[i].frame <= frame; i++) {
		if (events[i].kind == 4) {
			state->clockSet = true;
			state->clockMs = events[i].x;
			if (Script_clockHook != NULL) {
				Script_clockHook(events[i].x);
			}
		}
	}
	while (eventNext < eventCount && events[eventNext].frame <= frame) {
		Event *e = &events[eventNext++];
		if (e->kind == 0) {
			state->buttons = e->down ? (state->buttons | e->button) : (state->buttons & ~e->button);
		} else if (e->kind == 1) {
			state->touching = e->down;
			if (e->down) {
				state->touchX = e->x;
				state->touchY = e->y;
			}
		} else if (e->kind == 2) {
			state->circleX = e->cx;
			state->circleY = e->cy;
			uint32_t dirs = state->buttons & ~(uint32_t)(PORT_BTN_UP | PORT_BTN_DOWN | PORT_BTN_LEFT | PORT_BTN_RIGHT);
			if (e->cy > 0.5f) {
				dirs |= PORT_BTN_UP;
			}
			if (e->cy < -0.5f) {
				dirs |= PORT_BTN_DOWN;
			}
			if (e->cx < -0.5f) {
				dirs |= PORT_BTN_LEFT;
			}
			if (e->cx > 0.5f) {
				dirs |= PORT_BTN_RIGHT;
			}
			state->buttons = dirs;
		} else if (e->kind == 7) {
			state->circleX = e->cx;
			state->circleY = e->cy;
		} else if (e->kind == 4) {
			state->clockSet = true;
			state->clockMs = e->x;
		} else if (e->kind == 5) {
			if (Script_stateFn == NULL) {
				continue;
			}
			Script_checks++;
			if (Script_stateFn() != e->button && Script_differs++ == 0) {
				Script_differsAt = e->frame;
			}
		} else if (e->kind == 6) {
			state->away = true;
			Script_date = e->date;
		} else if (Script_doHook != NULL) {
			Script_doHook(e->text);
		}
	}
}
