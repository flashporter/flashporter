/* A finished screen picture made small without loss, and back: the pictures that wait in the queue of finished
 * frames (framequeue.h). A 3DS framebuffer is a list of columns, 240 pixels of 3 bytes = 180 words each. A flat
 * area repeats the word one column earlier (180 words back) or one pattern of 4 equal pixels earlier (3 words
 * back), so the code is a list of runs: "the same as the column before", "the same as 3 words before", "these
 * words". Four bytes are compared at a time: it must cost less than the frame that it saves.
 *
 * The code is written as 32-bit words: a head (the run's kind in the upper 2 bits, its length in words below),
 * then the words of a FRAMECODE_WORDS run. */
#ifndef FLASH_FRAMECODE_H
#define FLASH_FRAMECODE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { FRAMECODE_COLUMN = 180, FRAMECODE_PATTERN = 3, FRAMECODE_LEAST = 4 };
#define FRAMECODE_WORDS 0u
#define FRAMECODE_AS_COLUMN 1u
#define FRAMECODE_AS_PATTERN 2u
#define FRAMECODE_HEAD(kind, n) ((uint32_t)(kind) << 30 | (uint32_t)(n))

/* where the code goes: pieces of memory, asked for one after another */
typedef struct FrameCodeOut {
	uint32_t *at, *end;
	bool (*more)(struct FrameCodeOut *out); /* a new piece into at / end; false: no room */
	void *user;
} FrameCodeOut;

typedef struct FrameCodeIn {
	const uint32_t *at, *end;
	bool (*more)(struct FrameCodeIn *in);
	void *user;
} FrameCodeIn;

static inline bool framecode_put(FrameCodeOut *o, uint32_t word)
{
	if (o->at == o->end && !o->more(o)) {
		return false;
	}
	*o->at++ = word;
	return true;
}

static inline bool framecode_words(FrameCodeOut *o, const uint32_t *from, uint32_t n)
{
	if (n == 0) {
		return true;
	}
	if (!framecode_put(o, FRAMECODE_HEAD(FRAMECODE_WORDS, n))) {
		return false;
	}
	while (n > 0) {
		if (o->at == o->end && !o->more(o)) {
			return false;
		}
		uint32_t part = (uint32_t)(o->end - o->at);
		part = part < n ? part : n;
		memcpy(o->at, from, part * 4);
		o->at += part, from += part, n -= part;
	}
	return true;
}

/* false: no room for it (what was written is not a picture) */
static inline bool FrameCode_pack(const uint32_t *p, uint32_t count, FrameCodeOut *o)
{
	uint32_t from = 0, i = 0; /* from: the first word that no run has taken yet */
	while (i < count) {
		uint32_t back = 0, kind = 0;
		const uint32_t w = p[i];
		if (i >= FRAMECODE_COLUMN && w == p[i - FRAMECODE_COLUMN]) {
			back = FRAMECODE_COLUMN, kind = FRAMECODE_AS_COLUMN;
		} else if (i >= FRAMECODE_PATTERN && w == p[i - FRAMECODE_PATTERN]) {
			back = FRAMECODE_PATTERN, kind = FRAMECODE_AS_PATTERN;
		} else {
			i++;
			continue;
		}
		uint32_t to = i + 1;
		while (to < count && p[to] == p[to - back]) {
			to++;
		}
		if (to - i < FRAMECODE_LEAST) {
			i++; /* (the other kind may begin at the next word) */
			continue;
		}
		if (!framecode_words(o, p + from, i - from) || !framecode_put(o, FRAMECODE_HEAD(kind, to - i))) {
			return false;
		}
		from = i = to;
	}
	return framecode_words(o, p + from, count - from);
}

static inline bool framecode_get(FrameCodeIn *in, uint32_t *word)
{
	if (in->at == in->end && !in->more(in)) {
		return false;
	}
	*word = *in->at++;
	return true;
}

/* false: the code ends too early or names a run that does not fit (never written past count) */
static inline bool FrameCode_unpack(FrameCodeIn *in, uint32_t *p, uint32_t count)
{
	uint32_t i = 0;
	while (i < count) {
		uint32_t head;
		if (!framecode_get(in, &head)) {
			return false;
		}
		uint32_t n = head & 0x3FFFFFFFu;
		const uint32_t kind = head >> 30;
		if (n == 0 || n > count - i) {
			return false;
		}
		if (kind == FRAMECODE_WORDS) {
			while (n > 0) {
				if (in->at == in->end && !in->more(in)) {
					return false;
				}
				uint32_t part = (uint32_t)(in->end - in->at);
				part = part < n ? part : n;
				memcpy(p + i, in->at, part * 4);
				in->at += part, i += part, n -= part;
			}
			continue;
		}
		const uint32_t back = kind == FRAMECODE_AS_COLUMN ? FRAMECODE_COLUMN : FRAMECODE_PATTERN;
		if (kind > FRAMECODE_AS_PATTERN || back > i) {
			return false;
		}
		if (back == FRAMECODE_COLUMN) {
			while (n > 0) { /* a column at a time: the two places do not overlap */
				uint32_t part = n < back ? n : back;
				memcpy(p + i, p + i - back, part * 4);
				i += part, n -= part;
			}
		} else {
			for (uint32_t end = i + n; i < end; i++) {
				p[i] = p[i - back];
			}
		}
	}
	return true;
}
#endif
