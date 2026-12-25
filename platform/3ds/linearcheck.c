/* Every block of the linear memory (textures, sounds, the collector's huge blocks) watched, to find who breaks another's:
     PORT_CFLAGS=-DPORT_LINEAR_CHECK python tools/port.py --game ../<name> build      (tools/port.py links the --wrap for it)
   runtime.log then says "LINEAR CHECK: ..." with the callers (arm-none-eabi-addr2line -f -e build/translated/3ds/<name>.elf):
   a block given back twice or never taken, a write past a block's end, a write into a block after it was given back, a huge
   block whose header is broken, with all that happened at its place before. Slow: for a hunt only. Not in a normal build.
   -DPORT_LINEAR_CHECK=2: no guard behind the blocks, so each lies where it would without the check */
#ifdef PORT_LINEAR_CHECK
#include <3ds.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "as3/as3.h"
#include "as3/as3gc_internal.h"

void Port_note(const char *line);
void *__real_linearMemAlign(size_t size, size_t align);
void __real_linearFree(void *p);

enum { BLOCKS = 2048, GUARD = PORT_LINEAR_CHECK == 2 ? 0 : 0x80, GONE = 24, PAST = 8192 };
typedef struct { uint8_t *p; size_t size; uint32_t by, freed; bool huge, made; } Block; /* made: the collector's, its header not written yet */
static Block watched[BLOCKS];
static int count;
static Block gone[GONE]; /* the last ones given back */
static int goneAt;
static uint32_t said, calls;
static struct { uint8_t *p; uint32_t size, by, call; char what; } past[PAST]; /* 't' taken, 'g' given back, 'h' the collector's from here on */
static uint32_t pastAt;

static void note_past(char what, uint8_t *p, size_t size, uint32_t by)
{
	past[pastAt % PAST].p = p, past[pastAt % PAST].size = (uint32_t)size, past[pastAt % PAST].by = by;
	past[pastAt % PAST].call = calls, past[pastAt % PAST].what = what;
	pastAt++;
}

/* all that took or gave back a byte of [p, p + size) */
static void say_past(const uint8_t *p, size_t size)
{
	for (uint32_t i = pastAt > PAST ? pastAt - PAST : 0; i < pastAt; i++) {
		const uint8_t *q = past[i % PAST].p;
		if (q < p + size && p < q + past[i % PAST].size) {
			char line[160];
			snprintf(line, sizeof line, "LINEAR CHECK:    %c %p %lu bytes by %08lx (call %lu)", past[i % PAST].what, (const void *)q,
				(unsigned long)past[i % PAST].size, (unsigned long)past[i % PAST].by, (unsigned long)past[i % PAST].call);
			Port_note(line);
		}
	}
}

static void say(const char *what, const Block *b, uint32_t by)
{
	if (said++ > 60) {
		return;
	}
	char line[300];
	snprintf(line, sizeof line, "LINEAR CHECK: %s: block %p, %lu bytes, taken by %08lx, now %08lx (call %lu)", what, (void *)b->p,
		(unsigned long)b->size, (unsigned long)b->by, (unsigned long)by, (unsigned long)calls);
	Port_note(line);
}

static bool tail_ok(const Block *b)
{
	const uint32_t *t = (const uint32_t *)(const void *)(b->p + b->size);
	for (int i = 0; i < GUARD / 4; i++) {
		if (t[i] != 0xA5A5A5A5u) {
			return false;
		}
	}
	return true;
}

/* all of them: called for each call here and once a frame */
void LinearCheck_all(const char *when, uint32_t by)
{
	for (int i = 0; i < count; i++) {
		Block *b = &watched[i];
		if (!tail_ok(b)) {
			say(when, b, by);
			say("... its end was written over", b, by);
			memset(b->p + b->size, 0xA5, GUARD);
		}
		if (b->made && ((const GcBig *)(const void *)b->p)->magic == 0xA53C0DE5u) {
			b->made = false;
			b->huge = true;
			note_past('h', b->p, b->size, 0);
		}
		if (b->huge) {
			const GcBig *g = (const GcBig *)(const void *)b->p;
			if (g->magic != 0xA53C0DE5u && g->magic != 0xDEADB10Cu) {
				say(when, b, by);
				char line[200];
				const uint32_t *w = (const uint32_t *)(const void *)b->p;
				snprintf(line, sizeof line, "LINEAR CHECK: ... its header is broken: %08lx %08lx %08lx %08lx %08lx %08lx", (unsigned long)w[0],
					(unsigned long)w[1], (unsigned long)w[2], (unsigned long)w[3], (unsigned long)w[4], (unsigned long)w[5]);
				Port_note(line);
				say_past(b->p, 64);
				b->huge = false;
			}
		}
	}
}

/* the block at p is the collector's: its header is watched from when it is written */
void LinearCheck_huge(const void *p)
{
	for (int i = 0; i < count; i++) {
		if (watched[i].p == p) {
			watched[i].made = true;
		}
	}
}
static bool collectors; /* spare_free (main_3ds.c) gives the next one back */
void LinearCheck_byCollector(void)
{
	collectors = true;
}

static void *take(size_t size, size_t align, uint32_t by)
{
	calls++;
	size = (size + 0x7F) & ~(size_t)0x7F;
	LinearCheck_all("at a new block", by);
	uint8_t *p = __real_linearMemAlign(size + GUARD, align);
	if (p == NULL) {
		return NULL;
	}
	memset(p + size, 0xA5, GUARD);
	note_past('t', p, size, by);
	for (int i = 0; i < count; i++) {
		if (p < watched[i].p + watched[i].size && watched[i].p < p + size) {
			say("the system gave memory of a block that nobody gave back", &watched[i], by);
			say_past(watched[i].p, watched[i].size);
		}
	}
	if (count < BLOCKS) {
		watched[count++] = (Block){p, size, by, 0, false, false};
	} else {
		static bool full;
		if (!full) {
			full = true;
			Port_note("LINEAR CHECK: more blocks than it can watch");
		}
	}
	return p;
}

void *__wrap_linearAlloc(size_t size)
{
	return take(size, 0x80, (uint32_t)__builtin_return_address(0));
}

void *__wrap_linearMemAlign(size_t size, size_t align)
{
	return take(size, align, (uint32_t)__builtin_return_address(0));
}

void __wrap_linearFree(void *p)
{
	uint32_t by = (uint32_t)__builtin_return_address(0);
	calls++;
	const bool mine = collectors;
	collectors = false;
	if (p == NULL) {
		return;
	}
	LinearCheck_all("at a free", by);
	for (int i = 0; i < count; i++) {
		if (watched[i].p == p) {
			if (watched[i].huge && !mine) {
				say("a block of the collector's was given back by another", &watched[i], by);
				say_past(p, 64);
			}
			note_past('g', p, watched[i].size, by);
			gone[goneAt] = watched[i];
			gone[goneAt].freed = by;
			goneAt = (goneAt + 1) % GONE;
			watched[i] = watched[--count];
			__real_linearFree(p);
			return;
		}
	}
	Block none = {p, 0, 0, 0, false, false};
	say("given back, but it is not a block now", &none, by);
	for (int i = 0; i < GONE; i++) {
		if (gone[i].p == p) {
			say("... the one that was there", &gone[i], gone[i].freed);
		}
	}
	__real_linearFree(p);
}
#endif
