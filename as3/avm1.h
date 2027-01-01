/* AVM1 (AS2) virtual machine: the first slices (audit/plans/AVM1.md).
 *
 * AVM1 is a stack machine. This runs an action block over the AS3 value
 * model (Any, As3List, As3Dict): the stack, four registers and a scope object
 * (the clip's variables, read and written by name, with a prototype chain).
 * Functions defined by DefineFunction / DefineFunction2 are objects of their
 * own (a dict with the code, the captured scope and registers); calling one
 * runs its code in a child frame. The movie timeline and the full AS2 API
 * come next.
 */
#ifndef AS3_AVM1_H
#define AS3_AVM1_H
#include <math.h>
#include <string.h>
#include "as3.h"
#include "as3rt.h"

/* Flash stops a script after 15 seconds. ADAPTATION: here it is a number of steps, the same on every machine. The star map of Death in
   Sakkara needs a little over a million for its 400 stars (@avm1_long_script) */
#define AVM1_MAX_STEPS 10000000

/* a button's action records (DefineButton2): the conditions are the SWF's ButtonActionCondition bits */
typedef struct Avm1ButtonData {
	int id;
	int recordCount;
	const uint16_t *conditions;
	const unsigned char *const *code;
	const uint32_t *length;
} Avm1ButtonData;

/* an exported symbol of a movie (id -> name) */
typedef struct Avm1Symbol {
	const char *name;
	int id;
} Avm1Symbol;

/* what AS2 Sound asks the platform: set by it (the flash layer wraps the sound
   backend). NULL functions are ignored. */
enum { AVM1_ALL_VOICES = -1 };
typedef struct Avm1Sound {
	int (*load)(const char *name);   /* a sound of the game's files; -1: not there */
	int (*play)(int sound, Number startMs, int loops, Number volume, Number pan); /* -> voice, -1: none */
	void (*stop)(int voice);         /* AVM1_ALL_VOICES: every one */
	void (*setVolume)(int voice, Number volume); /* 0..100 */
	void (*setPan)(int voice, Number pan);       /* -100..100 */
	bool (*finished)(int voice);
	Number (*position)(int voice);
	Number (*length)(int sound); /* milliseconds */
} Avm1Sound;

struct Avm1;
typedef bool (*Avm1Sequence)(struct Avm1 *, const unsigned char *, uint32_t, uint32_t, const Any *);
typedef bool (*Avm1BodyFn)(struct Avm1 *vm, Any *targetClip, As3Dict *baseScope, bool *returned);
typedef struct Avm1Body {
	uint32_t offset;
	uint32_t length;
	Avm1BodyFn fn;
	uint8_t flags; /* bit 0: noLocalScope, bit 1: noArguments */
} Avm1Body;
typedef struct Avm1Param {
	const char *name;
	uint8_t reg;
} Avm1Param;
typedef struct Avm1FuncDef {
	uint32_t offset;
	uint32_t length;
	const char *name;
	const Avm1Param *params;
	uint16_t paramCount;
	int16_t regCount;
	uint16_t flags;
	const Avm1Body *body;
} Avm1FuncDef;
typedef struct Avm1Program {
	const unsigned char *source, *sites;
	const Avm1Sequence *sequences;
	uint32_t length;
	const Avm1Body *bodies;
	uint32_t bodyCount;
	uint32_t *hints;
	uint32_t hintCount;
} Avm1Program;

/* what the ids and names of one SWF mean: the fields of Avm1 with these names. They change place while the clips of a loaded SWF
   run (avm1_load.inc) */
typedef struct Avm1Set {
	const struct Avm1ClipData *movie, **library;
	const Avm1Symbol *symbols;
	const struct Avm1ButtonData *buttons;
	const struct Avm1TextVar *textVars;
	As3Dict *classes;
	uint8_t *initDone;
	uint32_t movieBytes;
	int movieCount, librarySize, symbolCount, buttonCount, textVarCount;
} Avm1Set;

typedef struct Avm1 {
	As3List *stack;   /* Any items, the top at the end */
	As3Dict *scope;   /* the variables of the clip being run */
	Any *registers;
	int registerCount; /* DefineFunction2's registers */
	uint32_t steps;   /* a runaway block is stopped at AVM1_MAX_STEPS */
	/* the running frame (saved and restored around a function call) */
	const unsigned char *code;
	uint32_t at, length;
	uint32_t leap;    /* (Avm1TryDef) */
	Any thisArg;
	Any baseClip;     /* the clip the running code was written in: what its bare gotoAndStop, stop, play and _x act on */
	Any returnValue;
	As3List *arguments;
	As3List *constantPool; /* ActionConstantPool of the frame (Push's constants) */
	Any superHome;    /* the prototype the next called function was found on, for its super (a super call sets it) */
	Any pressedClip, overClip; /* the clips the mouse is down on and over (those that take it), else undefined */
	bool mouseTold[2]; /* this release, this press: every clip's onMouseUp, onMouseDown was called for it */
	bool returned;
	int depth;        /* function calls inside each other, stopped at AVM1_MAX_DEPTH */
	/* the movie being played (Avm1Movie_new): a placed sprite is found here */
	const struct Avm1ClipData *movie;
	int movieCount;
	const Avm1Symbol *symbols; /* its exported names (Avm1Movie_setSymbols): attachMovie */
	int symbolCount;
	const struct Avm1ButtonData *buttons; /* its buttons (Avm1Movie_setButtons) */
	int buttonCount;
	const struct Avm1TextVar *textVars; /* DefineEditText variable bindings */
	int textVarCount;
	As3List *boundTexts;
	As3Dict *global;  /* _global: one object for every clip and function */
	As3Dict *clipProto; /* MovieClip.prototype, shared within this VM */
	As3Dict *objectProto; /* Object.prototype: the root of every AS2 object */
	/* input, set by the platform (or a test): is that Flash key down now */
	bool (*keyDown)(uint32_t keyCode);
	uint32_t movieBytes;
	const char *url; /* _url of the movie (port.json "translated": {"url"}); NULL: not known */
	Any (*picture)(int id); /* optional leaf or button from the SWF library */
	/* optional: `picture` will be asked for this one within the next AVM1_AHEAD frames (its file can be read by then), or,
	   likely, whenever a clip that stands still goes on. By default each kind is told once per AVM1_TOLD
	   advances. With renewSoon, imminent repeats are coalesced only within one advance. */
	void (*soon)(int id, bool likely);
	uint8_t *soonTold; /* a bit for each id, then the same for the likely ones */
	int soonAge;
	void (*renewSoon)(int id); /* optional, renew imminent pages without reissuing guesses */
	uint8_t *soonVisited; /* cycle guard for this advance only, when renewing */
	bool soonDirty;
	As3List *timers;  /* setInterval, setTimeout (avm1_host.inc) */
	int32_t timerId;
	struct {
		const struct Avm1SoundEvent *event; /* NULL: free */
		int voice;
		Number start; /* getTimer() then */
	} fading[8]; /* timeline sounds with an envelope that has not ended (fade_sounds) */
	uint32_t lastKey, lastChar; /* Key.getCode, Key.getAscii */
	As3Dict *classes; /* Object.registerClass: a symbol's id -> its class. NULL: none yet */
	/* FSCommand (getURL("FSCommand:...")): set by the platform (a test can read it) */
	void (*fsCommand)(const char *command, const char *arg);
	/* the sound backend, set by the platform (AS2 Sound) */
	const Avm1Sound *sound;
	As3List *activeSounds;
	As3Dict *soundProto; /* Sound.prototype */
	/* the DoInitAction blocks of the frames a running script's goto reached (clip, timeline, block per
	   entry): Flash runs them once a function call returns or the outermost script ends, before the
	   queued DoActions */
	As3List *initQueue;
	bool drainingInits;
	As3Dict *colorProto; /* Color.prototype (AS2 Color) */
	const struct Avm1ClipData **library;
	int librarySize;
	const Avm1Program *program;
	uint32_t compiledSteps;
	uint32_t interpSteps;
	uint32_t stackBase;
	As3List *poolCache;
	bool everWith;
	bool protoHasEnterFrame;
	uint32_t advanceVisits;
	void *mathClass; /* cached Math class pointer for fast Math.* dispatch */
	void *prof; /* opt-in body profiler (Avm1_profEnable), NULL when disabled */
	/* the sprites whose DoInitAction has run (bit per character id): Flash runs it once a movie. initDone is initOwn, or a loaded
	   movie's while its clips run (avm1_load.inc) */
	uint8_t initOwn[65536 / 8];
	uint8_t *initDone;
	const struct Avm1Load *const *loads; /* the SWFs it can load (Avm1Movie_setLoads) */
	int loadCount;
	struct Avm1Loaded *from; /* the loaded movie whose library, symbols, buttons... are in the fields above; NULL: the game's own */
	Avm1Set own; /* the game's own, while `from` is another */
	/* a goto made by running code: the target frame's DoActions wait here (clip, code, length per
	   entry) and run once the outermost script has finished, as in Flash */
	As3List *actionQueue;
	bool queueGoto;     /* set around a goto's run_frame: its DoActions go to actionQueue */
	bool drainingQueue; /* actionQueue is being run: a script that ends inside does not run it again */
	/* the clips a running script attached (attachMovie...) whose first frame placed children: those children's frame 1
	   scripts wait here and start once the outermost script is done (Flash: the attaching script goes on first) */
	As3List *kidsQueue;
	bool drainingKids;
	/* the clip of the action block that run_block is running, and the vm depth it runs at: once that
	   clip is removed (a goto past its frames, removeMovieClip), Flash ends the block's remaining
	   actions. removals counts the clips removed so far, so a block checks only after one. */
	As3Dict *blockClip;
	int blockDepth;
	uint32_t removals;
} Avm1;

void Avm1_profEnable(Avm1 *vm, bool on);
void Avm1_profReport(const Avm1 *vm, void *file);

Any Avm1_loadProperty(Avm1 *vm, Any current, Any target, Any index);
void Avm1_storeProperty(Avm1 *vm, Any current, Any target, Any index, Any value);
Any Avm1_extract(Any s, Any index, Any count);
Any Avm1_less_slow(Any a, Any b);
static inline Any Avm1_less(Any a, Any b)
{
	if (a.tag == ANY_T_NUM && b.tag == ANY_T_NUM) {
		return any_bool(a.u.n < b.u.n);
	}
	return Avm1_less_slow(a, b);
}
Any Avm1_pushNumber(const unsigned char *p, bool wide);
bool Avm1_callFunction(Avm1 *vm);
bool Avm1_callMethod(Avm1 *vm);
Any Avm1_takeOperand(Avm1 *vm);
Any Avm1_loadMemberSlow(Any object, Any key);
/* the common case inline: an Array read by a number within its length (generated AOT bodies compile this in) */
static inline Any Avm1_loadMember(Any object, Any key)
{
	if (object.tag == ANY_T_OBJ && key.tag == ANY_T_NUM) {
		const As3Object *o = object.u.p;
		if (as3_is_list_class(o->klass)) {
			const As3List *l = (const As3List *)o;
			uint32_t i = (uint32_t)AS3_INT(key.u.n);
			if ((double)i == key.u.n && i < l->length) {
				return List_get(l, (int32_t)i);
			}
		}
	}
	return Avm1_loadMemberSlow(object, key);
}
Any Avm1_loadVariable(Avm1 *vm, Any key);
void Avm1_storeMember(Any object, Any key, Any value);
void Avm1_storeVariable(Avm1 *vm, Any key, Any value);

/* Whole-body AOT runtime helpers. The plain-name lookups and Math method calls take a fast inline
   path here: the per-site 16-bit hint usually names the object's own slot (a global variable or a
   clip's field), which is most of the property traffic of a game's frame (Super Mario 63's frames
   make thousands of them). A miss goes to the general lookup in avm1.c. */
Any Avm1_getVarPlainSlow(Avm1 *vm, const char *name, uint32_t *hint);
void Avm1_setVarPlainSlow(Avm1 *vm, const char *name, Any value, uint32_t *hint);
Any Avm1_getVarName(Avm1 *vm, const char *name);
void Avm1_setVarName(Avm1 *vm, const char *name, Any value);
Any Avm1_getMemberPlainSlow(Any object, const char *name, uint32_t *hint);
void Avm1_setMemberPlainSlow(Any object, const char *name, Any value, uint32_t *hint);
Any Avm1_getMemberName(Any object, const char *name);
/* the display object of a movie clip, button or text field (the clip itself is the movie's object: a dict); undefined: none */
Any Avm1_displayOf(Any clip);
void Avm1_setMemberName(Any object, const char *name, Any value);
/* the clip nearest to `root` (itself first) that has a variable, a function or a child of this name itself; undefined: none */
Any Avm1_ownerOf(Any root, const char *name);
bool Avm1_callMethodArgs(Avm1 *vm, Any object, const char *name, int argc, const Any *args, Any *out);
bool Avm1_callMethodPlainSlow(Avm1 *vm, Any object, const char *name, int argc, const Any *args, Any *out, uint32_t *hint);
static inline Any Avm1_getVarPlain(Avm1 *vm, const char *name, uint32_t *hint)
{
	if (!vm->everWith) {
		const As3Dict *d = vm->scope;
		uint32_t h = *hint & 0xFFFFu;
		if (!d->weakKeys && h < d->length && d->keys[h] != NULL &&
				(d->keys[h] == name || strcmp(d->keys[h], name) == 0)) {
			return d->values[h];
		}
		/* the high half is the slot in _global (Math, Object, Array...), after the scope's prototypes */
		d = vm->global;
		h = *hint >> 16;
		if (!d->weakKeys && h < d->length && d->keys[h] != NULL &&
				(d->keys[h] == name || strcmp(d->keys[h], name) == 0)) {
			return d->values[h];
		}
	}
	return Avm1_getVarPlainSlow(vm, name, hint);
}
static inline Any Avm1_getMemberPlain(Any object, const char *name, uint32_t *hint)
{
	if (object.tag == ANY_T_OBJ) {
		const As3Object *o = object.u.p;
		if (o->klass == &As3Dict_class) {
			const As3Dict *d = (const As3Dict *)o;
			uint32_t h = *hint & 0xFFFFu;
			if (!d->weakKeys && h < d->length && d->keys[h] != NULL &&
					(d->keys[h] == name || strcmp(d->keys[h], name) == 0)) {
				return d->values[h];
			}
		} else if (as3_is_list_class(o->klass) && name[0] == 'l' && strcmp(name, "length") == 0) {
			return any_num(((const As3List *)o)->length);
		}
	}
	return Avm1_getMemberPlainSlow(object, name, hint);
}
static inline void Avm1_setVarPlain(Avm1 *vm, const char *name, Any value, uint32_t *hint)
{
	if (!vm->everWith && name[0] != 'o' && name[0] != '_') {
		As3Dict *d = vm->scope;
		uint32_t i = *hint;
		if (!d->weakKeys && i < d->length && d->keys[i] != NULL &&
				(d->keys[i] == name || strcmp(d->keys[i], name) == 0)) {
			AS3_STORE_WB_ANY(d->values[i], value);
			return;
		}
	}
	Avm1_setVarPlainSlow(vm, name, value, hint);
}
static inline void Avm1_setMemberPlain(Any object, const char *name, Any value, uint32_t *hint)
{
	if (name[0] != 'o' && name[0] != '_' && object.tag == ANY_T_OBJ &&
			((const As3Object *)object.u.p)->klass == &As3Dict_class) {
		As3Dict *d = object.u.p;
		uint32_t s = *hint;
		if (!d->weakKeys && s < d->length && d->keys[s] != NULL &&
				(d->keys[s] == name || strcmp(d->keys[s], name) == 0)) {
			AS3_STORE_WB_ANY(d->values[s], value);
			return;
		}
	}
	Avm1_setMemberPlainSlow(object, name, value, hint);
}
/* Math.abs/random/... : the Math class is compared by pointer and the method name by its first letter */
static inline bool avm1_call_math(const char *name, int argc, const Any *args, Any *out)
{
	switch (name[0]) {
	case 'a':
		if (strcmp(name, "abs") == 0) {
			*out = any_num(fabs(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		if (strcmp(name, "atan2") == 0) {
			*out = any_num(atan2(argc > 0 ? any_to_num(args[0]) : NAN, argc > 1 ? any_to_num(args[1]) : NAN));
			return true;
		}
		break;
	case 'c':
		if (strcmp(name, "ceil") == 0) {
			*out = any_num(ceil(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		if (strcmp(name, "cos") == 0) {
			*out = any_num(cos(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		break;
	case 'e':
		if (strcmp(name, "exp") == 0) {
			*out = any_num(exp(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		break;
	case 'f':
		if (strcmp(name, "floor") == 0) {
			*out = any_num(as3_floor(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		break;
	case 'l':
		if (strcmp(name, "log") == 0) {
			*out = any_num(log(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		break;
	case 'm':
		if (strcmp(name, "min") == 0) {
			*out = any_num(Math_min(argc > 0 ? any_to_num(args[0]) : NAN, argc > 1 ? any_to_num(args[1]) : NAN));
			return true;
		}
		if (strcmp(name, "max") == 0) {
			*out = any_num(Math_max(argc > 0 ? any_to_num(args[0]) : NAN, argc > 1 ? any_to_num(args[1]) : NAN));
			return true;
		}
		break;
	case 'p':
		if (strcmp(name, "pow") == 0) {
			*out = any_num(Math_pow(argc > 0 ? any_to_num(args[0]) : NAN, argc > 1 ? any_to_num(args[1]) : NAN));
			return true;
		}
		break;
	case 'r':
		if (strcmp(name, "random") == 0) {
			*out = any_num(Math_random());
			return true;
		}
		if (strcmp(name, "round") == 0) {
			*out = any_num(Math_round(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		break;
	case 's':
		if (strcmp(name, "sqrt") == 0) {
			*out = any_num(sqrt(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		if (strcmp(name, "sin") == 0) {
			*out = any_num(sin(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		break;
	case 't':
		if (strcmp(name, "tan") == 0) {
			*out = any_num(tan(argc > 0 ? any_to_num(args[0]) : NAN));
			return true;
		}
		break;
	}
	return false;
}
static inline bool Avm1_callMethodPlain(Avm1 *vm, Any object, const char *name, int argc, const Any *args, Any *out, uint32_t *hint)
{
	if (object.tag == ANY_T_CLASS && object.u.p == vm->mathClass && avm1_call_math(name, argc, args, out)) {
		return true;
	}
	return Avm1_callMethodPlainSlow(vm, object, name, argc, args, out, hint);
}
bool Avm1_callFunctionArgs(Avm1 *vm, const char *name, int argc, const Any *args, Any *out);
bool Avm1_newObjectArgs(Avm1 *vm, const char *name, int argc, const Any *args, Any *out);
bool Avm1_newMethodArgs(Avm1 *vm, Any receiver, Any method, int argc, const Any *args, Any *out);
Any Avm1_defineFunc(Avm1 *vm, const Avm1FuncDef *def);
void Avm1_setConstPool(Avm1 *vm, uint32_t poolId, const char *const *strings, int count);
void Avm1_push(Avm1 *vm, Any v);
void Avm1_setTarget(Avm1 *vm, Any *targetClip, As3Dict *baseScope, Any target);
/* ActionWith's scope, for the AOT bodies: enter returns the scope to give back to leave */
As3Dict *Avm1_withEnter(Avm1 *vm, Any object);
void Avm1_withLeave(Avm1 *vm, As3Dict *saved);
void Avm1_gotoFrame(Avm1 *vm, Any targetClip, int frame, bool play);
void Avm1_gotoLabel(Avm1 *vm, Any targetClip, const char *label);
void Avm1_gotoFrame2(Avm1 *vm, Any targetClip, Any arg, bool play, int bias);
void Avm1_stepFrame(Avm1 *vm, Any targetClip, int delta);
void Avm1_setPlaying(Any targetClip, bool play);
Any Avm1_initObject(Avm1 *vm, int count, const Any *pairs);
Any Avm1_initArray(int count, const Any *items);
Any Avm1_delete2(Avm1 *vm, const char *name);
void Avm1_defineLocal(Avm1 *vm, const char *name, Any value);
void Avm1_defineLocal2(Avm1 *vm, const char *name);
Any Avm1_instanceOf(Any object, Any ctor);
Any Avm1_typeOf(Any v);
void Avm1_enumerate2(Avm1 *vm, Any object);
/* ActionTry: its try, catch and finally parts, each a compiled body, or (NULL) the actions from start to stop of the running code.
   A branch out of a part (break, continue) leaves its target in vm->leap: the place in the code + 1, 0 = none */
typedef struct Avm1TryDef {
	bool catches;
	int catchRegister;     /* -1: the variable catchName takes the error */
	const char *catchName;
	Avm1BodyFn part[3];
	uint32_t start[3], stop[3];
} Avm1TryDef;
bool Avm1_try(Avm1 *vm, const Avm1TryDef *def, Any *targetClip, bool *returned);
/* one action each, for the interpreter and the compiled bodies alike (emit_avm1_body.py) */
Any Avm1_castTo(Any ctor, Any object);
Any Avm1_deleteMember(Any object, Any name);
Any Avm1_codeOf(const char *s);
Any Avm1_targetPath(Any clip);
void Avm1_stopSounds(Avm1 *vm);
void Avm1_extends(Avm1 *vm, Any sub, Any superClass);
void Avm1_cloneSprite(Avm1 *vm, Any targetClip, Any source, Any name, Any depth);
void Avm1_callFrame(Avm1 *vm, Any targetClip, Any which);
void Avm1_startDrag(Avm1 *vm, Any targetClip); /* (their operands from the stack) */
void Avm1_stopDrag(Any targetClip);
void Avm1_implements(Avm1 *vm);
void Avm1_removeSprite(Avm1 *vm, Any targetClip, Any target);
void Avm1_getURL(Avm1 *vm, const char *url, const char *target);
void Avm1_getURL2(Avm1 *vm, Any url, Any target, int flags); /* loadMovie(url, target), loadMovieNum(url, 0) too: avm1_load.inc */
Any Avm1_random(Any maxVal);
Any Avm1_bitOp(int op, Any a, Any b);
const char *Avm1_nameOf(Any v);

/* the SWF version of the movie: tools/avm1/avm1c.py writes it (avm1_swfVersion), platform/flash/flash_port.c sets
   it. 0 is not known, which converts as SWF 7 and later do */
extern int Avm1_swfVersion;

/* Names in more than one letter case. In a movie of SWF 6 or older tileWidth and tilewidth are one name (from SWF 7 on they are two).
   avm1c.py writes a row for each spelling of such a name and each other spelling of it, sorted by name; the player looks here only
   when it does not find a name (respelled, avm1.c). No rows: the movie is newer, or it always spells its names alike */
typedef struct Avm1Spelling {
	const char *name, *other;
	bool known, otherKnown; /* one of the player's own names (onEnterFrame): that spelling is the one that is kept */
} Avm1Spelling;
extern const Avm1Spelling *Avm1_spellings;
extern int Avm1_spellingCount;
extern bool Avm1_anyCase; /* a movie of SWF 6 or older is there: a name that is put together while it runs ("bubble_" + who) is found so too */
/* SWF 6 and older convert as Flash Player does for them (Ruffle core/src/avm1/value.rs: primitive_as_number,
   as_bool, coerce_to_string): undefined and null are 0 as a number, undefined is "" as a text, and a text is true
   when its number is neither 0 nor NaN. The interpreter (avm1.c run_to) calls these in place of the AS3
   conversions, and avm1c.py maps the AS3 names to them in the compiled C of a SWF 6 movie. */
static inline bool Avm1_as1(void)
{
	return Avm1_swfVersion > 0 && Avm1_swfVersion < 7;
}
static inline Number Avm1_as1Num(Any a)
{
	if (a.tag == ANY_T_NUM) {
		return a.u.n;
	}
	if (a.tag <= ANY_T_NULL && Avm1_as1()) {
		return 0;
	}
	return any_to_num_slow(a);
}
bool Avm1_as1Bool_slow(Any a);
static inline bool Avm1_as1Bool(Any a)
{
	return a.tag == ANY_T_BOOL ? a.u.b : Avm1_as1Bool_slow(a);
}
static inline const char *Avm1_as1Str(Any a)
{
	return a.tag == ANY_T_UNDEF && Avm1_as1() ? "" : any_String(a);
}
Any Avm1_as1Add_slow(Any a, Any b);
static inline Any Avm1_as1Add(Any a, Any b)
{
	if (a.tag == ANY_T_NUM && b.tag == ANY_T_NUM) {
		return any_num(a.u.n + b.u.n);
	}
	return Avm1_as1Add_slow(a, b);
}

static inline uint32_t Avm1_u32(const unsigned char *p)
{
	return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline Any Avm1_constant(Avm1 *vm, unsigned index)
{
	return vm->constantPool && index < vm->constantPool->length ? LIST_AT(vm->constantPool, index) : ANY_UNDEF;
}

/* a function of the program's own that a movie can call or keep as a value */
Any Avm1_nativeFunction(const char *name, Any (*fn)(Avm1 *vm, Any thisArg, int argc, const Any *args));
Avm1 *Avm1_new(void);
/* the clip of the running action block was removed (its remaining actions do not run) */
bool Avm1_blockGone(const Avm1 *vm);
/* runs one action block to its end. false: an opcode not translated yet
   (the stack is as far as it got), or too many steps. */
bool Avm1_run(Avm1 *vm, const unsigned char *code, uint32_t length);
/* the top of the stack, ANY_UNDEF when empty (tests) */
Any Avm1_top(Avm1 *vm);

typedef struct Avm1TextVar {
	int id;
	const char *varName;
	bool isHtml;
} Avm1TextVar;

/* one timeline of a movie, as tools/avm1/avm1c.py writes it from a SWF */
typedef struct Avm1Event {
	uint32_t flags; /* SWF ClipEventFlags */
	uint8_t key;
	const unsigned char *code;
	uint32_t length;
} Avm1Event;

typedef struct Avm1Filter { /* tools/avm1/swf.py Filter; flash.filters.SwfFilter makes the object */
	uint8_t kind, quality, flags;
	uint8_t colors, numbers; /* how many of each are in v: the colours first, three values each (RGB, alpha, ratio) */
	const float *v;
} Avm1Filter;

typedef struct Avm1Place {
	int frame;  /* 1 based: the frame it happens on */
	int depth;
	int id;     /* the character placed at that depth; 0: removed, -1: update only */
	const char *name;
	Number x, y;   /* the place matrix's translation (pixels) */
	Number sx, sy; /* and its scale (1 = as it is) */
	Number rotation;
	bool hasMatrix; /* a move can update just the events */
	const Avm1Event *events;
	int eventCount;
	int alphaPlusOne; /* zero keeps the old alpha, 1 is transparent and 257 opaque */
	uint8_t blend;
	uint16_t clipDepth;
	bool hasSkew;
	Number ma, mb, mc, md;
	const Avm1Filter *filters;
	int filterCount;
	uint16_t pictureId; /* sampled morph pose, zero for ordinary placements */
	const float *cxform; /* NULL, or 8 CXFORMWITHALPHA terms [r,g,b,a mult, r,g,b,a add] when the RGB/alpha-offset
	                        terms matter (the alpha multiplier alone is already alphaPlusOne) */
} Avm1Place;
#define AVM1_AHEAD 50
#define AVM1_TOLD 500
#define AVM1_IDS 65536
typedef struct Avm1SoundEvent {
	int frame;
	int id;
	uint8_t flags; /* bit 0: SyncStop, bit 1: SyncNoMultiple */
	uint16_t loops;
	/* the tag's volume envelope: rows of [44100ths of a second since the start, left, right], 32768 a full channel; NULL: none */
	const uint32_t (*levels)[3];
	int levelCount;
} Avm1SoundEvent;

typedef struct Avm1ClipData {
	int id;          /* the sprite id, 0 for the root */
	int frameCount;
	const int32_t *frameFirst;
	const unsigned char *const *code;
	const uint32_t *length;
	const char *const *labels;
	const Avm1Place *places;
	int placeCount;
	/* DoInitAction blocks run when a clip of this sprite is made (data built by hand; tools/avm1/avm1c.py
	   writes none here: it puts a DoInitAction in the frame of the timeline whose tag holds it, blockInit) */
	const unsigned char *const *init;
	const uint32_t *initLength;
	int initCount;
	const Avm1SoundEvent *sounds;
	int soundCount;
	int streamStartFrame;
	/* per block of code: the sprite a DoInitAction block initialises, -1 for a DoAction; NULL when the timeline
	   holds no DoInitAction. Flash runs a DoInitAction once a movie, when its frame is first reached (also on a
	   goto past it), before that frame's DoAction blocks, with that timeline as scope, whether or not the sprite
	   is ever placed: an AS2 class (#initclip) is defined that way. */
	const int32_t *blockInit;
} Avm1ClipData;

/* A movie clip for AVM1: a scope object with a timeline of its own. Its frame
   scripts run with the clip as scope; it has _parent, _root, _name,
   _currentframe, _totalframes and play/stop/gotoAndPlay/gotoAndStop. The code
   of a frame is a C array that stays (a game's is static, as the translator
   writes it). */
Any Avm1Clip_new(Avm1 *vm, Any parent, const char *name);
/* the timeline: frameCount frames, the frame'th frame (0 based) running the
   action blocks frameFirst[frame] .. frameFirst[frame + 1] of code/length.
   labels: one per frame or NULL. The arrays are C data that stays. */
void Avm1Clip_setTimeline(Any clip, int frameCount, const int32_t *frameFirst,
	const unsigned char *const *code, const uint32_t *length, const char *const *labels,
	const Avm1Place *places, int placeCount);
void Avm1Clip_gotoAndStop(Avm1 *vm, Any clip, int frame);
void Avm1Clip_gotoAndPlay(Avm1 *vm, Any clip, int frame);
/* one frame goes by: if it is playing, the next frame (or the first) runs. false: not a clip */
bool Avm1Clip_advance(Avm1 *vm, Any clip);

/* the whole movie: the root clip (id 0) and its sprites; starts playing its frame 1 */
Any Avm1Movie_new(Avm1 *vm, const Avm1ClipData *clips, int count);
/* its exported names, for attachMovie */
void Avm1Movie_setSymbols(Avm1 *vm, const Avm1Symbol *symbols, int count);
/* its buttons (DefineButton2 records), for the clips a timeline places */
void Avm1Movie_setButtons(Avm1 *vm, const Avm1ButtonData *buttons, int count);
/* DefineEditText variable bindings */
void Avm1Movie_setTextVars(Avm1 *vm, const Avm1TextVar *vars, int count);
/* A SWF the game loads (port.json "translated": {"movies"}; tools/avm1/avm1c.py --load writes one of these for each). Its character
   ids are its own; its pictures are number * 65536 + the id for Avm1.picture (SwfTimeline.MOVIE) */
typedef struct Avm1Load {
	const char *url;
	const char *folder; /* its timeline, pictures and sounds among the game's files */
	int number;
	const Avm1ClipData *clips;
	int clipCount;
	const Avm1Symbol *symbols;
	int symbolCount;
	const Avm1ButtonData *buttons;
	int buttonCount;
	const Avm1TextVar *textVars;
	int textVarCount;
	uint32_t bytes;
} Avm1Load;
void Avm1Movie_setLoads(Avm1 *vm, const Avm1Load *const *loads, int count);
/* one frame of the root clip (and its children) */
void Avm1Movie_mouse(Avm1 *vm, Any clip, bool down);
/* the pointer is somewhere else than in the frame before: onMouseMove, onClipEvent(mouseMove), the listeners of Mouse */
void Avm1Movie_mouseMove(Avm1 *vm, Any root);
/* a key went down or up: on(keyPress), onClipEvent(keyDown), the listeners of Key. charCode: 0 when it writes nothing */
void Avm1Movie_key(Avm1 *vm, Any root, uint32_t keyCode, uint32_t charCode, bool down);
/* what Stage.width and Stage.height say */
void Avm1_setStage(Avm1 *vm, int width, int height);
/* the mouse goes to buttons and to clips with a mouse handler only (DisplayObjectContainer.takesMouse); off: to any picture, as in AS3 */
void Avm1Movie_ownMouse(bool on);
/* the button came up where nothing is: the clip it went down on gets onReleaseOutside */
void Avm1Movie_mouseOutside(Avm1 *vm);
/* for writing a play (platform/host/movieplay.c): the first shown clip whose path ends with this name, or undefined */
Any Avm1Movie_find(Any root, const char *name);
/* a point of the stage where the mouse would go to this clip now; false: there is none (hidden, covered, no button) */
bool Avm1Movie_pointOn(Any root, Any clip, Number *x, Number *y);
/* diagnosis: calls `found` for every visible clip that takes the mouse, with its path and its box on the stage */
void Avm1Movie_buttons(Any root, void (*found)(const char *path, const char *text, Number x, Number y, Number w, Number h));
bool Avm1Movie_advance(Avm1 *vm, Any movie);
/* could the player do something now that the movie would notice: a shown button or clip with a mouse or key handler, a listener of Key
   or Mouse, or Key.isDown was asked since the last question. NULL: no (flash_port.h Flash_hears) */
const char *Avm1Movie_hears(Avm1 *vm, Any root);

/* the movie, generated (tools/avm1/avm1c.py; avm1_program: tools/as2c/emit_avm1_body.py). Declared here so that the
   generated definitions, which include this header, are checked against what the player reads (flash_port.c). */
extern const Avm1ClipData avm1_clips[];
extern const Avm1ButtonData avm1_buttons[];
extern const Avm1Symbol avm1_symbols[];
extern const Avm1TextVar avm1_textVars[];
extern const int avm1_clipCount, avm1_buttonCount, avm1_symbolCount, avm1_textVarCount;
extern const uint32_t avm1_movieBytes;
extern const Avm1Program avm1_program;
extern const double avm1_movieRate;
extern const int avm1_swfVersion;
extern const Avm1Spelling avm1_spellings[];
extern const int avm1_spellingCount;
extern const bool avm1_anyCase;
extern const int32_t avm1_bgColor;
extern const Avm1Load *const avm1_loads[]; /* (tools/port.py avm1_loads) */
extern const int avm1_loadCount;

#endif
