/* HOW LONG THE GPU NEEDS FOR EACH DRAW OF STAGE3D, for runtime.log. Only with PORT_CFLAGS=-DPORT_S3D_DRAW_TIMES=600: every 600th
   picture of Stage3D is drawn one command at a time, and the GPU's own time of each is read (C3D_GetDrawingTime). That picture takes
   long, the others are as always.

   The idea is CitroGX's (EstebanPdN, MIT: src/device.cpp, submitSlowly), with its way to take the time of an empty list away. What
   it cannot show: Azahar says the same small time for everything, so this is for a console. A draw alone is a little slower than
   among others, because the GPU's units no longer overlap: the parts are comparable, their sum is more than the picture's time. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { S3DTIMES_MAX = 1024, S3DTIMES_SHOWN = 24 };
enum { S3DTIMES_CLEAR, S3DTIMES_OPAQUE, S3DTIMES_MIXED, S3DTIMES_SHADOW, S3DTIMES_KINDS };

typedef struct {
	float ms;
	int16_t command; /* its place in the game's order, -1 for a copy of one */
	int8_t target; /* -1 the picture, 0.. a texture */
	uint8_t kind, eye;
	uint16_t instructions, lights;
	uint32_t triangles;
} S3DTime;

typedef struct {
	S3DTime each[S3DTIMES_MAX];
	int count, lost; /* lost: more draws than there is room for */
	float empty; /* ms of a list with nothing in it */
	uint32_t pictures;
	bool on, waits; /* waits: each[count] was given to the GPU and its time is not read yet */
} S3DTimes;

/* one more picture; -> true: this one is measured */
static bool S3DTimes_begin(S3DTimes *t, uint32_t every)
{
	t->on = every > 0 && ++t->pictures % every == 0;
	t->waits = false;
	t->count = t->lost = 0;
	t->empty = 0;
	return t->on;
}

/* a draw was given to the GPU. Two for one command (the two faces of a stencil) are one */
static void S3DTimes_drawn(S3DTimes *t, S3DTime what)
{
	if (!t->on || t->waits) {
		return;
	}
	if (t->count == S3DTIMES_MAX) {
		t->lost++;
		return;
	}
	t->each[t->count] = what;
	t->waits = true;
}

/* ... and is done: ms the GPU's time since the draw before */
static void S3DTimes_took(S3DTimes *t, float ms)
{
	if (t->waits) {
		t->each[t->count++].ms = ms > t->empty ? ms - t->empty : 0;
		t->waits = false;
	}
}

/* the lines for the log, one a call: the sums first, then the longest draws. -> false: there are no more. line from 0 */
static bool S3DTimes_line(S3DTimes *t, int line, char *out, size_t size)
{
	static const char *const kinds[S3DTIMES_KINDS] = {"clears", "opaque", "mixed", "shadow masks"};
	if (line == 0) {
		float sum[S3DTIMES_KINDS + 1] = {0}; /* the last: into textures, of whatever kind */
		int n[S3DTIMES_KINDS + 1] = {0};
		for (int i = 0; i < t->count; i++) {
			const int k = t->each[i].target >= 0 ? S3DTIMES_KINDS : t->each[i].kind;
			sum[k] += t->each[i].ms, n[k]++;
		}
		size_t len = (size_t)snprintf(out, size, "Stage3D draw by draw, picture %u (an empty list: %.3f ms):", (unsigned)t->pictures, (double)t->empty);
		for (int k = 0; k <= S3DTIMES_KINDS && len < size; k++) {
			if (n[k] > 0) {
				len += (size_t)snprintf(out + len, size - len, " %s %d, %.2f ms;", k == S3DTIMES_KINDS ? "into textures" : kinds[k], n[k], (double)sum[k]);
			}
		}
		if (t->lost > 0 && len < size) {
			snprintf(out + len, size - len, " %d more not measured", t->lost);
		}
		return true;
	}
	int longest = -1;
	for (int i = 0; i < t->count; i++) { /* (one that was shown has a time below 0) */
		if (t->each[i].ms >= 0 && (longest < 0 || t->each[i].ms > t->each[longest].ms)) {
			longest = i;
		}
	}
	if (line > S3DTIMES_SHOWN || longest < 0) {
		return false;
	}
	S3DTime *d = &t->each[longest];
	char where[16] = "picture";
	if (d->target >= 0) {
		snprintf(where, sizeof where, "texture %d", d->target);
	}
	snprintf(out, size, "  %.3f ms: %s, eye %d, command %d, %s, %u triangles, %u instructions, %u lights", (double)d->ms, where, d->eye,
		d->command, kinds[d->kind], (unsigned)d->triangles, d->instructions, d->lights);
	d->ms = -1;
	return true;
}
