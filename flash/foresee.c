/* what a game will ask for next (foresee.h) */
#include "foresee.h"
#include "../as3/plain.h"
#include "flash.h"
#include "gpu.h"
#include "text.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BUCKETS = 512, MOST_BYTES = 512 * 1024 };

typedef struct {
	const char *line;
	int scene, next; /* next: the one before it in its bucket, -1: none */
} Item;

static AS3_PLAIN struct {
	char *text;
	Item *item;
	int *scene; /* scene[s]: its first item; scene[scenes]: past the last one */
	bool *last; /* no scene follows it in its play */
	int items, scenes, now, told;
	int bucket[BUCKETS];
	ForeseeTell tell;
} known;

static unsigned hash(const char *p)
{
	unsigned h = 2166136261u;
	while (*p != 0) {
		h = (h ^ (unsigned char)*p++) * 16777619u;
	}
	return h % BUCKETS;
}

void Foresee_forget(void)
{
	free(known.text);
	free(known.item);
	free(known.scene);
	free(known.last);
	memset(&known, 0, sizeof known);
}

bool Foresee_learn(const char *text, size_t length, ForeseeTell tell)
{
	Foresee_forget();
	if (length == 0 || length > MOST_BYTES) {
		return false;
	}
	int lines = 1;
	for (size_t i = 0; i < length; i++) {
		lines += text[i] == '\n';
	}
	known.text = malloc(length + 1);
	known.item = malloc((size_t)lines * sizeof *known.item);
	known.scene = malloc(((size_t)lines + 1) * sizeof *known.scene);
	known.last = calloc((size_t)lines + 1, sizeof *known.last);
	if (known.text == NULL || known.item == NULL || known.scene == NULL || known.last == NULL) {
		Foresee_forget();
		return false;
	}
	memcpy(known.text, text, length);
	known.text[length] = 0;
	for (int i = 0; i < BUCKETS; i++) {
		known.bucket[i] = -1;
	}
	bool open = false;
	for (char *p = known.text; p != NULL;) {
		char *end = strchr(p, '\n');
		if (end != NULL) {
			*end = 0;
		}
		size_t n = strlen(p);
		if (n > 0 && p[n - 1] == '\r') {
			p[--n] = 0;
		}
		if (n == 0 || strcmp(p, "--") == 0) {
			if (n != 0 && known.scenes > 0) {
				known.last[known.scenes - 1] = true;
			}
			open = false;
		} else {
			if (!open) {
				known.scene[known.scenes++] = known.items;
				open = true;
			}
			const unsigned h = hash(p);
			known.item[known.items] = (Item){p, known.scenes - 1, known.bucket[h]};
			known.bucket[h] = known.items++;
		}
		p = end != NULL ? end + 1 : NULL;
	}
	if (known.scenes == 0) {
		Foresee_forget();
		return false;
	}
	known.scene[known.scenes] = known.items;
	known.last[known.scenes - 1] = true;
	known.now = known.told = -1;
	known.tell = tell;
	return true;
}

static void tell_scene(int s)
{
	if (s == known.told) {
		return;
	}
	known.told = s;
	for (int i = known.scene[s]; i < known.scene[s + 1]; i++) {
		known.tell(known.item[i].line);
	}
}

void Foresee_begin(void)
{
	if (known.scenes > 0) {
		tell_scene(0);
	}
}

void Foresee_asked(const char *line)
{
	if (known.scenes == 0) {
		return;
	}
	/* the scene that is on, else the nearest one after it, else the first one that has it (a way back, another play) */
	int best = -1;
	for (int i = known.bucket[hash(line)]; i >= 0; i = known.item[i].next) {
		const int s = known.item[i].scene;
		if (strcmp(known.item[i].line, line) != 0) {
			continue;
		}
		if (s == known.now) {
			return;
		}
		if (best < 0 || (s > known.now ? best < known.now || s < best : best < known.now && s < best)) {
			best = s;
		}
	}
	if (best < 0) {
		return;
	}
	known.now = best;
	if (!known.last[best]) {
		tell_scene(best + 1);
	}
}

/* ---- the engine's side ---- */

static FILE *record;
static bool telling; /* what is read because it was told is not asked for by the program */

void Foresee_record(const char *path)
{
	if (record != NULL) {
		fclose(record);
	}
	record = path != NULL ? fopen(path, "w") : NULL;
}

static void asked(const char *line)
{
	if (record != NULL) {
		fprintf(record, "%u %s\n", (unsigned)Gpu_frameNo, line);
	}
	if (!telling) {
		telling = true;
		Foresee_asked(line);
		telling = false;
	}
}

void Foresee_picture(const char *embedName)
{
	if ((record != NULL || known.scenes > 0) && embedName != NULL && embedName[0] != 0) {
		asked(embedName);
	}
}

void Foresee_font(const char *name, int size)
{
	if (record != NULL || known.scenes > 0) {
		char line[160];
		snprintf(line, sizeof line, "@%s %d", name, size);
		asked(line);
	}
}

static void tell_engine(const char *line)
{
	if (line[0] != '@') {
		Embed_soon(line, true);
		return;
	}
	const char *space = strrchr(line, ' ');
	char name[128];
	if (space == NULL || (size_t)(space - line) > sizeof name) {
		return;
	}
	memcpy(name, line + 1, (size_t)(space - line - 1));
	name[space - line - 1] = 0;
	TextField_fontAhead(name, atoi(space + 1));
}

void Foresee_open(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return;
	}
	const long end = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
	rewind(f);
	char *text = end > 0 && end <= MOST_BYTES ? malloc((size_t)end) : NULL;
	if (text != NULL && fread(text, (size_t)end, 1, f) == 1 && Foresee_learn(text, (size_t)end, tell_engine)) {
		telling = true;
		Foresee_begin();
		telling = false;
	}
	free(text);
	fclose(f);
}
