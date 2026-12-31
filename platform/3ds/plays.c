#include "plays.h"
#include "../../as3/plain.h"
#include "asynclog.h"
#include "../common/playlog.h"
#include <3ds.h>
#include "platform/3ds/clock3ds.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char root[160], folder[200]; /* the data folder; this play's folder, "" = none */

static bool copy_file(const char *from, const char *to)
{
	FILE *a = fopen(from, "rb");
	if (a == NULL) {
		return false;
	}
	FILE *b = fopen(to, "wb");
	bool ok = b != NULL;
	if (b != NULL) {
		static AS3_PLAIN char buf[8192];
		size_t n;
		while ((n = fread(buf, 1, sizeof buf, a)) > 0)
			ok = fwrite(buf, 1, n, b) == n && ok;
		ok = !ferror(a) && ok;
		ok = fclose(b) == 0 && ok;
	}
	fclose(a);
	return ok;
}

static bool is_there(const char *dir, const char *name, bool notEmpty)
{
	char path[900];
	struct stat st;
	snprintf(path, sizeof path, "%s/%s", dir, name);
	return stat(path, &st) == 0 && (!notEmpty || st.st_size > 0);
}

/* the names in dir that end in suffix, malloc'ed */
static int names_in(const char *dir, const char *suffix, char ***out)
{
	int count = 0, cap = 0;
	char **names = NULL;
	size_t s = strlen(suffix);
	DIR *d = opendir(dir);
	struct dirent *e;
	while (d != NULL && (e = readdir(d)) != NULL) {
		size_t n = strlen(e->d_name);
		if (n < s || strcmp(e->d_name + n - s, suffix) != 0 || strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
			continue;
		}
		if (count == cap) {
			char **grown = realloc(names, (size_t)(cap = cap ? cap * 2 : 16) * sizeof *names);
			if (grown == NULL) {
				break;
			}
			names = grown;
		}
		if ((names[count] = strdup(e->d_name)) == NULL) {
			break;
		}
		count++;
	}
	if (d != NULL) {
		closedir(d);
	}
	*out = names;
	return count;
}

static void names_free(char **names, int count)
{
	for (int i = 0; i < count; i++)
		free(names[i]);
	free(names);
}

/* the save files into this play's folder; how many could not be copied */
static int copy_saves(void)
{
	char **names, from[600], to[600];
	int failed = 0;
	int n = names_in(root, ".sol", &names);
	for (int i = 0; i < n; i++) {
		snprintf(from, sizeof from, "%s/%s", root, names[i]);
		snprintf(to, sizeof to, "%s/%s", folder, names[i]);
		if (!copy_file(from, to)) {
			remove(to);
			failed++;
		}
	}
	names_free(names, n);
	/* a <name>.sol.old without its <name>.sol is the save the game reads (as3rt.c NativeFile_readData: a write stopped
	   between its renames): it is the start copy then (audit DS-03, 2026-11-26) */
	n = names_in(root, ".sol.old", &names);
	for (int i = 0; i < n; i++) {
		snprintf(from, sizeof from, "%s/%s", root, names[i]);
		names[i][strlen(names[i]) - 4] = 0; /* without ".old" */
		if (is_there(root, names[i], false)) {
			continue;
		}
		snprintf(to, sizeof to, "%s/%s", folder, names[i]);
		if (!copy_file(from, to)) {
			remove(to);
			failed++;
		}
	}
	names_free(names, n);
	return failed;
}

/* runtime.log in the data folder is a person's play, not a test script's run after it */
static bool log_of_play(void)
{
	char path[600], text[400];
	snprintf(path, sizeof path, "%s/runtime.log", root);
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return false;
	}
	size_t n = fread(text, 1, sizeof text - 1, f);
	fclose(f);
	text[n] = 0;
	return strstr(text, "autotest=0") != NULL;
}

#ifndef SLOW_MS /* PORT_CFLAGS=-DSLOW_MS=0: as on a slow card */
#define SLOW_MS 1500
#endif

bool Plays_slowCard(uint32_t ms)
{
	char path[200];
	snprintf(path, sizeof path, "%s/slow_card", root);
	bool slow = ms >= (uint32_t)SLOW_MS, was = root[0] != 0 && is_there(root, "slow_card", false);
	if (slow && !was && root[0] != 0) {
		FILE *f = fopen(path, "w"); /* (empty: it needs no room of its own) */
		if (f != NULL) {
			fclose(f);
		}
	} else if (!slow && was) {
		remove(path);
	}
	return slow;
}

/* a new folder; false: not there, or only after so long that the card is a slow one */
static bool new_folder(const char *path)
{
	u64 t = clock_ms();
	bool made = mkdir(path, 0777) == 0;
	return !Plays_slowCard((uint32_t)(clock_ms() - t)) && made;
}

/* the highest number that a name in dir begins with; 0: none */
static int last_number(const char *dir)
{
	char **names;
	int n = names_in(dir, "", &names), last = 0;
	for (int i = 0; i < n; i++) {
		int number = atoi(names[i]);
		last = number > last ? number : last;
	}
	names_free(names, n);
	return last;
}

void Plays_keepLogs(const char *dataRoot)
{
	static const char *const logs[] = {"runtime.log", "stderr.txt", "crash.txt"};
	char dir[180], path[600], to[600];
	snprintf(root, sizeof root, "%s", dataRoot);
	bool any = false;
	for (size_t i = 0; i < sizeof logs / sizeof logs[0]; i++) {
		any = is_there(root, logs[i], true) || any;
	}
	if (!any) {
		root[0] = 0;
		return;
	}
	/* the last play's go to its folder (a play that just stops, its console switched off or the crash handler broken too, has
	   nothing else to say why). It had a problem if it said so, or crashed (the crash handler writes crash.txt only: the
	   program may be broken) */
	snprintf(dir, sizeof dir, "%s/plays", root);
	int last = last_number(dir);
	if (last > 0 && log_of_play()) {
		snprintf(folder, sizeof folder, "%s/%04d", dir, last);
		if (!is_there(folder, "runtime.log", false)) {
			bool crashed = is_there(root, "crash.txt", true);
			for (size_t i = 0; i < sizeof logs / sizeof logs[0]; i++) {
				snprintf(path, sizeof path, "%s/%s", root, logs[i]);
				snprintf(to, sizeof to, "%s/%s", folder, logs[i]);
				if (is_there(root, logs[i], true) && !is_there(folder, logs[i], false)) {
					rename(path, to);
				}
			}
			if (crashed && !is_there(folder, "problem.txt", false)) {
				Plays_problem(0, "crash", "see crash.txt");
			}
		}
		folder[0] = 0;
	}
	/* those of a run without a folder (a test script's, or on a slow card): logs/<number>_<name>, or beside the new ones where no
	   folder can be made */
	snprintf(dir, sizeof dir, "%s/logs", root);
	if (!is_there(root, "logs", false) && (is_there(root, "slow_card", false) || !new_folder(dir))) {
		snprintf(dir, sizeof dir, "%s", root);
	}
	int number = last_number(dir) + 1;
	for (size_t i = 0; i < sizeof logs / sizeof logs[0]; i++) {
		if (is_there(root, logs[i], true)) {
			snprintf(path, sizeof path, "%s/%s", root, logs[i]);
			snprintf(to, sizeof to, "%s/%04d_%s", dir, number, logs[i]);
			rename(path, to);
		}
	}
	root[0] = 0; /* (Plays_begin's: without it, in a test script's run, no card is called slow) */
}

FILE *Plays_begin(const char *dataRoot, uint32_t seed, int64_t dateMs, float slider)
{
	char plays[180], path[600];
	snprintf(root, sizeof root, "%s", dataRoot);
	snprintf(plays, sizeof plays, "%s/plays", root);
	if (is_there(root, "slow_card", false)) {
		return NULL;
	}
	if (!is_there(root, "plays", false) && !new_folder(plays)) {
		return NULL;
	}
	snprintf(folder, sizeof folder, "%s/%04d", plays, last_number(plays) + 1);
	if (!new_folder(folder)) {
		rmdir(folder);
		folder[0] = 0;
		return NULL;
	}
	int failed = copy_saves();
	snprintf(path, sizeof path, "%s/play.txt", folder);
	FILE *f = AsyncLog_open(path, 32 * 1024);
	if (f != NULL) {
		PlayLog_begin(f, seed, dateMs, slider);
	}
	if (f != NULL && failed) {
		fprintf(f, "# WARNING: %d save files could not be copied: this play does not replay as it was\n", failed);
	}
	return f;
}

void Plays_problem(uint32_t frame, const char *kind, const char *text)
{
	static int count;
	if (folder[0] == 0 || count >= 200) {
		return;
	}
	count++;
	char path[240];
	snprintf(path, sizeof path, "%s/problem.txt", folder);
	FILE *f = fopen(path, "a");
	if (f == NULL) {
		return;
	}
	fprintf(f, "frame %lu: %s: %s\n", (unsigned long)frame, kind, text);
	fclose(f);
}
