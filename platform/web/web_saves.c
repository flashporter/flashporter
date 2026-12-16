/* The web build's saves (SharedObject files, as3rt.h As3_dataRoot): kept in the browser's storage for the page's site
 * (IndexedDB, through Emscripten's IDBFS mounted on the data folder), so they are there the next time the page is
 * opened.
 *
 * The folder is read from the storage before the game starts (WebSaves_load). The game writes its files into memory
 * as on the PC; once a second, and when the page is hidden or left, a change in the folder (a file's name, size or
 * time, or a file more or less) is written to the storage. A browser that keeps no storage (a private window can
 * refuse it, or there is no IndexedDB): the saves stay in the page's memory and are gone when it is left. */
#include "../../as3/as3rt.h"
#include <emscripten.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void (*whenLoaded)(void);
static uint64_t written; /* the folder's signature as last written to the storage */
static bool stored;      /* the folder is in the storage (mounted, and read) */
static bool failed;      /* the last write to the storage failed (web_saves_failed) */

/* folder: As3_dataRoot. ready: called when it has been read (at once without a storage) */
EM_JS(void, web_saves_mount, (const char *folder), {
	var path = UTF8ToString(folder);
	if (typeof IDBFS == 'undefined' || typeof indexedDB == 'undefined') {
		_web_saves_ready(0);
		return;
	}
	try {
		FS.mount(IDBFS, {}, path);
	} catch (e) {
		console.warn('saves: ' + e);
		_web_saves_ready(0);
		return;
	}
	FS.syncfs(true, function(err) {
		if (err) {
			console.warn('saves: ' + err);
		}
		_web_saves_ready(err ? 0 : 1);
	});
	var leave = function() {
		_web_saves_check();
	};
	document.addEventListener('visibilitychange', function() {
		if (document.hidden) {
			leave();
		}
	});
	window.addEventListener('pagehide', leave);
});

/* memory -> storage; another write that is asked for while one runs follows it. That one is a write, not another
   check: web_saves_check took the folder's new signature when it asked, and the running write may have read the files
   before they changed (IDBFS reads them only once IndexedDB has answered). A write that failed is tried again by the
   next check (web_saves_failed). */
EM_JS(void, web_saves_write, (void), {
	var s = Module['webSaves'] || (Module['webSaves'] = {busy: false, again: false});
	if (s.busy) {
		s.again = true;
		return;
	}
	var run = function() {
		s.busy = true;
		FS.syncfs(false, function(err) {
			s.busy = false;
			if (err) {
				console.warn('saves: ' + err);
				_web_saves_failed();
			}
			if (s.again) {
				s.again = false;
				run();
			}
		});
	};
	run();
});

static uint64_t mix(uint64_t h, uint64_t v)
{
	for (int i = 0; i < 8; i++) {
		h = (h ^ (v & 0xFF)) * 1099511628211ull;
		v >>= 8;
	}
	return h;
}

/* the folder's files: their names, sizes, inodes (a file written again is a new one: as3rt.c write_file renames) and
   times */
static uint64_t signature(void)
{
	uint64_t h = 14695981039346656037ull;
	DIR *d = opendir(As3_dataRoot);
	if (d == NULL) {
		return h;
	}
	struct dirent *e;
	char path[600];
	while ((e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.') {
			continue;
		}
		uint64_t name = 0;
		for (const char *p = e->d_name; *p; p++) {
			name = mix(name, (unsigned char)*p);
		}
		struct stat st;
		snprintf(path, sizeof path, "%s/%s", As3_dataRoot, e->d_name);
		if (stat(path, &st) == 0) {
			name = mix(name, (uint64_t)st.st_size);
			name = mix(name, (uint64_t)st.st_ino);
			name = mix(name, (uint64_t)st.st_mtim.tv_sec * 1000000000ull + (uint64_t)st.st_mtim.tv_nsec);
		}
		h += name; /* the order of readdir does not count */
	}
	closedir(d);
	return h;
}

EMSCRIPTEN_KEEPALIVE void web_saves_check(void)
{
	if (!stored) {
		return;
	}
	uint64_t now = signature();
	if (now != written || failed) {
		written = now, failed = false;
		web_saves_write();
	}
}

/* a write to the storage failed: the next check writes again, changed or not */
EMSCRIPTEN_KEEPALIVE void web_saves_failed(void)
{
	failed = true;
}

EMSCRIPTEN_KEEPALIVE void web_saves_ready(int ok)
{
	stored = ok != 0;
	written = signature();
	if (whenLoaded != NULL) {
		void (*then)(void) = whenLoaded;
		whenLoaded = NULL;
		then();
	}
}

void WebSaves_load(void (*then)(void))
{
	mkdir(As3_dataRoot, 0755);
	whenLoaded = then;
	web_saves_mount(As3_dataRoot);
}

/* every game frame */
void WebSaves_frame(void)
{
	static double last;
	double now = emscripten_get_now();
	if (now - last >= 1000) {
		last = now;
		web_saves_check();
	}
}
