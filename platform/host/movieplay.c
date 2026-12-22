/* A play written with the names of the game's objects (an AS1/2 movie's clips; an AS3 game's display objects by their
 * `name`, those of Starling's stage too): FLASH_PLAY=<file> (PC only). A game is played to its end
 * without looking for points in pictures; what was touched is written to <out>/play.txt as an ordinary script
 * (platform/common/script.h), which the console and every other test play. FLASH_BUTTONS=<n> lists the names of a movie.
 *
 *   click <clip>              waits until the stylus would reach this clip (the end of its path is enough), then taps it
 *   times <n> <clip>          the same, n times
 *   turn <clip> <var> <value> taps it until its variable has this value
 *   touch <x> <y>             taps this point of the stage (the movie's pixels)
 *   pixel <x> <y>             taps this pixel of the lower screen (a menu of the port's own)
 *   over <clip>               taps the middle of a clip that takes no mouse itself (to put a carried item there)
 *   btn <name>                presses a console button
 *   wait <frames>
 *   until <clip> <var> <value>  waits for a clip's variable ("." for the clip: the movie itself)
 *                             of an AS3 game: of a path, `until Global currentLevel Lyzar` for Global.currentLevel
 *   loop <n> <a,b,c> <clip> <var> <value>  every n frames taps the next of these that can be touched, until the value is there
 *                             (one that runs out of patience, too)
 *   shown <clip>              waits until this clip is there
 *   say <clip> <var>          (AS1/2) writes a clip's variable or property to stderr
 *   patience <frames>        how long each of these waits before the play stops with an error (default 900)
 */
#include "movieplay.h"
#include "../common/buttons.h"
#include "../flash/flash_port.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game/game.h"
#ifdef FLASH_AVM1_PLAYER
#include "../../as3/avm1.h"
#endif

enum { MOST = 4000, HELD = 4, REST = 10 };
static char *lines[MOST];
static int lineCount, at, repeated;
static uint32_t since, patience = 900, quietUntil, releaseAt;
static uint32_t heldButton;
static FILE *written;

static void load(const char *path, const char *out)
{
	FILE *f = fopen(path, "r");
	if (f == NULL) {
		fprintf(stderr, "FLASH_PLAY: cannot read %s\n", path);
		exit(2);
	}
	char line[400];
	while (lineCount < MOST && fgets(line, sizeof line, f) != NULL) {
		line[strcspn(line, "\r\n")] = 0;
		char *start = line + strspn(line, " \t");
		if (*start != 0 && *start != '#') {
			size_t size = strlen(start) + 1;
			lines[lineCount] = malloc(size);
			if (lines[lineCount] == NULL) {
				break;
			}
			memcpy(lines[lineCount++], start, size);
		}
	}
	fclose(f);
	char name[600];
	snprintf(name, sizeof name, "%s/play.txt", out);
	written = fopen(name, "w");
}

static bool pixel(uint32_t frame, ScriptState *input, int px, int py)
{
	if (px < 0 || px >= 320 || py < 0 || py >= 240) {
		return false;
	}
	input->touching = true, input->touchX = px, input->touchY = py;
	releaseAt = frame + HELD;
	if (written != NULL) {
		fprintf(written, "%u touch %d %d\n", (unsigned)frame, px, py);
	}
	return true;
}

/* the stage's point under the stylus: false when the lower screen does not show it */
static bool touch(uint32_t frame, ScriptState *input, Number x, Number y)
{
	Number s, ox, oy;
	Flash_fitBottom(&s, &ox, &oy);
	return pixel(frame, input, (int)(ox + x * s + 0.5), (int)(oy + y * s + 0.5));
}

static bool is_value(Any now, const char *value)
{
	const char *text = now.tag == ANY_T_UNDEF ? "undefined" : any_to_str(now);
	return text != NULL && strcmp(text, value) == 0;
}

/* a member of a Rectangle, whichever way it comes */
static Number side(Any box, const char *name)
{
	return any_to_num(dyn_get(box, name));
}

#ifdef FLASH_AVM1_PLAYER
static Any named(const char *name)
{
	return strcmp(name, ".") == 0 ? Flash_movieRoot() : Avm1Movie_find(Flash_movieRoot(), name);
}

static bool has_value(const char *clip, const char *var, const char *value)
{
	Any holder = named(clip);
	return is_value(holder.tag == ANY_T_OBJ ? Avm1_getMemberName(holder, var) : ANY_UNDEF, value);
}

static bool tap(uint32_t frame, ScriptState *input, const char *name)
{
	Number x, y;
	Any clip = named(name);
	return clip.tag == ANY_T_OBJ && Avm1Movie_pointOn(Flash_movieRoot(), clip, &x, &y) && touch(frame, input, x, y);
}

static bool tap_over(uint32_t frame, ScriptState *input, const char *name)
{
	Any clip = named(name);
	Any disp = clip.tag == ANY_T_OBJ ? Avm1_getMemberName(clip, "@display") : ANY_UNDEF;
	if (disp.tag != ANY_T_OBJ) {
		return false;
	}
	Any stage = dyn_get(disp, "stage");
	Any box = dyn_callv(disp, "getBounds", 1, &stage);
	return (box.tag == ANY_T_RECT || box.tag == ANY_T_OBJ) &&
		touch(frame, input, side(box, "x") + side(box, "width") / 2, side(box, "y") + side(box, "height") / 2);
}
#else
/* ---- an AS3 game: objects by their `name`, of Starling's stage first (when the game has one), then of Flash's */

static bool starling_stage(Any *stage)
{
	return Flash_value("Starling.current.stage", stage) && stage->tag == ANY_T_OBJ;
}

static Any below(Any node, const char *name, int depth)
{
	if (node.tag != ANY_T_OBJ || depth > 60) {
		return ANY_UNDEF;
	}
	if (dyn_has(node, any_str("name")) && is_value(dyn_get(node, "name"), name)) {
		return node;
	}
	if (dyn_has(node, any_str("numChildren"))) {
		int n = (int)any_to_num(dyn_get(node, "numChildren"));
		for (int i = n - 1; i >= 0; i--) { /* (the one on top first) */
			Any at_i = any_num(i);
			Any found = below(dyn_callv(node, "getChildAt", 1, &at_i), name, depth + 1);
			if (found.tag == ANY_T_OBJ) {
				return found;
			}
		}
	}
	return ANY_UNDEF;
}

static Any named(const char *name)
{
	Any root, found = ANY_UNDEF;
	if (starling_stage(&root)) {
		found = below(root, name, 0);
	}
	if (found.tag != ANY_T_OBJ && Flash_value("document", &root)) {
		found = below(root, name, 0);
	}
	return found;
}

/* until Global currentLevel Lyzar: the value of the path Global.currentLevel */
static bool has_value(const char *owner, const char *var, const char *value)
{
	char path[400];
	Any now = ANY_UNDEF;
	snprintf(path, sizeof path, "%s.%s", owner, var);
	return Flash_value(path, &now) && is_value(now, value);
}

static bool same_or_inside(Any node, Any of)
{
	for (int i = 0; i < 60 && node.tag == ANY_T_OBJ; i++) {
		if (node.u.p == of.u.p) {
			return true;
		}
		node = dyn_get(node, "parent");
	}
	return false;
}

/* a point of the object that a touch reaches (Starling's own hitTest); of a Flash object the middle, unchecked */
static bool tap_at(uint32_t frame, ScriptState *input, const char *name, bool checked)
{
	Any node = named(name), stage = ANY_UNDEF;
	if (node.tag != ANY_T_OBJ) {
		return false;
	}
	bool starling = starling_stage(&stage) && same_or_inside(node, stage);
	if (!starling) {
		stage = dyn_get(node, "stage");
	}
	Any box = dyn_callv(node, "getBounds", 1, &stage);
	if (box.tag != ANY_T_RECT && box.tag != ANY_T_OBJ) {
		return false;
	}
	Number bx = side(box, "x"), by = side(box, "y"), bw = side(box, "width"), bh = side(box, "height");
	if (!starling || !checked) {
		return touch(frame, input, bx + bw / 2, by + bh / 2);
	}
	static const int order[] = {4, 3, 5, 2, 6, 1, 7}; /* eighths, the middle first */
	for (int j = 0; j < 7; j++) {
		for (int i = 0; i < 7; i++) {
			Number px = bx + bw * order[i] / 8, py = by + bh * order[j] / 8;
			Point *point = as3_alloc_atomic(sizeof *point);
			*point = Point_new(px, py);
			Any args[2] = {any_point(point), any_bool(true)};
			if (same_or_inside(dyn_callv(stage, "hitTest", 2, args), node) && touch(frame, input, px, py)) {
				return true;
			}
		}
	}
	return false;
}

static bool tap(uint32_t frame, ScriptState *input, const char *name)
{
	return tap_at(frame, input, name, true);
}

static bool tap_over(uint32_t frame, ScriptState *input, const char *name)
{
	return tap_at(frame, input, name, false);
}
#endif

/* loop: the next of the names that a touch reaches now */
static void tap_next(uint32_t frame, ScriptState *input, char *names)
{
	static int turn;
	char *list[32];
	int n = 0;
	for (char *s = strtok(names, ","); s != NULL && n < 32; s = strtok(NULL, ",")) {
		list[n++] = s;
	}
	for (int i = 0; i < n; i++) {
		if (tap(frame, input, list[turn++ % n])) {
			return;
		}
	}
}

static uint32_t button_named(const char *name)
{
	for (size_t i = 0; i < PORT_BUTTON_NAME_COUNT; i++) {
		if (strcmp(PORT_BUTTON_NAMES[i].name, name) == 0) {
			return PORT_BUTTON_NAMES[i].bit;
		}
	}
	return 0;
}

/* one line of the play; true: done, the next one comes after a short rest */
static bool step(uint32_t frame, ScriptState *input, const char *line)
{
	char a[200] = "", b[100] = "", c[100] = "";
	int n;
	double x, y;
	if (sscanf(line, "click %199s", a) == 1) {
		return tap(frame, input, a);
	}
	if (sscanf(line, "times %d %199s", &n, a) == 2) {
		if (repeated < n && tap(frame, input, a)) {
			repeated++;
			since = frame;
		}
		return repeated >= n;
	}
	if (sscanf(line, "turn %199s %99s %99s", a, b, c) == 3) {
		if (has_value(a, b, c)) {
			return true;
		}
		if (repeated < 50 && tap(frame, input, a)) { /* (it never gets there: the patience ends) */
			repeated++;
			since = frame;
		}
		return false;
	}
	if (sscanf(line, "touch %lf %lf", &x, &y) == 2) {
		return touch(frame, input, x, y);
	}
	if (sscanf(line, "pixel %lf %lf", &x, &y) == 2) {
		return pixel(frame, input, (int)x, (int)y);
	}
	if (sscanf(line, "over %199s", a) == 1) {
		return tap_over(frame, input, a);
	}
	char names[300] = "";
	if (sscanf(line, "loop %d %299s %199s %99s %99s", &n, names, a, b, c) == 5) {
		if (has_value(a, b, c)) {
			return true;
		}
		tap_next(frame, input, names);
		quietUntil = frame + (uint32_t)(n > 0 ? n : 1);
		return false;
	}
	if (sscanf(line, "btn %199s", a) == 1) {
		heldButton = button_named(a);
		input->buttons |= heldButton;
		releaseAt = frame + HELD;
		if (written != NULL) {
			fprintf(written, "%u btn %s down\n%u btn %s up\n", (unsigned)frame, a, (unsigned)releaseAt, a);
		}
		return true;
	}
	if (sscanf(line, "wait %d", &n) == 1) {
		quietUntil = frame + (uint32_t)n;
		return true;
	}
	if (sscanf(line, "until %199s %99s %99s", a, b, c) == 3) {
		return has_value(a, b, c);
	}
	if (sscanf(line, "shown %199s", a) == 1) {
		return named(a).tag == ANY_T_OBJ;
	}
#ifdef FLASH_AVM1_PLAYER
	if (sscanf(line, "say %199s %99s", a, b) == 2) {
		Any holder = named(a);
		Any value = holder.tag == ANY_T_OBJ ? Avm1_getMemberName(holder, b) : ANY_UNDEF;
		fprintf(stderr, "play %u: %s.%s = %s\n", (unsigned)frame, a, b, any_to_str(value) ? any_to_str(value) : "null");
		return true;
	}
#endif
	if (sscanf(line, "patience %d", &n) == 1) {
		patience = (uint32_t)n;
		return true;
	}
	fprintf(stderr, "FLASH_PLAY: not a line of a play: %s\n", line);
	exit(2);
}

bool Host_moviePlay(uint32_t frame, ScriptState *input, const char *out)
{
	static int on = -1;
	if (on < 0) {
		const char *path = getenv("FLASH_PLAY");
		on = path != NULL && *path != 0;
		if (on) {
			load(path, out);
		}
	}
	if (!on) {
		return true;
	}
	if (releaseAt != 0) {
		if (frame < releaseAt) {
			return true;
		}
		if (input->touching) {
			input->touching = false;
			if (written != NULL) {
				fprintf(written, "%u touch up\n", (unsigned)frame);
			}
		}
		input->buttons &= ~heldButton;
		heldButton = 0, releaseAt = 0;
		if (quietUntil < frame + REST) {
			quietUntil = frame + REST;
		}
	}
	if (frame < quietUntil || at >= lineCount) {
		return true;
	}
	if (step(frame, input, lines[at])) {
		fprintf(stderr, "play %u: %s\n", (unsigned)frame, lines[at]);
		at++, since = frame, repeated = 0;
		if (at == lineCount) {
			fprintf(stderr, "play %u: DONE\n", (unsigned)frame);
		}
	} else if (frame - since > patience) {
		fprintf(stderr, "play %u: STOPPED, waited %u frames for: %s\n", (unsigned)frame, (unsigned)patience, lines[at]);
		return false;
	}
	if (written != NULL) {
		fflush(written);
	}
	return true;
}
