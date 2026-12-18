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

#define AVM1_MAX_STEPS 1000000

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
	bool (*finished)(int voice);
	Number (*position)(int voice);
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
	Any superHome;    /* the prototype the next called function was found on, for its super (a super call sets it) */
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
	Any (*picture)(int id); /* optional leaf or button from the SWF library */
	/* FSCommand (getURL("FSCommand:...")): set by the platform (a test can read it) */
	void (*fsCommand)(const char *command, const char *arg);
	/* the sound backend, set by the platform (AS2 Sound) */
	const Avm1Sound *sound;
	As3List *activeSounds;
	As3Dict *soundProto; /* Sound.prototype */
	As3Dict *xmlProto;   /* XML.prototype (AS2 XML) */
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
	/* the sprites whose DoInitAction has run (bit per character id): Flash runs it once a movie */
	uint8_t initDone[65536 / 8];
	/* a goto made by running code: the target frame's DoActions wait here (clip, code, length per
	   entry) and run once the outermost script has finished, as in Flash */
	As3List *actionQueue;
	bool queueGoto;     /* set around a goto's run_frame: its DoActions go to actionQueue */
	bool drainingQueue; /* actionQueue is being run: a script that ends inside does not run it again */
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
Any Avm1_loadMember(Any object, Any key);
Any Avm1_loadVariable(Avm1 *vm, Any key);
void Avm1_storeMember(Any object, Any key, Any value);
void Avm1_storeVariable(Avm1 *vm, Any key, Any value);

/* Whole-body AOT runtime helpers */
Any Avm1_getVarPlain(Avm1 *vm, const char *name, uint32_t *hint);
void Avm1_setVarPlain(Avm1 *vm, const char *name, Any value, uint32_t *hint);
Any Avm1_getVarName(Avm1 *vm, const char *name);
void Avm1_setVarName(Avm1 *vm, const char *name, Any value);
Any Avm1_getMemberPlain(Any object, const char *name, uint32_t *hint);
void Avm1_setMemberPlain(Any object, const char *name, Any value, uint32_t *hint);
Any Avm1_getMemberName(Any object, const char *name);
void Avm1_setMemberName(Any object, const char *name, Any value);
bool Avm1_callMethodArgs(Avm1 *vm, Any object, const char *name, int argc, const Any *args, Any *out);
bool Avm1_callMethodPlain(Avm1 *vm, Any object, const char *name, int argc, const Any *args, Any *out, uint32_t *hint);
bool Avm1_callFunctionArgs(Avm1 *vm, const char *name, int argc, const Any *args, Any *out);
bool Avm1_newObjectArgs(Avm1 *vm, const char *name, int argc, const Any *args, Any *out);
bool Avm1_newMethodArgs(Avm1 *vm, Any receiver, Any method, int argc, const Any *args, Any *out);
Any Avm1_defineFunc(Avm1 *vm, const Avm1FuncDef *def);
void Avm1_setConstPool(Avm1 *vm, uint32_t poolId, const char *const *strings, int count);
void Avm1_push(Avm1 *vm, Any v);
void Avm1_setTarget(Avm1 *vm, Any *targetClip, As3Dict *baseScope, Any target);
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
void Avm1_removeSprite(Avm1 *vm, Any targetClip, Any target);
void Avm1_getURL(Avm1 *vm, const char *url, const char *target);
Any Avm1_random(Any maxVal);
Any Avm1_bitOp(int op, Any a, Any b);
const char *Avm1_nameOf(Any v);

/* the SWF version of the movie: tools/avm1/avm1c.py writes it (avm1_swfVersion), platform/flash/flash_port.c sets
   it. 0 is not known, which converts as SWF 7 and later do */
extern int Avm1_swfVersion;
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

typedef struct Avm1Filter {
	uint8_t kind; /* 0: DropShadow, 1: Blur, 2: Glow, 3: Bevel, 6: ColorMatrix */
	uint32_t color;
	uint32_t color2;
	float p[8];
	const float *matrix;
	uint8_t flags;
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
} Avm1Place;
typedef struct Avm1SoundEvent {
	int frame;
	int id;
	uint8_t flags; /* bit 0: SyncStop, bit 1: SyncNoMultiple */
	uint16_t loops;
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
/* one frame of the root clip (and its children) */
void Avm1Movie_mouse(Avm1 *vm, Any clip, bool down);
bool Avm1Movie_advance(Avm1 *vm, Any movie);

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
extern const int32_t avm1_bgColor;

#endif
