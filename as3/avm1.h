/* AVM1 (AS2) virtual machine: the first slices (audit/plans/AS2_PLAN.md F2).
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
#include "as3.h"
#include "as3rt.h"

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
typedef struct Avm1Sound {
	int (*load)(const char *name);   /* a sound of the game's files; -1: not there */
	int (*play)(int sound, Number startMs, int loops, Number volume, Number pan); /* -> voice, -1: none */
	void (*stop)(int voice);
	void (*setVolume)(int voice, Number volume); /* 0..100 */
	void (*setPan)(int voice, Number pan);       /* -100..100 */
} Avm1Sound;

struct Avm1;
typedef bool (*Avm1Sequence)(struct Avm1 *, const unsigned char *, uint32_t, uint32_t, const Any *);
typedef struct Avm1Program {
	const unsigned char *source, *sites;
	const Avm1Sequence *sequences;
	uint32_t length;
} Avm1Program;

typedef struct Avm1 {
	As3List *stack;   /* Any items, the top at the end */
	As3Dict *scope;   /* the variables of the clip being run */
	Any *registers;
	int registerCount; /* DefineFunction2's registers */
	uint32_t steps;   /* a runaway block is stopped at AVM1_MAX_STEPS */
	/* the running frame (saved and restored around a function call) */
	const unsigned char *code;
	uint32_t at, length;
	Any thisArg;
	Any returnValue;
	As3List *arguments;
	As3List *constantPool; /* ActionConstantPool of the frame (Push's constants) */
	bool returned;
	int depth;        /* function calls inside each other, stopped at AVM1_MAX_DEPTH */
	/* the movie being played (Avm1Movie_new): a placed sprite is found here */
	const struct Avm1ClipData *movie;
	int movieCount;
	const Avm1Symbol *symbols; /* its exported names (Avm1Movie_setSymbols): attachMovie */
	int symbolCount;
	const struct Avm1ButtonData *buttons; /* its buttons (Avm1Movie_setButtons) */
	int buttonCount;
	As3Dict *global;  /* _global: one object for every clip and function */
	As3Dict *clipProto; /* MovieClip.prototype, shared within this VM */
	As3Dict *objectProto; /* Object.prototype: the root of every AS2 object */
	/* input, set by the platform (or a test): is that Flash key down now */
	bool (*keyDown)(uint32_t keyCode);
	uint32_t movieBytes;
	Any (*picture)(int id); /* optional leaf or button from the SWF library */
	/* FSCommand (getURL("FSCommand:...")): set by the platform (a test can read it) */
	void (*fsCommand)(const char *command, const char *arg);
	/* the sound backend, set by the platform (AS2 Sound) */
	const Avm1Sound *sound;
	As3Dict *soundProto; /* Sound.prototype */
	As3Dict *xmlProto;   /* XML.prototype (AS2 XML) */
	const struct Avm1ClipData **library;
	int librarySize;
	const Avm1Program *program;
	uint32_t compiledSteps;
} Avm1;

Any Avm1_loadProperty(Avm1 *vm, Any current, Any target, Any index);
void Avm1_storeProperty(Avm1 *vm, Any current, Any target, Any index, Any value);
Any Avm1_less(Any a, Any b);
Any Avm1_pushNumber(const unsigned char *p, bool wide);
bool Avm1_callFunction(Avm1 *vm);
bool Avm1_callMethod(Avm1 *vm);
Any Avm1_takeOperand(Avm1 *vm);
Any Avm1_loadMember(Any object, Any key);
Any Avm1_loadVariable(Avm1 *vm, Any key);
void Avm1_storeMember(Any object, Any key, Any value);
void Avm1_storeVariable(Avm1 *vm, Any key, Any value);

static inline uint32_t Avm1_u32(const unsigned char *p)
{
	return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline Any Avm1_constant(Avm1 *vm, unsigned index)
{
	return vm->constantPool && index < vm->constantPool->length ? LIST_AT(vm->constantPool, index) : ANY_UNDEF;
}

Avm1 *Avm1_new(void);
/* runs one action block to its end. false: an opcode not translated yet
   (the stack is as far as it got), or too many steps. */
bool Avm1_run(Avm1 *vm, const unsigned char *code, uint32_t length);
/* the top of the stack, ANY_UNDEF when empty (tests) */
Any Avm1_top(Avm1 *vm);

/* one timeline of a movie, as tools/avm1/avm1c.py writes it from a SWF */
typedef struct Avm1Event {
	uint32_t flags; /* SWF ClipEventFlags */
	uint8_t key;
	const unsigned char *code;
	uint32_t length;
} Avm1Event;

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
} Avm1Place;
typedef struct Avm1ClipData {
	int id;          /* the sprite id, 0 for the root */
	int frameCount;
	const int32_t *frameFirst;
	const unsigned char *const *code;
	const uint32_t *length;
	const char *const *labels;
	const Avm1Place *places;
	int placeCount;
	/* DoInitAction: run once when the clip is first made */
	const unsigned char *const *init;
	const uint32_t *initLength;
	int initCount;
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
/* one frame of the root clip (and its children) */
void Avm1Movie_mouse(Avm1 *vm, Any clip, bool down);
bool Avm1Movie_advance(Avm1 *vm, Any movie);

#endif
