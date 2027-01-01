#include "avm1.h"
#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define AVM1_MAX_DEPTH 256

/* Slot 0 of every AVM1 function dict holds Avm1Func* under FN_SLOT. */
#define FN_SLOT "@fn"
#define CLIP_TIMELINE "@avm1timeline"

typedef Any (*Avm1Native)(Avm1 *vm, Any thisArg, int argc, const Any *args);

typedef struct Avm1Func {
	Avm1Native nativeFn;
	const Avm1Body *body;
	const unsigned char *code;
	uint32_t length;
	Any scope;
	Any baseClip; /* Avm1.baseClip when it was made */
	Any regs[4];
	const Avm1Param *staticParams;
	int staticParamCount;
	As3List *params;
	As3List *pool;
	const char *name;
	int flags;
	int regCount;
	bool isNative;
	bool noLocalScope;
	bool noArguments;
	int8_t usesSuper; /* -1 not known yet; 1: its code or its constant pool names super (func_uses_super) */
} Avm1Func;

/* a movie clip's timeline: its frames' action blocks (C arrays that stay) */
typedef struct Avm1Timeline {
	int count, current, displayed;
	bool playing, removedChildren, hasClipMask, looked; /* (looked: look_ahead since the last jump) */
	int likely; /* the frame it stood on when tell_likely saw it */
	bool placed; /* its first frame's children stand there, its scripts have not run (place_first) */
	bool waits;  /* placed with its parent's first frame: its load event and its scripts run when the parent's do (clip_start) */
	bool kidsWait; /* some of its children wait so */
	bool starting; /* its load event runs: frame 1's scripts come after it, before those of a frame it is sent to (clip_start) */
	bool construct; /* the class of registerClass has not run yet: it does once the first frame's children are there */
	bool alive, hasEnterEvent, hasOnEnterFrame, hasActiveChild, subtreeActive;
	struct Avm1Timeline *parent;
	As3List *kidList;
	const Avm1Place *place;
	const int32_t *first;            /* frame f runs blocks first[f] .. first[f + 1] */
	const int32_t *blockInit;        /* Avm1ClipData.blockInit: DoInitAction blocks, NULL for none */
	const unsigned char *const *code;
	const uint32_t *length;
	const char *const *labels;
	const Avm1Place *places;
	int placeCount;
	int clipId;
	const Avm1SoundEvent *sounds;
	int soundCount;
	int streamStartFrame;
	int streamVoice;
	struct {
		int soundId;
		int voice;
	} voices[16];
	int voiceCount;
	struct Avm1Loaded *from; /* the loaded SWF it is of (avm1_load.inc); NULL: the game's own */
} Avm1Timeline;

static Avm1 *activeVm = NULL;
static bool avm1_everText = false;
static bool avm1_everXml = false; /* the movie made an XML or a node: a member of an ActionScript 3 object may be a node's */
static bool is_xml_node(Any v);
static Any xml_node_get(Any node, const char *name);
static void xml_node_set(Any node, const char *name, Any value);
static bool xml_method(Any node, const char *name, int argc, const Any *args, Any *out);
static bool everMouseMove = false; /* an onMouseMove was written, or a clip with onClipEvent(mouseMove) placed */

#include "avm1_number.inc"
int Avm1_swfVersion = 0;
const Avm1Spelling *Avm1_spellings = NULL;
int Avm1_spellingCount = 0;
bool Avm1_anyCase = false;
static void activate_up(Avm1Timeline *t);
static void timeline_set_playing(Avm1Timeline *t, bool play);
static bool place_has_enter_frame(const Avm1Place *place);
static void note_enter_frame_slow(As3Dict *d, const char *name);
static bool is_function(Any v);
static void lock_root(As3Dict *clip);
static void text_hears(As3Dict *field, const char *handler);

/* also for the names of an object literal, which may be a class's prototype */
static inline void note_mouse_move(const char *name)
{
	if (name != NULL && name[0] == 'o' && strcmp(name, "onMouseMove") == 0) {
		everMouseMove = true;
	}
}

static inline void note_prop_write(As3Dict *d, const char *name)
{
	note_mouse_move(name);
	if (name != NULL && ((name[0] == 'o' && strcmp(name, "onEnterFrame") == 0) ||
		(name[0] == '_' && strcmp(name, "__proto__") == 0))) {
		note_enter_frame_slow(d, name);
	} else if (name != NULL && name[0] == '_' && strcmp(name, "_lockroot") == 0) {
		lock_root(d);
	} else if (avm1_everText && name != NULL && name[0] == 'o' && name[1] == 'n') {
		text_hears(d, name);
	}
}

/* the movie clip functions come after run_frame, which places children */
Any Avm1Clip_new(Avm1 *vm, Any parent, const char *name);
static Any clip_setup(Avm1 *vm, As3Dict *clip, Any parent, const char *name, Any artwork);
void Avm1Clip_setTimeline(Any clip, int frameCount, const int32_t *frameFirst,
	const unsigned char *const *code, const uint32_t *length, const char *const *labels,
	const Avm1Place *places, int placeCount);
void Avm1Clip_gotoAndPlay(Avm1 *vm, Any clip, int frame);
static Avm1Timeline *timeline_of(Any clip);
static int frame_of(Avm1Timeline *t, Any v);
static Any avm1_saved_form(Any v);
static void remove_child(Avm1 *vm, Any clip);
static void run_block(Avm1 *vm, Any clip, const unsigned char *code, uint32_t length);
static void run_frame(Avm1 *vm, Any clip, Avm1Timeline *t);
static void run_init_block(Avm1 *vm, Any clip, Avm1Timeline *t, int32_t b);
static Any clip_duplicate(Avm1 *vm, Any thisArg, int argc, const Any *args);
static void goto_run_frame(Avm1 *vm, Any clip, Avm1Timeline *t);
static void fade_start(Avm1 *vm, const Avm1SoundEvent *ev, int voice);
static void drain_actions(Avm1 *vm);
static void drain_kids(Avm1 *vm);
static Any object_registerClass(Avm1 *vm, Any thisArg, int argc, const Any *args);
static void drain_inits(Avm1 *vm);
static void queue_init_block(Avm1 *vm, Any clip, Avm1Timeline *t, int32_t b);
static const char PROTO[] = "__proto__";
typedef struct Avm1Loaded Avm1Loaded;
static Avm1Loaded *movie_enter(Avm1 *vm, Avm1Loaded *to);
static Any picture_of(Avm1 *vm, int id);
static void clip_timeline_of(Any clip, const struct Avm1ClipData *data);
static int sound_of(Avm1 *vm, const char *name, int id);
static void clip_tell_url(const Avm1 *vm, Any clip);
static Any loader_loadClip(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any loader_unloadClip(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any loader_getProgress(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any clip_loadMovie(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any clip_unloadMovie(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any clip_loadNow(Avm1 *vm, Any thisArg, int argc, const Any *args);
#define WITH "@avm1with"
#define DONT_ENUM "@dontEnum" /* the members ASSetPropFlags hid from for-in (true) or showed (false) */
#define DISPLAY "@display"

static inline Any dict_proto(const As3Dict *d)
{
	if (d->length > 0 && d->keys[0] == PROTO) {
		return d->values[0];
	}
	if (d->length > 1 && d->keys[1] == PROTO) {
		return d->values[1];
	}
	return Dict_gets(d, PROTO);
}

static const char *fmt_prefix_int(char *out, size_t outCap, const char *prefix, int val)
{
	size_t plen = strlen(prefix);
	char num[16];
	int pos = 0;
	unsigned u = val < 0 ? (unsigned)(-(long long)val) : (unsigned)val;
	do {
		num[pos++] = (char)('0' + (u % 10));
		u /= 10;
	} while (u != 0 && pos < 15);
	if (val < 0 && pos < 15) {
		num[pos++] = '-';
	}
	size_t i = 0;
	if (plen >= outCap) {
		plen = outCap - 1;
	}
	memcpy(out, prefix, plen);
	i = plen;
	while (pos > 0 && i + 1 < outCap) {
		out[i++] = num[--pos];
	}
	out[i] = 0;
	return out;
}

/* A clip's "@depth" is what getDepth gives: a place of the timeline is 16384 below the SWF's number, so all of the timeline is
   below what a script puts at 0 and above, and they never take each other's place */
#define PLACED_DEPTH (-16384)

static const char *depth_key_str(int depth, char buf[16], bool *isStatic)
{
	bool placed = depth < 0;
	int index = placed ? depth - PLACED_DEPTH : depth;
	if ((unsigned)index < 512u) {
		static char cache[2][512][8];
		static bool ready = false;
		if (!ready) {
			for (int i = 0; i < 512; i++) {
				fmt_prefix_int(cache[0][i], sizeof cache[0][i], "", i);
				fmt_prefix_int(cache[1][i], sizeof cache[1][i], "", i + PLACED_DEPTH);
			}
			ready = true;
		}
		*isStatic = true;
		return cache[placed][index];
	}
	*isStatic = false;
	return fmt_prefix_int(buf, 16, "", depth);
}

static bool is_dict(Any a)
{
	return a.tag == ANY_T_OBJ && ((const As3Object *)a.u.p)->klass == &As3Dict_class;
}

typedef struct Avm1BodyStat {
	const unsigned char *code;
	uint32_t length;
	const char *name;
	uint64_t calls;
	uint64_t exclusiveUs;
	uint64_t steps;
	uint64_t compiledSteps;
	uint64_t varGets;
	uint64_t memberGets;
	uint64_t allocBytes;
	bool isCompiled;
} Avm1BodyStat;

typedef struct Avm1Prof {
	Avm1BodyStat *bodies;
	uint32_t count, cap;
	uint32_t *hash;
	uint32_t hashCap;
	uint64_t fallbackOpcodes[256];
	uint64_t childUs;
	uint64_t childAlloc;
	uint32_t currentIdx;
} Avm1Prof;

static Avm1Prof *activeProf;
static bool avm1_everProperty = false; /* Object.addProperty was called */

static uint32_t prof_find_or_add(Avm1Prof *p, const unsigned char *code, uint32_t length, const char *name)
{
	if (p->count * 2 >= p->hashCap) {
		uint32_t ncap = p->hashCap ? p->hashCap * 2 : 256;
		uint32_t *nh = malloc(sizeof(uint32_t) * ncap);
		if (nh == NULL) {
			return UINT32_MAX;
		}
		memset(nh, 0xFF, sizeof(uint32_t) * ncap);
		for (uint32_t i = 0; i < p->count; i++) {
			uintptr_t k = (uintptr_t)p->bodies[i].code ^ ((uintptr_t)p->bodies[i].length << 7);
			uint32_t h = (uint32_t)((k ^ (k >> 16)) & (ncap - 1));
			while (nh[h] != UINT32_MAX) {
				h = (h + 1) & (ncap - 1);
			}
			nh[h] = i;
		}
		free(p->hash);
		p->hash = nh;
		p->hashCap = ncap;
	}
	uintptr_t k = (uintptr_t)code ^ ((uintptr_t)length << 7);
	uint32_t h = (uint32_t)((k ^ (k >> 16)) & (p->hashCap - 1));
	while (p->hash[h] != UINT32_MAX) {
		uint32_t idx = p->hash[h];
		if (p->bodies[idx].code == code && p->bodies[idx].length == length) {
			if (name != NULL && p->bodies[idx].name == NULL) {
				p->bodies[idx].name = name;
			}
			return idx;
		}
		h = (h + 1) & (p->hashCap - 1);
	}
	if (p->count == p->cap) {
		uint32_t ncap = p->cap ? p->cap * 2 : 128;
		Avm1BodyStat *nb = realloc(p->bodies, sizeof(Avm1BodyStat) * ncap);
		if (nb == NULL) {
			return UINT32_MAX;
		}
		p->bodies = nb;
		p->cap = ncap;
	}
	uint32_t idx = p->count++;
	memset(&p->bodies[idx], 0, sizeof(Avm1BodyStat));
	p->bodies[idx].code = code;
	p->bodies[idx].length = length;
	p->bodies[idx].name = name;
	p->hash[h] = idx;
	return idx;
}

void Avm1_profEnable(Avm1 *vm, bool on)
{
	if (vm == NULL) {
		return;
	}
	if (on && vm->prof == NULL) {
		Avm1Prof *p = calloc(1, sizeof *p);
		if (p != NULL) {
			p->currentIdx = UINT32_MAX;
			vm->prof = p;
			activeProf = p;
		}
	} else if (!on && vm->prof != NULL) {
		Avm1Prof *p = vm->prof;
		if (activeProf == p) {
			activeProf = NULL;
		}
		free(p->bodies);
		free(p->hash);
		free(p);
		vm->prof = NULL;
	}
}

static int prof_by_us(const void *a, const void *b)
{
	const Avm1BodyStat *x = a, *y = b;
	if (y->exclusiveUs > x->exclusiveUs) {
		return 1;
	}
	if (y->exclusiveUs < x->exclusiveUs) {
		return -1;
	}
	if (y->steps > x->steps) {
		return 1;
	}
	if (y->steps < x->steps) {
		return -1;
	}
	return 0;
}

void Avm1_profReport(const Avm1 *vm, void *file)
{
	FILE *out = file != NULL ? (FILE *)file : stderr;
	if (vm == NULL || vm->prof == NULL) {
		return;
	}
	const Avm1Prof *p = vm->prof;
	uint64_t totalUs = 0, totalCalls = 0, totalSteps = 0, totalComp = 0, totalVar = 0, totalMem = 0, totalAlloc = 0;
	for (uint32_t i = 0; i < p->count; i++) {
		totalUs += p->bodies[i].exclusiveUs;
		totalCalls += p->bodies[i].calls;
		totalSteps += p->bodies[i].steps;
		totalComp += p->bodies[i].compiledSteps;
		totalVar += p->bodies[i].varGets;
		totalMem += p->bodies[i].memberGets;
		totalAlloc += p->bodies[i].allocBytes;
	}
	fprintf(out, "=== AVM1 Profile ===\n");
	fprintf(out, "bodies=%lu calls=%llu steps=%llu compiled=%llu (%.2f%%) time=%.2fms alloc=%lluKB varGets=%llu memberGets=%llu\n",
		(unsigned long)p->count, (unsigned long long)totalCalls, (unsigned long long)totalSteps, (unsigned long long)totalComp,
		totalSteps ? (100.0 * (double)totalComp / (double)totalSteps) : 0.0,
		(double)totalUs / 1000.0, (unsigned long long)(totalAlloc >> 10),
		(unsigned long long)totalVar, (unsigned long long)totalMem);
	if (p->count > 0) {
		Avm1BodyStat *sorted = malloc(sizeof(Avm1BodyStat) * p->count);
		if (sorted != NULL) {
			memcpy(sorted, p->bodies, sizeof(Avm1BodyStat) * p->count);
			qsort(sorted, p->count, sizeof(Avm1BodyStat), prof_by_us);
			uint32_t top = p->count < 25 ? p->count : 25;
			fprintf(out, "Top %lu bodies by exclusive time:\n", (unsigned long)top);
			for (uint32_t i = 0; i < top; i++) {
				const Avm1BodyStat *b = &sorted[i];
				ptrdiff_t off = vm->program != NULL && b->code >= vm->program->source &&
					b->code < vm->program->source + vm->program->length
					? (b->code - vm->program->source) : -1;
				fprintf(out, "  #%-2lu off=%-7td len=%-4lu calls=%-7llu ms=%7.2f (%5.1f%%) steps=%-9llu comp=%5.1f%% alloc=%6lluKB var=%-7llu mem=%-7llu %s\n",
					(unsigned long)(i + 1), off, (unsigned long)b->length, (unsigned long long)b->calls,
					(double)b->exclusiveUs / 1000.0,
					totalUs ? (100.0 * (double)b->exclusiveUs / (double)totalUs) : 0.0,
					(unsigned long long)b->steps,
					b->steps ? (100.0 * (double)b->compiledSteps / (double)b->steps) : 0.0,
					(unsigned long long)(b->allocBytes >> 10),
					(unsigned long long)b->varGets, (unsigned long long)b->memberGets,
					b->name ? b->name : "(anon)");
			}
			free(sorted);
		}
	}
	uint64_t ops[256];
	memcpy(ops, p->fallbackOpcodes, sizeof ops);
	fprintf(out, "Top fallback (interpreted) opcodes:\n");
	for (int k = 0; k < 15; k++) {
		int best = -1;
		uint64_t bestCount = 0;
		for (int op = 0; op < 256; op++) {
			if (ops[op] > bestCount) {
				best = op;
				bestCount = ops[op];
			}
		}
		if (best < 0 || bestCount == 0) {
			break;
		}
		fprintf(out, "  op 0x%02X: %llu\n", best, (unsigned long long)bestCount);
		ops[best] = 0;
	}
}

/* AS2 aliases use the same monomorphic field sites as generated AS3.
   Getters and setters have separate cache entries. */
typedef struct ClipProperty {
	const char *key, *field;
	bool percent;
	const char *kept; /* where the clip keeps the percent a script gave (scale_percent) */
	As3DynSite read, write;
} ClipProperty;

static ClipProperty *display_property(const char *name)
{
	if (name[0] != '_') {
		return NULL;
	}
	static ClipProperty fields[] = {
		{"_x", "x", false, NULL}, {"_y", "y", false, NULL},
		{"_xscale", "scaleX", true, "@xscale"}, {"_yscale", "scaleY", true, "@yscale"},
		{"_alpha", "alpha", true, NULL}, {"_visible", "visible", false, NULL},
		{"_rotation", "rotation", false, NULL}, {"_width", "width", false, NULL}, {"_height", "height", false, NULL}
	};
	for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; i++) {
		if (name[1] == fields[i].key[1] && strcmp(name, fields[i].key) == 0) {
			return &fields[i];
		}
	}
	return NULL;
}

static bool own_member(const As3Dict *d, const char *name, Any *out);

enum { /* As3Dict.clipMarks. They were names in the clip ("@placement", "@byScript", "@skewed"), looked up at every write of _x: Super Mario 63's
          scripts took 8 % longer (Azahar, 64 MB, 2026-12-25) */
	CLIP_PLACED = 1,    /* the timeline placed it */
	CLIP_BY_SCRIPT = 2,
	CLIP_SKEWED = 4,    /* its matrix is no scale and rotation */
	CLIP_PERCENT = 8    /* it keeps the percent of a scale (scale_percent) */
};

/* _xscale of a clip whose scaleX is `scale`: the very percent a script gave while that is still its scale. 29 / 100 * 100 is
   28.999999999999996: Math.floor(clip._xscale) was 28, and _xscale == 29 false. (Idea: IsaacRecomp's DisplayObject::cacheSR)
   A clip that was given only percents that read back by themselves keeps none (scale_keep) */
static Number scale_percent(const As3Dict *clip, const ClipProperty *dp, Number scale)
{
	Any kept = dp->kept != NULL && (clip->clipMarks & CLIP_PERCENT) != 0 ? Dict_gets(clip, dp->kept) : ANY_UNDEF;
	return kept.tag == ANY_T_NUM && kept.u.n / 100 == scale ? kept.u.n : scale * 100;
}

static void scale_keep(As3Dict *clip, const ClipProperty *dp, Number percent)
{
	if ((clip->clipMarks & CLIP_PERCENT) != 0 || percent / 100 * 100 != percent) {
		clip->clipMarks |= CLIP_PERCENT;
		Dict_set(clip, any_str(dp->kept), any_num(percent));
	}
}

static bool is_bitmap(Any v);
static Any bitmap_get(Any bitmap, const char *name);
static bool shown_get(Any clip, const char *name, Any *out);
static bool shown_set(Any clip, const char *name, Any value);
static bool flash_method(Any object, const char *name, int argc, const Any *args, Any *out);
static bool text_method(Any tf, const char *name, int argc, const Any *args, Any *out);
static void flash_globals(Avm1 *vm);
static void xml_globals(Avm1 *vm);
static void drag_start(Any clip, bool lock, const Any *box);
static void drag_stop(Any clip);

static Any display_of(Any clip)
{
	Any d;
	return is_dict(clip) && own_member(clip.u.p, DISPLAY, &d) ? d : ANY_UNDEF;
}

/* the AS2 path of a clip: _level0, then ".name" for each child */
static Any obj_get(Any object, const char *name);

/* A clip that a script has moved, scaled, turned or faded is the script's from then on: the timeline's later tags for it no longer
   change its place or its colour (Flash; Ruffle: transformed_by_script), until it leaves the timeline. So does one whose colour
   alone was set (Color, Transform.colorTransform): played in Flash Player 32, 2026-12-24. _visible takes nothing over. */
static bool avm1_placing = false; /* apply_place writes the timeline's own values */

static void taken_by_script(Any clip)
{
	if (!avm1_placing && is_dict(clip) && (((As3Dict *)clip.u.p)->clipMarks & CLIP_PLACED) != 0) {
		((As3Dict *)clip.u.p)->clipMarks |= CLIP_BY_SCRIPT;
	}
}

static bool call_value(Avm1 *vm, Any fn, Any thisArg, int argc, const Any *args, Any *out);
static Any avm1_to_primitive(Any object, int hint);
static bool avm1_dict_call(Any fn, Any thisArg, int argc, const Any *args, Any *out);
static const char *target_path(Any clip)
{
	Any parent = obj_get(clip, "_parent");
	if (parent.tag != ANY_T_OBJ) {
		return as3_strdup("_level0");
	}
	const char *pn = target_path(parent);
	const char *n = any_to_str(obj_get(clip, "_name"));
	return AS3_CAT(pn, ".", n != NULL ? n : "");
}

/* a clip's _target, Flash's slash form: "/" for the root, then "/name" for each child */
static const char *slash_path(Any clip)
{
	Any parent = obj_get(clip, "_parent");
	if (parent.tag != ANY_T_OBJ) {
		return as3_strdup("/");
	}
	const char *pn = slash_path(parent);
	const char *n = any_to_str(obj_get(clip, "_name"));
	return AS3_CAT(strcmp(pn, "/") == 0 ? "" : pn, "/", n != NULL ? n : "");
}

static uint16_t rd16(const unsigned char *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

/* a NUL-ended string of an action's payload (before end), vm->at moved past it; NULL: it runs past end
   (a broken SWF: DefineFunction read its names with strlen, past the code block) */
static const char *rd_str(Avm1 *vm, uint32_t end)
{
	const char *s = (const char *)vm->code + vm->at;
	const char *nul = vm->at < end ? memchr(s, 0, end - vm->at) : NULL;
	if (nul == NULL) {
		return NULL;
	}
	vm->at += (uint32_t)(nul - s) + 1;
	return s;
}

static Any pop(Avm1 *vm)
{
	/* The operand stack is a reusable slice [vm->stackBase .. vm->stack->length). */
	As3List *stack = vm->stack;
	if (stack->length <= vm->stackBase) {
		return ANY_UNDEF;
	}
	uint32_t at = --stack->length;
	Any value = LIST_AT(stack, at);
	LIST_PUT(stack, at, ANY_UNDEF);
	return value;
}

static void push(Avm1 *vm, Any v)
{
	List_push(vm->stack, v);
}

static const char *name_of(Any v)
{
	const char *n = any_to_str(v);
	return n != NULL ? n : "null";
}

/* a property of an AVM1 object, up its prototype chain (a guard against a cyclic __proto__) */
static const char *text_property_name(const char *name);
/* ActionScript 2 takes any value for a field's autoSize: true is "left", a word in any case, all else "none" (ActionScript 3 throws) */
static Any auto_size(Any value)
{
	static const char *const words[] = {"left", "center", "right"};
	const char *s = value.tag == ANY_T_STR ? value.u.s : NULL;
	for (unsigned i = 0; s != NULL && i < sizeof words / sizeof *words; i++) {
		unsigned k = 0;
		while (words[i][k] != 0 && (s[k] | 0x20) == words[i][k]) {
			k++;
		}
		if (words[i][k] == 0 && s[k] == 0) {
			return any_str(words[i]);
		}
	}
	return any_str(value.tag == ANY_T_BOOL && any_to_bool(value) ? "left" : "none");
}

/* Repeated reads of the same constant on clips with the same layout.
   The hint never retains a GC pointer. Validate against the current keys
   after deletion, reinsertion or a change of receiver. */
static bool own_member(const As3Dict *d, const char *name, Any *out)
{
	static uint32_t hints[2048];
	AS3_SKIP_ROOT_ONCE(hints);
	uintptr_t id = (uintptr_t)name;
	uint32_t *hint = &hints[(id ^ (id >> 11)) & 2047];
	uint32_t i = *hint;
	if (!d->weakKeys && i < d->length && d->keys[i] != NULL &&
		(d->keys[i] == name || strcmp(d->keys[i], name) == 0)) {
		*out = d->values[i];
		return true;
	}
	return Dict_tryGet(d, name, out, hint);
}

Any Avm1_displayOf(Any clip)
{
	return display_of(clip);
}

Any Avm1_ownerOf(Any root, const char *name)
{
	As3List *clips = List_new();
	List_push(clips, root);
	for (int32_t i = 0; i < clips->length; i++) { /* (it grows: the children after their parents) */
		Any clip = LIST_AT(clips, i), kids;
		if (!is_dict(clip)) {
			continue;
		}
		if (Dict_has(clip.u.p, name)) {
			return clip;
		}
		if (own_member(clip.u.p, "@childlist", &kids) && kids.tag == ANY_T_OBJ) {
			const As3List *list = kids.u.p;
			for (int32_t k = 0; k < list->length; k++) {
				List_push(clips, LIST_AT(list, k));
			}
		}
	}
	return ANY_UNDEF;
}

/* Sound.position and Sound.duration, in milliseconds. A sound that ended stands at its end. */
static bool sound_time(As3Dict *d, const char *name, Any *out)
{
	bool position = name[0] == 'p' && strcmp(name, "position") == 0;
	if (!position && !(name[0] == 'd' && strcmp(name, "duration") == 0)) {
		return false;
	}
	Any id = Dict_gets(d, "@soundId");
	if (id.tag != ANY_T_NUM || Dict_has(d, name)) {
		return false;
	}
	const Avm1Sound *sound = activeVm != NULL ? activeVm->sound : NULL;
	int voice = (int)any_to_num(Dict_gets(d, "@voice"));
	if (position && voice >= 0) {
		*out = any_num(sound != NULL && sound->position != NULL ? sound->position(voice) : 0);
		return true;
	}
	Any length = Dict_gets(d, "@length");
	*out = position && !any_to_bool(Dict_gets(d, "@ended")) ? any_num(0) : length;
	return true;
}

/* Object.addProperty (`function get x()` of an ActionScript 2 class): the object's PROPS has name -> [get, set, vm]. They are looked
   for after the plain members, which is where a name that is not found goes anyway: a movie without them pays one test there.
   ADAPTATION: a plain member further up the prototypes hides a property nearer to the object */
#define PROPS "@props"

static As3List *property_of(Any object, const char *name)
{
	int guard = 0;
	for (; is_dict(object) && guard++ < 1000; object = dict_proto(object.u.p)) {
		Any props, p;
		if (Dict_tryGet(object.u.p, PROPS, &props, &(uint32_t){0}) && is_dict(props) &&
			Dict_tryGet(props.u.p, name, &p, &(uint32_t){0}) && p.tag == ANY_T_OBJ) {
			return p.u.p;
		}
	}
	return NULL;
}

/* Object.watch(name, callback, userData): such a member is kept in PROPS too, as {null, null, vm, value, callback, userData}, so that
   no write goes past it. ADAPTATION: for (in) and hasOwnProperty do not see it while it is watched */
enum { WATCH_VALUE = 3, WATCH_CALL, WATCH_DATA, WATCH_SIZE };

/* the value to store: what the callback(name, old, new, userData) gives back. It is not called for what it writes itself */
static Any watch_ask(As3List *p, Any object, const char *name, Any old, Any value)
{
	Any call = LIST_AT(p, WATCH_CALL), out = value;
	if (call.tag == ANY_T_OBJ) {
		Any args[] = {any_str(name), old, value, LIST_AT(p, WATCH_DATA)};
		List_set(p, WATCH_CALL, ANY_NULL);
		if (!call_value(LIST_AT(p, 2).u.p, call, object, 4, args, &out)) {
			out = value;
		}
		List_set(p, WATCH_CALL, call);
	}
	return out;
}

/* the object's own watch of this name, or NULL */
static As3List *watch_of(Any object, const char *name)
{
	Any props = is_dict(object) ? Dict_gets(object.u.p, PROPS) : ANY_UNDEF, p = is_dict(props) ? Dict_gets(props.u.p, name) : ANY_UNDEF;
	return p.tag == ANY_T_OBJ && ((As3List *)p.u.p)->length == WATCH_SIZE ? p.u.p : NULL;
}

static bool property_get(Any object, const char *name, Any *out)
{
	As3List *p = property_of(object, name);
	if (p == NULL) {
		return false;
	}
	if (p->length == WATCH_SIZE) {
		*out = LIST_AT(p, WATCH_VALUE);
		return true;
	}
	*out = ANY_UNDEF;
	if (LIST_AT(p, 0).tag == ANY_T_OBJ && !call_value(LIST_AT(p, 2).u.p, LIST_AT(p, 0), object, 0, NULL, out)) {
		*out = ANY_UNDEF;
	}
	return true;
}

static bool property_set(Any object, const char *name, Any value)
{
	As3List *p = Dict_has(object.u.p, name) ? NULL : property_of(object, name);
	Any out;
	if (p == NULL) {
		return false;
	}
	if (p->length == WATCH_SIZE) {
		if (p != watch_of(object, name)) {
			return false; /* (a prototype's: the object gets a member of its own) */
		}
		List_set(p, WATCH_VALUE, watch_ask(p, object, name, LIST_AT(p, WATCH_VALUE), value));
		note_prop_write(object.u.p, name);
		return true;
	}
	if (LIST_AT(p, 1).tag == ANY_T_OBJ) { /* (without a setter the value goes nowhere) */
		call_value(LIST_AT(p, 2).u.p, LIST_AT(p, 1), object, 1, &value, &out);
	}
	return true;
}

/* a variable that no scope has: a property of the clip whose code runs */
static bool property_variable(Avm1 *vm, const char *name, Any *out)
{
	int guard = 0;
	for (Any o = any_obj(vm->scope); is_dict(o) && guard++ < 1000; o = dict_proto(o.u.p)) {
		if (Dict_has(o.u.p, "@childlist")) {
			return property_get(o, name, out);
		}
	}
	return false;
}

static Any object_addProperty(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	const char *name = argc > 0 ? any_to_str(args[0]) : NULL;
	if (!is_dict(thisArg) || name == NULL || name[0] == 0 || argc < 2) {
		return any_bool(false);
	}
	Any props = Dict_gets(thisArg.u.p, PROPS);
	if (!is_dict(props)) {
		props = any_obj(Dict_new());
		Dict_set(thisArg.u.p, any_str(PROPS), props);
	}
	Any p[] = {args[1], argc > 2 ? args[2] : ANY_NULL, any_raw(vm)};
	Dict_set(props.u.p, any_str(name), any_obj(List_of(3, p)));
	Dict_delete(thisArg.u.p, name); /* its plain member of that name is gone */
	avm1_everProperty = true;
	return any_bool(true);
}

/* An AS2 TextField's property (text_property_name); false: none, or no text field. The readers and writers of compiled code
   (Avm1_getMemberPlainSlow, Avm1_setMemberPlainSlow) ask here too: the compiler needs no list of these names */
static bool text_get(Any object, const char *name, Any *out)
{
	const char *textName = avm1_everText ? text_property_name(name) : NULL;
	Any tf = textName != NULL ? Dict_gets(object.u.p, "@text") : ANY_UNDEF;
	if (tf.tag != ANY_T_OBJ) {
		return false;
	}
	*out = dyn_get(tf, textName);
	return true;
}

static bool text_set(Any object, const char *name, Any value)
{
	const char *textName = avm1_everText ? text_property_name(name) : NULL;
	Any tf = textName != NULL ? Dict_gets(object.u.p, "@text") : ANY_UNDEF;
	if (tf.tag != ANY_T_OBJ) {
		return false;
	}
	if (strcmp(textName, "textWidth") == 0 || strcmp(textName, "textHeight") == 0 || strcmp(textName, "length") == 0 ||
		strncmp(textName, "maxScroll", 9) == 0) {
		return true; /* read only */
	}
	As3List *watch = avm1_everProperty ? watch_of(object, name) : NULL;
	value = watch != NULL ? watch_ask(watch, object, name, dyn_get(tf, textName), value) : value;
	if ((value.tag == ANY_T_NULL || value.tag == ANY_T_UNDEF) && (strcmp(textName, "text") == 0 || strcmp(textName, "htmlText") == 0)) {
		value = any_str(value.tag == ANY_T_NULL ? "null" : Avm1_swfVersion > 0 && Avm1_swfVersion < 7 ? "" : "undefined");
	}
	dyn_set(tf, textName, strcmp(name, "autoSize") == 0 ? auto_size(value) : value);
	return true;
}

/* _width and _height of a text field are the size of its box: its letters keep their size, unlike a clip's picture (Flash; @avm1_text_size).
   The field is a clip with the AS3 text in it, and the clip was scaled: Death in Sakkara's captions were pressed together */
static bool text_resize(Any object, Any shown, const ClipProperty *dp, Number value)
{
	bool wide = strcmp(dp->key, "_width") == 0;
	if (!avm1_everText || !is_dict(object) || (!wide && strcmp(dp->key, "_height") != 0)) {
		return false;
	}
	Any tf = Dict_gets(object.u.p, "@text");
	if (tf.tag != ANY_T_OBJ) {
		return false;
	}
	Number scale = fabs(any_to_num(dyn_get(shown, wide ? "scaleX" : "scaleY")));
	if (scale > 0) {
		dyn_set(tf, dp->field, any_num(value / scale));
	}
	return true;
}

/* the first row of a name in Avm1_spellings; -1: it is always spelled so */
static int spelling_row(const char *name)
{
	int low = 0, high = Avm1_spellingCount;
	while (low < high) {
		int middle = (low + high) / 2;
		if (strcmp(Avm1_spellings[middle].name, name) < 0) {
			low = middle + 1;
		} else {
			high = middle;
		}
	}
	return low < Avm1_spellingCount && strcmp(Avm1_spellings[low].name, name) == 0 ? low : -1;
}

static Any obj_get_exact(Any object, const char *name);
static Any var_get_exact(Avm1 *vm, const char *name);

/* the key of `object`, or of what it inherits from, that is `name` in another letter case; NULL: none */
static const char *key_in_other_case(Any object, const char *name)
{
	const int first = tolower((unsigned char)name[0]);
	if (first == 0 || (first >= '0' && first <= '9')) {
		return NULL;
	}
	int guard = 0;
	for (; is_dict(object) && guard++ < 1000; object = dict_proto(object.u.p)) {
		const As3Dict *d = object.u.p;
		for (uint32_t i = 0; !d->weakKeys && i < d->length; i++) {
			const char *x = d->keys[i], *y = name;
			if (x == NULL || tolower((unsigned char)x[0]) != first || d->values[i].tag == ANY_T_UNDEF) {
				continue;
			}
			while (*x != 0 && tolower((unsigned char)*x) == tolower((unsigned char)*y)) {
				x++, y++;
			}
			if (*x == 0 && *y == 0) {
				return d->keys[i];
			}
		}
	}
	return NULL;
}

/* the spelling under which a member of `object` (a variable, when object is undefined) is there; when it is not there under any: the
   player's own spelling (onenterframe: onEnterFrame), else the name as it is.
   ADAPTATION: a SWF 7 movie that is loaded into a SWF 6 one, or loads one, finds the other spelling too. */
static const char *respelled(Avm1 *vm, Any object, const char *name)
{
	bool variable = object.tag == ANY_T_UNDEF;
	if ((variable ? var_get_exact(vm, name) : obj_get_exact(object, name)).tag != ANY_T_UNDEF) {
		return name;
	}
	const char *own = NULL;
	const int first = spelling_row(name);
	for (int i = first; i >= 0 && i < Avm1_spellingCount && strcmp(Avm1_spellings[i].name, name) == 0; i++) {
		const char *other = Avm1_spellings[i].other;
		if ((variable ? var_get_exact(vm, other) : obj_get_exact(object, other)).tag != ANY_T_UNDEF) {
			return other;
		}
		if (own == NULL && Avm1_spellings[i].otherKnown) {
			own = other;
		}
	}
	const char *there = key_in_other_case(variable ? any_obj(vm->scope) : object, name); /* a name that no code spells out */
	if (there == NULL && variable) {
		there = key_in_other_case(any_obj(vm->global), name);
	}
	return there != NULL ? there : own != NULL && !Avm1_spellings[first].known ? own : name;
}

static Any obj_get(Any object, const char *name)
{
	Any v = obj_get_exact(object, name);
	if (v.tag == ANY_T_UNDEF && Avm1_anyCase && object.tag != ANY_T_UNDEF) {
		const char *other = respelled(NULL, object, name);
		if (other != name) {
			return obj_get_exact(object, other);
		}
	}
	return v;
}

static Any obj_get_exact(Any object, const char *name)
{
	Any self = object;
	if (activeProf != NULL && activeProf->currentIdx != UINT32_MAX) {
		activeProf->bodies[activeProf->currentIdx].memberGets++;
	}
	if (name[0] == '_') {
		Any disp = display_of(object);
		if (disp.tag == ANY_T_OBJ) {
			if (!strcmp(name, "_xmouse") || !strcmp(name, "_ymouse")) {
				return dyn_get(disp, name[1] == 'x' ? "mouseX" : "mouseY");
			}
			ClipProperty *dp = display_property(name);
			if (dp != NULL) { /* _x is the display object's x... */
				Any v = dyn_get_site(&dp->read, AS3_SCOPE_ALL, disp, dp->field);
				return dp->percent ? any_num(scale_percent(object.u.p, dp, any_to_num(v))) : v;
			}
		}
		if (strcmp(name, "_target") == 0 && is_dict(object) && Dict_has(object.u.p, "_parent")) {
			return any_str(slash_path(object)); /* /clip/child, as Flash gives it */
		}
	}
	if (is_dict(object)) {
		Any time;
		if (text_get(object, name, &time)) {
			return time;
		}
		if (sound_time(object.u.p, name, &time)) {
			return time;
		}
	}
	if (is_xml_node(object)) {
		return xml_node_get(object, name);
	}
	int guard = 0;
	while (is_dict(object) && guard++ < 1000) {
		As3Dict *d = object.u.p;
		Any own;
		if (own_member(d, name, &own)) {
			return own;
		}
		object = dict_proto(d);
	}
	Any made;
	if ((avm1_everProperty && is_dict(self) && property_get(self, name, &made)) || shown_get(self, name, &made)) {
		return made;
	}
	if (is_bitmap(object)) {
		return bitmap_get(object, name);
	}
	if (object.tag == ANY_T_OBJ) {
		return dyn_get_in(AS3_SCOPE_ALL, object, name); /* an Array, a MovieClip... */
	}
	if (object.tag == ANY_T_CLASS) {
		/* Array.prototype: the object the class's instances find members in; Number.MAX_VALUE, Math.PI:
		   a constant set on the class */
		return dyn_get(object, name);
	}
	if (object.tag == ANY_T_STR && strcmp(name, "length") == 0) {
		return dyn_get(object, name);
	}
	return ANY_UNDEF;
}

/* two children of one clip had the same name: when one gives it up, the other is found under it */
static bool avm1_everSameName = false;

static bool is_live_clip(Any v)
{
	return is_dict(v) && Dict_gets(v.u.p, "@alive").tag != ANY_T_UNDEF;
}

/* a child is found under its name from now on */
static void child_named(Any parent, const char *name, Any kid)
{
	Any was = Dict_gets(parent.u.p, name);
	avm1_everSameName |= is_live_clip(was) && was.u.p != kid.u.p;
	Dict_set(parent.u.p, any_str(as3_strdup(name)), kid);
}

/* and no longer under this one; a variable of that name stays. -> false: the name stands for nothing now */
static bool child_unnamed(Any parent, const char *name, Any kid)
{
	Any now = Dict_gets(parent.u.p, name), list = Dict_gets(parent.u.p, "@childlist");
	if (!is_dict(now) || now.u.p != kid.u.p) {
		return true;
	}
	for (int32_t i = avm1_everSameName && list.tag == ANY_T_OBJ ? ((As3List *)list.u.p)->length - 1 : -1; i >= 0; i--) {
		Any other = LIST_AT((As3List *)list.u.p, i);
		const char *its = is_live_clip(other) && other.u.p != kid.u.p ? any_to_str(Dict_gets(other.u.p, "_name")) : NULL;
		if (its != NULL && strcmp(its, name) == 0) {
			Dict_set(parent.u.p, any_str(as3_strdup(name)), other);
			return true;
		}
	}
	return false;
}

static void obj_set(Any object, const char *name, Any value)
{
	if (name == NULL || name[0] == 0) { /* Flash: an empty property name is a no-op (Ruffle object.rs:250) */
		return;
	}
	Any disp = name[0] == '_' ? display_of(object) : ANY_UNDEF;
	ClipProperty *dp = display_property(name);
	if (disp.tag == ANY_T_OBJ && dp != NULL) { /* _x = 10 is x = 10 on the display object */
		/* undefined, null and what is no number leave the property as it is (Ruffle avm1 property_coerce_to_number).
		   Super Mario 63's title shows courses without a player and computes the scale from the player's place: NaN,
		   and the course vanished (2026-12-22) */
		if (value.tag == ANY_T_UNDEF || value.tag == ANY_T_NULL || isnan(any_to_num(value))) {
			return;
		}
		if (is_dict(object) && (((As3Dict *)object.u.p)->clipMarks & CLIP_SKEWED) != 0 &&
			(strcmp(dp->key, "_xscale") == 0 || strcmp(dp->key, "_yscale") == 0 || strcmp(dp->key, "_rotation") == 0)) {
			((As3Dict *)object.u.p)->clipMarks &= (uint8_t)~CLIP_SKEWED;
			if (strcmp(dp->key, "_rotation") != 0) {
				dyn_callv(disp, "clearSkew", 0, NULL);
			}
		}
		/* Flash 32: undefined, null and NaN leave the property as it was; _x and _y keep whole twips
		   (a value past the int range is the lowest one), _alpha keeps 1/256 steps, _visible is n != 0 */
		if (value.tag == ANY_T_UNDEF || value.tag == ANY_T_NULL) {
			return;
		}
		Number n = any_to_num(value);
		if (n != n) {
			return;
		}
		Any v;
		if (dp->key[1] == 'x' || dp->key[1] == 'y') {
			if (dp->key[2] == 0) {
				Number tw = n * 20;
				v = any_num((tw >= -2147483648.0 && tw < 2147483648.0 ? (Number)(int32_t)tw : -2147483648.0) / 20);
			} else {
				v = any_num(n / 100); /* _xscale, _yscale */
				scale_keep(object.u.p, dp, n);
			}
		} else if (dp->key[1] == 'a') {
			Number steps = n * 256 / 100;
			v = any_num((steps >= -2147483648.0 && steps < 2147483648.0 ? (Number)(int32_t)steps : 0) / 256);
		} else if (dp->key[1] == 'v') {
			v = any_bool(n != 0);
		} else {
			v = dp->percent ? any_num(n / 100) : any_num(n);
		}
		if (!text_resize(object, disp, dp, n)) {
			dyn_set_site(&dp->write, AS3_SCOPE_ALL, disp, dp->field, v);
		}
		if (dp->key[1] != 'v') {
			taken_by_script(object);
		}
		return;
	}
	if (name[0] == '_' && strcmp(name, "_name") == 0 && is_live_clip(object)) { /* its parent finds it under the new name, not the old one */
		Any parent = Dict_gets(object.u.p, "_parent");
		const char *was = any_to_str(Dict_gets(object.u.p, name)), *now = as3_strdup(any_String(value));
		if (is_dict(parent) && was != NULL && strcmp(was, now) != 0) {
			if (!child_unnamed(parent, was, object)) {
				Dict_delete(parent.u.p, was);
			}
			child_named(parent, now, object);
		}
		Dict_set(object.u.p, any_str(name), any_str(now));
		return;
	}
	if (is_dict(object) && text_set(object, name, value)) {
		return;
	}
	if ((avm1_everProperty && is_dict(object) && property_set(object, name, value)) || shown_set(object, name, value)) {
		return;
	}
	if (Avm1_anyCase && object.tag != ANY_T_UNDEF) {
		const char *other = respelled(NULL, object, name);
		if (other != name) {
			obj_set(object, other, value);
			return;
		}
	}
	if (is_dict(object)) {
		Dict_set(object.u.p, any_str(name), value);
		note_prop_write(object.u.p, name);
	} else if (is_xml_node(object)) {
		xml_node_set(object, name, value);
	} else if (object.tag == ANY_T_OBJ) {
		dyn_set_in(AS3_SCOPE_ALL, object, name, value);
	} else if (object.tag == ANY_T_CLASS) { /* Math.snap = function...: a class is an object */
		dyn_set(object, name, value);
	}
}

static bool obj_has(Any object, const char *name)
{
	if (name[0] == '_' && display_property(name) != NULL && display_of(object).tag == ANY_T_OBJ) {
		return true; /* with (clip) { _x = 5 }: a clip has its display properties */
	}
	int guard = 0;
	while (is_dict(object) && guard++ < 1000) {
		if (Dict_has(object.u.p, name)) {
			return true;
		}
		object = dict_proto(object.u.p);
	}
	return object.tag == ANY_T_OBJ && dyn_has(object, any_str(name));
}

static Any var_get1(Avm1 *vm, const char *name)
{
	Any v = var_get_exact(vm, name);
	if (v.tag == ANY_T_UNDEF && Avm1_anyCase) {
		const char *other = respelled(vm, ANY_UNDEF, name);
		if (other != name) {
			return var_get_exact(vm, other);
		}
	}
	return v;
}

/* one name: the with objects in front of the scope first, then the scopes, then _global */
static Any var_get_exact(Avm1 *vm, const char *name)
{
	if (strcmp(name, "this") == 0) { /* `this` is not a property: the running frame's object */
		return vm->thisArg;
	}
	if (strcmp(name, "_global") == 0) { /* one object for every clip and function */
		return any_obj(vm->global);
	}
	if (strcmp(name, "_level0") == 0) { /* the first level is the root of the root clip */
		return var_get1(vm, "_root");
	}
	int guard = 0;
	for (Any o = any_obj(vm->scope); is_dict(o) && guard++ < 1000; o = dict_proto(o.u.p)) {
		Any target = Dict_gets(o.u.p, WITH);
		if (target.tag != ANY_T_UNDEF && obj_has(target, name)) {
			return obj_get(target, name);
		}
		if (display_property(name) && Dict_has(o.u.p, DISPLAY)) {
			return obj_get(o, name);
		}
		Any own;
		if (own_member(o.u.p, name, &own)) {
			return own;
		}
	}
	Any made;
	if (avm1_everProperty && property_variable(vm, name, &made)) {
		return made;
	}
	/* the global object ends every scope chain (Sound, Key, Object... are its properties) */
	return obj_get(any_obj(vm->global), name);
}

/* a path: a.b.c, /a/b, ../x (AS2 resolves these in GetVariable/SetVariable and property targets) */
static Any path_get(Avm1 *vm, const char *path)
{
	Any base = ANY_UNDEF;
	const char *p = path;
	if (*p == '/') {
		base = var_get1(vm, "_root");
		while (*p == '/') {
			p++;
		}
	} else {
		while (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == 0)) {
			base = base.tag == ANY_T_UNDEF ? var_get1(vm, "_parent") : obj_get(base, "_parent");
			p += p[2] == '/' ? 3 : 2;
			while (*p == '/') {
				p++;
			}
		}
	}
	while (*p) {
		const char *end = p;
		while (*end && *end != '.' && *end != '/') {
			end++;
		}
		if (end == p) {
			p++;
			continue;
		}
		char part[256];
		size_t n = (size_t)(end - p);
		if (n >= sizeof part) {
			n = sizeof part - 1;
		}
		memcpy(part, p, n);
		part[n] = 0;
		base = base.tag == ANY_T_UNDEF ? var_get1(vm, part) : obj_get(base, part);
		p = *end ? end + 1 : end;
	}
	return base;
}

static Any var_get(Avm1 *vm, const char *name)
{
	if (vm->prof != NULL) {
		Avm1Prof *p = vm->prof;
		if (p->currentIdx != UINT32_MAX) {
			p->bodies[p->currentIdx].varGets++;
		}
	}
	return (strchr(name, '.') != NULL || strchr(name, '/') != NULL || strncmp(name, "../", 3) == 0)
		? path_get(vm, name) : var_get1(vm, name);
}

/* one name: where it already is (a with object or a scope), else the top scope */
static void var_set1(Avm1 *vm, const char *name, Any value)
{
	if (Avm1_anyCase) {
		name = respelled(vm, ANY_UNDEF, name);
	}
	int guard = 0;
	for (Any o = any_obj(vm->scope); is_dict(o) && guard++ < 1000; o = dict_proto(o.u.p)) {
		Any target = Dict_gets(o.u.p, WITH);
		if (target.tag != ANY_T_UNDEF && obj_has(target, name)) {
			obj_set(target, name, value);
			return;
		}
		/* SetVariable creates unqualified names on the enclosing target.
		   DefineLocal still writes into the current activation. */
		if (Dict_has(o.u.p, "@childlist")) {
			obj_set(o, name, value);
			return;
		}
		if (Dict_has(o.u.p, name)) {
			Dict_set(o.u.p, any_str(name), value);
			note_prop_write(o.u.p, name);
			return;
		}
	}
	Dict_set(vm->scope, any_str(name), value);
	note_prop_write(vm->scope, name);
}

static void var_set(Avm1 *vm, const char *name, Any value)
{
	const char *dot = strrchr(name, '.');
	const char *slash = strrchr(name, '/');
	const char *last = dot != NULL && (slash == NULL || dot > slash) ? dot : slash;
	if (last == NULL) {
		var_set1(vm, name, value);
		return;
	}
	char parent[256];
	size_t n = (size_t)(last - name);
	if (n >= sizeof parent) {
		n = sizeof parent - 1;
	}
	memcpy(parent, name, n);
	parent[n] = 0;
	Any object = path_get(vm, parent);
	if (object.tag == ANY_T_OBJ) {
		obj_set(object, last + 1, value);
	}
}

/* an AS2 object whose __proto__ is Object.prototype's */
static Any object_construct(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg, (void)argc, (void)args;
	As3Dict *o = Dict_new();
	Dict_set(o, any_str(PROTO), any_obj(vm->objectProto));
	return any_obj(o);
}

/* a movie clip, a button or a field as text is its path, "_level0.name" (as in the expected output of Shumway's samedepth.swf and
   symbolclass.swf) */
static Any object_toString(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	if (timeline_of(thisArg) != NULL || (display_of(thisArg).tag == ANY_T_OBJ && obj_get(thisArg, "_parent").tag == ANY_T_OBJ)) {
		return any_str(target_path(thisArg));
	}
	return any_str("[object Object]");
}

static Any object_valueOf(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return thisArg;
}

static Any object_watch(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	const char *name = argc > 0 ? any_to_str(args[0]) : NULL;
	if (!is_dict(thisArg) || name == NULL || argc < 2 || !is_function(args[1])) {
		return any_bool(false);
	}
	As3List *was = watch_of(thisArg, name);
	Any props = Dict_gets(thisArg.u.p, PROPS);
	if (was == NULL && is_dict(props) && Dict_has(props.u.p, name)) {
		return any_bool(false); /* a member of addProperty: Flash does not watch those either */
	}
	Any value = was != NULL ? LIST_AT(was, WATCH_VALUE) : Dict_gets(thisArg.u.p, name);
	if (!is_dict(props)) {
		props = any_obj(Dict_new());
		Dict_set(thisArg.u.p, any_str(PROPS), props);
	}
	Any p[WATCH_SIZE] = {ANY_NULL, ANY_NULL, any_raw(vm), value, args[1], argc > 2 ? args[2] : ANY_UNDEF};
	Dict_set(props.u.p, any_str(name), any_obj(List_of(WATCH_SIZE, p)));
	Dict_delete(thisArg.u.p, name);
	avm1_everProperty = true;
	return any_bool(true);
}

static Any object_unwatch(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	const char *name = argc > 0 ? any_to_str(args[0]) : NULL;
	As3List *p = name != NULL ? watch_of(thisArg, name) : NULL;
	if (p == NULL) {
		return any_bool(false);
	}
	Dict_delete(Dict_gets(thisArg.u.p, PROPS).u.p, name);
	Dict_set(thisArg.u.p, any_str(name), LIST_AT(p, WATCH_VALUE));
	return any_bool(true);
}

static Any object_hasOwn(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	const char *n = argc > 0 ? any_to_str(args[0]) : NULL;
	bool has = false;
	if (n != NULL && is_dict(thisArg)) {
		has = Dict_has(thisArg.u.p, n);
	} else if (n != NULL && thisArg.tag == ANY_T_OBJ) {
		has = dyn_has(thisArg, any_str(n));
	}
	return any_bool(has);
}

/* a native (engine) function: a dict with a C function the VM calls */
static Any make_native(const char *name, Avm1Native fn)
{
	Avm1Func *f = as3_alloc(sizeof *f);
	memset(f, 0, sizeof *f);
	f->nativeFn = fn;
	f->name = name;
	f->isNative = true;
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(FN_SLOT), any_raw(f));
	Dict_set(d, any_str("name"), any_str(name));
	return any_obj(d);
}

static bool keyRead; /* Avm1Movie_hears */

/* Key.isDown(code): the platform says whether that key is down */
static Any key_isDown(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	keyRead = true;
	if (argc < 1 || vm->keyDown == NULL) {
		return any_bool(false);
	}
	return any_bool(vm->keyDown((uint32_t)any_to_num(args[0])));
}

static Any mouse_hide(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	if (thisArg.tag == ANY_T_OBJ) {
		Dict_set(thisArg.u.p, any_str("@hidden"), any_bool(true));
	}
	return ANY_UNDEF;
}

static Any mouse_show(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	if (thisArg.tag == ANY_T_OBJ) {
		Dict_set(thisArg.u.p, any_str("@hidden"), any_bool(false));
	}
	return ANY_UNDEF;
}

/* the global functions */
static Any global_parseInt(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	if (argc < 1) {
		return any_num(NAN);
	}
	int32_t radix = argc > 1 ? (int32_t)AS3_INT(any_to_num(args[1])) : 0;
	return any_num(parseIntRadix(any_String(args[0]), radix));
}

static Any global_isNaN(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	Number n = argc > 0 ? any_to_num(args[0]) : NAN;
	return any_bool(isnan(n));
}

static Any global_ASSetPropFlags(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any broadcaster_initialize(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any broadcaster_broadcast(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any broadcaster_add(Avm1 *vm, Any thisArg, int argc, const Any *args);
static Any broadcaster_remove(Avm1 *vm, Any thisArg, int argc, const Any *args);

static Any global_trace(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	if (argc > 0) {
		as3_trace(any_String(args[0]));
	}
	return ANY_UNDEF;
}

/* AS2 Sound: its methods over the platform's Avm1Sound hooks (NULL ones are ignored) */
static Any sound_ctor(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	if (thisArg.tag == ANY_T_OBJ) {
		Dict_set(thisArg.u.p, any_str("@soundId"), any_num(-1));
		Dict_set(thisArg.u.p, any_str("@voice"), any_num(-1));
		Dict_set(thisArg.u.p, any_str("@volume"), any_num(100));
		Dict_set(thisArg.u.p, any_str("@pan"), any_num(0));
	}
	return ANY_UNDEF;
}

static Any sound_attach(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || argc < 1 || vm->sound == NULL || vm->sound->load == NULL) {
		return ANY_UNDEF;
	}
	const char *n = any_to_str(args[0]);
	int id = n != NULL ? sound_of(vm, n, 0) : -1;
	Dict_set(thisArg.u.p, any_str("@soundId"), any_num(id));
	Dict_set(thisArg.u.p, any_str("@length"), id >= 0 ? any_num(vm->sound->length != NULL ? vm->sound->length(id) : 0) : ANY_UNDEF);
	return ANY_UNDEF;
}

static void remove_active_sound(Avm1 *vm, Any snd)
{
	if (vm->activeSounds == NULL || snd.tag != ANY_T_OBJ) {
		return;
	}
	As3List *list = vm->activeSounds;
	for (uint32_t i = 0; i < list->length; i++) {
		Any item = LIST_AT(list, i);
		if (item.tag == ANY_T_OBJ && item.u.p == snd.u.p) {
			uint32_t last = list->length - 1;
			if (i != last) {
				List_set(list, (int32_t)i, LIST_AT(list, last));
			}
			List_setLength(list, last, ANY_UNDEF);
			return;
		}
	}
}

static Any sound_start(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || vm->sound == NULL || vm->sound->play == NULL) {
		return ANY_UNDEF;
	}
	int id = (int)any_to_num(Dict_gets(thisArg.u.p, "@soundId"));
	if (id < 0) {
		return ANY_UNDEF;
	}
	Number rawOffset = argc > 0 ? any_to_num(args[0]) : 0;
	Number offsetMs = (!isnan(rawOffset) && rawOffset > 0) ? rawOffset * 1000.0 : 0;
	int loops = argc > 1 ? (int)any_to_num(args[1]) : 1;
	if (loops < 1) {
		loops = 1;
	}
	Number volume = any_to_num(Dict_gets(thisArg.u.p, "@volume"));
	Number pan = any_to_num(Dict_gets(thisArg.u.p, "@pan"));
	int voice = vm->sound->play(id, offsetMs, loops, volume, pan);
	Dict_set(thisArg.u.p, any_str("@voice"), any_num(voice));
	/* ADAPTATION: a sound that got no voice counts as ended at once, so a game that waits for its end goes on */
	Dict_set(thisArg.u.p, any_str("@ended"), any_bool(voice < 0));
	if (voice >= 0 && vm->activeSounds != NULL) {
		bool found = false;
		for (uint32_t i = 0; i < vm->activeSounds->length; i++) {
			Any item = LIST_AT(vm->activeSounds, i);
			if (item.tag == ANY_T_OBJ && item.u.p == thisArg.u.p) {
				found = true;
				break;
			}
		}
		if (!found) {
			List_push(vm->activeSounds, thisArg);
		}
	}
	return ANY_UNDEF;
}

static Any sound_stop(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	if (thisArg.tag != ANY_T_OBJ || vm->sound == NULL || vm->sound->stop == NULL) {
		return ANY_UNDEF;
	}
	int voice = (int)any_to_num(Dict_gets(thisArg.u.p, "@voice"));
	if (voice >= 0) {
		vm->sound->stop(voice);
		Dict_set(thisArg.u.p, any_str("@voice"), any_num(-1));
	}
	remove_active_sound(vm, thisArg);
	return ANY_UNDEF;
}

/* StopSounds (stopAllSounds()): every sound of the movie, without an onSoundComplete */
static void stop_all_sounds(Avm1 *vm)
{
	As3List *list = vm->activeSounds;
	for (uint32_t i = 0; list != NULL && i < list->length; i++) {
		Any item = LIST_AT(list, i);
		if (item.tag == ANY_T_OBJ) {
			Dict_set(item.u.p, any_str("@voice"), any_num(-1));
		}
	}
	if (list != NULL) {
		List_setLength(list, 0, ANY_UNDEF);
	}
	if (vm->sound != NULL && vm->sound->stop != NULL) {
		vm->sound->stop(AVM1_ALL_VOICES);
	}
}

static Any sound_setVolume(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || argc < 1) {
		return ANY_UNDEF;
	}
	Number v = any_to_num(args[0]);
	v = v < 0 ? 0 : v > 100 ? 100 : v;
	Dict_set(thisArg.u.p, any_str("@volume"), any_num(v));
	int voice = (int)any_to_num(Dict_gets(thisArg.u.p, "@voice"));
	if (voice >= 0 && vm->sound != NULL && vm->sound->setVolume != NULL) {
		vm->sound->setVolume(voice, v);
	}
	return ANY_UNDEF;
}

static Any sound_getVolume(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return thisArg.tag == ANY_T_OBJ ? Dict_gets(thisArg.u.p, "@volume") : any_num(0);
}

static Any sound_setPan(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || argc < 1) {
		return ANY_UNDEF;
	}
	Number p = any_to_num(args[0]);
	p = p < -100 ? -100 : p > 100 ? 100 : p;
	Dict_set(thisArg.u.p, any_str("@pan"), any_num(p));
	int voice = (int)any_to_num(Dict_gets(thisArg.u.p, "@voice"));
	if (voice >= 0 && vm->sound != NULL && vm->sound->setPan != NULL) {
		vm->sound->setPan(voice, p);
	}
	return ANY_UNDEF;
}

static Any sound_getPan(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return thisArg.tag == ANY_T_OBJ ? Dict_gets(thisArg.u.p, "@pan") : any_num(0);
}

/* AS2 Color: the colour transform of a movie clip (Color.setTransform / setRGB), kept on the
   display object (DisplayObject.ownColorTransform / setOwnColorTransform: [rMul, gMul, bMul, aMul,
   rOff, gOff, bOff, aOff]). */
static Any color_display(Avm1 *vm, Any thisArg)
{
	if (thisArg.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any target = Dict_gets(thisArg.u.p, "@colorTarget");
	if (target.tag == ANY_T_STR && target.u.s != NULL) {
		target = var_get(vm, target.u.s);
	}
	if (is_dict(target)) {
		Any disp = display_of(target);
		if (disp.tag == ANY_T_OBJ) {
			return disp;
		}
	}
	return target.tag == ANY_T_OBJ && !is_dict(target) ? target : ANY_UNDEF;
}

static Number color_input(Any o, const char *key, Number def)
{
	Any v = is_dict(o) ? obj_get(o, key) : ANY_UNDEF;
	if (v.tag == ANY_T_UNDEF || v.tag == ANY_T_NULL) {
		return def;
	}
	Number n = any_to_num(v);
	return isnan(n) ? def : n;
}

static Any color_ctor(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	if (thisArg.tag == ANY_T_OBJ) {
		Dict_set(thisArg.u.p, any_str("@colorTarget"), argc > 0 ? args[0] : ANY_UNDEF);
	}
	return ANY_UNDEF;
}

/* the display object's eight colour transform numbers: RGB/alpha multipliers and RGB/alpha offsets. */
static bool color_read(Avm1 *vm, Any thisArg, Number v[8])
{
	Any disp = color_display(vm, thisArg);
	if (disp.tag != ANY_T_OBJ) {
		return false;
	}
	Any cur = dyn_callv(disp, "ownColorTransform", 0, NULL);
	if (cur.tag != ANY_T_OBJ || !as3_is_list_class(((As3Object *)cur.u.p)->klass) || ((As3List *)cur.u.p)->length < 8) {
		return false;
	}
	for (int i = 0; i < 8; i++) {
		v[i] = List_getNum(cur.u.p, i);
	}
	return true;
}

static bool color_apply(Avm1 *vm, Any thisArg, const Number v[8])
{
	Any disp = color_display(vm, thisArg);
	if (disp.tag != ANY_T_OBJ) {
		return false;
	}
	As3List *arr = List_new();
	for (int i = 0; i < 8; i++) {
		List_push(arr, any_num(v[i]));
	}
	Any arg = any_obj(arr);
	Any unused = dyn_callv(disp, "setOwnColorTransform", 1, &arg);
	(void)unused;
	Any target = Dict_gets(thisArg.u.p, "@colorTarget");
	taken_by_script(target.tag == ANY_T_STR && target.u.s != NULL ? var_get(vm, target.u.s) : target);
	return true;
}

static Any color_setTransform(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (argc < 1) {
		return ANY_UNDEF;
	}
	/* a term the object does not name keeps the clip's value */
	static const char *const terms[8] = {"ra", "ga", "ba", "aa", "rb", "gb", "bb", "ab"};
	Number v[8] = {1, 1, 1, 1, 0, 0, 0, 0};
	color_read(vm, thisArg, v);
	for (int i = 0; i < 8; i++) {
		Number unit = i < 4 ? 100 : 1;
		v[i] = color_input(args[0], terms[i], v[i] * unit) / unit;
	}
	color_apply(vm, thisArg, v);
	return ANY_UNDEF;
}

static Any color_getTransform(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(PROTO), any_obj(vm->objectProto));
	Number v[8] = {1, 1, 1, 1, 0, 0, 0, 0};
	color_read(vm, thisArg, v);
	Dict_set(d, any_str("ra"), any_num(v[0] * 100));
	Dict_set(d, any_str("ga"), any_num(v[1] * 100));
	Dict_set(d, any_str("ba"), any_num(v[2] * 100));
	Dict_set(d, any_str("aa"), any_num(v[3] * 100));
	Dict_set(d, any_str("rb"), any_num(v[4]));
	Dict_set(d, any_str("gb"), any_num(v[5]));
	Dict_set(d, any_str("bb"), any_num(v[6]));
	Dict_set(d, any_str("ab"), any_num(v[7]));
	return any_obj(d);
}

static Any color_setRGB(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (argc < 1) {
		return ANY_UNDEF;
	}
	uint32_t c = (uint32_t)any_to_num(args[0]) & 0xFFFFFFu;
	Number v[8] = {0, 0, 0, 1, (Number)((c >> 16) & 255), (Number)((c >> 8) & 255), (Number)(c & 255), 0};
	Number cur[8];
	if (color_read(vm, thisArg, cur)) {
		v[3] = cur[3]; /* setRGB changes the RGB terms only: keep the clip's alpha terms */
		v[7] = cur[7];
	}
	color_apply(vm, thisArg, v);
	return ANY_UNDEF;
}

static Any color_getRGB(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	Number v[8] = {1, 1, 1, 1, 0, 0, 0, 0};
	color_read(vm, thisArg, v);
	Number ro = v[4], go = v[5], bo = v[6];
	int r = ro < 0 ? 0 : ro > 255 ? 255 : (int)(ro + 0.5);
	int g = go < 0 ? 0 : go > 255 ? 255 : (int)(go + 0.5);
	int b = bo < 0 ? 0 : bo > 255 ? 255 : (int)(bo + 0.5);
	return any_num((Number)((r << 16) | (g << 8) | b));
}

static void call_handler(Avm1 *vm, Any clip, const char *name);
static Any flash_call(const char *name, int argc, const Any *args); /* avm1_flash.inc */
#include "avm1_host.inc"

Any Avm1_nativeFunction(const char *name, Any (*fn)(Avm1 *vm, Any thisArg, int argc, const Any *args))
{
	return make_native(name, fn);
}

Avm1 *Avm1_new(void)
{
	Avm1 *vm = as3_alloc(sizeof *vm);
	as3_dict_to_primitive = avm1_to_primitive;
	as3_dict_call = avm1_dict_call;
	as3_saved_form = avm1_saved_form;
	as3_num_text = avm1_num_str;
	AS3_STORE_WB(As3List *, vm->stack, List_new());
	/* Widen out of compact int16 mode and reserve 64 slots once so frame slices reuse it. */
	List_push(vm->stack, any_str(""));
	List_setLength(vm->stack, 64, any_bool(false));
	List_setLength(vm->stack, 0, ANY_UNDEF);
	vm->stackBase = 0;
	vm->poolCache = NULL;
	AS3_STORE_WB(As3Dict *, vm->scope, Dict_new());
	vm->registerCount = 4;
	AS3_STORE_WB(Any *, vm->registers, as3_alloc(sizeof(Any) * 4));
	for (int i = 0; i < 4; i++) {
		vm->registers[i] = ANY_UNDEF;
	}
	vm->steps = 0;
	memset(vm->initOwn, 0, sizeof vm->initOwn);
	vm->initDone = vm->initOwn;
	vm->loads = NULL;
	vm->loadCount = 0;
	vm->from = NULL;
	memset(&vm->own, 0, sizeof vm->own);
	vm->code = NULL;
	vm->at = vm->length = 0;
	vm->thisArg = ANY_UNDEF;
	vm->baseClip = ANY_UNDEF;
	vm->pressedClip = vm->overClip = ANY_UNDEF;
	vm->returnValue = ANY_UNDEF;
	vm->arguments = NULL;
	vm->constantPool = NULL;
	vm->returned = false;
	vm->depth = 0;
	vm->movie = NULL;
	vm->movieCount = 0;
	vm->program = NULL;
	vm->compiledSteps = 0;
	vm->interpSteps = 0;
	vm->everWith = false;
	vm->protoHasEnterFrame = false;
	vm->advanceVisits = 0;
	vm->mathClass = NULL;
	vm->prof = NULL;
	vm->library = NULL;
	vm->librarySize = 0;
	vm->symbols = NULL;
	vm->symbolCount = 0;
	vm->buttons = NULL;
	vm->buttonCount = 0;
	vm->textVars = NULL;
	vm->textVarCount = 0;
	AS3_STORE_WB(As3List *, vm->boundTexts, List_new());
	AS3_STORE_WB(As3List *, vm->actionQueue, List_new());
	AS3_STORE_WB(As3List *, vm->initQueue, List_new());
	AS3_STORE_WB(As3List *, vm->kidsQueue, List_new());
	vm->drainingKids = false;
	vm->drainingInits = false;
	vm->queueGoto = false;
	vm->drainingQueue = false;
	vm->keyDown = NULL;
	vm->picture = NULL;
	vm->soon = NULL;
	vm->soonTold = NULL;
	vm->soonAge = 0;
	vm->renewSoon = NULL;
	vm->soonVisited = NULL;
	vm->soonDirty = false;
	vm->classes = NULL;
	vm->movieBytes = 1; /* a complete in-memory fixture without a file */
	vm->fsCommand = NULL;
	AS3_STORE_WB(As3Dict *, vm->global, Dict_new());
	/* Object.prototype: the root of every AS2 object, and the Object constructor in _global */
	AS3_STORE_WB(As3Dict *, vm->objectProto, Dict_new());
	vm->clipProto = NULL;
	Dict_set(vm->objectProto, any_str("toString"), make_native("toString", object_toString));
	Dict_set(vm->objectProto, any_str("valueOf"), make_native("valueOf", object_valueOf));
	Dict_set(vm->objectProto, any_str("hasOwnProperty"), make_native("hasOwnProperty", object_hasOwn));
	Dict_set(vm->objectProto, any_str("addProperty"), make_native("addProperty", object_addProperty));
	Dict_set(vm->objectProto, any_str("watch"), make_native("watch", object_watch));
	Dict_set(vm->objectProto, any_str("unwatch"), make_native("unwatch", object_unwatch));
	Any objectCtor = make_native("Object", object_construct);
	Dict_set(vm->objectProto, any_str("constructor"), objectCtor);
	Dict_set(objectCtor.u.p, any_str("registerClass"), make_native("registerClass", object_registerClass));
	dyn_set(objectCtor, "prototype", any_obj(vm->objectProto));
	Dict_set(vm->global, any_str("Object"), objectCtor);
	/* the AS2 input classes */
	As3Dict *key = Dict_new();
	Dict_set(key, any_str("isDown"), make_native("isDown", key_isDown));
	Dict_set(key, any_str("LEFT"), any_num(37));
	Dict_set(key, any_str("UP"), any_num(38));
	Dict_set(key, any_str("RIGHT"), any_num(39));
	Dict_set(key, any_str("DOWN"), any_num(40));
	Dict_set(key, any_str("SPACE"), any_num(32));
	Dict_set(key, any_str("ENTER"), any_num(13));
	Dict_set(key, any_str("SHIFT"), any_num(16));
	Dict_set(key, any_str("CONTROL"), any_num(17));
	Dict_set(key, any_str("ESCAPE"), any_num(27));
	Dict_set(key, any_str(PROTO), any_obj(vm->objectProto));
	Dict_set(vm->global, any_str("Key"), any_obj(key));
	As3Dict *mouse = Dict_new();
	Dict_set(mouse, any_str("hide"), make_native("hide", mouse_hide));
	Dict_set(mouse, any_str("show"), make_native("show", mouse_show));
	Dict_set(mouse, any_str(PROTO), any_obj(vm->objectProto));
	Dict_set(vm->global, any_str("Mouse"), any_obj(mouse));
	host_objects(vm);
	/* AS2 Sound: a constructor whose prototype has the methods */
	vm->sound = NULL;
	AS3_STORE_WB(As3List *, vm->activeSounds, List_new());
	AS3_STORE_WB(As3Dict *, vm->soundProto, Dict_new());
	Dict_set(vm->soundProto, any_str("attachSound"), make_native("attachSound", sound_attach));
	Dict_set(vm->soundProto, any_str("start"), make_native("start", sound_start));
	Dict_set(vm->soundProto, any_str("stop"), make_native("stop", sound_stop));
	Dict_set(vm->soundProto, any_str("setVolume"), make_native("setVolume", sound_setVolume));
	Dict_set(vm->soundProto, any_str("getVolume"), make_native("getVolume", sound_getVolume));
	Dict_set(vm->soundProto, any_str("setPan"), make_native("setPan", sound_setPan));
	Dict_set(vm->soundProto, any_str("getPan"), make_native("getPan", sound_getPan));
	Any soundCtor = make_native("Sound", sound_ctor);
	Dict_set(vm->soundProto, any_str("constructor"), soundCtor);
	dyn_set(soundCtor, "prototype", any_obj(vm->soundProto));
	Dict_set(vm->global, any_str("Sound"), soundCtor);
	/* AS2 Color: the colour transform of a clip (intro films and the castle's shading use it) */
	AS3_STORE_WB(As3Dict *, vm->colorProto, Dict_new());
	Dict_set(vm->colorProto, any_str("setTransform"), make_native("setTransform", color_setTransform));
	Dict_set(vm->colorProto, any_str("getTransform"), make_native("getTransform", color_getTransform));
	Dict_set(vm->colorProto, any_str("setRGB"), make_native("setRGB", color_setRGB));
	Dict_set(vm->colorProto, any_str("getRGB"), make_native("getRGB", color_getRGB));
	Any colorCtor = make_native("Color", color_ctor);
	Dict_set(vm->colorProto, any_str("constructor"), colorCtor);
	dyn_set(colorCtor, "prototype", any_obj(vm->colorProto));
	Dict_set(vm->global, any_str("Color"), colorCtor);
	/* the built-in classes and global functions of the movie */
	{
		static const char *const classes[] = {"Math", "String", "Number", "Boolean", "Array", "SharedObject", "Date"};
		for (unsigned i = 0; i < sizeof classes / sizeof classes[0]; i++) {
			const As3Class *k = as3_class_named(classes[i]);
			if (k == NULL) {
				k = as3_builtin_class(classes[i]); /* the C runtime's own (String, Array...) */
			}
			if (k != NULL) {
				Dict_set(vm->global, any_str(classes[i]), any_class((void *)k));
			}
		}
	}
	Dict_set(vm->global, any_str("parseInt"), make_native("parseInt", global_parseInt));
	host_globals(vm);
	flash_globals(vm);
	xml_globals(vm);
	Dict_set(vm->global, any_str("isNaN"), make_native("isNaN", global_isNaN));
	Dict_set(vm->global, any_str("ASSetPropFlags"), make_native("ASSetPropFlags", global_ASSetPropFlags));
	As3Dict *broadcaster = Dict_new();
	Dict_set(broadcaster, any_str("initialize"), make_native("initialize", broadcaster_initialize));
	Dict_set(broadcaster, any_str("broadcastMessage"), make_native("broadcastMessage", broadcaster_broadcast));
	Dict_set(broadcaster, any_str("addListener"), make_native("addListener", broadcaster_add));
	Dict_set(broadcaster, any_str("removeListener"), make_native("removeListener", broadcaster_remove));
	Dict_set(broadcaster, any_str(PROTO), any_obj(vm->objectProto));
	Dict_set(vm->global, any_str("AsBroadcaster"), any_obj(broadcaster));
	Dict_set(vm->global, any_str("trace"), make_native("trace", global_trace));
	Dict_set(vm->global, any_str("NaN"), any_num(NAN));
	Dict_set(vm->global, any_str("Infinity"), any_num(INFINITY));
	/* the math functions (the translator inlines the calls; as a value they are as3_math_fn)
	   and String.fromCharCode */
	Any math = Dict_gets(vm->global, "Math");
	if (math.tag == ANY_T_CLASS) {
		vm->mathClass = math.u.p;
		static const char *const funcs[] = {"abs", "max", "min", "floor", "ceil", "round", "random", "sqrt",
			"pow", "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "exp", "log"};
		for (unsigned i = 0; i < sizeof funcs / sizeof funcs[0]; i++) {
			dyn_set(math, funcs[i], as3_math_fn(funcs[i]));
		}
		dyn_set(math, "PI", any_num(3.141592653589793));
		dyn_set(math, "E", any_num(2.718281828459045));
		dyn_set(math, "LN10", any_num(2.302585092994046));
		dyn_set(math, "LN2", any_num(0.6931471805599453));
		dyn_set(math, "LOG10E", any_num(0.4342944819032518));
		dyn_set(math, "LOG2E", any_num(1.4426950408889634));
		dyn_set(math, "SQRT1_2", any_num(0.7071067811865476));
		dyn_set(math, "SQRT2", any_num(1.4142135623730951));
	}
	Any numberClass = Dict_gets(vm->global, "Number");
	if (numberClass.tag == ANY_T_CLASS) { /* Number's constants (AS2 reads them off the class) */
		dyn_set(numberClass, "MAX_VALUE", any_num(1.7976931348623157e308));
		dyn_set(numberClass, "MIN_VALUE", any_num(5e-324));
		dyn_set(numberClass, "NaN", any_num(NAN));
		dyn_set(numberClass, "POSITIVE_INFINITY", any_num(INFINITY));
		dyn_set(numberClass, "NEGATIVE_INFINITY", any_num(-INFINITY));
	}
	Any stringClass = Dict_gets(vm->global, "String");
	if (stringClass.tag == ANY_T_CLASS) {
		dyn_set(stringClass, "fromCharCode", as3_fromCharCode_value());
	}
	return vm;
}

Any Avm1_top(Avm1 *vm)
{
	return vm->stack->length > vm->stackBase ? LIST_AT(vm->stack, vm->stack->length - 1) : ANY_UNDEF;
}

/* ---- reading the bytecode -------------------------------------------------------------------- */

static const char *const PROPERTY_NAMES[] = {
	"_x", "_y", "_xscale", "_yscale", "_currentframe", "_totalframes", "_alpha", "_visible",
	"_width", "_height", "_rotation", "_target", "_framesloaded", "_name", "_droptarget", "_url",
	"_highquality", "_focusrect", "_quality", "_soundbuftime", "_xmouse", "_ymouse"
};

/* the object a property action names: a path (this slice: a variable) or the object itself */
static Any target_of(Avm1 *vm, Any v, Any current)
{
	if (v.tag == ANY_T_STR && v.u.s && !v.u.s[0]) {
		return current;
	}
	return v.tag == ANY_T_STR ? var_get(vm, v.u.s) : v;
}

Any Avm1_loadProperty(Avm1 *vm, Any current, Any target, Any index)
{
	int i = AS3_INT(any_to_num(index));
	return i >= 0 && i < (int)(sizeof PROPERTY_NAMES / sizeof PROPERTY_NAMES[0])
		? obj_get(target_of(vm, target, current), PROPERTY_NAMES[i]) : ANY_UNDEF;
}

void Avm1_storeProperty(Avm1 *vm, Any current, Any target, Any index, Any value)
{
	int i = AS3_INT(any_to_num(index));
	if (i >= 0 && i < (int)(sizeof PROPERTY_NAMES / sizeof PROPERTY_NAMES[0])) {
		obj_set(target_of(vm, target, current), PROPERTY_NAMES[i], value);
	}
}

/* StringExtract (Flash 4's substring): the first letter is 1; a count below 0: to the end */
Any Avm1_extract(Any s, Any index, Any count)
{
	const char *str = Avm1_as1Str(s);
	const int32_t idx = AS3_INT(Avm1_as1Num(index)), len = as3_strlen(str);
	int32_t cnt = AS3_INT(Avm1_as1Num(count)), start = idx >= 1 ? idx - 1 : 0;
	if (start > len) {
		start = len;
	}
	if (cnt < 0 || cnt > len - start) {
		cnt = len - start;
	}
	return any_str(as3_str_substr(str, start, cnt));
}

Any Avm1_less_slow(Any a, Any b)
{
	return any_bool(a.tag == ANY_T_STR && b.tag == ANY_T_STR
		? as3_str_compare(a.u.s, b.u.s) < 0 : Avm1_as1Num(a) < Avm1_as1Num(b));
}

/* Do the last n strings of a constant pool go on after the length its action says (5 Minutes to Kill: Flash reads on)? Not when what
   follows is no text: the loaders of some hacked games cut theirs on purpose (tools/avm1/bytecode.py _whole_pool is the same) */
static bool whole_pool(const Avm1 *vm, uint32_t at, int n)
{
	for (; at < vm->length && n > 0; at++) {
		const uint8_t c = vm->code[at];
		if (c == 0) {
			n--;
		} else if (c < 32 && c != 9 && c != 10 && c != 13) {
			return false;
		}
	}
	return n == 0;
}

static bool do_push(Avm1 *vm, uint32_t end)
{
	const unsigned char *code = vm->code;
	while (vm->at < end) {
		uint8_t kind = code[vm->at++];
		switch (kind) {
		case 0: { /* a String, NUL ended */
			const char *s = (const char *)code + vm->at;
			const char *nul = memchr(s, 0, end - vm->at);
			if (nul == NULL) {
				return false;
			}
			vm->at = (uint32_t)(nul - (const char *)code) + 1;
			push(vm, any_str(s));
			break;
		}
		case 1: { /* Float, 4 bytes */
			if (vm->at + 4 > end) {
				return false;
			}
			push(vm, Avm1_pushNumber(code + vm->at, false));
			vm->at += 4;
			break;
		}
		case 2: push(vm, ANY_NULL); break;
		case 3: push(vm, ANY_UNDEF); break;
		case 4: /* Register */
			if (vm->at >= end) {
				return false;
			}
			if (code[vm->at] >= vm->registerCount) {
				return false; /* outside this activation */
			}
			push(vm, vm->registers[code[vm->at++]]);
			break;
		case 5: /* Boolean */
			if (vm->at >= end) {
				return false;
			}
			push(vm, any_bool(code[vm->at++] != 0));
			break;
		case 6: { /* Double: two 32-bit words, the high one first */
			if (vm->at + 8 > end) {
				return false;
			}
			push(vm, Avm1_pushNumber(code + vm->at, true));
			vm->at += 8;
			break;
		}
		case 7: { /* Int */
			if (vm->at + 4 > end) {
				return false;
			}
			const int32_t v = (int32_t)as3_load4(code + vm->at);
			vm->at += 4;
			push(vm, any_num(v));
			break;
		}
		case 8: case 9: { /* Constant8 / Constant16: the frame's pool */
			uint32_t index;
			if (kind == 8) {
				if (vm->at >= end) {
					return false;
				}
				index = code[vm->at++];
			} else {
				if (vm->at + 2 > end) {
					return false;
				}
				index = rd16(code + vm->at);
				vm->at += 2;
			}
			push(vm, vm->constantPool != NULL && index < vm->constantPool->length
				? List_get(vm->constantPool, (int32_t)index) : ANY_UNDEF);
			break;
		}
		default:
			return false;
		}
	}
	return true;
}

/* ---- functions ------------------------------------------------------------------------------- */

static const Avm1Body *find_body(const Avm1Program *program, const unsigned char *code, uint32_t length)
{
	if (program == NULL || program->bodies == NULL || program->bodyCount == 0) {
		return NULL;
	}
	uintptr_t off = (uintptr_t)code - (uintptr_t)program->source;
	if (off >= program->length || length > program->length - off) {
		return NULL;
	}
	uint32_t target = (uint32_t)off;
	uint32_t lo = 0, hi = program->bodyCount;
	while (lo < hi) {
		uint32_t mid = lo + (hi - lo) / 2;
		const Avm1Body *b = &program->bodies[mid];
		if (b->offset < target || (b->offset == target && b->length < length)) {
			lo = mid + 1;
		} else if (b->offset > target || b->length > length) {
			hi = mid;
		} else {
			return b;
		}
	}
	return NULL;
}

static inline Avm1Func *func_of(Any v)
{
	if (!is_dict(v)) {
		return NULL;
	}
	As3Dict *d = v.u.p;
	if (d->length > 0 && d->keys[0] != NULL && d->keys[0][0] == '@' &&
		d->keys[0][1] == 'f' && d->keys[0][2] == 'n' && d->keys[0][3] == 0 &&
		d->values[0].tag == ANY_T_RAW) {
		return (Avm1Func *)d->values[0].u.p;
	}
	Any raw = Dict_gets(d, FN_SLOT);
	return raw.tag == ANY_T_RAW ? (Avm1Func *)raw.u.p : NULL;
}

/* the clip a bare gotoAndStop, stop, play or _x of the running code acts on. Not `this`: a handler that the root gave
   a button moves the root (Flash 6 on; in a Flash 5 movie it is the clip the function is called on) */
static Any base_clip(const Avm1 *vm)
{
	return is_dict(vm->baseClip) ? vm->baseClip : vm->thisArg;
}

/* a function object: its code, the scope and registers it captured, its params
   (name, register pairs: register 0 = a local variable) */
static Any make_function(Avm1 *vm, const unsigned char *code, uint32_t length, Any scope, const Any *regs,
	const Avm1Param *staticParams, int staticParamCount, As3List *params, int flags, int regCount,
	As3List *pool, const char *name, const Avm1Body *body)
{
	Avm1Func *f = as3_alloc(sizeof *f);
	f->nativeFn = NULL;
	f->isNative = false;
	f->code = code;
	f->length = length;
	AS3_STORE_WB_ANY(f->scope, scope);
	AS3_STORE_WB_ANY(f->baseClip, vm != NULL ? base_clip(vm) : ANY_UNDEF);
	for (int i = 0; i < 4; i++) {
		AS3_STORE_WB_ANY(f->regs[i], regs != NULL ? regs[i] : ANY_UNDEF);
	}
	f->staticParams = staticParams;
	f->staticParamCount = staticParamCount;
	AS3_STORE_WB(As3List *, f->params, params);
	AS3_STORE_WB(As3List *, f->pool, pool);
	f->name = name;
	f->flags = flags;
	f->regCount = regCount;
	f->body = body != NULL ? body : (vm != NULL ? find_body(vm->program, code, length) : NULL);
	f->noLocalScope = (f->body != NULL && (f->body->flags & 1) != 0);
	f->noArguments = (f->body != NULL && (f->body->flags & 2) != 0);
	f->usesSuper = -1;
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(FN_SLOT), any_raw(f));
	As3Dict *proto = Dict_new(); /* every function has a prototype object (new C() takes it) */
	Dict_set(d, any_str("prototype"), any_obj(proto));
	Dict_set(proto, any_str("constructor"), any_obj(d));
	if (name != NULL) {
		Dict_set(d, any_str("name"), any_str(name));
	}
	return any_obj(d);
}

static bool is_function(Any v)
{
	return func_of(v) != NULL;
}

/* ---- super ----------------------------------------------------------------------------------------------------
   AS2's super (Ruffle core/src/avm1/object/super_object.rs): an object for one call, that holds the call's this and
   the prototype the running function was found on (its home). super(args) runs home.__constructor__ (Extends set it
   to the superclass), super.m(args) the m found above home; both with the same this. The function they run gets
   its own home one prototype up, so a chain of three classes walks up and does not loop. */
static bool call_value(Avm1 *vm, Any fn, Any thisArg, int argc, const Any *args, Any *out);
static const char SUPER_THIS[] = "@superThis";
static const char SUPER_HOME[] = "@superHome";

static bool is_super(Any v)
{
	return is_dict(v) && Dict_has(v.u.p, SUPER_HOME);
}

/* the prototype in this's chain that holds fn itself (not as __constructor__), else this.__proto__ */
static Any find_home(Any thisArg, Any fn)
{
	Any first = obj_get(thisArg, PROTO), p = first;
	for (int i = 0; i < 64 && is_dict(p); i++) {
		const As3Dict *d = p.u.p;
		for (uint32_t k = 0; k < d->length; k++) {
			if (d->keys[k] != NULL && d->values[k].tag == ANY_T_OBJ && d->values[k].u.p == fn.u.p &&
				strcmp(d->keys[k], "__constructor__") != 0) {
				return p;
			}
		}
		p = Dict_gets(p.u.p, PROTO);
	}
	return first;
}

static Any make_super(Any thisArg, Any home)
{
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(PROTO), obj_get(home, PROTO));
	Dict_set(d, any_str(SUPER_THIS), thisArg);
	Dict_set(d, any_str(SUPER_HOME), home);
	return any_obj(d);
}

static bool func_uses_super(Avm1Func *f)
{
	if (f->usesSuper < 0) {
		bool uses = false;
		for (uint32_t i = 0; f->code != NULL && i + 5 <= f->length && !uses; i++) {
			uses = f->code[i] == 's' && memcmp(f->code + i, "super", 5) == 0;
		}
		for (uint32_t i = 0; !uses && f->pool != NULL && i < f->pool->length; i++) {
			Any v = List_get(f->pool, (int32_t)i);
			uses = v.tag == ANY_T_STR && v.u.s != NULL && strcmp(v.u.s, "super") == 0;
		}
		f->usesSuper = uses ? 1 : 0;
	}
	return f->usesSuper > 0;
}

/* super(args), or super.name(args) when name is a method name: the call on a super object */
static bool call_super(Avm1 *vm, Any super, const char *name, int argc, const Any *args, Any *out)
{
	Any home = Dict_gets(super.u.p, SUPER_HOME), thisArg = Dict_gets(super.u.p, SUPER_THIS);
	Any fn = ANY_UNDEF, owner = ANY_UNDEF;
	if (name == NULL || name[0] == 0) {
		fn = obj_get(home, "__constructor__");
		owner = obj_get(home, PROTO);
	} else {
		for (Any p = obj_get(home, PROTO); is_dict(p); p = Dict_gets(p.u.p, PROTO)) {
			Any v;
			uint32_t hint = 0;
			if (Dict_tryGet(p.u.p, name, &v, &hint)) {
				fn = v;
				owner = p;
				break;
			}
		}
	}
	if (func_of(fn) == NULL) {
		*out = ANY_UNDEF;
		return true;
	}
	AS3_STORE_WB_ANY(vm->superHome, owner);
	return call_value(vm, fn, thisArg, argc, args, out);
}

static bool run_to(Avm1 *vm, uint32_t stop, bool part, bool *returned);
/* run what vm->code is (a compiled body, or its actions) as a script of its own: an error that nobody catches ends it and is told, and
   the player goes on, as in Flash (@avm1_uncaught). The caller puts its own frame back */
static bool run_guarded(Avm1 *vm, const Avm1Body *body, bool *returned)
{
	int depth = vm->depth, blockDepth = vm->blockDepth;
	As3Dict *blockClip = vm->blockClip;
	Avm1Loaded *from = vm->from;
	Avm1 *running = activeVm;
	bool inits = vm->drainingInits, queue = vm->drainingQueue, gotos = vm->queueGoto;
	As3Try t;
	as3_try_enter(&t);
	if (setjmp(t.jb) == 0) {
		bool ok;
		if (body != NULL) {
			Any targetClip = base_clip(vm);
			ok = body->fn(vm, &targetClip, vm->scope, returned);
		} else {
			ok = run_to(vm, vm->length, false, returned);
		}
		as3_try_leave();
		return ok;
	}
	static int told;
	if (told++ < 20) { /* (one that comes every frame fills no log) */
		const char *text = any_String(t.error);
		fprintf(stderr, "avm1: uncaught error: %s\n", text);
		if (as3_problemHook != NULL) {
			as3_problemHook("script", text);
		}
	}
	vm->depth = depth;
	vm->blockDepth = blockDepth;
	AS3_STORE_WB(As3Dict *, vm->blockClip, blockClip);
	movie_enter(vm, from);
	activeVm = running;
	vm->drainingInits = inits;
	vm->drainingQueue = queue;
	vm->queueGoto = gotos;
	vm->superHome = ANY_UNDEF;
	vm->returnValue = ANY_UNDEF;
	*returned = true;
	return true;
}

static bool call_func(Avm1 *vm, Avm1Func *f, Any fn, Any thisArg, int argc, const Any *args, Any *out)
{
	*out = ANY_UNDEF;
	Any home = vm->superHome; /* set by call_super for this call only */
	vm->superHome = ANY_UNDEF;
	if (f == NULL) {
		return true; /* not callable: Flash pushes undefined */
	}
	if (f->isNative) { /* a native (engine) function: the clip methods... */
		Avm1 *savedVm = activeVm;
		activeVm = vm;
		*out = f->nativeFn(vm, thisArg, argc, args);
		activeVm = savedVm;
		return true;
	}
	if (vm->depth >= AVM1_MAX_DEPTH) {
		return false;
	}
	if ((f->params != NULL && !as3_is_list_class(((As3Object *)f->params)->klass)) ||
		(f->staticParamCount > 0 && f->staticParams == NULL)) {
		return false;
	}
	/* the caller's frame */
	uint32_t savedBase = vm->stackBase;
	uint32_t savedLen = vm->stack->length;
	As3Dict *savedScope = vm->scope;
	Any savedThis = vm->thisArg, *savedRegs = vm->registers;
	int savedCount = vm->registerCount;
	As3List *savedArgs = vm->arguments, *savedPool = vm->constantPool;
	const unsigned char *savedCode = vm->code;
	uint32_t savedAt = vm->at, savedLength = vm->length;
	Any savedReturn = vm->returnValue;
	bool savedReturned = vm->returned;

	/* the new one: a local scope over the captured one */
	vm->depth++;
	vm->stackBase = savedLen;
	int flags = f->flags;
	As3Dict *local = NULL;
	if (!f->noLocalScope) {
		local = Dict_new();
		Dict_set(local, any_str(PROTO), f->scope);
		/* the this keyword: the caller's when this/suppress this is asked (Ruffle function.rs:351) */
		Dict_set(local, any_str("this"), (flags & 3) ? savedThis : thisArg);
		AS3_STORE_WB(As3Dict *, vm->scope, local);
	} else {
		AS3_STORE_WB(As3Dict *, vm->scope, is_dict(f->scope) ? f->scope.u.p : savedScope);
	}
	AS3_STORE_WB_ANY(vm->thisArg, thisArg);
	Any savedClip = vm->baseClip;
	bool gone = !is_dict(f->baseClip) || Dict_gets(f->baseClip.u.p, "@alive").tag == ANY_T_UNDEF;
	bool flash5 = Avm1_swfVersion > 0 && Avm1_swfVersion < 6;
	AS3_STORE_WB_ANY(vm->baseClip, gone || (flash5 && timeline_of(thisArg) != NULL) ? thisArg : f->baseClip);
	As3List *argument = NULL;
	if (!f->noArguments && ((flags & 8) == 0 || (flags & 4))) {
		argument = List_new();
		/* A function may return its arguments or use arguments.callee to
		   copy nested data. Preserve the function object, not just its body. */
		if (fn.tag == ANY_T_OBJ) { /* not dyn_set: its table of all Arrays with properties got an entry for every call, and had
			32 000 of them in Super Mario 63: two blocks of 256 KB that a full heap had no room for (2026-12-22) */
			AS3_STORE_WB(void *, argument->callee, fn.u.p);
		}
		for (int i = 0; i < argc; i++) {
			List_push(argument, args[i]);
		}
	}
	AS3_STORE_WB(As3List *, vm->arguments, argument);
	AS3_STORE_WB(As3List *, vm->constantPool, f->pool);
	/* registers: a DefineFunction runs on the caller's (the global set); a DefineFunction2 has
	   its own, undefined, then preloaded in Ruffle's order (function.rs:360-384) */
	int regCount = f->regCount;
	/* Register zero is separate from the numbered locals. Keep the four
	   baseline registers for the packed function metadata. */
	int newCount = regCount < 0 ? savedCount : regCount < 4 ? 4 : regCount + 1;
	Any regBuf[32];
	bool regsOnHeap = newCount > 32;
	Any *regs = regsOnHeap ? as3_alloc(sizeof(Any) * (size_t)newCount) : regBuf;
	if (regCount < 0) {
		if (regsOnHeap) {
			for (int i = 0; i < newCount; i++) {
				AS3_STORE_WB_ANY(regs[i], savedRegs[i]);
			}
		} else {
			for (int i = 0; i < newCount; i++) {
				regs[i] = savedRegs[i];
			}
		}
	} else {
		for (int i = 0; i < newCount; i++) {
			regs[i] = ANY_UNDEF;
		}
	}
	vm->registerCount = newCount;
	if (regsOnHeap) {
		AS3_STORE_WB(Any *, vm->registers, regs);
	} else {
		vm->registers = regs;
	}
	Any owner = (flags & (64 | 128)) ? f->scope : ANY_UNDEF;
	for (int i = 0; i < 64 && is_dict(owner) && !Dict_has(owner.u.p, "_root"); i++) {
		owner = dict_proto(owner.u.p);
	}
	int r = 1;
	if (flags & 1) {
		if (regsOnHeap) {
			AS3_STORE_WB_ANY(regs[r], thisArg);
		} else {
			regs[r] = thisArg;
		}
		r++;
	}
	if (flags & 4) {
		Any argObj = any_obj(argument);
		if (regsOnHeap) {
			AS3_STORE_WB_ANY(regs[r], argObj);
		} else {
			regs[r] = argObj;
		}
		r++;
	}
	if (flags & 16) { /* PreloadSuper */
		if (home.tag == ANY_T_UNDEF) {
			home = find_home(thisArg, fn);
		}
		Any sup = make_super(thisArg, home);
		if (r < vm->registerCount) {
			if (regsOnHeap) {
				AS3_STORE_WB_ANY(regs[r], sup);
			} else {
				regs[r] = sup;
			}
		}
		r++;
	} else if (local != NULL && (flags & 32) == 0 && func_uses_super(f)) {
		/* super as a variable: a DefineFunction, or a DefineFunction2 that neither preloads nor suppresses it */
		if (home.tag == ANY_T_UNDEF) {
			home = find_home(thisArg, fn);
		}
		Dict_set(local, any_str("super"), make_super(thisArg, home));
	}
	if ((flags & 64) && r < vm->registerCount) {
		static uint32_t rootHint = 0;
		Any rv;
		if (!is_dict(owner) || !Dict_tryGet(owner.u.p, "_root", &rv, &rootHint)) {
			rv = obj_get(owner, "_root");
		}
		if (regsOnHeap) {
			AS3_STORE_WB_ANY(regs[r], rv);
		} else {
			regs[r] = rv;
		}
		r++;
	}
	if ((flags & 128) && r < vm->registerCount) {
		static uint32_t parentHint = 0;
		Any pv;
		if (!is_dict(owner) || !Dict_tryGet(owner.u.p, "_parent", &pv, &parentHint)) {
			pv = obj_get(owner, "_parent");
		}
		if (regsOnHeap) {
			AS3_STORE_WB_ANY(regs[r], pv);
		} else {
			regs[r] = pv;
		}
		r++;
	}
	if ((flags & 256) && r < vm->registerCount) {
		Any gObj = any_obj(vm->global);
		if (regsOnHeap) {
			AS3_STORE_WB_ANY(regs[r], gObj);
		} else {
			regs[r] = gObj;
		}
	}
	/* Named parameters use register zero. */
	if (f->staticParams != NULL) {
		for (int i = 0; i < f->staticParamCount; i++) {
			int reg = f->staticParams[i].reg;
			Any v = i < argc ? args[i] : ANY_UNDEF;
			if (reg > 0 && reg < vm->registerCount) {
				if (regsOnHeap) {
					AS3_STORE_WB_ANY(regs[reg], v);
				} else {
					regs[reg] = v;
				}
			} else if (local != NULL && f->staticParams[i].name != NULL) {
				Dict_set(local, any_str(f->staticParams[i].name), v);
			}
		}
	} else if (f->params != NULL) {
		As3List *params = f->params;
		for (int i = 0; i < (int)params->length / 2; i++) {
			Any pn = List_get(params, i * 2);
			int reg = (int)any_to_num(List_get(params, i * 2 + 1));
			Any v = i < argc ? args[i] : ANY_UNDEF;
			if (reg > 0 && reg < vm->registerCount) {
				if (regsOnHeap) {
					AS3_STORE_WB_ANY(regs[reg], v);
				} else {
					regs[reg] = v;
				}
			} else if (local != NULL && pn.tag != ANY_T_UNDEF) {
				Dict_set(local, any_str(name_of(pn)), v);
			}
		}
	}
	if (local != NULL && (flags & 4) == 0 && (flags & 8) == 0) {
		Dict_set(local, any_str("arguments"), any_obj(argument));
	}
	vm->code = f->code;
	vm->length = f->length;
	vm->at = 0;
	vm->returned = false;
	vm->returnValue = ANY_UNDEF;
	bool ok;
	Avm1 *savedVm = activeVm;
	activeVm = vm;
	const Avm1Body *body = vm->program != NULL ? f->body : NULL;
	if (vm->prof != NULL) {
		Avm1Prof *prof = vm->prof;
		uint32_t prevIdx = prof->currentIdx;
		uint64_t prevChildUs = prof->childUs, prevChildAlloc = prof->childAlloc;
		uint32_t idx = prof_find_or_add(prof, vm->code, vm->length, f->name);
		prof->currentIdx = idx;
		prof->childUs = 0;
		prof->childAlloc = 0;
		uint64_t t0 = as3_gc_now_us ? as3_gc_now_us() : 0;
		size_t a0 = as3_allocated;
		uint32_t s0 = vm->steps, cs0 = vm->compiledSteps;
		if (body != NULL) {
			Any targetClip = base_clip(vm);
			bool ret = false;
			ok = body->fn(vm, &targetClip, vm->scope, &ret);
			if (!ok) {
				fprintf(stderr, "avm1: stopped at %lu of %lu\n", (unsigned long)vm->at, (unsigned long)vm->length);
			}
			vm->returned = ret;
		} else {
			ok = Avm1_run(vm, vm->code, vm->length);
		}
		uint64_t dt = (as3_gc_now_us ? as3_gc_now_us() : 0) - t0;
		uint64_t da = as3_allocated >= a0 ? (uint64_t)(as3_allocated - a0) : 0;
		if (idx != UINT32_MAX) {
			Avm1BodyStat *b = &prof->bodies[idx];
			b->calls++;
			b->exclusiveUs += dt > prof->childUs ? dt - prof->childUs : 0;
			b->allocBytes += da > prof->childAlloc ? da - prof->childAlloc : 0;
			b->steps += vm->steps - s0;
			b->compiledSteps += vm->compiledSteps - cs0;
			if (body != NULL) {
				b->isCompiled = true;
			}
		}
		prof->currentIdx = prevIdx;
		prof->childUs = prevChildUs + dt;
		prof->childAlloc = prevChildAlloc + da;
	} else if (as3_tryTop == NULL) { /* called by the player, not by a script */
		bool ret = false;
		ok = run_guarded(vm, body, &ret);
		vm->returned = ret;
	} else if (body != NULL) {
		Any targetClip = base_clip(vm);
		bool ret = false;
		ok = body->fn(vm, &targetClip, vm->scope, &ret);
		if (!ok) {
			fprintf(stderr, "avm1: stopped at %lu of %lu\n", (unsigned long)vm->at, (unsigned long)vm->length);
		}
		vm->returned = ret;
	} else {
		ok = Avm1_run(vm, vm->code, vm->length);
	}
	*out = vm->returnValue;
	activeVm = savedVm;

	/* back to the caller */
	if (vm->stack->length > savedLen) {
		List_setLength(vm->stack, savedLen, ANY_UNDEF);
	}
	vm->stackBase = savedBase;
	AS3_STORE_WB(As3Dict *, vm->scope, savedScope);
	AS3_STORE_WB_ANY(vm->thisArg, savedThis);
	AS3_STORE_WB_ANY(vm->baseClip, savedClip);
	/* savedRegs can be a heap block even when savedCount is small: the four
	   registers Avm1_new allocates. The barrier is a no-op for a caller's
	   stack buffer, so it always runs here. */
	AS3_STORE_WB(Any *, vm->registers, savedRegs);
	vm->registerCount = savedCount;
	AS3_STORE_WB(As3List *, vm->arguments, savedArgs);
	AS3_STORE_WB(As3List *, vm->constantPool, savedPool);
	vm->code = savedCode;
	vm->at = savedAt;
	vm->length = savedLength;
	AS3_STORE_WB_ANY(vm->returnValue, savedReturn);
	vm->returned = savedReturned;
	vm->depth--;
	drain_inits(vm);
	drain_actions(vm);
	return ok;
}

/* runs the function in a child frame: false when its code could not run (an
   opcode not translated yet); *out is its return value */
static bool call_value(Avm1 *vm, Any fn, Any thisArg, int argc, const Any *args, Any *out)
{
	Avm1Func *f = func_of(fn);
	if (f == NULL) {
		*out = ANY_UNDEF;
		return true;
	}
	return call_func(vm, f, fn, thisArg, argc, args, out);
}

/* as3rt.h as3_dict_call */
static bool avm1_dict_call(Any fn, Any thisArg, int argc, const Any *args, Any *out)
{
	if (activeVm == NULL || func_of(fn) == NULL) {
		return false;
	}
	call_value(activeVm, fn, thisArg, argc, args, out);
	return true;
}

/* ---- running --------------------------------------------------------------------------------- */

Any Avm1_pushNumber(const unsigned char *p, bool wide)
{
	if (!wide) {
		const uint32_t word = as3_load4(p);
		float value;
		memcpy(&value, &word, sizeof value);
		return any_num(value);
	}
	const uint64_t bits = (uint64_t)as3_load4(p) << 32 | as3_load4(p + 4); /* (its two halves are the other way round) */
	double value;
	memcpy(&value, &bits, sizeof value);
	return any_num(value);
}

static bool pop_args(Avm1 *vm, int argc, Any *small, Any **argsOut)
{
	if (argc < 0 || (uint32_t)argc > vm->stack->length - vm->stackBase) {
		return false;
	}
	Any *args = argc > 8 ? as3_alloc(sizeof(Any) * (size_t)argc) : argc ? small : NULL;
	for (int i = 0; i < argc; i++) {
		args[i] = pop(vm); /* the top first: the bytecode pushes the last argument first */
	}
	*argsOut = args;
	return true;
}

bool Avm1_callFunctionArgs(Avm1 *vm, const char *name, int argc, const Any *args, Any *out)
{
	if (name[0] == 's' && strcmp(name, "super") == 0) {
		Any sup = var_get(vm, name);
		if (is_super(sup)) {
			return call_super(vm, sup, NULL, argc, args, out); /* super(args) */
		}
	}
	/* AS1/AS2: calling a function that does not exist "fails silently" and the script goes on (Flash MX: The Definitive
	   Guide, Function Call Operator; 9.6 Function Availability). SM63 relies on it: e.g. a GoldCoin with bounce calls
	   bouncefunction() on frame 1, missing there, and the frame's next DoAction block makes it. */
	/* A method invoked by name must receive the target clip, not
	   the activation dictionary of the enclosing function. */
	Any receiver = any_obj(vm->scope);
	for (int i = 0; i < 64 && is_dict(receiver) && !Dict_has(receiver.u.p, "@childlist"); i++) {
		receiver = Dict_gets(receiver.u.p, PROTO);
	}
	if (!is_dict(receiver)) {
		receiver = any_obj(vm->scope);
	}
	return call_value(vm, var_get(vm, name), receiver, argc, args, out);
}

/* Function.call(this, a, b) and Function.apply(this, [a, b]) of the function `object`; false: it is neither.
   mx.utils.Delegate, by which most games of 2004 and later set their button handlers, is made of apply */
static bool function_method(Avm1 *vm, Any object, const char *name, int argc, const Any *args, Any *out, bool *ok)
{
	bool apply = strcmp(name, "apply") == 0;
	if ((!apply && strcmp(name, "call") != 0) || !is_function(object)) {
		return false;
	}
	Any self = argc > 0 ? args[0] : ANY_UNDEF;
	if (!apply) {
		*ok = call_value(vm, object, self, argc > 0 ? argc - 1 : 0, args + 1, out);
		return true;
	}
	As3List *l = argc > 1 && args[1].tag == ANY_T_OBJ && as3_is_list_class(((const As3Object *)args[1].u.p)->klass) ? args[1].u.p : NULL;
	*ok = call_value(vm, object, self, l != NULL ? (int)List_length(l) : 0, l != NULL ? List_anys(l) : NULL, out);
	return true;
}

bool Avm1_callMethodArgs(Avm1 *vm, Any object, const char *name, int argc, const Any *args, Any *out)
{
	if (object.tag == ANY_T_NULL || object.tag == ANY_T_UNDEF) {
		*out = ANY_UNDEF; /* Flash: the call is skipped */
		return true;
	}
	if (is_super(object)) { /* super.name(args); an empty or undefined name is super(args) */
		bool ctor = name == NULL || name[0] == 0 || strcmp(name, "undefined") == 0 || strcmp(name, "null") == 0;
		return call_super(vm, object, ctor ? NULL : name, argc, args, out);
	}
	if (object.tag == ANY_T_CLASS && object.u.p == vm->mathClass && avm1_call_math(name, argc, args, out)) {
		return true;
	}
	Any fn = obj_get(object, name);
	Avm1Func *f = func_of(fn);
	if (f == NULL) {
		if (Avm1_anyCase && fn.tag == ANY_T_UNDEF) {
			name = respelled(NULL, object, name); /* the player's own method: getbytesloaded() */
		}
		bool ok;
		if (function_method(vm, object, name, argc, args, out, &ok)) {
			return ok;
		}
		if (avm1_everText && is_dict(object)) {
			Any tf = Dict_gets(object.u.p, "@text");
			if (tf.tag == ANY_T_OBJ && text_method(tf, name, argc, args, out)) { /* a TextField method (setTextFormat...): this is it */
				return true;
			}
		}
		if (!flash_method(object, name, argc, args, out)) {
			*out = dyn_callv(object, name, argc, args); /* an engine method (Array.push...), else undefined */
		}
		return true;
	}
	if (f->isNative) {
		Avm1 *savedVm = activeVm;
		activeVm = vm;
		*out = f->nativeFn(vm, object, argc, args);
		activeVm = savedVm;
		return true;
	}
	if (!call_func(vm, f, fn, object, argc, args, out)) {
		fprintf(stderr, "avm1: CallMethod %s: the call failed\n", name);
		return false;
	}
	return true;
}


/* what `new` gives: the object, or the ActionScript 3 one that a player's own class made (avm1_flash.inc) */
static Any made_by(Any ctor, As3Dict *object, Any result)
{
	const Avm1Func *f = func_of(ctor);
	return f != NULL && f->isNative && result.tag == ANY_T_OBJ && !is_dict(result) ? result : any_obj(object);
}

bool Avm1_newObjectArgs(Avm1 *vm, const char *name, int argc, const Any *args, Any *out)
{
	Any ctor = var_get(vm, name);
	if (ctor.tag == ANY_T_CLASS) { /* a built-in class: new Array(...), new String(...) */
		if (as3_is_list_class(ctor.u.p)) { /* new Array(2) is a length, new Array(1, 2) two items */
			As3List *l = List_new();
			if (argc == 1 && args[0].tag == ANY_T_NUM) {
				List_setLength(l, (uint32_t)any_to_num(args[0]), ANY_UNDEF);
			} else {
				for (int i = 0; i < argc; i++) {
					List_push(l, args[i]);
				}
			}
			*out = any_obj(l);
			return true;
		}
		*out = as3_newv(ctor.u.p, argc, args);
		return true;
	}
	if (!is_function(ctor)) {
		*out = ANY_UNDEF;
		return true;
	}
	As3Dict *object = Dict_new();
	Any proto = obj_get(ctor, "prototype");
	if (proto.tag == ANY_T_OBJ) {
		Dict_set(object, any_str(PROTO), proto);
	}
	Any result;
	if (!call_value(vm, ctor, any_obj(object), argc, args, &result)) {
		return false;
	}
	*out = made_by(ctor, object, result); /* a bytecode constructor's return value is ignored */
	return true;
}

bool Avm1_newMethodArgs(Avm1 *vm, Any receiver, Any method, int argc, const Any *args, Any *out)
{
	const char *n = name_of(method);
	Any ctor = method.tag == ANY_T_UNDEF || n[0] == 0 ? receiver : obj_get(receiver, n);
	if (ctor.tag == ANY_T_CLASS) {
		if (as3_is_list_class(ctor.u.p)) {
			As3List *l = List_new();
			if (argc == 1 && args[0].tag == ANY_T_NUM) {
				List_setLength(l, (uint32_t)any_to_num(args[0]), ANY_UNDEF);
			} else {
				for (int i = 0; i < argc; i++) {
					List_push(l, args[i]);
				}
			}
			*out = any_obj(l);
			return true;
		}
		*out = as3_newv(ctor.u.p, argc, args);
		return true;
	}
	if (!is_function(ctor)) {
		*out = ANY_UNDEF;
		return true;
	}
	As3Dict *object = Dict_new();
	Any proto = obj_get(ctor, "prototype");
	if (proto.tag == ANY_T_OBJ) {
		Dict_set(object, any_str(PROTO), proto);
	}
	Any result;
	if (!call_value(vm, ctor, any_obj(object), argc, args, &result)) {
		return false;
	}
	*out = made_by(ctor, object, result);
	return true;
}

bool Avm1_callFunction(Avm1 *vm)
{
	const char *n = name_of(pop(vm));
	int argc = (int)any_to_num(pop(vm));
	Any small[8], *args = NULL, result;
	if (!pop_args(vm, argc, small, &args) || !Avm1_callFunctionArgs(vm, n, argc, args, &result)) {
		return false;
	}
	push(vm, result);
	return true;
}

bool Avm1_callMethod(Avm1 *vm)
{
	const char *n = name_of(pop(vm));
	Any object = pop(vm);
	int argc = (int)any_to_num(pop(vm));
	Any small[8], *args = NULL, result;
	if (!pop_args(vm, argc, small, &args)) {
		fprintf(stderr, "avm1: CallMethod %s: argc %d, stack %u\n", n, argc, (unsigned)(vm->stack->length - vm->stackBase));
		return false;
	}
	if (!Avm1_callMethodArgs(vm, object, n, argc, args, &result)) {
		return false;
	}
	push(vm, result);
	return true;
}

/* Preserve AVM1 scope and prototype rules at the AS2C boundary. */
Any Avm1_takeOperand(Avm1 *vm)
{
	return pop(vm);
}

Any Avm1_loadMemberSlow(Any object, Any key)
{
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((const As3Object *)object.u.p)->klass)) {
		if (key.tag == ANY_T_NUM) {
			return List_get(object.u.p, AS3_INT(key.u.n));
		}
		return dyn_index_in(AS3_SCOPE_ALL, object, key);
	}
	return obj_get(object, name_of(key));
}

Any Avm1_loadVariable(Avm1 *vm, Any key)
{
	return var_get(vm, name_of(key));
}

void Avm1_storeMember(Any object, Any key, Any value)
{
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((const As3Object *)object.u.p)->klass)) {
		if (key.tag == ANY_T_NUM) {
			List_set(object.u.p, AS3_INT(key.u.n), value);
			return;
		}
		dyn_index_set_in(AS3_SCOPE_ALL, object, key, value);
		return;
	}
	obj_set(object, name_of(key), value);
}

void Avm1_storeVariable(Avm1 *vm, Any key, Any value)
{
	var_set(vm, name_of(key), value);
}

static inline bool dict_hint_get(const As3Dict *d, const char *name, Any *out, uint32_t *hint)
{
	uint32_t i = *hint;
	if (!d->weakKeys && i < d->length && d->keys[i] != NULL &&
		(d->keys[i] == name || strcmp(d->keys[i], name) == 0)) {
		*out = d->values[i];
		return true;
	}
	return Dict_tryGet(d, name, out, hint);
}

static inline bool dict_hint16_get(const As3Dict *d, const char *name, Any *out, uint32_t *hint, bool hi)
{
	uint32_t h = hi ? (*hint >> 16) : (*hint & 0xFFFFu);
	if (!d->weakKeys && h < d->length && d->keys[h] != NULL &&
		(d->keys[h] == name || strcmp(d->keys[h], name) == 0)) {
		*out = d->values[h];
		return true;
	}
	uint32_t slot = h;
	if (Dict_tryGet(d, name, out, &slot)) {
		if (slot <= 0xFFFFu) {
			if (hi) {
				*hint = (*hint & 0xFFFFu) | (slot << 16);
			} else {
				*hint = (*hint & 0xFFFF0000u) | slot;
			}
		}
		return true;
	}
	return false;
}

/* Pre-classified plain literal lookup: skips name_of, path, _, text, and XML checks. */
Any Avm1_getMemberPlainSlow(Any object, const char *name, uint32_t *hint)
{
	if (activeProf != NULL && activeProf->currentIdx != UINT32_MAX) {
		activeProf->bodies[activeProf->currentIdx].memberGets++;
	}
	Any time;
	if (is_dict(object) && sound_time(object.u.p, name, &time)) {
		return time;
	}
	if (is_dict(object)) {
		As3Dict *d = object.u.p;
		Any own;
		if (dict_hint16_get(d, name, &own, hint, false)) {
			return own;
		}
		Any cur = dict_proto(d);
		int guard = 0;
		while (is_dict(cur) && guard++ < 1000) {
			As3Dict *pd = cur.u.p;
			if (dict_hint16_get(pd, name, &own, hint, true)) {
				return own;
			}
			cur = dict_proto(pd);
		}
		if (text_get(object, name, &own) || (avm1_everProperty && property_get(object, name, &own)) || shown_get(object, name, &own)) {
			return own;
		}
		if (Avm1_anyCase) {
			return obj_get(object, name);
		}
		if (cur.tag == ANY_T_OBJ) {
			return dyn_get_in(AS3_SCOPE_ALL, cur, name);
		}
		return ANY_UNDEF;
	}
	if (object.tag == ANY_T_OBJ && ((const As3Object *)object.u.p)->klass == &As3List_class &&
		name[0] == 'l' && strcmp(name, "length") == 0) {
		return any_num(List_length(object.u.p));
	}
	return Avm1_loadMember(object, any_str(name));
}

bool Avm1_callMethodPlainSlow(Avm1 *vm, Any object, const char *name, int argc, const Any *args, Any *out, uint32_t *hint)
{
	if (activeProf != NULL && activeProf->currentIdx != UINT32_MAX) {
		activeProf->bodies[activeProf->currentIdx].memberGets++;
	}
	if (object.tag == ANY_T_NULL || object.tag == ANY_T_UNDEF) {
		*out = ANY_UNDEF;
		return true;
	}
	if (object.tag == ANY_T_CLASS && object.u.p == vm->mathClass && avm1_call_math(name, argc, args, out)) {
		return true;
	}
	if (is_super(object) || object.tag == ANY_T_CLASS) { /* (a class: the movie's own Math.snap(...)) */
		return Avm1_callMethodArgs(vm, object, name, argc, args, out);
	}
	if (is_dict(object)) {
		As3Dict *d = object.u.p;
		Any fn = ANY_UNDEF;
		bool found = dict_hint16_get(d, name, &fn, hint, false);
		Any cur = ANY_UNDEF;
		if (!found) {
			cur = dict_proto(d);
			int guard = 0;
			while (is_dict(cur) && guard++ < 1000) {
				As3Dict *pd = cur.u.p;
				if (dict_hint16_get(pd, name, &fn, hint, true)) {
					found = true;
					break;
				}
				cur = dict_proto(pd);
			}
		}
		if (!found && Avm1_anyCase) {
			return Avm1_callMethodArgs(vm, object, name, argc, args, out);
		}
		Avm1Func *f = found ? func_of(fn) : NULL;
		if (f != NULL) {
			if (f->isNative) {
				Avm1 *savedVm = activeVm;
				activeVm = vm;
				*out = f->nativeFn(vm, object, argc, args);
				activeVm = savedVm;
				return true;
			}
			if (!call_func(vm, f, fn, object, argc, args, out)) {
				fprintf(stderr, "avm1: CallMethod %s: the call failed\n", name);
				return false;
			}
			return true;
		}
		if (avm1_everText) {
			Any tf = Dict_gets(d, "@text");
			if (tf.tag == ANY_T_OBJ && text_method(tf, name, argc, args, out)) {
				return true;
			}
		}
		bool ok;
		if (!found && function_method(vm, object, name, argc, args, out, &ok)) {
			return ok;
		}
		if (!found && cur.tag == ANY_T_OBJ) {
			*out = dyn_callv(cur, name, argc, args);
			return true;
		}
		*out = dyn_callv(object, name, argc, args);
		return true;
	}
	if (object.tag == ANY_T_OBJ && name[0] == 'c' && !strcmp(name, "callee") &&
		as3_is_list_class(((As3Object *)object.u.p)->klass)) {
		return Avm1_callMethodArgs(vm, object, name, argc, args, out);
	}
	if (!flash_method(object, name, argc, args, out)) {
		*out = dyn_callv(object, name, argc, args);
	}
	return true;
}

void Avm1_setMemberPlainSlow(Any object, const char *name, Any value, uint32_t *hint)
{
	if (is_dict(object)) {
		As3Dict *d = object.u.p;
		if (text_set(object, name, value) || (avm1_everProperty && property_set(object, name, value)) || shown_set(object, name, value)) {
			return;
		}
		if (Avm1_anyCase) {
			const char *other = respelled(NULL, object, name);
			if (other != name) {
				obj_set(object, other, value);
				return;
			}
		}
		Dict_setHint(d, name, value, hint);
		note_prop_write(d, name);
	} else if (object.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)object.u.p)->klass)) {
		dyn_index_set_in(AS3_SCOPE_ALL, object, any_str(name), value);
	} else if (is_xml_node(object)) {
		xml_node_set(object, name, value);
	} else if (object.tag == ANY_T_OBJ) {
		dyn_set_in(AS3_SCOPE_ALL, object, name, value);
	} else if (object.tag == ANY_T_CLASS) {
		dyn_set(object, name, value);
	}
}

Any Avm1_getMemberName(Any object, const char *name)
{
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)object.u.p)->klass)) {
		return dyn_index_in(AS3_SCOPE_ALL, object, any_str(name));
	}
	return obj_get(object, name);
}

void Avm1_setMemberName(Any object, const char *name, Any value)
{
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)object.u.p)->klass)) {
		dyn_index_set_in(AS3_SCOPE_ALL, object, any_str(name), value);
		return;
	}
	obj_set(object, name, value);
}

Any Avm1_getVarPlainSlow(Avm1 *vm, const char *name, uint32_t *hint)
{
	if (vm->prof != NULL) {
		Avm1Prof *p = vm->prof;
		if (p->currentIdx != UINT32_MAX) {
			p->bodies[p->currentIdx].varGets++;
		}
	}
	Any own;
	Any o;
	if (!vm->everWith) {
		if (dict_hint16_get(vm->scope, name, &own, hint, false)) {
			return own;
		}
		o = dict_proto(vm->scope);
	} else {
		o = any_obj(vm->scope);
	}
	int guard = 0;
	uint32_t scratch = *hint;
	for (; is_dict(o) && guard++ < 1000; o = dict_proto(o.u.p)) {
		As3Dict *d = o.u.p;
		if (vm->everWith) {
			Any target = Dict_gets(d, WITH);
			if (target.tag != ANY_T_UNDEF) {
				Any v = obj_get(target, name);
				if (v.tag != ANY_T_UNDEF) {
					return v;
				}
			}
		}
		if (dict_hint16_get(d, name, &own, o.u.p == vm->scope ? hint : &scratch, false)) {
			return own;
		}
	}
	if (dict_hint16_get(vm->global, name, &own, hint, true)) {
		return own;
	}
	for (o = dict_proto(vm->global), guard = 0; is_dict(o) && guard++ < 1000; o = dict_proto(o.u.p)) {
		if (dict_hint16_get(o.u.p, name, &own, &scratch, false)) {
			return own;
		}
	}
	if (avm1_everProperty && property_variable(vm, name, &own)) {
		return own;
	}
	return Avm1_anyCase ? var_get1(vm, name) : ANY_UNDEF;
}

void Avm1_setVarPlainSlow(Avm1 *vm, const char *name, Any value, uint32_t *hint)
{
	if (!vm->everWith) {
		As3Dict *sd = vm->scope;
		uint32_t i = *hint;
		if (!sd->weakKeys && i < sd->length && sd->keys[i] != NULL &&
			(sd->keys[i] == name || strcmp(sd->keys[i], name) == 0)) {
			AS3_STORE_WB_ANY(sd->values[i], value);
			note_prop_write(sd, name);
			return;
		}
	}
	if (Avm1_anyCase) {
		name = respelled(vm, ANY_UNDEF, name);
	}
	int guard = 0;
	for (Any o = any_obj(vm->scope); is_dict(o) && guard++ < 1000; o = dict_proto(o.u.p)) {
		As3Dict *d = o.u.p;
		if (vm->everWith) {
			Any target = Dict_gets(d, WITH);
			if (target.tag != ANY_T_UNDEF && obj_get(target, name).tag != ANY_T_UNDEF) {
				obj_set(target, name, value);
				return;
			}
		}
		if (Dict_has(d, "@childlist")) {
			Avm1_setMemberPlain(o, name, value, hint);
			return;
		}
		Any unused;
		if (dict_hint_get(d, name, &unused, hint)) {
			Dict_setHint(d, name, value, hint);
			note_prop_write(d, name);
			return;
		}
	}
	Dict_setHint(vm->scope, name, value, hint);
	note_prop_write(vm->scope, name);
}

Any Avm1_getVarName(Avm1 *vm, const char *name)
{
	return var_get(vm, name);
}

void Avm1_setVarName(Avm1 *vm, const char *name, Any value)
{
	var_set(vm, name, value);
}

Any Avm1_defineFunc(Avm1 *vm, const Avm1FuncDef *def)
{
	const unsigned char *code = vm->program != NULL ? vm->program->source + def->offset : NULL;
	Any fn = make_function(vm, code, def->length, any_obj(vm->scope), vm->registers,
		def->params, def->paramCount, NULL, def->flags, def->regCount,
		vm->constantPool, def->name, def->body);
	if (def->name != NULL && def->name[0] != 0) {
		obj_set(any_obj(vm->scope), def->name, fn);
		return ANY_UNDEF;
	}
	return fn;
}

void Avm1_setConstPool(Avm1 *vm, uint32_t poolId, const char *const *strings, int count)
{
	if (vm->poolCache == NULL) {
		AS3_STORE_WB(As3List *, vm->poolCache, List_new());
	}
	if (poolId >= vm->poolCache->length) {
		List_setLength(vm->poolCache, poolId + 1, ANY_UNDEF);
	}
	Any cached = LIST_AT(vm->poolCache, poolId);
	if (cached.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)cached.u.p)->klass)) {
		AS3_STORE_WB(As3List *, vm->constantPool, cached.u.p);
		return;
	}
	As3List *pool = List_new();
	for (int i = 0; i < count; i++) {
		List_push(pool, any_str(strings[i]));
	}
	List_set(vm->poolCache, (int32_t)poolId, any_obj(pool));
	AS3_STORE_WB(As3List *, vm->constantPool, pool);
}

void Avm1_push(Avm1 *vm, Any v)
{
	push(vm, v);
}

/* ActionWith's scope for the compiled bodies: the object first in the chain, the enclosing scope after it */
As3Dict *Avm1_withEnter(Avm1 *vm, Any object)
{
	As3Dict *saved = vm->scope;
	As3Dict *w = Dict_new();
	Dict_set(w, any_str(PROTO), any_obj(saved));
	Dict_set(w, any_str(WITH), object);
	AS3_STORE_WB(As3Dict *, vm->scope, w);
	vm->everWith = true;
	return saved;
}

void Avm1_withLeave(Avm1 *vm, As3Dict *saved)
{
	AS3_STORE_WB(As3Dict *, vm->scope, saved);
}

void Avm1_setTarget(Avm1 *vm, Any *targetClip, As3Dict *baseScope, Any target)
{
	AS3_STORE_WB(As3Dict *, vm->scope, baseScope);
	if (target.tag == ANY_T_STR && !target.u.s[0]) {
		*targetClip = base_clip(vm);
		return;
	}
	Any resolved = target_of(vm, target, *targetClip);
	if (is_dict(resolved) && Dict_has(resolved.u.p, "@children")) {
		*targetClip = resolved;
		AS3_STORE_WB(As3Dict *, vm->scope, resolved.u.p);
	} else {
		*targetClip = ANY_UNDEF;
	}
}

static int goto_frame(Avm1 *vm, Any *clip, Any v);

static void apply_goto(Avm1 *vm, Any targetClip, Avm1Timeline *t, int frame, bool play)
{
	if (t != NULL && frame > 0 && t->count > 0) {
		if (frame > t->count) {
			frame = t->count;
		}
		t->playing = play;
		if (play && t->count > 1) {
			activate_up(t);
		}
		if (frame != t->current) {
			t->current = frame;
			goto_run_frame(vm, targetClip, t);
		}
	}
}

void Avm1_gotoFrame(Avm1 *vm, Any targetClip, int frame, bool play)
{
	apply_goto(vm, targetClip, timeline_of(targetClip), frame, play);
}

void Avm1_gotoLabel(Avm1 *vm, Any targetClip, const char *label)
{
	Avm1Timeline *t = timeline_of(targetClip);
	apply_goto(vm, targetClip, t, t ? frame_of(t, any_str(label)) : 0, false);
}

void Avm1_gotoFrame2(Avm1 *vm, Any targetClip, Any arg, bool play, int bias)
{
	int frame = goto_frame(vm, &targetClip, arg);
	Avm1Timeline *t = timeline_of(targetClip);
	if (bias != 0 && frame > 0 && frame <= 65535) {
		frame += bias;
	}
	apply_goto(vm, targetClip, t, frame, play);
}

void Avm1_stepFrame(Avm1 *vm, Any targetClip, int delta)
{
	Avm1Timeline *t = timeline_of(targetClip);
	if (t == NULL) {
		return;
	}
	int frame = t->current + delta;
	if (frame < 1) {
		frame = 1;
	}
	apply_goto(vm, targetClip, t, frame, false);
}

void Avm1_setPlaying(Any targetClip, bool play)
{
	Avm1Timeline *t = timeline_of(targetClip);
	if (t != NULL) {
		timeline_set_playing(t, play);
	}
}

Any Avm1_initObject(Avm1 *vm, int count, const Any *pairs)
{
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(PROTO), any_obj(vm->objectProto));
	for (int i = 0; i < count; i++) {
		Any value = pairs[i * 2];
		const char *key = name_of(pairs[i * 2 + 1]);
		Dict_set(d, any_str(key), value);
		note_mouse_move(key);
	}
	return any_obj(d);
}

Any Avm1_initArray(int count, const Any *items)
{
	As3List *l = List_new();
	for (int i = 0; i < count; i++) {
		List_push(l, items[i]);
	}
	return any_obj(l);
}

Any Avm1_delete2(Avm1 *vm, const char *name)
{
	bool deleted = false;
	Any scope = any_obj(vm->scope);
	for (int i = 0; i < 1000 && is_dict(scope); i++) {
		if (Dict_has(scope.u.p, name)) {
			deleted = Dict_delete(scope.u.p, name);
			break;
		}
		scope = Dict_gets(scope.u.p, PROTO);
	}
	return any_bool(deleted);
}

void Avm1_defineLocal(Avm1 *vm, const char *name, Any value)
{
	Dict_set(vm->scope, any_str(name), value);
	note_prop_write(vm->scope, name);
}

void Avm1_defineLocal2(Avm1 *vm, const char *name)
{
	if (!Dict_has(vm->scope, name)) {
		Dict_set(vm->scope, any_str(name), ANY_UNDEF);
	}
}

Any Avm1_instanceOf(Any object, Any ctor)
{
	bool match = false;
	if (ctor.tag == ANY_T_CLASS && object.tag == ANY_T_OBJ) {
		match = as3_is(object.u.p, ctor.u.p);
	} else if (is_function(ctor)) {
		Any proto = obj_get(ctor, "prototype");
		for (int i = 0; i < 1000 && proto.tag == ANY_T_OBJ && is_dict(object); i++) {
			object = Dict_gets(object.u.p, PROTO);
			if (object.tag == ANY_T_OBJ && object.u.p == proto.u.p) {
				match = true;
				break;
			}
			/* an interface a class on the chain implements (ImplementsOp) */
			Any ifaces = is_dict(object) ? Dict_gets(object.u.p, "@interfaces") : ANY_UNDEF;
			if (ifaces.tag == ANY_T_OBJ && as3_is(ifaces.u.p, &As3List_class)) {
				As3List *l = ifaces.u.p;
				for (uint32_t k = 0; k < l->length && !match; k++) {
					Any it = List_get(l, k);
					match = it.tag == ANY_T_OBJ && it.u.p == ctor.u.p;
				}
				if (match) {
					break;
				}
			}
		}
	}
	return any_bool(match);
}

/* a movie clip (a sprite instance, the root or an empty clip) is "movieclip"; a button and a text
   field (createTextField or an edit text on the timeline: it carries "@text") stay "object" */
static bool is_movie_clip(Any v)
{
	return is_dict(v) && Dict_gets(v.u.p, CLIP_TIMELINE).tag == ANY_T_RAW &&
		Dict_gets(v.u.p, "@button").tag == ANY_T_UNDEF && Dict_gets(v.u.p, "@text").tag == ANY_T_UNDEF;
}

Any Avm1_typeOf(Any v)
{
	const char *t;
	switch (v.tag) {
	case ANY_T_NUM: t = "number"; break;
	case ANY_T_BOOL: t = "boolean"; break;
	case ANY_T_STR: t = "string"; break;
	case ANY_T_UNDEF: t = "undefined"; break;
	case ANY_T_OBJ: t = is_function(v) ? "function" : is_movie_clip(v) ? "movieclip" : "object"; break;
	default: t = "object"; break;
	}
	return any_str(t);
}

/* for (k in o) skips these: a member ASSetPropFlags hid (bit 1, kept in the object's DONT_ENUM marks), and by
   default the engine's own members (a built-in method, a prototype's constructor, a function's prototype)
   as Flash Player's are. ASSetPropFlags can show one of those again (Array.prototype.push). */
static bool enumerable(const As3Dict *d, const char *key, Any value)
{
	if (key == NULL || key[0] == '@' || strcmp(key, PROTO) == 0 || strcmp(key, "__constructor__") == 0) {
		return false;
	}
	if (key[0] == '_' && Dict_has(d, "@childlist")) { /* a clip's own properties are none of its members (@avm1_clip_forin) */
		static const char *const own[] = {"_parent", "_root", "_name", "_currentframe", "_totalframes", "_framesloaded", "_url", "_target",
			"_lockroot", "_droptarget", "_focusrect", "_quality", "_highquality", "_soundbuftime"};
		for (unsigned i = 0; i < sizeof own / sizeof *own; i++) {
			if (strcmp(key, own[i]) == 0) {
				return false;
			}
		}
	}
	Any marks = Dict_gets(d, DONT_ENUM);
	if (is_dict(marks) && Dict_has(marks.u.p, key)) {
		return !any_to_bool(Dict_gets(marks.u.p, key));
	}
	Avm1Func *f = func_of(value);
	if ((f != NULL && f->isNative) || as3_is_builtin_fn(value)) {
		return false;
	}
	if (strcmp(key, "constructor") == 0 && (func_of(value) != NULL || value.tag == ANY_T_CLASS)) {
		return false;
	}
	return !(strcmp(key, "prototype") == 0 && func_of(any_obj((As3Dict *)d)) != NULL);
}

/* what SharedObject writes of an AS2 value: plain copies of the objects and Arrays with their own members that for-in
   lists. A function is left out, a clip (and an object inside itself, which Flash writes as a reference) is undefined. */
static bool saved_copy(Any v, As3List *inside, Any *out)
{
	*out = v;
	if (v.tag == ANY_T_RAW || v.tag == ANY_T_CLASS || is_function(v) || as3_is_builtin_fn(v)) {
		return false;
	}
	bool list = v.tag == ANY_T_OBJ && v.u.p != NULL && ((const As3Object *)v.u.p)->klass == &As3List_class;
	if (!is_dict(v) && !list) {
		return true;
	}
	bool again = false;
	for (uint32_t i = 0; i < inside->length; i++) {
		again = again || LIST_AT(inside, i).u.p == v.u.p;
	}
	if (again || (!list && Dict_gets(v.u.p, DISPLAY).tag != ANY_T_UNDEF)) {
		*out = ANY_UNDEF;
		return true;
	}
	List_push(inside, v);
	Any item;
	if (list) {
		As3List *from = v.u.p, *to = List_new();
		List_whole(from);
		for (uint32_t i = 0; i < from->length; i++) {
			if (list_has_item(from, i)) {
				List_set(to, (int32_t)i, saved_copy(List_get(from, (int32_t)i), inside, &item) ? item : ANY_UNDEF);
			}
		}
		List_setLength(to, from->length, ANY_UNDEF);
		*out = any_obj(to);
	} else {
		const As3Dict *from = v.u.p;
		As3Dict *to = Dict_new();
		for (uint32_t i = 0; i < from->length; i++) {
			const char *key = from->keys[i];
			if (key != NULL && enumerable(from, key, from->values[i]) && saved_copy(from->values[i], inside, &item)) {
				Dict_set(to, any_str(key), item);
			}
		}
		*out = any_obj(to);
	}
	List_pop(inside);
	return true;
}

static Any avm1_saved_form(Any v)
{
	Any out;
	return saved_copy(v, List_new(), &out) ? out : ANY_UNDEF;
}

/* one object's names for for-in: those it has not already given (seen), in the order they were made */
static void enumerate_level(As3List *out, As3Dict *seen, const As3Dict *d)
{
	for (uint32_t i = 0; d != NULL && i < d->length; i++) {
		const char *key = d->keys[i];
		if (key == NULL || Dict_has(seen, key) || !enumerable(d, key, d->values[i])) {
			continue; /* a hidden member does not hide the prototype's one (Ruffle: Object.prototype.toString
			             shown again is listed for an Array, though Array.prototype has its own) */
		}
		Dict_set(seen, any_str(key), any_bool(true));
		List_push(out, any_str(key));
	}
}

/* Enumerate2: a null, then the names. Flash Player gives the object's own names newest first, then its
   prototype's (those the object does not have itself), up the __proto__ chain to Object.prototype. The loop
   pops them, so they are pushed oldest first, own names before the prototype's. An Array gives its indexes,
   its own named members, then Array.prototype's members and Object.prototype's. */
void Avm1_enumerate2(Avm1 *vm, Any object)
{
	push(vm, ANY_NULL);
	As3List *names = List_new();
	As3Dict *seen = Dict_new();
	Any next = ANY_UNDEF;
	if (is_dict(object)) {
		next = object;
	} else if (object.tag == ANY_T_OBJ && as3_is(object.u.p, &As3List_class)) {
		As3List *list = object.u.p;
		List_whole(list);
		for (uint32_t i = 0; i < list->length; i++) {
			if (!list_has_item(list, i)) {
				continue; /* new Array(200), or a place jumped over: nothing is there until it is written (Flash keeps the items
				             of an Array as members like any other; IsaacRecomp found it against Ruffle) */
			}
			const char *index = any_String(any_num(i));
			Dict_set(seen, any_str(index), any_bool(true));
			List_push(names, any_str(index));
		}
		As3Dict *own = as3_own_props(object);
		enumerate_level(names, seen, own);
		Any proto = own != NULL ? Dict_gets(own, PROTO) : ANY_UNDEF;
		if (is_dict(proto)) { /* a.__proto__ = {...} replaces Array.prototype */
			next = proto;
		} else {
			enumerate_level(names, seen, as3_class_prototype(&As3List_class));
			next = any_obj(vm->objectProto);
		}
	}
	int guard = 0;
	for (; is_dict(next) && guard++ < 1000; next = dict_proto(next.u.p)) {
		enumerate_level(names, seen, next.u.p);
	}
	for (uint32_t i = 0; i < names->length; i++) {
		push(vm, LIST_AT(names, i));
	}
}

/* ASSetPropFlags(object, names, set, clear): the flags of these members become (flags & ~clear) | set. Only
   bit 1, "not enumerated by for-in", is kept; bits 2 and 4 (not deleted, read only) are not. names: null for
   every own member, "a,b", or an array of names. */
static Any global_ASSetPropFlags(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	if (argc < 3 || !is_dict(args[0])) {
		return ANY_UNDEF;
	}
	int set = (int)AS3_INT(any_to_num(args[2])), clear = argc > 3 ? (int)AS3_INT(any_to_num(args[3])) : 0;
	if (((set | clear) & 1) == 0) {
		return ANY_UNDEF;
	}
	As3Dict *d = args[0].u.p;
	Any marks = Dict_gets(d, DONT_ENUM);
	if (!is_dict(marks)) {
		marks = any_obj(Dict_new());
		Dict_set(d, any_str(DONT_ENUM), marks);
	}
	Any hide = any_bool((set & 1) != 0);
	As3List *names = List_new();
	if (args[1].tag == ANY_T_NULL || args[1].tag == ANY_T_UNDEF) {
		for (uint32_t i = 0; i < d->length; i++) {
			if (d->keys[i] != NULL && d->keys[i][0] != '@') {
				List_push(names, any_str(d->keys[i]));
			}
		}
	} else if (args[1].tag == ANY_T_OBJ && as3_is(args[1].u.p, &As3List_class)) {
		As3List *list = args[1].u.p;
		List_whole(list);
		for (uint32_t i = 0; i < list->length; i++) {
			List_push(names, any_str(any_String(LIST_AT(list, i))));
		}
	} else {
		const char *text = any_String(args[1]);
		while (text != NULL && *text != 0) {
			const char *comma = strchr(text, ',');
			size_t n = comma != NULL ? (size_t)(comma - text) : strlen(text);
			if (n > 0) {
				char *name = as3_alloc_atomic(n + 1);
				memcpy(name, text, n);
				name[n] = 0;
				List_push(names, any_str(name));
			}
			text = comma != NULL ? comma + 1 : NULL;
		}
	}
	for (uint32_t i = 0; i < names->length; i++) {
		Dict_set(marks.u.p, LIST_AT(names, i), hide);
	}
	return ANY_UNDEF;
}

/* AsBroadcaster (Flash Player 6+, undocumented but used by AS2 code: MovieClipLoader, TextField, Stage, Key and
   Mouse are built on it). initialize(o) gives o its own broadcastMessage, addListener and removeListener and an
   empty _listeners Array, all four hidden from for-in (ASSetPropFlags(o, names, 1), as Flash Player does). */
static Any broadcaster_list(Any self)
{
	Any list = obj_get(self, "_listeners");
	return list.tag == ANY_T_OBJ && as3_is(list.u.p, &As3List_class) ? list : ANY_UNDEF;
}

/* addListener(o): o once, at the end (one that is there already moves); true */
static Any broadcaster_add(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any list = broadcaster_list(thisArg);
	if (list.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any who = argc > 0 ? args[0] : ANY_UNDEF;
	As3List *l = list.u.p;
	for (uint32_t i = 0; i < l->length; i++) {
		if (any_strict_eq(LIST_AT(l, i), who)) {
			List_spliceDrop(l, (int32_t)i, 1, NULL);
			break;
		}
	}
	List_push(l, who);
	return any_bool(true);
}

/* removeListener(o): true when o was a listener */
static Any broadcaster_remove(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any list = broadcaster_list(thisArg);
	if (list.tag != ANY_T_OBJ) {
		return any_bool(false);
	}
	Any who = argc > 0 ? args[0] : ANY_UNDEF;
	As3List *l = list.u.p;
	for (uint32_t i = 0; i < l->length; i++) {
		if (any_strict_eq(LIST_AT(l, i), who)) {
			List_spliceDrop(l, (int32_t)i, 1, NULL);
			return any_bool(true);
		}
	}
	return any_bool(false);
}

/* broadcastMessage(name, args...): name(args...) on each listener, in the order they were added. It goes over a
   copy, so a listener that adds or removes listeners changes the next broadcast, not this one. undefined, as
   Ruffle gives (its AsBroadcaster tests are checked against Flash Player) */
static Any broadcaster_broadcast(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Any list = broadcaster_list(thisArg);
	if (list.tag != ANY_T_OBJ || argc < 1) {
		return ANY_UNDEF;
	}
	const char *name = any_String(args[0]);
	As3List *l = list.u.p;
	uint32_t n = l->length;
	if (n == 0) {
		return ANY_UNDEF;
	}
	Any *who = as3_alloc(n * sizeof *who);
	for (uint32_t i = 0; i < n; i++) {
		who[i] = LIST_AT(l, i);
	}
	for (uint32_t i = 0; i < n; i++) {
		Any out;
		Avm1_callMethodArgs(vm, who[i], name, argc - 1, args + 1, &out);
	}
	return ANY_UNDEF;
}

static Any broadcaster_initialize(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	if (argc < 1 || args[0].tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any self = Dict_gets(vm->global, "AsBroadcaster");
	static const char *const methods[] = {"broadcastMessage", "addListener", "removeListener"};
	for (unsigned i = 0; i < 3; i++) {
		obj_set(args[0], methods[i], is_dict(self) ? Dict_gets(self.u.p, methods[i]) : ANY_UNDEF);
	}
	obj_set(args[0], "_listeners", any_obj(List_new()));
	if (is_dict(args[0])) {
		Any hide[4] = {args[0], any_str("broadcastMessage,addListener,removeListener,_listeners"), any_num(1),
			any_num(0)};
		global_ASSetPropFlags(vm, ANY_UNDEF, 4, hide);
	}
	return ANY_UNDEF;
}

void Avm1_removeSprite(Avm1 *vm, Any targetClip, Any target)
{
	Any clip = target_of(vm, target, targetClip);
	/* (a clip of the timeline stays, unless swapDepths moved it) */
	if (is_dict(clip) && Dict_gets(clip.u.p, "@alive").tag == ANY_T_BOOL && !(any_to_num(Dict_gets(clip.u.p, "@depth")) < 0)) {
		remove_child(vm, clip);
	}
}

void Avm1_getURL(Avm1 *vm, const char *url, const char *target)
{
	if (url != NULL && strncmp(url, "FSCommand:", 10) == 0) {
		if (vm->fsCommand != NULL) {
			vm->fsCommand(url + 10, target != NULL ? target : "");
		}
	} else if (url != NULL && target != NULL && strncmp(target, "_level", 6) == 0) {
		Avm1_getURL2(vm, any_str(url), any_str(target), 0);
	}
}

Any Avm1_random(Any maxVal)
{
	Number max = any_to_num(maxVal);
	int limit = max >= 2147483647 ? 2147483647 : max > 0 ? (int)max : 0;
	return any_num(limit > 0 ? as3_floor(Math_random() * limit) : 0);
}

bool Avm1_as1Bool_slow(Any a)
{
	if (a.tag == ANY_T_STR && Avm1_as1()) {
		Number n = as3_str_num(a.u.s);
		return n != 0 && !isnan(n);
	}
	return any_to_bool_slow(a);
}

/* one side of an SWF 6 Add2: undefined or null is 0 beside a number, and undefined is "" beside a text */
static Any as1_add_side(Any v, Any other)
{
	if (v.tag > ANY_T_NULL) {
		return v;
	}
	if (other.tag == ANY_T_STR || other.tag == ANY_T_OBJ) {
		return v.tag == ANY_T_UNDEF ? any_str("") : v;
	}
	return any_num(0);
}

/* ECMA-262 ToPrimitive for an AS1/AS2 object (as3rt.h as3_dict_to_primitive): its valueOf, then its toString
   (toString first for the string hint), each found through the __proto__ chain and called with no arguments; the
   first one that gives a primitive wins. Object.prototype.valueOf gives the object itself, so a plain object ends at
   its toString ("[object Object]"). A function object and an object with no __proto__ (not made by the player) are
   left as they are. A valueOf that coerces its own object again stops after AVM1_PRIMITIVE_DEPTH calls with
   undefined (Flash Player and Ruffle halt the script there; coerce_recursion_guard). */
#define AVM1_PRIMITIVE_DEPTH 64
static Any avm1_to_primitive(Any object, int hint)
{
	static int depth = 0;
	Avm1 *vm = activeVm;
	if (vm == NULL || !is_dict(object) || func_of(object) != NULL || !Dict_has(object.u.p, PROTO)) {
		return object;
	}
	if (depth >= AVM1_PRIMITIVE_DEPTH) {
		return ANY_UNDEF;
	}
	const char *order[2] = {"valueOf", "toString"};
	if (hint == AS3_HINT_STRING) {
		order[0] = "toString";
		order[1] = "valueOf";
	}
	for (int i = 0; i < 2; i++) {
		Any fn = obj_get(object, order[i]);
		if (func_of(fn) == NULL) {
			continue;
		}
		Any out = ANY_UNDEF;
		depth++;
		bool ok = call_value(vm, fn, object, 0, NULL, &out);
		depth--;
		if (ok && out.tag <= ANY_T_STR) {
			return out;
		}
	}
	return object;
}

Any Avm1_as1Add_slow(Any a, Any b)
{
	if (Avm1_as1()) {
		Any sideA = as1_add_side(a, b), sideB = as1_add_side(b, a);
		a = sideA;
		b = sideB;
	}
	return any_add(a, b);
}

Any Avm1_bitOp(int op, Any aVal, Any bVal)
{
	int32_t a = AS3_INT(Avm1_as1Num(aVal)), b = AS3_INT(Avm1_as1Num(bVal));
	int32_t r;
	if (op == 0x60) {
		r = a & b;
	} else if (op == 0x61) {
		r = a | b;
	} else if (op == 0x62) {
		r = a ^ b;
	} else if (op == 0x63) {
		r = (int32_t)((uint32_t)a << (b & 31));
	} else if (op == 0x64) {
		r = a >> (b & 31);
	} else {
		r = (int32_t)((uint32_t)a >> (b & 31));
	}
	return any_num(r);
}

const char *Avm1_nameOf(Any v)
{
	return name_of(v);
}

static bool run_to(Avm1 *vm, uint32_t stop, bool part, bool *returned);

static bool try_part(Avm1 *vm, const Avm1TryDef *def, int k, Any *targetClip, bool *returned)
{
	*returned = false;
	if (def->part[k] != NULL) {
		return def->part[k](vm, targetClip, vm->scope, returned);
	}
	if (def->start[k] == def->stop[k]) {
		return true;
	}
	vm->at = def->start[k];
	return run_to(vm, def->stop[k], true, returned);
}

/* what the machine was at a Try, for after an error from deeper calls */
typedef struct TryState {
	uint32_t base, stack, length;
	Any *registers;
	int registerCount, depth;
	As3Dict *scope;
	Any self;
	As3List *pool;
	const unsigned char *code;
} TryState;

static void try_restore(Avm1 *vm, const TryState *s)
{
	vm->stackBase = s->base;
	if (vm->stack->length > s->stack) {
		List_setLength(vm->stack, s->stack, ANY_UNDEF);
	}
	AS3_STORE_WB(Any *, vm->registers, s->registers);
	vm->registerCount = s->registerCount;
	AS3_STORE_WB(As3Dict *, vm->scope, s->scope);
	AS3_STORE_WB_ANY(vm->thisArg, s->self);
	AS3_STORE_WB(As3List *, vm->constantPool, s->pool);
	vm->code = s->code;
	vm->length = s->length;
	vm->depth = s->depth;
	vm->leap = 0;
}

/* avm1.h. An error of the catch part, and one that nothing here catches, go on after the finally part */
bool Avm1_try(Avm1 *vm, const Avm1TryDef *def, Any *targetClip, bool *returned)
{
	const TryState was = {vm->stackBase, vm->stack->length, vm->length, vm->registers, vm->registerCount, vm->depth, vm->scope, vm->thisArg,
		vm->constantPool, vm->code};
	volatile bool failed = false;
	bool ok = true, inside = false;
	Any error = ANY_UNDEF;
	As3Try t;
	vm->leap = 0;
	as3_try_enter(&t);
	if (setjmp(t.jb) == 0) {
		ok = try_part(vm, def, 0, targetClip, &inside);
		as3_try_leave();
	} else {
		try_restore(vm, &was);
		failed = true;
		error = t.error;
	}
	if (failed && def->catches) {
		if (def->catchRegister >= 0) {
			if (def->catchRegister < vm->registerCount) {
				AS3_STORE_WB_ANY(vm->registers[def->catchRegister], error);
			}
		} else {
			var_set(vm, def->catchName, error);
		}
		as3_try_enter(&t);
		if (setjmp(t.jb) == 0) {
			ok = try_part(vm, def, 1, targetClip, &inside);
			as3_try_leave();
			failed = false;
		} else {
			try_restore(vm, &was);
			failed = true;
			ok = true;
			inside = false;
			error = t.error;
		}
	}
	if (!ok) {
		return false;
	}
	const uint32_t leap = vm->leap;
	bool last = false;
	vm->leap = 0;
	if (!try_part(vm, def, 2, targetClip, &last)) {
		return false;
	}
	if (vm->leap == 0) {
		vm->leap = leap;
	}
	if (failed) {
		as3_throw(error);
	}
	*returned = inside || last;
	return true;
}

/* ---- one action each, as the interpreter and the compiled bodies have it ---- */

Any Avm1_castTo(Any ctor, Any object)
{
	return Avm1_instanceOf(object, ctor).u.b ? object : ANY_NULL;
}

Any Avm1_deleteMember(Any object, Any name)
{
	const char *n = name_of(name);
	return any_bool(is_dict(object) && n != NULL && Dict_has(object.u.p, n) && Dict_delete(object.u.p, n));
}

Any Avm1_codeOf(const char *s)
{
	const Number code = as3_str_charCodeAt(s, 0);
	return any_num(code == code ? code : 0);
}

Any Avm1_targetPath(Any clip)
{
	return timeline_of(clip) != NULL ? any_str(target_path(clip)) : ANY_UNDEF;
}

void Avm1_stopSounds(Avm1 *vm)
{
	stop_all_sounds(vm);
}

void Avm1_extends(Avm1 *vm, Any sub, Any superClass)
{
	As3Dict *proto = Dict_new();
	Any superProto = obj_get(superClass, "prototype");
	Dict_set(proto, any_str(PROTO), superProto.tag == ANY_T_OBJ ? superProto : any_obj(vm->objectProto));
	Dict_set(proto, any_str("__constructor__"), superClass);
	if (sub.tag == ANY_T_OBJ) {
		obj_set(sub, "prototype", any_obj(proto));
	}
}

void Avm1_cloneSprite(Avm1 *vm, Any targetClip, Any source, Any name, Any depth)
{
	Any clip = target_of(vm, source, targetClip);
	Any args[2] = {name, any_num(Avm1_as1Num(depth) + PLACED_DEPTH)};
	if (is_dict(clip)) {
		clip_duplicate(vm, clip, 2, args);
	}
}

void Avm1_callFrame(Avm1 *vm, Any targetClip, Any which)
{
	Avm1Timeline *t = timeline_of(targetClip);
	const int frame = t != NULL ? frame_of(t, which) : 0;
	if (t != NULL && t->code != NULL && frame >= 1 && frame <= t->count) {
		for (int32_t b = t->first[frame - 1]; b < t->first[frame]; b++) {
			run_block(vm, targetClip, t->code[b], t->length[b]);
		}
	}
}

void Avm1_startDrag(Avm1 *vm, Any targetClip)
{
	Any clip = target_of(vm, pop(vm), targetClip);
	const bool lock = any_to_bool(pop(vm)), in = any_to_num(pop(vm)) != 0;
	Any box[4];
	for (int i = 3; in && i >= 0; i--) {
		box[i] = pop(vm);
	}
	drag_start(clip, lock, in ? box : NULL);
}

void Avm1_stopDrag(Any targetClip)
{
	drag_stop(targetClip);
}

void Avm1_implements(Avm1 *vm)
{
	Any ctor = pop(vm);
	const int n = (int)Avm1_as1Num(pop(vm));
	As3List *list = List_new();
	for (int i = 0; i < n && i < 256; i++) {
		List_push(list, pop(vm));
	}
	Any proto = obj_get(ctor, "prototype");
	if (is_dict(proto)) {
		Dict_set(proto.u.p, any_str("@interfaces"), any_obj(list));
	}
}

/* runs this frame's code from vm->at to stop (or the block's end). *returned: a Return or End
   ended the frame. Used for the whole block and for the bodies of With and Try. */
/* the clip of the running action block was removed: Flash runs none of the block's remaining actions
   (only the block's own code; a function it calls runs on) */
bool Avm1_blockGone(const Avm1 *vm)
{
	return vm->blockClip != NULL && vm->depth == vm->blockDepth && Dict_gets(vm->blockClip, "@alive").tag == ANY_T_UNDEF;
}

/* part: of a Try; a branch out of it goes on in vm->leap */
static bool run_to(Avm1 *vm, uint32_t stop, bool part, bool *returned)
{
	const uint32_t from = part ? vm->at : 0;
	uint32_t removals = vm->removals;
	As3Dict *baseScope = vm->scope;
	Any targetClip = base_clip(vm);
	*returned = false;
	const Avm1Program *program = vm->program;
	if (vm->at == 0 && stop == vm->length && program != NULL && program->bodies != NULL) {
		const Avm1Body *b = find_body(program, vm->code, vm->length);
		if (b != NULL) {
			return b->fn(vm, &targetClip, baseScope, returned);
		}
	}
	const unsigned char *sites = NULL;
	if (program != NULL && program->sites != NULL) {
		uintptr_t offset = (uintptr_t)vm->code - (uintptr_t)program->source;
		if (offset < program->length && vm->length <= program->length - offset) {
			sites = program->sites + offset;
		}
	}
	while (vm->at >= from && vm->at < stop && vm->at < vm->length) {
		if (vm->removals != removals) {
			removals = vm->removals;
			if (Avm1_blockGone(vm)) {
				*returned = false;
				return true;
			}
		}
		if (sites && sites[vm->at] && vm->steps < AVM1_MAX_STEPS) {
			uint32_t before = vm->compiledSteps;
			uint32_t room = (stop < vm->length ? stop : vm->length) - vm->at;
			if (program->sequences[sites[vm->at]](vm, vm->code + vm->at, room, AVM1_MAX_STEPS - vm->steps, &targetClip)) {
				continue;
			}
			/* A native call that consumed a step has already run. Never
			   retry its side effects via the interpreter on failure. */
			if (vm->compiledSteps != before) {
				return false;
			}
		}
		if (++vm->steps > AVM1_MAX_STEPS) {
			return false;
		}
		vm->interpSteps++;
		uint8_t op = vm->code[vm->at++];
		if (vm->prof != NULL) {
			((Avm1Prof *)vm->prof)->fallbackOpcodes[op]++;
		}
		uint32_t end = vm->at;
		if (op >= 0x80) {
			if (vm->at + 2 > vm->length) {
				return false;
			}
			end = vm->at + 2 + rd16(vm->code + vm->at);
			vm->at += 2;
			if (end > vm->length) {
				end = vm->length; /* Flash's old lenient reading */
			}
		}
		switch (op) {
		case 0x00: /* End: ends this action list (not an explicit Return from an enclosing body) */
			*returned = false;
			return true;
		case 0x3E: /* Return */
			AS3_STORE_WB_ANY(vm->returnValue, pop(vm));
			*returned = true;
			return true;
		case 0x20: case 0x8B: { /* SetTarget2 / SetTarget: tellTarget changes the scope, not this. */
			Any target;
			if (op == 0x8B) {
				const char *s = rd_str(vm, end);
				if (!s) {
					return false;
				}
				target = any_str(s);
			} else {
				target = pop(vm);
			}
			Avm1_setTarget(vm, &targetClip, baseScope, target);
			break;
		}
		case 0x27: { /* StartDrag: target, lock, constrained, then bottom, right, top, left */
			Avm1_startDrag(vm, targetClip);
			break;
		}
		case 0x28: /* EndDrag */
			Avm1_stopDrag(targetClip);
			break;
		case 0x25: /* RemoveSprite */
			Avm1_removeSprite(vm, targetClip, pop(vm));
			break;
		case 0x33: /* AsciiToChar */
			push(vm, any_str(as3_fromCharCode(AS3_INT(Avm1_as1Num(pop(vm))) & 65535)));
			break;
		case 0x41: /* DefineLocal2: leave an existing binding unchanged. */
			Avm1_defineLocal2(vm, name_of(pop(vm)));
			break;
		case 0x3B: /* Delete2 */
			push(vm, Avm1_delete2(vm, name_of(pop(vm))));
			break;
		case 0x54: { /* InstanceOf: built-in classes and AS2 constructor prototypes. */
			Any ctor = pop(vm), object = pop(vm);
			push(vm, Avm1_instanceOf(object, ctor));
			break;
		}
		case 0x55: /* Enumerate2: the loop pops names down to a null sentinel. */
			Avm1_enumerate2(vm, pop(vm));
			break;
		case 0x04: case 0x05: case 0x81: case 0x8C: case 0x9F: {
			/* NextFrame, PreviousFrame, GotoFrame, GotoLabel and GotoFrame2. */
			Avm1Timeline *t = timeline_of(targetClip);
			int frame = 0;
			bool play = false;
			if (op == 0x81) {
				if (end - vm->at < 2) {
					return false;
				}
				frame = 1 + rd16(vm->code + vm->at);
			} else if (op == 0x8C) {
				const char *label = rd_str(vm, end);
				if (label == NULL) {
					return false;
				}
				frame = t ? frame_of(t, any_str(label)) : 0;
			} else if (op == 0x9F) {
				if (vm->at >= end) {
					return false;
				}
				unsigned flags = vm->code[vm->at++];
				play = (flags & 1) != 0;
				if ((flags & 2) != 0 && end - vm->at < 2) {
					return false;
				}
				Avm1_gotoFrame2(vm, targetClip, pop(vm), play, (flags & 2) != 0 ? rd16(vm->code + vm->at) : 0);
				break;
			} else if (t != NULL) {
				frame = t->current + (op == 4 ? 1 : -1);
				if (frame < 1) {
					frame = 1;
				}
			}
			if (t != NULL && frame > 0 && t->count > 0) {
				frame = frame > t->count ? t->count : frame;
				timeline_set_playing(t, play);
				if (frame != t->current) {
					t->current = frame;
					goto_run_frame(vm, targetClip, t);
				}
			}
			break;
		}
		case 0x30: { /* RandomNumber */
			Number max = Avm1_as1Num(pop(vm));
			int limit = max >= 2147483647 ? 2147483647 : max > 0 ? (int)max : 0;
			push(vm, any_num(limit > 0 ? as3_floor(Math_random() * limit) : 0));
			break;
		}
		case 0x34: /* GetTime */
			push(vm, any_num(as3_getTimerPolled(vm->steps)));
			break;
		case 0x06: case 0x07: { /* Play / Stop */
			Avm1Timeline *t = timeline_of(targetClip);
			if (t != NULL) {
				timeline_set_playing(t, op == 0x06);
			}
			break;
		}
		case 0x4C: /* PushDuplicate */
			push(vm, Avm1_top(vm));
			break;
		case 0x96: /* Push */
			if (!do_push(vm, end)) {
				return false;
			}
			break;
		case 0x88: { /* ConstantPool: the strings a Push's Constant index reads */
			if (vm->at + 2 > end) {
				return false;
			}
			int n = rd16(vm->code + vm->at);
			vm->at += 2;
			As3List *pool = List_new();
			for (int i = 0; i < n; i++) {
				const char *s = (const char *)vm->code + vm->at;
				const char *nul = vm->at < end ? memchr(s, 0, end - vm->at) : NULL;
				if (nul == NULL) {
					if (!whole_pool(vm, vm->at, n - i)) {
						return false;
					}
					end = vm->length;
					nul = memchr(s, 0, end - vm->at);
				}
				vm->at = (uint32_t)(nul - (const char *)vm->code) + 1;
				List_push(pool, any_str(s));
			}
			AS3_STORE_WB(As3List *, vm->constantPool, pool);
			break;
		}
		case 0x17: /* Pop */
			pop(vm);
			break;
		case 0x0A: case 0x47: { /* Add / Add2 */
			Any b = pop(vm), a = pop(vm);
			push(vm, Avm1_as1Add(a, b));
			break;
		}
		case 0x0B: { /* Subtract */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_num(Avm1_as1Num(a) - Avm1_as1Num(b)));
			break;
		}
		case 0x0C: { /* Multiply */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_num(Avm1_as1Num(a) * Avm1_as1Num(b)));
			break;
		}
		case 0x0D: { /* Divide */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_num(Avm1_as1Num(a) / Avm1_as1Num(b)));
			break;
		}
		case 0x3F: { /* Modulo */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_num(fmod(Avm1_as1Num(a), Avm1_as1Num(b))));
			break;
		}
		case 0x12: /* Not */
			push(vm, any_bool(!Avm1_as1Bool(pop(vm))));
			break;
		case 0x49: { /* Equals2 */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_eq(a, b)));
			break;
		}
		case 0x66: { /* StrictEquals */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_strict_eq(a, b)));
			break;
		}
		case 0x4A: /* ToNumber */
			push(vm, any_num(Avm1_as1Num(pop(vm))));
			break;
		case 0x4B: /* ToString */
			push(vm, any_str(Avm1_as1Str(pop(vm))));
			break;
		case 0x50: /* Increment */
			push(vm, any_num(Avm1_as1Num(pop(vm)) + 1));
			break;
		case 0x51: /* Decrement */
			push(vm, any_num(Avm1_as1Num(pop(vm)) - 1));
			break;
		case 0x1C: { /* GetVariable */
			const char *n = name_of(pop(vm));
			push(vm, var_get(vm, n));
			break;
		}
		case 0x1D: { /* SetVariable: the value, then the name (the scope chain) */
			Any value = pop(vm);
			const char *n = name_of(pop(vm));
			var_set(vm, n, value);
			break;
		}
		case 0x3C: { /* DefineLocal: the value, then the name, on the top scope */
			Any value = pop(vm);
			const char *n = name_of(pop(vm));
			Avm1_defineLocal(vm, n, value);
			break;
		}
		case 0x0E: { /* Equals (AS1: as numbers) */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(Avm1_as1Num(a) == Avm1_as1Num(b)));
			break;
		}
		case 0x0F: { /* Less */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(Avm1_as1Num(a) < Avm1_as1Num(b)));
			break;
		}
		case 0x10: { /* And */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(Avm1_as1Bool(a) && Avm1_as1Bool(b)));
			break;
		}
		case 0x11: { /* Or */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(Avm1_as1Bool(a) || Avm1_as1Bool(b)));
			break;
		}
		case 0x13: { /* StringEquals */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(strcmp(Avm1_as1Str(a), Avm1_as1Str(b)) == 0));
			break;
		}
		case 0x14: /* StringLength */
			push(vm, any_num(as3_strlen(Avm1_as1Str(pop(vm)))));
			break;
		case 0x15: { /* StringExtract: string, 1-based index, count (negative: to the end) */
			Any count = pop(vm), index = pop(vm), s = pop(vm);
			push(vm, Avm1_extract(s, index, count));
			break;
		}
		case 0x21: { /* StringAdd */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_str(AS3_CAT(Avm1_as1Str(a), Avm1_as1Str(b))));
			break;
		}
		case 0x29: { /* StringLess */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(as3_str_compare(Avm1_as1Str(a), Avm1_as1Str(b)) < 0));
			break;
		}
		case 0x48: { /* Less2: ECMA relational (string compare for two strings, numbers otherwise) */
			Any b = pop(vm), a = pop(vm);
			push(vm, Avm1_less(a, b));
			break;
		}
		case 0x67: { /* Greater: ECMA relational (a > b is b < a) */
			Any b = pop(vm), a = pop(vm);
			push(vm, Avm1_less(b, a));
			break;
		}
		case 0x68: { /* StringGreater */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(as3_str_compare(Avm1_as1Str(a), Avm1_as1Str(b)) > 0));
			break;
		}
		case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: { /* the bit operators */
			int32_t b = AS3_INT(Avm1_as1Num(pop(vm))), a = AS3_INT(Avm1_as1Num(pop(vm)));
			int32_t r;
			if (op == 0x60) {
				r = a & b;
			} else if (op == 0x61) {
				r = a | b;
			} else if (op == 0x62) {
				r = a ^ b;
			} else if (op == 0x63) {
				r = (int32_t)((uint32_t)a << (b & 31));
			} else if (op == 0x64) {
				r = a >> (b & 31);
			} else {
				r = (int32_t)((uint32_t)a >> (b & 31));
			}
			push(vm, any_num(r));
			break;
		}
		case 0x44: /* TypeOf: null is "object" too, as AS2 */
			push(vm, Avm1_typeOf(pop(vm)));
			break;
		case 0x22: { /* GetProperty: target, index */
			Any index = pop(vm), target = pop(vm);
			push(vm, Avm1_loadProperty(vm, targetClip, target, index));
			break;
		}
		case 0x23: { /* SetProperty: target, index, value */
			Any value = pop(vm), index = pop(vm), target = pop(vm);
			Avm1_storeProperty(vm, targetClip, target, index, value);
			break;
		}
		case 0x4E: { /* GetMember: object, name */
			Any key = pop(vm);
			Any object = pop(vm);
			push(vm, Avm1_loadMember(object, key));
			break;
		}
		case 0x4F: { /* SetMember: object, name, value */
			Any value = pop(vm);
			Any key = pop(vm);
			Any object = pop(vm);
			Avm1_storeMember(object, key, value);
			break;
		}
		case 0x4D: { /* StackSwap: the top two */
			Any a = pop(vm), b = pop(vm);
			push(vm, a);
			push(vm, b);
			break;
		}
		case 0x43: { /* InitObject: name, value pairs, then the count */
			int n = (int)Avm1_as1Num(pop(vm));
			As3Dict *d = Dict_new();
			Dict_set(d, any_str(PROTO), any_obj(vm->objectProto)); /* every object's root */
			for (int i = 0; i < n; i++) {
				Any value = pop(vm);
				const char *key = name_of(pop(vm));
				Dict_set(d, any_str(key), value);
				note_mouse_move(key);
			}
			push(vm, any_obj(d));
			break;
		}
		case 0x42: { /* InitArray: values, then the count (first pop = element 0) */
			int n = (int)Avm1_as1Num(pop(vm));
			As3List *l = List_new();
			for (int i = 0; i < n; i++) {
				List_push(l, pop(vm));
			}
			push(vm, any_obj(l));
			break;
		}
		case 0x3D: { /* CallFunction: args, count, function name */
			if (!Avm1_callFunction(vm)) {
				return false;
			}
			break;
		}
		case 0x52: { /* CallMethod: args, count, object, method name */
			if (!Avm1_callMethod(vm)) {
				return false;
			}
			break;
		}
		case 0x9B: { /* DefineFunction: name, params, code length, code */
			const char *n = rd_str(vm, end);
			if (n == NULL || vm->at + 2 > end) {
				return false;
			}
			int np = rd16(vm->code + vm->at);
			vm->at += 2;
			As3List *params = List_new();
			for (int i = 0; i < np; i++) {
				const char *pn = rd_str(vm, end);
				if (pn == NULL) {
					return false;
				}
				List_push(params, any_str(pn));
				List_push(params, any_num(0));
			}
			if (vm->at + 2 > end) {
				return false;
			}
			uint32_t len = rd16(vm->code + vm->at);
			vm->at += 2;
			if (vm->at + len > vm->length) {
				return false; /* the body runs past the code */
			}
			Any fn = make_function(vm, vm->code + vm->at, len, any_obj(vm->scope), vm->registers, NULL, 0, params, 0, -1, vm->constantPool, n, NULL);
			vm->at += len;
			if (n[0]) {
				obj_set(any_obj(vm->scope), n, fn);
			} else {
				push(vm, fn);
			}
			continue; /* vm->at is past the body: not the end of the declared payload */
		}
		case 0x8E: { /* DefineFunction2: name, params (register, name), registers, flags, code */
			const char *n = rd_str(vm, end);
			if (n == NULL || vm->at + 5 > end) {
				return false;
			}
			int np = rd16(vm->code + vm->at);
			vm->at += 2;
			int regCount = vm->code[vm->at++]; /* register count (the highest preloaded one) */
			int flags = rd16(vm->code + vm->at);
			vm->at += 2;
			As3List *params = List_new();
			for (int i = 0; i < np; i++) {
				if (vm->at >= end) {
					return false;
				}
				int reg = vm->code[vm->at++];
				const char *pn = rd_str(vm, end);
				if (pn == NULL) {
					return false;
				}
				List_push(params, any_str(pn));
				List_push(params, any_num(reg));
			}
			if (vm->at + 2 > end) {
				return false;
			}
			uint32_t len = rd16(vm->code + vm->at);
			vm->at += 2;
			if (vm->at + len > vm->length) {
				return false; /* the body runs past the code */
			}
			Any fn = make_function(vm, vm->code + vm->at, len, any_obj(vm->scope), vm->registers, NULL, 0, params, flags, regCount, vm->constantPool, n, NULL);
			vm->at += len;
			if (n[0]) {
				obj_set(any_obj(vm->scope), n, fn);
			} else {
				push(vm, fn);
			}
			continue; /* vm->at is past the body */
		}
		case 0x2A: /* Throw */
			as3_throw(pop(vm));
			return true; /* not reached when a try catches it */
		case 0x40: case 0x53: { /* NewObject / NewMethod */
			Any method = pop(vm);
			const char *n = name_of(method);
			Any receiver = op == 0x53 ? pop(vm) : ANY_UNDEF;
			int argc = (int)Avm1_as1Num(pop(vm));
			Any small[8], *args = NULL, out;
			if (!pop_args(vm, argc, small, &args)) {
				return false;
			}
			bool ok = op == 0x40
				? Avm1_newObjectArgs(vm, n, argc, args, &out)
				: Avm1_newMethodArgs(vm, receiver, method, argc, args, &out);
			if (!ok) {
				return false;
			}
			push(vm, out);
			break;
		}
		case 0x94: { /* With: the object first in the scope for its body */
			/* after the record's Length field comes u16 body size and the body (a Body outside the declared payload,
			   as Flash writes it: Length=2, then size, then body; Length covers both in older/other writers) */
			if (vm->at + 2 > stop) {
				return false;
			}
			uint32_t len = rd16(vm->code + vm->at);
			uint32_t bodyStart = vm->at + 2;
			if (len > stop - bodyStart) {
				return false;
			}
			uint32_t bodyEnd = bodyStart + len;
			vm->at = bodyStart;
			Any object = pop(vm);
			if (object.tag == ANY_T_NULL || object.tag == ANY_T_UNDEF) {
				end = bodyEnd; /* Flash: with (null) runs nothing */
				break;
			}
			As3Dict *saved = Avm1_withEnter(vm, object);
			bool inside = false;
			bool ok = run_to(vm, bodyEnd, false, &inside);
			Avm1_withLeave(vm, saved);
			if (!ok) {
				return false;
			}
			if (inside) {
				*returned = true;
				return true;
			}
			end = bodyEnd; /* (the record's own end is before the body, which ran once more) */
			break;
		}
		case 0x8F: { /* Try: flags, sizes, catch variable, then the three bodies */
			if (vm->at + 7 > end) {
				vm->at = end; /* Flash: a short Try is empty */
				break;
			}
			int flags = vm->code[vm->at++];
			uint32_t trySize = rd16(vm->code + vm->at);
			vm->at += 2;
			uint32_t catchSize = rd16(vm->code + vm->at);
			vm->at += 2;
			uint32_t finallySize = rd16(vm->code + vm->at);
			vm->at += 2;
			Any catchVar;
			if (flags & 4) { /* the catch variable is a register */
				if (vm->at >= end) {
					return false;
				}
				catchVar = any_num(vm->code[vm->at++]);
			} else {
				const char *name = (const char *)vm->code + vm->at;
				const char *nul = memchr(name, 0, end - vm->at);
				if (nul == NULL) {
					return false;
				}
				vm->at = (uint32_t)(nul - (const char *)vm->code) + 1;
				catchVar = any_str(name);
			}
			const uint32_t body = vm->at, caught = body + trySize, last = caught + catchSize, after = last + finallySize;
			if (after > vm->length) {
				return false;
			}
			const Avm1TryDef def = {(flags & 1) != 0, catchVar.tag == ANY_T_NUM ? (int)catchVar.u.n : -1, catchVar.tag == ANY_T_STR ? name_of(catchVar) : NULL,
				{NULL, NULL, NULL}, {body, caught, last}, {caught, last, after}};
			bool inside = false;
			if (!Avm1_try(vm, &def, &targetClip, &inside)) {
				return false;
			}
			if (inside) {
				*returned = true;
				return true;
			}
			end = vm->leap != 0 ? vm->leap - 1 : after; /* (the record's own end is before the parts, which ran once more) */
			vm->leap = 0;
			break;
		}
		case 0x87: /* StoreRegister: reads the top of the stack, does not pop it (Ruffle pops and pushes back) */
			if (vm->at >= end) {
				return false;
			}
			if (vm->code[vm->at] >= vm->registerCount) {
				return false; /* outside this activation */
			}
			AS3_STORE_WB_ANY(vm->registers[vm->code[vm->at++]], Avm1_top(vm));
			break;
		case 0x99: case 0x9D: { /* Jump / If: the offset is from the end of the record */
			if (vm->at + 2 > end) {
				return false;
			}
			int32_t target = (int32_t)end + (int16_t)rd16(vm->code + vm->at);
			if (op == 0x9D && !Avm1_as1Bool(pop(vm))) {
				break; /* false: the next action */
			}
			if (target < 0 || (uint32_t)target > vm->length) {
				return true; /* past the block: Flash stops there */
			}
			vm->at = (uint32_t)target;
			continue;
		}
		case 0x83: { /* GetURL */
			const char *u = rd_str(vm, end), *t = rd_str(vm, end);
			if (u == NULL || t == NULL) {
				return false;
			}
			Avm1_getURL(vm, u, t);
			break;
		}
		case 0x9A: { /* GetURL2: the flags are the last byte of the action */
			Any t = pop(vm), u = pop(vm);
			Avm1_getURL2(vm, u, t, vm->at < end ? vm->code[vm->at] : 0);
			break;
		}
		case 0x26: /* Trace */
			as3_trace(any_String(pop(vm)));
			break;
		case 0x09: /* StopSounds */
			Avm1_stopSounds(vm);
			break;
		case 0x08: /* ToggleQuality: the console draws at one quality */
			break;
		case 0x8A: case 0x8D: /* WaitForFrame / WaitForFrame2: every frame is loaded, nothing is skipped */
			if (op == 0x8D) {
				pop(vm); /* the frame */
			}
			break;
		case 0x18: /* ToInteger */
			push(vm, any_num(AS3_INT(Avm1_as1Num(pop(vm)))));
			break;
		case 0x31: /* MBStringLength: the strings are Unicode already, as StringLength */
			push(vm, any_num(as3_strlen(Avm1_as1Str(pop(vm)))));
			break;
		case 0x35: { /* MBStringExtract: as StringExtract */
			Any count = pop(vm), index = pop(vm), s = pop(vm);
			push(vm, Avm1_extract(s, index, count));
			break;
		}
		case 0x32: case 0x36: /* CharToAscii / MBCharToAscii: the code of the first character, 0 for "" */
			push(vm, Avm1_codeOf(Avm1_as1Str(pop(vm))));
			break;
		case 0x37: /* MBAsciiToChar: as AsciiToChar */
			push(vm, any_str(as3_fromCharCode(AS3_INT(Avm1_as1Num(pop(vm))) & 65535)));
			break;
		case 0x3A: { /* Delete: object, name: an own member of the object */
			Any name = pop(vm), object = pop(vm);
			push(vm, Avm1_deleteMember(object, name));
			break;
		}
		case 0x46: /* Enumerate: the names of the variable named on the stack */
			Avm1_enumerate2(vm, var_get(vm, name_of(pop(vm))));
			break;
		case 0x45: /* TargetPath: a clip's _level0.a.b, undefined for anything else */
			push(vm, Avm1_targetPath(pop(vm)));
			break;
		case 0x2B: { /* CastOp: the object when it is an instance of the class, else null */
			Any object = pop(vm), ctor = pop(vm);
			push(vm, Avm1_castTo(ctor, object));
			break;
		}
		case 0x2C: /* ImplementsOp: the class, the count, the interfaces (instanceof finds them) */
			Avm1_implements(vm);
			break;
		case 0x69: { /* Extends: the subclass, then the superclass */
			Any superClass = pop(vm), sub = pop(vm);
			Avm1_extends(vm, sub, superClass);
			break;
		}
		case 0x24: { /* CloneSprite: the source, the new name, the depth (+16384, as duplicateMovieClip writes) */
			Any depth = pop(vm), name = pop(vm), source = pop(vm);
			Avm1_cloneSprite(vm, targetClip, source, name, depth);
			break;
		}
		case 0x9E: /* Call: runs a frame's actions (by number or label) of the target clip, which stays */
			Avm1_callFrame(vm, targetClip, pop(vm));
			break;
		default:
			/* StrictMode, Flash Lite's FSCommand2, or no action at all: Flash steps over what it does not know */
			fprintf(stderr, "avm1: action 0x%02X stepped over\n", op);
			break;
		}
		vm->at = end;
	}
	if (vm->at > stop || vm->at < from) {
		vm->leap = part ? vm->at + 1 : 0;
		vm->at = stop; /* a jump out of the body: it ends there */
	}
	return true;
}

bool Avm1_run(Avm1 *vm, const unsigned char *code, uint32_t length)
{
	if (vm->depth == 0) { /* the step budget is for one top-level block, not the VM's life */
		vm->steps = 0;
	}
	vm->code = code;
	vm->length = length;
	vm->at = 0;
	vm->returned = false;
	vm->returnValue = ANY_UNDEF;
	bool returned;
	As3Dict *baseScope = vm->scope;
	Avm1 *savedVm = activeVm;
	activeVm = vm;
	bool ok = run_to(vm, length, false, &returned);
	activeVm = savedVm;
	AS3_STORE_WB(As3Dict *, vm->scope, baseScope);
	if (!ok) {
		fprintf(stderr, "avm1: stopped at %lu of %lu\n", (unsigned long)vm->at, (unsigned long)length);
	}
	vm->returned = returned;
	return ok;
}

/* ---- movie clips and their timelines ------------------------------------------------------------- */

static Avm1Timeline *timeline_of(Any clip)
{
	Any t;
	return is_dict(clip) && own_member(clip.u.p, CLIP_TIMELINE, &t) && t.tag == ANY_T_RAW ? t.u.p : NULL;
}

static void activate_up(Avm1Timeline *t)
{
	if (t == NULL) {
		return;
	}
	t->subtreeActive = true;
	for (Avm1Timeline *p = t->parent; p != NULL; p = p->parent) {
		if (p->subtreeActive && p->hasActiveChild) {
			break;
		}
		p->hasActiveChild = true;
		p->subtreeActive = true;
	}
}

static void timeline_set_playing(Avm1Timeline *t, bool play)
{
	t->playing = play;
	if (play && t->count > 1) {
		activate_up(t);
	}
}

static bool place_has_enter_frame(const Avm1Place *place)
{
	if (place == NULL || place->events == NULL) {
		return false;
	}
	for (int i = 0; i < place->eventCount; i++) {
		if (place->events[i].flags & 2) {
			return true;
		}
	}
	return false;
}

/* clip._lockroot = true: _root in it and in all that is in it is this clip, not the movie's (a SWF made to run alone, loaded into
   another one). Each clip keeps its _root, so the whole branch is told; a clip made later takes its parent's */
static void lock_branch(Any clip, Any root)
{
	Dict_set(clip.u.p, any_str("_root"), root);
	Any list = Dict_gets(clip.u.p, "@childlist");
	As3List *kids = list.tag == ANY_T_OBJ ? list.u.p : NULL;
	for (uint32_t i = 0; kids != NULL && i < kids->length; i++) {
		Any kid = List_get(kids, (int32_t)i);
		if (is_dict(kid) && Dict_has(kid.u.p, "@childlist") && !any_to_bool(Dict_gets(kid.u.p, "_lockroot"))) {
			lock_branch(kid, root);
		}
	}
}

static void lock_root(As3Dict *clip)
{
	Any parent = Dict_gets(clip, "_parent");
	if (Dict_has(clip, "@childlist") && is_dict(parent)) { /* (the movie's own root is its _root in any case) */
		lock_branch(any_obj(clip), any_to_bool(Dict_gets(clip, "_lockroot")) ? any_obj(clip) : Dict_gets(parent.u.p, "_root"));
	}
}

static Any text_heard(void *self, int argc, const Any *argv)
{
	Any field = any_obj(self), vm = obj_get(field, "@vm"), type = argc > 0 ? dyn_get(argv[0], "type") : ANY_UNDEF, out;
	if (vm.tag != ANY_T_RAW || type.tag != ANY_T_STR) {
		return ANY_UNDEF;
	}
	bool changed = strcmp(type.u.s, "change") == 0;
	Any fn = obj_get(field, changed ? "onChanged" : strcmp(type.u.s, "focusIn") == 0 ? "onSetFocus" : "onKillFocus");
	if (func_of(fn) != NULL) {
		/* onChanged gets the field. ADAPTATION: the other two get null, not what had (will have) the focus */
		Any arg = changed ? field : ANY_NULL;
		Avm1 *m = vm.u.p;
		if (m->depth == 0) {
			m->steps = 0;
		}
		call_value(m, fn, field, 1, &arg, &out);
	}
	return ANY_UNDEF;
}

/* a handler of a text field was written: the field on the display list tells of it from then on */
static void text_hears(As3Dict *field, const char *handler)
{
	static const struct { const char *handler, *event, *mark; } all[] = {{"onChanged", "change", "@hearsChange"},
		{"onSetFocus", "focusIn", "@hearsFocusIn"}, {"onKillFocus", "focusOut", "@hearsFocusOut"}};
	for (unsigned i = 0; i < sizeof all / sizeof *all; i++) {
		if (strcmp(handler, all[i].handler) != 0) {
			continue;
		}
		Any tf = Dict_gets(field, "@text");
		if (tf.tag == ANY_T_OBJ && !Dict_has(field, all[i].mark)) {
			Dict_set(field, any_str(all[i].mark), any_bool(true));
			Any args[2] = {any_str(all[i].event), any_fn3(field, (void *)text_heard, text_heard)};
			dyn_callv(tf, "addEventListener", 2, args);
		}
		return;
	}
}

static void note_enter_frame_slow(As3Dict *d, const char *name)
{
	Avm1Timeline *t = timeline_of(any_obj(d));
	if (t != NULL) {
		if (name[0] == 'o') {
			t->hasOnEnterFrame = true;
		}
		activate_up(t);
	} else if (activeVm != NULL) {
		activeVm->protoHasEnterFrame = true;
	}
}

/* PlaceObject actions belong to the instance, not to its library symbol. */
static void clip_event(Avm1 *vm, Any clip, uint32_t flags)
{
	Any value = Dict_gets(clip.u.p, "@events");
	if (value.tag != ANY_T_RAW) {
		return;
	}
	const Avm1Place *place = value.u.p;
	for (int i = 0; i < place->eventCount; i++) {
		const Avm1Event *event = &place->events[i];
		if (event->flags & flags) {
			run_block(vm, clip, event->code, event->length);
		}
	}
}

/* A ratio change updates the picture inside the same display object. Preserve
   its transforms, clip events, depth and references held by scripts. */
static void update_pose(Avm1 *vm, Any kid, const Avm1Place *pl)
{
	if (!pl->pictureId || !vm->picture) {
		return;
	}
	Any prior = Dict_gets(kid.u.p, "@pose");
	if (prior.tag == ANY_T_NUM && prior.u.n == pl->pictureId) {
		return;
	}
	Any container = display_of(kid);
	if (container.tag == ANY_T_OBJ) {
		Any next = picture_of(vm, pl->pictureId);
		if (next.tag == ANY_T_OBJ) {
			Any old = Dict_gets(kid.u.p, "@poseObject");
			if (old.tag == ANY_T_OBJ) {
				dyn_callv(container, "removeChild", 1, &old);
			}
			dyn_callv(container, "addChild", 1, &next);
			Dict_set(kid.u.p, any_str("@poseObject"), next);
			Dict_set(kid.u.p, any_str("@pose"), any_num(pl->pictureId));
		}
	}
}

static void apply_place(Any kid, const Avm1Place *place)
{
	bool wasPlacing = avm1_placing, mine = (((As3Dict *)kid.u.p)->clipMarks & CLIP_BY_SCRIPT) == 0;
	avm1_placing = true;
	if (place->events != NULL) {
		Dict_set(kid.u.p, any_str("@events"), any_raw((void *)place));
		for (int i = 0; i < place->eventCount; i++) {
			everMouseMove |= (place->events[i].flags & 0x08) != 0;
		}
		Avm1Timeline *t = timeline_of(kid);
		if (t != NULL) {
			t->place = place;
			t->hasEnterEvent = place_has_enter_frame(place);
			if (t->hasEnterEvent) {
				activate_up(t);
			}
		}
	}
	if (place->cxform != NULL && mine) {
		Any disp = display_of(kid);
		if (disp.tag == ANY_T_OBJ) {
			/* RGB multipliers and offsets in the display object's colour transform; the alpha multiplier is
			   set through _alpha below (Flash's AVM1 _alpha), and the alpha add term stays in the _ct row. */
			As3List *ct = List_new();
			for (int i = 0; i < 8; i++) {
				List_push(ct, any_num(i == 3 ? 1.0 : (Number)place->cxform[i]));
			}
			Any arg = any_obj(ct);
			dyn_callv(disp, "setOwnColorTransform", 1, &arg);
		}
	}
	if (place->alphaPlusOne && mine) {
		obj_set(kid, "_alpha", any_num((place->alphaPlusOne - 1) * (100.0 / 256)));
	}
	if ((place->hasMatrix || place->id > 0) && mine) {
		obj_set(kid, "_x", any_num(place->x));
		obj_set(kid, "_y", any_num(place->y));
		if (place->hasSkew) {
			((As3Dict *)kid.u.p)->clipMarks |= CLIP_SKEWED;
			Any disp = display_of(kid);
			if (disp.tag == ANY_T_OBJ) {
				Any args[4] = {any_num(place->ma), any_num(place->mb), any_num(place->mc), any_num(place->md)};
				dyn_callv(disp, "setMatrix2x2", 4, args);
			}
		} else {
			((As3Dict *)kid.u.p)->clipMarks &= (uint8_t)~CLIP_SKEWED;
			obj_set(kid, "_xscale", any_num(place->sx * 100));
			obj_set(kid, "_yscale", any_num(place->sy * 100));
			obj_set(kid, "_rotation", any_num(place->rotation));
		}
	}
	if (place->blend > 0 && place->blend < 15) {
		static const char *const blendModes[15] = {
			"normal", "normal", "layer", "multiply", "screen", "lighten", "darken",
			"difference", "add", "subtract", "invert", "alpha", "erase", "overlay", "hardlight"
		};
		Any disp = display_of(kid);
		if (disp.tag == ANY_T_OBJ) {
			dyn_set(disp, "blendMode", any_str(blendModes[place->blend]));
		}
	}
	if (place->clipDepth > 0) {
		Dict_set(kid.u.p, any_str("@clipDepth"), any_num(place->clipDepth));
		Any disp = display_of(kid);
		if (disp.tag == ANY_T_OBJ) {
			dyn_callv(disp, "setMaskLayer", 0, NULL);
		}
	}
	if (place->filters != NULL) { /* (an empty list: the move takes them away) */
		Any prevF = Dict_gets(kid.u.p, "@filters");
		if (prevF.tag != ANY_T_RAW || prevF.u.p != (void *)place->filters) {
			Dict_set(kid.u.p, any_str("@filters"), any_raw((void *)place->filters));
			Any disp = display_of(kid);
			if (disp.tag == ANY_T_OBJ) {
				As3List *fl = List_new();
				for (int i = 0; i < place->filterCount; i++) {
					const Avm1Filter *f = &place->filters[i];
					As3List *values = List_new();
					for (int k = 0; k < f->colors * 3 + f->numbers; k++) {
						List_push(values, any_num(f->v[k]));
					}
					Any a[5] = {any_num(f->kind), any_num(f->quality), any_num(f->flags), any_num(f->colors), any_obj(values)};
					Any item = flash_call("placedFilter", 5, a);
					if (item.tag == ANY_T_OBJ) {
						List_push(fl, item);
					}
				}
				dyn_set(disp, "filters", any_obj(fl));
			}
		}
	}
	avm1_placing = wasPlacing;
}

/* calls the clip's handler of that name (onLoad, onEnterFrame...), when it has one */
static void call_handler(Avm1 *vm, Any clip, const char *name)
{
	Any fn = obj_get(clip, name);
	if (!is_function(fn)) {
		return;
	}
	Any out;
	/* A new event gets its own instruction budget. Nested script calls
	   still share the caller's limit. */
	if (vm->depth == 0) {
		vm->steps = 0;
	}
	call_value(vm, fn, clip, 0, NULL, &out);
}

/* where a clip of this depth goes among the parent's children on the stage (SWF depths may be sparse): after the live
   siblings below it */
static int place_among(Any parent, Any self, int depth)
{
	As3List *siblings = Dict_gets(parent.u.p, "@childlist").u.p;
	int index = 0;
	for (uint32_t i = 0; i < siblings->length; i++) {
		Any other = LIST_AT(siblings, i);
		Any alive, level, display;
		if (is_dict(other) && other.u.p != self.u.p && own_member(other.u.p, "@alive", &alive) && alive.tag != ANY_T_UNDEF &&
			own_member(other.u.p, "@depth", &level) && any_to_num(level) < depth &&
			own_member(other.u.p, DISPLAY, &display)) {
			index++;
		}
	}
	return index;
}

/* Object.registerClass(linkage name, class): every clip of that symbol, attached or placed, is one of the class. null: no more */
static Any object_registerClass(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	const char *link = argc > 1 ? any_to_str(args[0]) : NULL;
	for (int i = 0; link != NULL && i < vm->symbolCount; i++) {
		if (strcmp(vm->symbols[i].name, link) == 0) {
			if (vm->classes == NULL) {
				AS3_STORE_WB(As3Dict *, vm->classes, Dict_new());
			}
			Dict_set(vm->classes, any_num(vm->symbols[i].id), is_function(args[1]) ? args[1] : ANY_NULL);
			return any_bool(true);
		}
	}
	return any_bool(false);
}

static Any class_of_symbol(Avm1 *vm, int id)
{
	return vm->classes == NULL ? ANY_UNDEF : Dict_get(vm->classes, any_num(id));
}

/* a child clip at a depth: made, bound by name, in the display list, its frame 1 run
   (data NULL: an empty clip) */
/* What stands on a clip's first frame, and in the clips on it, without running a script of them. Flash has it there before the
   init object of attachMovie and before onClipEvent(load): _width can be set and _root.a.b be read in them (@avm1_init_size) */
static bool placingFirst = false;

static void place_first(Avm1 *vm, Any kid)
{
	Avm1Timeline *t = timeline_of(kid);
	if (t == NULL) {
		return;
	}
	bool was = placingFirst;
	placingFirst = true;
	t->current = 1;
	run_frame(vm, kid, t);
	placingFirst = was;
}

/* The scripts of a clip that was made: hand-built DoInitAction, its load event and onLoad, then its frame 1 */
static void clip_start(Avm1 *vm, Any kid, const Avm1ClipData *data)
{
	Avm1Timeline *t = timeline_of(kid);
	bool ofClass = t != NULL && t->construct;
	/* DoInitAction of hand-built data first (avm1c runs it from its frame: blockInit), then onLoad, then its frame 1 */
	for (int i = 0; i < data->initCount; i++) {
		run_block(vm, kid, data->init[i], data->initLength[i]);
	}
	if (ofClass) { /* its class runs in its first frame (run_frame), before its onLoad */
		Avm1Clip_gotoAndPlay(vm, kid, 1);
	}
	if (t != NULL && !ofClass) { /* it plays from here on: its load event can stop it or send it to another frame (@avm1_load_event) */
		t->current = 1;
		timeline_set_playing(t, true);
		t->starting = true;
	}
	clip_event(vm, kid, 1); /* Load */
	call_handler(vm, kid, "onLoad");
	if (t != NULL && t->starting) {
		t->starting = false;
		run_frame(vm, kid, t);
	}
}

/* The children that place_first made start now, in the order they were placed; one may have been removed in the meantime */
static void start_kids(Avm1 *vm, Any clip, Avm1Timeline *t)
{
	As3List *list = Dict_gets(clip.u.p, "@childlist").u.p;
	if (vm->depth > 0 && vm->kidsQueue != NULL) {
		/* a clip attached by a running script: the children its first frame placed wait until the outermost script is done.
		   SM63: the room art (BackGFX, attached first) places TippingLogs and FallingLogs whose frame 1 attaches their
		   collision platform into Course.BPlatforms, which the same script attaches just after the art: inside the
		   attachMovie call BPlatforms is not there yet, the logs stayed without their platform and with _rotation undefined
		   (Char.xspeed became NaN). */
		bool queued = false;
		for (uint32_t i = 0; i < vm->kidsQueue->length && !queued; i++) {
			queued = LIST_AT(vm->kidsQueue, i).tag == ANY_T_OBJ && LIST_AT(vm->kidsQueue, i).u.p == clip.u.p;
		}
		if (!queued) {
			List_push(vm->kidsQueue, clip);
		}
		return;
	}
	while (t->kidsWait) {
		t->kidsWait = false;
		for (uint32_t i = 0; i < list->length; i++) {
			Any kid = LIST_AT(list, i);
			Avm1Timeline *k = is_dict(kid) ? timeline_of(kid) : NULL;
			if (k == NULL || !k->waits) {
				continue;
			}
			k->waits = false;
			if (Dict_gets(kid.u.p, "@alive").tag != ANY_T_UNDEF) {
				t->kidsWait = true; /* (its scripts can move the others in the list: once more from the start) */
				clip_start(vm, kid, Dict_gets(kid.u.p, "@data").u.p);
			}
		}
	}
}

static Any make_child(Avm1 *vm, Any parent, const char *name, int depth, const Avm1ClipData *data, const Avm1Place *place, Any init, Any artwork)
{
	if (!is_dict(parent) || !is_dict(Dict_gets(parent.u.p, "@children"))) {
		return ANY_UNDEF;
	}
	char depthBuf[16];
	bool depthStatic = false;
	const char *depthKey = depth_key_str(depth, depthBuf, &depthStatic);
	Any oldAtDepth = Dict_gets(Dict_gets(parent.u.p, "@children").u.p, depthKey);
	if (is_dict(oldAtDepth) && Dict_gets(oldAtDepth.u.p, "@alive").tag != ANY_T_UNDEF) {
		remove_child(vm, oldAtDepth); /* a new child at an occupied depth replaces the old one */
	}
	Any kid = clip_setup(vm, Dict_new(), parent, name, artwork);
	Any kidClass = data != NULL ? class_of_symbol(vm, data->id) : ANY_UNDEF;
	if (kidClass.tag == ANY_T_OBJ) {
		Dict_set(kid.u.p, any_str(PROTO), obj_get(kidClass, "prototype"));
	}
	if (!data && !place) {
		/* An empty dynamic clip can still have EnterFrame and children. */
		Avm1Clip_setTimeline(kid, 1, NULL, NULL, NULL, NULL, NULL, 0);
	}
	if (data != NULL) {
		clip_timeline_of(kid, data);
		Avm1Timeline *kt = timeline_of(kid);
		if (kt != NULL) {
			AS3_STORE_WB(Avm1Loaded *, kt->from, vm->from);
			clip_tell_url(vm, kid);
			kt->construct = kidClass.tag == ANY_T_OBJ;
		}
	}
	Dict_set(kid.u.p, any_str("@depth"), any_num(depth));
	Dict_set(kid.u.p, any_str("@data"), data != NULL ? any_raw((void *)data) : ANY_NULL);
	Dict_set(Dict_gets(parent.u.p, "@children").u.p, any_str(depthStatic ? depthKey : as3_strdup(depthKey)), kid);
	child_named(parent, name, kid);
	List_push(Dict_gets(parent.u.p, "@childlist").u.p, kid);
	Any pd = display_of(parent), kd = display_of(kid);
	if (pd.tag == ANY_T_OBJ && kd.tag == ANY_T_OBJ) {
		Any args[2] = { kd, any_num(place_among(parent, kid, depth)) }; /* (@childlist, what runs, stays in placement order) */
		dyn_callv(pd, "addChildAt", 2, args);
	}
	if (place != NULL) {
		Dict_set(kid.u.p, any_str("@placement"), any_raw((void *)place));
		((As3Dict *)kid.u.p)->clipMarks |= CLIP_PLACED;
		apply_place(kid, place);
	}
	if (data != NULL) {
		place_first(vm, kid);
		if (placingFirst) {
			Avm1Timeline *mine = timeline_of(kid), *above = timeline_of(parent);
			if (mine != NULL && above != NULL) {
				mine->waits = above->kidsWait = true;
				return kid;
			}
		}
		if (is_dict(init)) {
			As3Dict *d = init.u.p;
			for (uint32_t i = 0; i < d->length; i++) {
				const char *key = d->keys[i];
				if (key && key[0] != '@' && strcmp(key, PROTO)) {
					obj_set(kid, key, Dict_gets(d, key));
				}
			}
		}
		clip_start(vm, kid, data);
	}
	return kid;
}

/* a child clip out of its parent and the display list */
static void remove_child(Avm1 *vm, Any clip)
{
	if (!is_dict(clip) || Dict_gets(clip.u.p, "@alive").tag == ANY_T_UNDEF) {
		return; /* already removed: do not touch a replacement at the same depth/name */
	}
	Any parent = obj_get(clip, "_parent");
	if (parent.tag != ANY_T_OBJ) {
		return;
	}
	char depthBuf[16];
	bool depthStatic = false;
	const char *depthKey = depth_key_str((int)any_to_num(Dict_gets(clip.u.p, "@depth")), depthBuf, &depthStatic);
	Dict_set(Dict_gets(parent.u.p, "@children").u.p, any_str(depthStatic ? depthKey : as3_strdup(depthKey)), ANY_UNDEF);
	const char *nm = any_to_str(Dict_gets(clip.u.p, "_name"));
	if (nm != NULL && !child_unnamed(parent, nm, clip)) {
		Dict_set(parent.u.p, any_str(nm), ANY_UNDEF);
	}
	call_handler(vm, clip, "onUnload");
	Dict_set(clip.u.p, any_str("@alive"), ANY_UNDEF);
	vm->removals++;
	Avm1Timeline *kt = timeline_of(clip);
	if (kt != NULL) {
		kt->alive = false;
		if (kt->streamVoice >= 0 && vm->sound != NULL && vm->sound->stop != NULL) {
			vm->sound->stop(kt->streamVoice);
			kt->streamVoice = -1;
		}
	}
	Avm1Timeline *t = timeline_of(parent);
	if (t != NULL) {
		t->removedChildren = true;
		activate_up(t);
	}
	Any pd = display_of(parent), kd = display_of(clip);
	if (pd.tag == ANY_T_OBJ && kd.tag == ANY_T_OBJ) {
		if (Dict_gets(clip.u.p, "@maskDisp").tag == ANY_T_OBJ) {
			Dict_set(clip.u.p, any_str("@maskDisp"), ANY_NULL);
			dyn_set(kd, "mask", ANY_NULL);
		}
		dyn_callv(pd, "removeChild", 1, &kd);
	}
}

typedef struct ClipDepthItem {
	int depth;
	int clipDepth;
	Any kid;
	Any disp;
} ClipDepthItem;

/* Sync Flash clipDepth masking across children in ascending depth order. */
static void sync_clip_masks(Any clip, Avm1Timeline *t)
{
	As3List *list = t->kidList;
	if (list == NULL || list->length == 0) {
		t->hasClipMask = false;
		return;
	}
	ClipDepthItem stackBuf[64];
	ClipDepthItem *items = list->length <= 64 ? stackBuf : as3_alloc(sizeof(ClipDepthItem) * (size_t)list->length);
	int count = 0;
	for (uint32_t i = 0; i < list->length; i++) {
		Any kid = LIST_AT(list, i);
		if (!is_dict(kid) || Dict_gets(kid.u.p, "@alive").tag == ANY_T_UNDEF) {
			continue;
		}
		Any disp = display_of(kid);
		if (disp.tag != ANY_T_OBJ) {
			continue;
		}
		ClipDepthItem it;
		it.depth = (int)any_to_num(Dict_gets(kid.u.p, "@depth"));
		it.clipDepth = (int)any_to_num(Dict_gets(kid.u.p, "@clipDepth"));
		it.kid = kid;
		it.disp = disp;
		int j = count++;
		while (j > 0 && items[j - 1].depth > it.depth) {
			items[j] = items[j - 1];
			j--;
		}
		items[j].depth = it.depth;
		items[j].clipDepth = it.clipDepth;
		AS3_STORE_WB_ANY(items[j].kid, it.kid);
		AS3_STORE_WB_ANY(items[j].disp, it.disp);
	}
	int clipTo = INT32_MIN;
	Any maskDisp = ANY_NULL;
	bool anyClip = false;
	for (int i = 0; i < count; i++) {
		int d = items[i].depth;
		if (d > clipTo) {
			maskDisp = ANY_NULL;
		}
		Any wantMask = maskDisp.tag == ANY_T_OBJ ? maskDisp : ANY_NULL;
		Any prevMask = Dict_gets(items[i].kid.u.p, "@maskDisp");
		bool same = (prevMask.tag == ANY_T_OBJ && wantMask.tag == ANY_T_OBJ && prevMask.u.p == wantMask.u.p) ||
			(prevMask.tag != ANY_T_OBJ && wantMask.tag != ANY_T_OBJ);
		if (!same) {
			Dict_set(items[i].kid.u.p, any_str("@maskDisp"), wantMask);
			dyn_set(items[i].disp, "mask", wantMask);
		}
		if (items[i].clipDepth > 0) {
			maskDisp = items[i].disp;
			clipTo = items[i].clipDepth + PLACED_DEPTH;
			anyClip = true;
		}
	}
	if (!anyClip) {
		t->hasClipMask = false;
	}
}

/* the ButtonActionCondition bit of an AS2 handler (SWF19 ButtonActionCondition) */
static uint16_t button_condition(const char *handler)
{
	if (strcmp(handler, "onPress") == 0) {
		return 1 << 2; /* OVER_UP_TO_OVER_DOWN */
	}
	if (strcmp(handler, "onRelease") == 0) {
		return 1 << 3; /* OVER_DOWN_TO_OVER_UP */
	}
	if (strcmp(handler, "onRollOver") == 0) {
		return 1 << 0; /* IDLE_TO_OVER_UP */
	}
	if (strcmp(handler, "onRollOut") == 0) {
		return 1 << 1; /* OVER_UP_TO_IDLE */
	}
	if (strcmp(handler, "onReleaseOutside") == 0) {
		return 1 << 6; /* OUT_DOWN_TO_IDLE */
	}
	if (strcmp(handler, "onDragOut") == 0) {
		return 1 << 4; /* OVER_DOWN_TO_OUT_DOWN */
	}
	if (strcmp(handler, "onDragOver") == 0) {
		return 1 << 5; /* OUT_DOWN_TO_OVER_DOWN */
	}
	return 0;
}

static const struct { const char *name; uint32_t flag; } MOUSE_HANDLERS[] = { /* the flag: SWF19 ClipEventFlags */
	{"onPress", 0x400}, {"onRelease", 0x800}, {"onReleaseOutside", 0x1000}, {"onRollOver", 0x2000}, {"onRollOut", 0x4000},
	{"onDragOver", 0x8000}, {"onDragOut", 0x10000}};
enum { MOUSE_HANDLER_COUNT = sizeof MOUSE_HANDLERS / sizeof *MOUSE_HANDLERS, MOUSE_FLAGS = 0x1FC00 };

static bool alive(Any clip)
{
	return is_dict(clip) && Dict_gets(clip.u.p, "@alive").tag != ANY_T_UNDEF;
}

/* does this clip act as a button: it is one, or has a mouse handler; enabled = false: not */
static bool button_mode(Any clip)
{
	Any enabled = obj_get(clip, "enabled");
	if (enabled.tag != ANY_T_UNDEF && !any_to_bool(enabled)) {
		return false;
	}
	if (Dict_gets(clip.u.p, "@button").tag == ANY_T_RAW) {
		return true;
	}
	Any events = Dict_gets(clip.u.p, "@events");
	if (events.tag == ANY_T_RAW) {
		const Avm1Place *place = events.u.p;
		for (int i = 0; i < place->eventCount; i++) {
			if (place->events[i].flags & MOUSE_FLAGS) {
				return true;
			}
		}
	}
	for (int i = 0; i < MOUSE_HANDLER_COUNT; i++) {
		if (is_function(obj_get(clip, MOUSE_HANDLERS[i].name))) {
			return true;
		}
	}
	return false;
}

/* the clip that gets the mouse of this display object: the outermost one around it that acts as a button (Flash: what is
   inside such a clip gets nothing); undefined: none */
static Any mouse_owner(Any display)
{
	Any clip = ANY_UNDEF, owner = ANY_UNDEF;
	for (int i = 0; i < 64 && display.tag == ANY_T_OBJ && !is_dict(clip); i++) {
		clip = dyn_has(display, any_str("@avm1clip")) ? obj_get(display, "@avm1clip") : ANY_UNDEF; /* (a button has none) */
		display = dyn_get(display, "parent");
	}
	for (int i = 0; i < 256 && is_dict(clip); i++) {
		if (button_mode(clip)) {
			owner = clip;
		}
		clip = Dict_gets(clip.u.p, "_parent");
	}
	return owner;
}

/* DisplayObjectContainer.takesMouse: may the mouse go to this object; else it goes on to what is behind it. An input text takes it */
static Any avm1_takes_mouse(void *self, int argc, const Any *argv)
{
	(void)self;
	if (argc < 1 || argv[0].tag != ANY_T_OBJ) {
		return any_bool(false);
	}
	const As3Class *text = as3_class_named("TextField");
	if (text != NULL && as3_is(argv[0].u.p, text)) {
		Any type = dyn_get(argv[0], "type");
		if (type.tag == ANY_T_STR && strcmp(type.u.s, "input") == 0) {
			return any_bool(true);
		}
	}
	return any_bool(is_dict(mouse_owner(argv[0])));
}

/* the display object of clip.hitArea, another clip whose shape, seen or not, takes the mouse for a clip that acts as a button */
static Any hit_area(Any clip)
{
	Any area = obj_get(clip, "hitArea");
	Any display = is_dict(area) && alive(area) ? Dict_gets(area.u.p, DISPLAY) : ANY_UNDEF;
	return display.tag == ANY_T_OBJ && button_mode(clip) ? display : ANY_NULL;
}

/* DisplayObjectContainer.areaOf */
static Any avm1_area_of(void *self, int argc, const Any *argv)
{
	(void)self;
	Any clip = argc > 0 && argv[0].tag == ANY_T_OBJ && dyn_has(argv[0], any_str("@avm1clip")) ? obj_get(argv[0], "@avm1clip") : ANY_UNDEF;
	return is_dict(clip) ? hit_area(clip) : ANY_NULL;
}

void Avm1Movie_ownMouse(bool on)
{
	const As3Class *container = as3_class_named("DisplayObjectContainer");
	if (container != NULL) {
		dyn_set(any_class(container), "areaOf", on ? any_fn3(NULL, (void *)avm1_area_of, avm1_area_of) : ANY_NULL);
		dyn_set(any_class(container), "takesMouse", on ? any_fn3(NULL, (void *)avm1_takes_mouse, avm1_takes_mouse) : ANY_NULL);
	}
}

/* one mouse event of a clip: a button's records, the clip's own events (onClipEvent), its handler */
static void mouse_fire(Avm1 *vm2, Any clip, const char *handler)
{
	if (!alive(clip)) {
		return;
	}
	Any btn = Dict_gets(clip.u.p, "@button");
	if (btn.tag == ANY_T_RAW) { /* a button: its action records for this event, run in the clip that holds it (Flash) */
		Any holder = Dict_gets(clip.u.p, "_parent");
		if (!is_dict(holder)) {
			holder = clip;
		}
		const Avm1ButtonData *bd = btn.u.p;
		uint16_t cond = button_condition(handler);
		for (int i = 0; i < bd->recordCount; i++) {
			if ((bd->conditions[i] & cond) != 0) {
				run_block(vm2, holder, bd->code[i], bd->length[i]);
			}
		}
	}
	for (int i = 0; i < MOUSE_HANDLER_COUNT; i++) {
		if (strcmp(MOUSE_HANDLERS[i].name, handler) == 0) {
			clip_event(vm2, clip, MOUSE_HANDLERS[i].flag);
		}
	}
	Any fn = obj_get(clip, handler);
	Any out;
	if (is_function(fn)) {
		call_value(vm2, fn, clip, 0, NULL, &out);
	}
}

static bool same_clip(Any a, Any b)
{
	return is_dict(a) && is_dict(b) && a.u.p == b.u.p;
}

/* the mouse is over this clip now (undefined: over none that takes it) */
static void mouse_now_over(Avm1 *vm, Any owner)
{
	Any was = vm->overClip;
	if (same_clip(was, owner) || (!is_dict(was) && !is_dict(owner))) {
		return;
	}
	AS3_STORE_WB_ANY(vm->overClip, owner);
	if (!is_dict(vm->pressedClip)) {
		mouse_fire(vm, was, "onRollOut");
		mouse_fire(vm, owner, "onRollOver");
	} else if (same_clip(was, vm->pressedClip)) {
		mouse_fire(vm, was, "onDragOut");
	} else if (same_clip(owner, vm->pressedClip)) {
		mouse_fire(vm, owner, "onDragOver");
	}
}

/* onMouseDown and onMouseUp go to every clip, before the pressed one gets its onPress or onRelease (Flash; Ruffle player.rs): when the
   press meets a clip they are told from here, and Avm1Movie_mouse, which the platform calls for every press, has nothing left to tell */
static void mouse_tell(Avm1 *vm, Any clip, bool down);

/* The mouse events of the whole movie, heard at the root's display object, where they bubble to: each goes to one clip
   (mouse_owner). A release counts only on the clip that was pressed. One listener for the movie, not four for every clip. */
static Any avm1_on_mouse(void *self, int argc, const Any *argv)
{
	Any root = self != NULL ? obj_get(any_obj(self), "@avm1clip") : ANY_UNDEF;
	Any vmAny = obj_get(root, "@vm");
	if (!is_dict(root) || vmAny.tag != ANY_T_RAW || argc < 1 || argv[0].tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Avm1 *vm = vmAny.u.p;
	Any type = dyn_get(argv[0], "type");
	const char *name = type.tag == ANY_T_STR ? type.u.s : "";
	if (strcmp(name, "mouseOut") == 0) { /* (to where it goes now; a mouseOver follows when something is there) */
		mouse_now_over(vm, mouse_owner(dyn_get(argv[0], "relatedObject")));
		return ANY_UNDEF;
	}
	Any owner = mouse_owner(dyn_get(argv[0], "target"));
	bool down = strcmp(name, "mouseDown") == 0;
	if (down || strcmp(name, "mouseUp") == 0) {
		mouse_tell(vm, root, down);
		vm->mouseTold[down] = true;
	}
	if (strcmp(name, "mouseOver") == 0) {
		mouse_now_over(vm, owner);
	} else if (down) {
		AS3_STORE_WB_ANY(vm->pressedClip, owner);
		mouse_fire(vm, owner, "onPress");
	} else if (strcmp(name, "mouseUp") == 0) {
		if (same_clip(owner, vm->pressedClip)) {
			vm->pressedClip = ANY_UNDEF;
			mouse_fire(vm, owner, "onRelease");
		} else {
			Avm1Movie_mouseOutside(vm);
			mouse_fire(vm, owner, "onRollOver");
		}
	}
	return ANY_UNDEF;
}

static void list_buttons(Any clip, const char *path, Any stage, void (*found)(const char *, const char *, Number, Number, Number, Number))
{
	As3List *kids = is_dict(clip) ? Dict_gets(clip.u.p, "@childlist").u.p : NULL;
	Any disp = is_dict(clip) ? Dict_gets(clip.u.p, DISPLAY) : ANY_UNDEF;
	if (!alive(clip) || disp.tag != ANY_T_OBJ || !any_to_bool(dyn_get(disp, "visible"))) {
		return;
	}
	if (button_mode(clip)) {
		Any area = hit_area(clip), box = dyn_callv(area.tag == ANY_T_OBJ ? area : disp, "getBounds", 1, &stage);
		if (box.tag != ANY_T_UNDEF && box.tag != ANY_T_NULL && any_to_num(dyn_get(box, "width")) > 0) {
			found(path, "", any_to_num(dyn_get(box, "x")), any_to_num(dyn_get(box, "y")), any_to_num(dyn_get(box, "width")), any_to_num(dyn_get(box, "height")));
		}
		return; /* (what is inside gets nothing) */
	}
	for (uint32_t i = 0; kids != NULL && i < kids->length; i++) {
		Any kid = LIST_AT(kids, i);
		if (is_dict(kid)) {
			char longer[300];
			snprintf(longer, sizeof longer, "%s.%s", path, any_to_str(obj_get(kid, "_name")));
			list_buttons(kid, longer, stage, found);
		}
	}
}

void Avm1Movie_buttons(Any root, void (*found)(const char *path, const char *text, Number x, Number y, Number w, Number h))
{
	Any disp = is_dict(root) ? Dict_gets(root.u.p, DISPLAY) : ANY_UNDEF;
	if (disp.tag == ANY_T_OBJ) {
		list_buttons(root, "", dyn_get(disp, "stage"), found);
	}
}

static Any find_named(Any clip, const char *path, const char *name)
{
	As3List *kids = is_dict(clip) ? Dict_gets(clip.u.p, "@childlist").u.p : NULL;
	Any disp = is_dict(clip) ? Dict_gets(clip.u.p, DISPLAY) : ANY_UNDEF;
	if (!alive(clip) || disp.tag != ANY_T_OBJ || !any_to_bool(dyn_get(disp, "visible"))) {
		return ANY_UNDEF;
	}
	size_t have = strlen(path), want = strlen(name);
	if (have > want && path[have - want - 1] == '.' && strcmp(path + have - want, name) == 0) {
		return clip;
	}
	for (uint32_t i = 0; kids != NULL && i < kids->length; i++) {
		Any kid = LIST_AT(kids, i);
		if (is_dict(kid)) {
			char longer[300];
			snprintf(longer, sizeof longer, "%s.%s", path, any_to_str(obj_get(kid, "_name")));
			Any found = find_named(kid, longer, name);
			if (is_dict(found)) {
				return found;
			}
		}
	}
	return ANY_UNDEF;
}

Any Avm1Movie_find(Any root, const char *name)
{
	return find_named(root, "", name);
}

static bool reaches(Any stage, Any clip, Number x, Number y)
{
	Any at[2] = {any_num(x), any_num(y)};
	Any hit = dyn_callv(stage, "mouseTargetAt", 2, at);
	return hit.tag == ANY_T_OBJ && same_clip(mouse_owner(hit), clip);
}

bool Avm1Movie_pointOn(Any root, Any clip, Number *x, Number *y)
{
	Any disp = is_dict(clip) ? Dict_gets(clip.u.p, DISPLAY) : ANY_UNDEF;
	Any rootDisp = is_dict(root) ? Dict_gets(root.u.p, DISPLAY) : ANY_UNDEF;
	if (!alive(clip) || disp.tag != ANY_T_OBJ || rootDisp.tag != ANY_T_OBJ) {
		return false;
	}
	Any stage = dyn_get(rootDisp, "stage");
	Any box = dyn_callv(disp, "getBounds", 1, &stage);
	if (box.tag == ANY_T_UNDEF || box.tag == ANY_T_NULL) {
		return false;
	}
	Number bx = any_to_num(dyn_get(box, "x")), by = any_to_num(dyn_get(box, "y"));
	Number bw = any_to_num(dyn_get(box, "width")), bh = any_to_num(dyn_get(box, "height"));
	enum { SIDE = 9 };
	Number best = -1;
	for (int row = 0; row < SIDE; row++) {
		for (int col = 0; col < SIDE; col++) {
			Number fx = (col + 0.5) / SIDE - 0.5, fy = (row + 0.5) / SIDE - 0.5; /* (the middle first in worth) */
			Number far = fx * fx + fy * fy;
			if (best >= 0 && far >= best) {
				continue;
			}
			if (reaches(stage, clip, bx + bw * (fx + 0.5), by + bh * (fy + 0.5))) {
				best = far, *x = bx + bw * (fx + 0.5), *y = by + bh * (fy + 0.5);
			}
		}
	}
	/* the middle of what can be reached around that point: a pixel of the lower screen is several of the stage's */
	for (int side = 0; best >= 0 && side < 2; side++) {
		Number less = 0, more = 0;
		while (less < 200 && reaches(stage, clip, *x - (side == 0 ? less + 2 : 0), *y - (side == 1 ? less + 2 : 0))) {
			less += 2;
		}
		while (more < 200 && reaches(stage, clip, *x + (side == 0 ? more + 2 : 0), *y + (side == 1 ? more + 2 : 0))) {
			more += 2;
		}
		Number mx = *x + (side == 0 ? (more - less) / 2 : 0), my = *y + (side == 1 ? (more - less) / 2 : 0);
		if (reaches(stage, clip, mx, my)) {
			*x = mx, *y = my;
		}
	}
	return best >= 0;
}

void Avm1Movie_mouseOutside(Avm1 *vm)
{
	Any was = vm->pressedClip;
	vm->pressedClip = ANY_UNDEF;
	mouse_fire(vm, was, "onReleaseOutside");
}

/* the AS2 selection getters: the AS3 TextField's properties */
static Any text_selection(Any thisArg, const char *name)
{
	Any tf = is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@text") : ANY_UNDEF;
	return tf.tag == ANY_T_OBJ ? dyn_get(tf, name) : any_num(0);
}

static Any clip_getBeginIndex(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return text_selection(thisArg, "selectionBeginIndex");
}

static Any clip_getEndIndex(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return text_selection(thisArg, "selectionEndIndex");
}

static Any clip_getCaretIndex(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return text_selection(thisArg, "caretIndex");
}

/* MovieClip.getDepth() */static Any clip_getDepth(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@depth") : any_num(0);
}

/* MovieClip.removeTextField() (of a createTextField clip) */
static Any clip_removeTextField(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	remove_child(vm, thisArg);
	return ANY_UNDEF;
}

/* MovieClip.createEmptyMovieClip(name, depth) */static Any clip_createEmpty(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	const char *n = argc > 0 ? any_to_str(args[0]) : NULL;
	if (n == NULL) {
		return ANY_UNDEF;
	}
	return make_child(vm, thisArg, n, argc > 1 ? (int)any_to_num(args[1]) : 0, NULL, NULL, ANY_UNDEF, ANY_UNDEF);
}

/* MovieClip.removeMovieClip() */static Any clip_remove(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	Avm1_removeSprite(vm, ANY_UNDEF, thisArg);
	return ANY_UNDEF;
}

/* MovieClip.duplicateMovieClip(name, depth[, init object]): a copy of the clip (its timeline data and frame) */
static Any clip_duplicate(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	const char *name = argc > 0 ? any_to_str(args[0]) : NULL;
	if (name == NULL) {
		return ANY_UNDEF;
	}
	int depth = argc > 1 ? (int)any_to_num(args[1]) : 0;
	Any parent = obj_get(thisArg, "_parent");
	if (parent.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any d = is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@data") : ANY_UNDEF;
	const Avm1ClipData *data = d.tag == ANY_T_RAW ? d.u.p : NULL;
	Avm1Timeline *src = timeline_of(thisArg);
	Avm1Loaded *saved = movie_enter(vm, src != NULL ? src->from : vm->from);
	Any kid = make_child(vm, parent, name, depth, data, NULL, argc > 2 ? args[2] : ANY_UNDEF, ANY_UNDEF);
	movie_enter(vm, saved);
	Avm1Timeline *dst = timeline_of(kid);
	if (src != NULL && dst != NULL && data != NULL) {
		dst->current = src->current;
		run_frame(vm, kid, dst);
	}
	return kid;
}

/* MovieClip.swapDepths(target): with another clip (or the clip at that depth) of the same parent */
static Any clip_swapDepths(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any parent = obj_get(thisArg, "_parent");
	if (parent.tag != ANY_T_OBJ || argc < 1 || !is_dict(parent)) {
		return ANY_UNDEF;
	}
	As3Dict *kids = Dict_gets(parent.u.p, "@children").u.p;
	Any other = args[0];
	int d1 = (int)any_to_num(Dict_gets(thisArg.u.p, "@depth"));
	if (other.tag != ANY_T_OBJ) { /* a depth number */
		Number wanted = any_to_num(other);
		char k1Buf[16], k2Buf[16];
		bool k1Static = false, k2Static = false;
		if (!(wanted >= PLACED_DEPTH && wanted <= 2130690045)) { /* (Flash's own limits) */
			return ANY_UNDEF;
		}
		const char *k2 = depth_key_str((int)wanted, k2Buf, &k2Static);
		other = Dict_gets(kids, k2);
		if (!is_dict(other) || Dict_gets(other.u.p, "@alive").tag == ANY_T_UNDEF) { /* nobody is there: it moves */
			const char *k1 = depth_key_str(d1, k1Buf, &k1Static);
			Dict_set(kids, any_str(k1Static ? k1 : as3_strdup(k1)), ANY_UNDEF);
			Dict_set(kids, any_str(k2Static ? k2 : as3_strdup(k2)), thisArg);
			Dict_set(thisArg.u.p, any_str("@depth"), any_num((int)wanted));
			Any at[2] = { display_of(thisArg), any_num(place_among(parent, thisArg, (int)wanted)) };
			Any holder = display_of(parent);
			if (holder.tag == ANY_T_OBJ && at[0].tag == ANY_T_OBJ) {
				dyn_callv(holder, "setChildIndex", 2, at);
			}
			return ANY_UNDEF;
		}
	}
	if (other.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any p2 = obj_get(other, "_parent");
	if (p2.tag != ANY_T_OBJ || p2.u.p != parent.u.p) {
		return ANY_UNDEF; /* only siblings */
	}
	int d2 = (int)any_to_num(Dict_gets(other.u.p, "@depth"));
	if (d1 == d2) {
		return ANY_UNDEF;
	}
	char k1Buf[16], k2Buf[16];
	bool k1Static = false, k2Static = false;
	const char *k1 = depth_key_str(d1, k1Buf, &k1Static);
	const char *k2 = depth_key_str(d2, k2Buf, &k2Static);
	Dict_set(kids, any_str(k1Static ? k1 : as3_strdup(k1)), other);
	Dict_set(kids, any_str(k2Static ? k2 : as3_strdup(k2)), thisArg);
	Dict_set(thisArg.u.p, any_str("@depth"), any_num(d2));
	Dict_set(other.u.p, any_str("@depth"), any_num(d1));
	Any pd = display_of(parent), dd1 = display_of(thisArg), dd2 = display_of(other);
	if (pd.tag == ANY_T_OBJ && dd1.tag == ANY_T_OBJ && dd2.tag == ANY_T_OBJ) {
		Any sw[2] = { dd1, dd2 };
		dyn_callv(pd, "swapChildren", 2, sw);
	}
	return ANY_UNDEF;
}

/* the AS3 TextField's name for an AS2 TextField property: the same one for most. NULL: not one of them */
static const char *text_property_name(const char *name)
{
	static const char *const names[] = {"text", "htmlText", "border", "background", "wordWrap", "multiline",
		"autoSize", "selectable", "maxChars", "restrict", "type", "textColor", "embedFonts", "backgroundColor", "borderColor", "condenseWhite",
		"textWidth", "textHeight", "length"};
	static const char *const others[][2] = {{"scroll", "scrollV"}, {"maxscroll", "maxScrollV"}, {"bottomScroll", "bottomScrollV"},
		{"hscroll", "scrollH"}, {"maxhscroll", "maxScrollH"}, {"password", "displayAsPassword"}};
	for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
		if (name[0] == names[i][0] && strcmp(name, names[i]) == 0) {
			return names[i];
		}
	}
	for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++) {
		if (name[0] == others[i][0][0] && strcmp(name, others[i][0]) == 0) {
			return others[i][1];
		}
	}
	return NULL;
}

/* A text field or a button is a clip here, of its own class: what the movie puts on TextField.prototype or Button.prototype is its
   (@avm1_text_class). ADAPTATION: those prototypes go on to MovieClip.prototype, where the methods of all three are. */
static void set_kind(Avm1 *vm, Any kid, const char *kind)
{
	Any proto = obj_get(Dict_gets(vm->global, kind), "prototype");
	if (is_dict(proto)) {
		Dict_set(kid.u.p, any_str(PROTO), proto);
	}
}

/* MovieClip.createTextField(name, depth, x, y, width, height) */
static Any clip_createTextField(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (argc < 6 || any_to_str(args[0]) == NULL) {
		return ANY_UNDEF;
	}
	Any kid = make_child(vm, thisArg, any_to_str(args[0]), (int)any_to_num(args[1]), NULL, NULL, ANY_UNDEF, ANY_UNDEF);
	const As3Class *tfClass = as3_class_named("TextField");
	if (tfClass == NULL) {
		return kid;
	}
	Any tf = as3_newv(tfClass, 0, NULL);
	if (tf.tag != ANY_T_OBJ) {
		return kid;
	}
	dyn_set(tf, "width", any_num(any_to_num(args[4])));
	dyn_set(tf, "height", any_num(any_to_num(args[5])));
	Any kd = display_of(kid);
	if (kd.tag == ANY_T_OBJ) { /* the clip is at the field's place: _x and _y read it */
		dyn_set(kd, "x", any_num(any_to_num(args[2])));
		dyn_set(kd, "y", any_num(any_to_num(args[3])));
		dyn_callv(kd, "addChild", 1, &tf);
	}
	avm1_everText = true;
	Dict_set(kid.u.p, any_str("@text"), tf); /* the AS2 TextField properties go here */
	set_kind(vm, kid, "TextField");
	return kid;
}

static Any attach_symbol(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	const char *link = argc > 0 ? any_to_str(args[0]) : NULL;
	const char *name = argc > 1 ? any_to_str(args[1]) : NULL;
	if (link == NULL || name == NULL) {
		return ANY_UNDEF;
	}
	int depth = argc > 2 ? (int)any_to_num(args[2]) : 0;
	int id = -1;
	for (int i = 0; i < vm->symbolCount; i++) {
		if (strcmp(vm->symbols[i].name, link) == 0) {
			id = vm->symbols[i].id;
			break;
		}
	}
	for (int i = 0; i < vm->movieCount; i++) {
		if (vm->movie[i].id == id) {
			return make_child(vm, thisArg, name, depth, &vm->movie[i], NULL, argc > 3 ? args[3] : ANY_UNDEF, ANY_UNDEF);
		}
	}
	return ANY_UNDEF;
}

/* MovieClip.attachMovie(linkage, name, depth): a symbol of the SWF that the clip is of */
static Any clip_attach(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Avm1Timeline *t = timeline_of(thisArg);
	Avm1Loaded *saved = movie_enter(vm, t != NULL ? t->from : vm->from);
	Any made = attach_symbol(vm, thisArg, argc, args);
	movie_enter(vm, saved);
	return made;
}

static const Avm1TextVar *find_text_var(const Avm1 *vm, int id)
{
	int lo = 0, hi = vm->textVarCount - 1;
	while (lo <= hi) {
		int mid = lo + (hi - lo) / 2;
		int midId = vm->textVars[mid].id;
		if (midId == id) {
			return &vm->textVars[mid];
		}
		if (midId < id) {
			lo = mid + 1;
		} else {
			hi = mid - 1;
		}
	}
	return NULL;
}

static void sync_text_var(Avm1 *vm, Any kid, bool placed)
{
	if (!is_dict(kid)) {
		return;
	}
	Any tf = Dict_gets(kid.u.p, "@text");
	Any varAny = Dict_gets(kid.u.p, "@textVar");
	Any parent = Dict_gets(kid.u.p, "@textParent");
	if (tf.tag != ANY_T_OBJ || varAny.tag != ANY_T_STR || !is_dict(parent) ||
		Dict_gets(parent.u.p, "@alive").tag == ANY_T_UNDEF) {
		return;
	}
	As3Dict *savedScope = vm->scope;
	AS3_STORE_WB(As3Dict *, vm->scope, parent.u.p);
	Any val = var_get(vm, varAny.u.s);
	if (val.tag == ANY_T_UNDEF && placed) {
		/* Flash makes the variable, with the text the field was drawn with (none: it stays undefined) */
		Any own = dyn_get(tf, "text");
		if (own.tag == ANY_T_STR && own.u.s != NULL && own.u.s[0] != 0) {
			var_set(vm, varAny.u.s, own);
			Dict_set(kid.u.p, any_str("@textLast"), own);
		}
	}
	AS3_STORE_WB(As3Dict *, vm->scope, savedScope);
	if (val.tag == ANY_T_UNDEF) {
		return;
	}
	const char *str = any_to_str(val);
	if (str == NULL) {
		str = "";
	}
	Any last = Dict_gets(kid.u.p, "@textLast");
	if (last.tag == ANY_T_STR && strcmp(last.u.s, str) == 0) {
		return;
	}
	Dict_set(kid.u.p, any_str("@textLast"), any_str(as3_strdup(str)));
	Any isHtml = Dict_gets(kid.u.p, "@textHtml");
	if (isHtml.tag == ANY_T_BOOL && isHtml.u.b) {
		static As3DynSite htmlSite;
		dyn_set_site(&htmlSite, AS3_SCOPE_ALL, tf, "htmlText", any_str(str));
	} else {
		static As3DynSite textSite;
		dyn_set_site(&textSite, AS3_SCOPE_ALL, tf, "text", any_str(str));
	}
}

static void sync_bound_texts(Avm1 *vm)
{
	if (vm->boundTexts == NULL || vm->boundTexts->length == 0) {
		return;
	}
	uint32_t kept = 0;
	for (uint32_t i = 0; i < vm->boundTexts->length; i++) {
		Any kid = LIST_AT(vm->boundTexts, i);
		if (!is_dict(kid) || Dict_gets(kid.u.p, "@alive").tag == ANY_T_UNDEF) {
			continue;
		}
		if (kept != i) {
			List_set(vm->boundTexts, (int32_t)kept, kid);
		}
		kept++;
		sync_text_var(vm, kid, false);
	}
	if (kept < vm->boundTexts->length) {
		List_setLength(vm->boundTexts, kept, ANY_UNDEF);
	}
}

/* runs the current frame's scripts with the clip as scope (its own stack) */
/* the first of the timeline's places that is on this frame or a later one (they are in the order of their frames) */
static int first_place(const Avm1Place *places, int count, int frame)
{
	int lo = 0, hi = count;
	while (lo < hi) {
		int mid = lo + (hi - lo) / 2;
		if (places[mid].frame < frame) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	return lo;
}

/* vm->soon for the pictures that the frames from .. to place, with those in frame 1 of the clips they place */
static void tell_places(Avm1 *vm, const Avm1Place *places, int count, int from, int to, bool likely)
{
	uint8_t *told = vm->soonTold + (likely ? AVM1_IDS / 8 : 0);
	uint8_t *visited = !likely && vm->renewSoon ? vm->soonVisited : told;
	for (int i = first_place(places, count, from); i < count && places[i].frame <= to; i++) {
		int id = places[i].pictureId ? places[i].pictureId : places[i].id;
		if (id <= 0 || id >= AVM1_IDS || (visited[id >> 3] & (1u << (id & 7))) != 0) {
			continue;
		}
		uint8_t bit = (uint8_t)(1u << (id & 7));
		bool repeat = (told[id >> 3] & bit) != 0;
		if (visited != told) {
			visited[id >> 3] |= bit;
			vm->soonDirty = true;
		}
		told[id >> 3] |= bit;
		const Avm1ClipData *data = id < vm->librarySize ? vm->library[id] : NULL;
		if (data != NULL) {
			tell_places(vm, data->places, data->placeCount, 1, 1, likely);
		} else if (repeat && vm->renewSoon != NULL) {
			vm->renewSoon(id);
		} else {
			vm->soon(id, likely);
		}
	}
}

static void tell_ahead(Avm1 *vm, const Avm1Timeline *t, int from, int to, bool likely)
{
	if (vm->soonTold == NULL) {
		vm->soonTold = as3_alloc_atomic(AVM1_IDS / 4);
		memset(vm->soonTold, 0, AVM1_IDS / 4);
	}
	if (!likely && vm->renewSoon && !vm->soonVisited) {
		vm->soonVisited = as3_alloc_atomic(AVM1_IDS / 8);
		memset(vm->soonVisited, 0, AVM1_IDS / 8);
	}
	tell_places(vm, t->places, t->placeCount, from, to, likely);
}

/* A clip that stands still, the movie or one a level or two below it, often holds the scenes of the game: a script sends it on
   to the next (Lume: 1, 11, 21). What the next frame that places anything needs is told as likely */
static void tell_likely(Avm1 *vm, Avm1Timeline *t, int levels)
{
	if (t->from != NULL) {
		return; /* (the ids told are the game's own) */
	}
	if (!t->playing && t->likely != t->current && t->current < t->count) {
		t->likely = t->current;
		int next = first_place(t->places, t->placeCount, t->current + 1);
		while (next < t->placeCount && t->places[next].id <= 0) {
			next++;
		}
		if (next < t->placeCount) {
			tell_ahead(vm, t, t->places[next].frame, t->places[next].frame, true);
		}
	}
	for (uint32_t i = 0; levels > 0 && t->kidList != NULL && i < t->kidList->length; i++) {
		Any kid = LIST_AT(t->kidList, i);
		Avm1Timeline *k = is_dict(kid) ? timeline_of(kid) : NULL;
		if (k != NULL && k->alive) {
			tell_likely(vm, k, levels - 1);
		}
	}
}

/* The clip shows this frame now: what its next AVM1_AHEAD frames need. A jump tells nothing yet: most clips stop on the frame
   they start with, and Lume keeps whole rooms so. Playing on, the first frame looks at all of them, then only the last is new */
static void look_ahead(Avm1 *vm, Avm1Timeline *t, int frame, bool playedOn)
{
	bool first = !t->looked;
	t->looked = playedOn;
	if (!playedOn || vm->soon == NULL || t->from != NULL || t->placeCount == 0 || (!first && frame + AVM1_AHEAD > t->count)) {
		return;
	}
	tell_ahead(vm, t, first ? frame + 1 : frame + AVM1_AHEAD, frame + AVM1_AHEAD, false);
}


static void run_frame_in(Avm1 *vm, Any clip, Avm1Timeline *t)
{
	/* only this frame's own DoActions wait: a child placed here runs its frame 1 as before */
	bool queue = vm->queueGoto && vm->depth > 0;
	vm->queueGoto = false;
	if (t->code == NULL || t->current < 1 || t->current > t->count) {
		return;
	}
	if (t->kidsWait && !placingFirst) {
		int asked = t->current;
		start_kids(vm, clip, t);
		if (t->current != asked) {
			return; /* a child's script sent it on */
		}
	}
	bool placed = t->placed && t->displayed == t->current; /* place_first did it: only the scripts are left */
	t->placed = placingFirst;
	Dict_set(clip.u.p, any_str("_currentframe"), any_num(t->current));
	/* the frame's place objects: a sprite is made (its frame 1 runs), a depth is emptied */
	As3Dict *kids = Dict_gets(clip.u.p, "@children").u.p;
	/* A seek applies the surviving display changes but skips intermediate scripts. */
	int target = t->current, from = t->displayed;
	t->displayed = target;
	bool rewind = target < from;
	bool seek = rewind || target > from + 1;
	int start = rewind ? 1 : seek ? from + 1 : target;
	int lo = first_place(t->places, t->placeCount, start);
	int end = lo;
	int maxDepth = 0;
	while (!placed && end < t->placeCount && t->places[end].frame <= target) {
		if (t->places[end].depth > maxDepth) {
			maxDepth = t->places[end].depth;
		}
		end++;
	}
	int *last = NULL;
	if (seek && end > lo && maxDepth <= 65535) {
		/* Depths in the SWF are unsigned 16-bit values. Zero denotes no replacement. */
		size_t bytes = ((size_t)maxDepth + 1) * sizeof(int);
		last = as3_alloc(bytes);
		memset(last, 0, bytes);
		for (int i = lo; i < end; i++) {
			if (t->places[i].id >= 0 && t->places[i].depth >= 0) {
				last[t->places[i].depth] = i + 1;
			}
		}
	}
	if (t->blockInit != NULL && !queue && !placed) { /* the classes these frames define, before the clips they place (which can be of them);
		   a running script's goto queues them below instead (Flash 32: the script's next lines run first) */
		for (int32_t b = t->first[start - 1]; b < t->first[target] && target == t->current; b++) {
			if (t->blockInit[b] >= 0) {
				run_init_block(vm, clip, t, b);
			}
		}
	}
	if (rewind) {
		As3List *list = Dict_gets(clip.u.p, "@childlist").u.p;
		for (uint32_t i = 0; i < list->length; i++) {
			Any child = List_get(list, (int32_t)i);
			if (!is_dict(child) || Dict_gets(child.u.p, "@alive").tag == ANY_T_UNDEF) {
				continue;
			}
			Any placed = Dict_gets(child.u.p, "@placement");
			if (placed.tag == ANY_T_RAW && ((const Avm1Place *)placed.u.p)->frame > target &&
				any_to_num(Dict_gets(child.u.p, "@depth")) < 0) { /* (one that swapDepths took from the timeline stays) */
				remove_child(vm, child);
			}
		}
	}
	for (int i = lo; i < end; i++) {
		const Avm1Place *pl = &t->places[i];
		if (t->current != target) {
			return;
		}
		if (last && pl->depth >= 0 && pl->id != -1 && last[pl->depth] > i + 1) {
			continue;
		}
		if (pl->clipDepth > 0) {
			t->hasClipMask = true;
		}
		char depthBuf[16];
		bool depthStatic = false;
		const char *depthKey = depth_key_str(pl->depth + PLACED_DEPTH, depthBuf, &depthStatic);
		Any old = Dict_gets(kids, depthKey);
		if (pl->id == -1) {
			if (old.tag == ANY_T_OBJ) {
				apply_place(old, pl);
				update_pose(vm, old, pl);
			}
			continue;
		}
		if (pl->id == 0) {
			if (old.tag == ANY_T_OBJ) {
				remove_child(vm, old);
			}
			continue;
		}
		bool inheritPos = false;
		bool inheritAlpha = false;
		Number savedX = 0, savedY = 0, savedSx = 100, savedSy = 100, savedRot = 0, savedAlpha = 100;
		if (old.tag == ANY_T_OBJ) {
			Any previous = Dict_gets(old.u.p, "@placement");
			if (previous.tag == ANY_T_RAW && previous.u.p == pl) {
				if (rewind) {
					Dict_set(old.u.p, any_str("@events"), ANY_UNDEF);
					Avm1Timeline *ot = timeline_of(old);
					if (ot != NULL) {
						ot->place = NULL;
						ot->hasEnterEvent = false;
					}
					apply_place(old, pl);
					update_pose(vm, old, pl);
				}
				continue; /* looping back over the same placement */
			}
			if (!pl->hasMatrix) {
				inheritPos = true;
				savedX = any_to_num(obj_get(old, "_x"));
				savedY = any_to_num(obj_get(old, "_y"));
				savedSx = any_to_num(obj_get(old, "_xscale"));
				savedSy = any_to_num(obj_get(old, "_yscale"));
				savedRot = any_to_num(obj_get(old, "_rotation"));
			}
			if (!pl->alphaPlusOne) {
				inheritAlpha = true;
				savedAlpha = any_to_num(obj_get(old, "_alpha"));
			}
			remove_child(vm, old);
		}
		const Avm1ClipData *data = NULL;
		/* The packer emits clips in character order. Hand-built tables can
		   use arbitrary order, so build the index once when the movie opens. */
		if (pl->id >= 0 && pl->id < vm->librarySize) {
			data = vm->library[pl->id];
		}
		const Avm1ButtonData *button = NULL;
		for (int k = 0; k < vm->buttonCount; k++) {
			if (vm->buttons[k].id == pl->id) {
				button = &vm->buttons[k];
				break;
			}
		}
		Any picture = ANY_UNDEF;
		if (data == NULL && vm->picture != NULL) {
			picture = picture_of(vm, pl->pictureId ? pl->pictureId : pl->id);
		}
		if (data == NULL && button == NULL && picture.tag != ANY_T_OBJ) {
			continue;
		}
		char name[64];
		if (pl->name != NULL && pl->name[0] != 0) {
			size_t nlen = strlen(pl->name);
			if (nlen >= sizeof name) {
				nlen = sizeof name - 1;
			}
			memcpy(name, pl->name, nlen);
			name[nlen] = 0;
		} else {
			fmt_prefix_int(name, sizeof name, "depth", pl->depth);
		}
		bool direct = picture.tag == ANY_T_OBJ && !button && !pl->pictureId && !pl->name &&
			!pl->eventCount && !pl->clipDepth && !pl->filterCount && !pl->blend &&
			((As3Object *)picture.u.p)->klass == as3_class_named("SwfShape");
		Any kid = make_child(vm, clip, name, pl->depth + PLACED_DEPTH, data, pl, ANY_UNDEF, direct ? picture : ANY_UNDEF);
		avm1_placing = true;
		if (inheritPos && kid.tag == ANY_T_OBJ) {
			obj_set(kid, "_x", any_num(savedX));
			obj_set(kid, "_y", any_num(savedY));
			obj_set(kid, "_xscale", any_num(savedSx));
			obj_set(kid, "_yscale", any_num(savedSy));
			obj_set(kid, "_rotation", any_num(savedRot));
		}
		if (inheritAlpha && kid.tag == ANY_T_OBJ) {
			obj_set(kid, "_alpha", any_num(savedAlpha));
		}
		avm1_placing = false;
		if (!direct && picture.tag == ANY_T_OBJ) {
			Any container = display_of(kid);
			if (container.tag == ANY_T_OBJ) {
				dyn_callv(container, "addChild", 1, &picture);
				if (pl->pictureId) {
					Dict_set(kid.u.p, any_str("@poseObject"), picture);
					Dict_set(kid.u.p, any_str("@pose"), any_num(pl->pictureId));
				}
			}
			const Avm1TextVar *tv = find_text_var(vm, pl->id);
			if (tv != NULL) {
				avm1_everText = true;
				Dict_set(kid.u.p, any_str("@text"), picture);
				set_kind(vm, kid, "TextField");
				if (tv->varName != NULL && tv->varName[0] != 0) {
					Dict_set(kid.u.p, any_str("@textVar"), any_str(tv->varName));
					Dict_set(kid.u.p, any_str("@textHtml"), any_bool(tv->isHtml));
					Dict_set(kid.u.p, any_str("@textParent"), clip);
					List_push(vm->boundTexts, kid);
					sync_text_var(vm, kid, true);
				}
			}
		}
		if (button != NULL) {
			Dict_set(kid.u.p, any_str("@button"), any_raw((void *)button));
			set_kind(vm, kid, "Button");
		}
	}
	if (t->hasClipMask) {
		sync_clip_masks(clip, t);
	}
	if (placingFirst) {
		return;
	}
	look_ahead(vm, t, target, target == from + 1 && target > 1);
	int frame = target;
	if (!seek && vm->sound != NULL) {
		if (t->streamStartFrame > 0 && frame == t->streamStartFrame && t->streamVoice < 0 &&
			vm->sound->load != NULL && vm->sound->play != NULL) {
			char sname[32];
			fmt_prefix_int(sname, sizeof sname, "stream_", t->clipId);
			int sid = sound_of(vm, sname, 0);
			if (sid >= 0) {
				t->streamVoice = vm->sound->play(sid, 0, 1, 100, 0);
			}
		}
		for (int i = 0; i < t->soundCount; i++) {
			const Avm1SoundEvent *ev = &t->sounds[i];
			if (ev->frame != frame) {
				continue;
			}
			if (ev->flags & 1) { /* SyncStop */
				for (int j = t->voiceCount - 1; j >= 0; j--) {
					if (t->voices[j].soundId == ev->id) {
						if (vm->sound->stop != NULL && t->voices[j].voice >= 0) {
							vm->sound->stop(t->voices[j].voice);
						}
						for (int k = 0; k < (int)(sizeof vm->fading / sizeof *vm->fading); k++) {
							if (vm->fading[k].voice == t->voices[j].voice) { /* (its number can be another sound's next) */
								vm->fading[k].event = NULL;
							}
						}
						t->voices[j] = t->voices[--t->voiceCount];
					}
				}
				continue;
			}
			if (ev->flags & 2) { /* SyncNoMultiple */
				bool playing = false;
				for (int j = 0; j < t->voiceCount; j++) {
					if (t->voices[j].soundId == ev->id && t->voices[j].voice >= 0 &&
						(vm->sound->finished == NULL || !vm->sound->finished(t->voices[j].voice))) {
						playing = true;
						break;
					}
				}
				if (playing) {
					continue;
				}
			}
			if (vm->sound->load != NULL && vm->sound->play != NULL) {
				int sid = sound_of(vm, NULL, ev->id);
				if (sid >= 0) {
					int voice = vm->sound->play(sid, 0, ev->loops > 0 ? ev->loops : 1, 100, 0);
					if (voice >= 0) {
						if (vm->sound->finished != NULL) {
							for (int j = t->voiceCount - 1; j >= 0; j--) {
								if (vm->sound->finished(t->voices[j].voice)) {
									t->voices[j] = t->voices[--t->voiceCount];
								}
							}
						}
						if (t->voiceCount >= 16) {
							memmove(&t->voices[0], &t->voices[1], 15 * sizeof t->voices[0]);
							t->voiceCount = 15;
						}
						t->voices[t->voiceCount].soundId = ev->id;
						t->voices[t->voiceCount].voice = voice;
						t->voiceCount++;
						if (ev->levelCount > 0) {
							fade_start(vm, ev, voice);
						}
					}
				}
			}
		}
	}
	if (t->construct) {
		t->construct = false;
		Any made;
		call_value(vm, class_of_symbol(vm, t->clipId), clip, 0, NULL, &made);
	}
	if (t->blockInit != NULL) {
		/* the DoInitAction blocks of the frames a goto went past (start .. frame - 1): Flash runs them, not
		   those frames' DoAction blocks (a running script's goto: once a function returns or the script ends) */
		for (int f = start; f < frame && f <= t->count && frame == t->current; f++) {
			for (int32_t b = t->first[f - 1]; b < t->first[f] && frame == t->current; b++) {
				if (t->blockInit[b] >= 0) {
					if (queue) {
						queue_init_block(vm, clip, t, b);
					} else {
						run_init_block(vm, clip, t, b);
					}
				}
			}
		}
	}
	if (queue && t->starting) { /* sent on by its load event: frame 1's scripts are not lost, they run before this frame's */
		t->starting = false;
		for (int32_t b = t->first[0]; frame != 1 && b < t->first[1]; b++) {
			if (t->blockInit == NULL || t->blockInit[b] < 0) {
				List_push(vm->actionQueue, clip);
				List_push(vm->actionQueue, any_raw((void *)t->code[b]));
				List_push(vm->actionQueue, any_num(t->length[b]));
			}
		}
	}
	if (queue) {
		/* the frame's DoInitAction blocks wait for the next function return or the script's end (Flash 32:
		   the calling script's next lines run first); its DoActions wait for the outermost script */
		for (int32_t b = t->first[frame - 1]; b < t->first[frame]; b++) {
			if (t->blockInit != NULL && t->blockInit[b] >= 0) {
				queue_init_block(vm, clip, t, b);
				continue;
			}
			List_push(vm->actionQueue, clip);
			List_push(vm->actionQueue, any_raw((void *)t->code[b]));
			List_push(vm->actionQueue, any_num(t->length[b]));
		}
		return;
	}
	/* Every DoAction block of the frame that was entered runs, also when a block sent this clip to another frame on the way:
	   Flash's goto takes effect at once (_currentframe is the new one) and the frame's remaining blocks still run. SM63's
	   GoldCoins with bounce need it: frame 1 calls bouncefunction() (not there yet: a call of a missing function fails
	   silently in AS1/AS2), then GotoFrame, and the frame's next block is the one that makes bouncefunction. */
	for (int32_t b = t->first[frame - 1]; b < t->first[frame]; b++) {
		if (Dict_gets(clip.u.p, "@alive").tag == ANY_T_UNDEF) {
			break; /* a block removed this clip */
		}
		if (t->blockInit != NULL && t->blockInit[b] >= 0) {
			run_init_block(vm, clip, t, b);
			continue;
		}
		/* End terminates this DoAction, not the other blocks on its frame. */
		run_block(vm, clip, t->code[b], t->length[b]);
	}
}

/* a DoInitAction block that a running script's goto reached: it waits in vm->initQueue */
static void queue_init_block(Avm1 *vm, Any clip, Avm1Timeline *t, int32_t b)
{
	List_push(vm->initQueue, clip);
	List_push(vm->initQueue, any_raw(t));
	List_push(vm->initQueue, any_num(b));
}

/* the DoInitAction blocks that gotos queued, in order: after a function call returns and before the
   outermost script's queued DoActions (Flash 32) */
static void drain_inits(Avm1 *vm)
{
	if (vm->drainingInits || vm->initQueue == NULL || vm->initQueue->length == 0) {
		return;
	}
	vm->drainingInits = true;
	for (uint32_t i = 0; i + 2 < vm->initQueue->length; i += 3) {
		Any clip = LIST_AT(vm->initQueue, i);
		Any t = LIST_AT(vm->initQueue, i + 1);
		Any b = LIST_AT(vm->initQueue, i + 2);
		if (!is_dict(clip) || Dict_gets(clip.u.p, "@alive").tag == ANY_T_UNDEF || timeline_of(clip) != t.u.p) {
			continue; /* a clip removed in the meantime runs nothing */
		}
		run_init_block(vm, clip, t.u.p, (int32_t)b.u.n);
	}
	List_setLength(vm->initQueue, 0, ANY_UNDEF);
	vm->drainingInits = false;
}

/* a frame of a clip, with the library of the SWF it is of */
static void run_frame(Avm1 *vm, Any clip, Avm1Timeline *t)
{
	Avm1Loaded *saved = movie_enter(vm, t->from);
	run_frame_in(vm, clip, t);
	movie_enter(vm, saved);
}

/* a DoInitAction block of a frame (Avm1ClipData.blockInit): once a movie for its sprite */
static void run_init_block(Avm1 *vm, Any clip, Avm1Timeline *t, int32_t b)
{
	int id = t->blockInit[b];
	Avm1Loaded *saved = movie_enter(vm, t->from);
	if (id < 0 || id > 65535 || (vm->initDone[id >> 3] & (1u << (id & 7))) != 0) {
		movie_enter(vm, saved);
		return;
	}
	vm->initDone[id >> 3] |= (uint8_t)(1u << (id & 7));
	bool placing = placingFirst;
	placingFirst = false;
	run_block(vm, clip, t->code[b], t->length[b]);
	placingFirst = placing;
	movie_enter(vm, saved);
}

/* a goto's frame: when running code asked for it, the frame's display changes are made now and
   its DoActions wait in vm->actionQueue until the outermost script has finished (Flash runs the
   rest of the calling script first: _currentframe is already the new frame there) */
static void goto_run_frame(Avm1 *vm, Any clip, Avm1Timeline *t)
{
	vm->queueGoto = true;
	run_frame(vm, clip, t);
	vm->queueGoto = false;
}

/* the waiting children of the clips a running script attached: their frame 1 scripts start now that no script runs */
static void drain_kids(Avm1 *vm)
{
	if (vm->drainingKids || vm->depth != 0 || vm->kidsQueue == NULL || vm->kidsQueue->length == 0) {
		return;
	}
	vm->drainingKids = true;
	for (uint32_t i = 0; i < vm->kidsQueue->length; i++) {
		Any clip = LIST_AT(vm->kidsQueue, i);
		if (!is_dict(clip) || Dict_gets(clip.u.p, "@alive").tag == ANY_T_UNDEF) {
			continue;
		}
		Avm1Timeline *t = timeline_of(clip);
		if (t != NULL && t->kidsWait) {
			start_kids(vm, clip, t); /* (depth is 0 now: the children run; what they attach in turn is queued behind) */
		}
	}
	List_setLength(vm->kidsQueue, 0, ANY_UNDEF);
	vm->drainingKids = false;
}

/* the DoActions that gotos queued, in the order they were asked for (one queued now runs too) */
static void drain_actions(Avm1 *vm)
{
	if (vm->drainingInits) {
		return; /* an init block ending: the DoActions wait until every queued init has run */
	}
	if (vm->depth == 0) {
		drain_inits(vm);
		drain_kids(vm);
	}
	if (vm->drainingQueue || vm->depth != 0 || vm->actionQueue == NULL || vm->actionQueue->length == 0) {
		return;
	}
	vm->drainingQueue = true;
	for (uint32_t i = 0; i + 2 < vm->actionQueue->length; i += 3) {
		Any clip = LIST_AT(vm->actionQueue, i);
		Any code = LIST_AT(vm->actionQueue, i + 1);
		Any length = LIST_AT(vm->actionQueue, i + 2);
		/* a clip removed in the meantime runs nothing */
		if (!is_dict(clip) || Dict_gets(clip.u.p, "@alive").tag == ANY_T_UNDEF) {
			continue;
		}
		run_block(vm, clip, (const unsigned char *)code.u.p, (uint32_t)length.u.n);
	}
	List_setLength(vm->actionQueue, 0, ANY_UNDEF);
	vm->drainingQueue = false;
}

/* one action block of the clip on its own stack */
static void run_block(Avm1 *vm, Any clip, const unsigned char *code, uint32_t length)
{
	if (code == NULL || vm->depth >= AVM1_MAX_DEPTH) {
		return;
	}
	As3List *savedPool = vm->constantPool;
	uint32_t savedBase = vm->stackBase;
	uint32_t savedLen = vm->stack->length;
	As3Dict *savedScope = vm->scope;
	Any savedThis = vm->thisArg, savedClip = vm->baseClip;
	const unsigned char *savedCode = vm->code;
	uint32_t savedAt = vm->at, savedLength = vm->length;
	Any savedReturn = vm->returnValue;
	bool savedReturned = vm->returned;
	Any *savedRegs = vm->registers;
	int savedRegCount = vm->registerCount;
	vm->stackBase = savedLen;
	AS3_STORE_WB(As3Dict *, vm->scope, clip.u.p);
	AS3_STORE_WB_ANY(vm->thisArg, clip); /* a frame script's this is the clip */
	AS3_STORE_WB_ANY(vm->baseClip, clip);
	vm->code = code;
	vm->length = length;
	vm->at = 0;
	if (vm->depth == 0) {
		vm->steps = 0;
	}
	bool returned = false;
	Avm1 *savedVm = activeVm;
	activeVm = vm;
	Avm1Timeline *own = timeline_of(clip);
	Avm1Loaded *savedFrom = movie_enter(vm, own != NULL ? own->from : vm->from);
	vm->depth++;
	As3Dict *savedBlockClip = vm->blockClip;
	int savedBlockDepth = vm->blockDepth;
	AS3_STORE_WB(As3Dict *, vm->blockClip, is_dict(clip) ? clip.u.p : NULL);
	vm->blockDepth = vm->depth;
	if (vm->prof != NULL) {
		Avm1Prof *prof = vm->prof;
		uint32_t prevIdx = prof->currentIdx;
		uint64_t prevChildUs = prof->childUs, prevChildAlloc = prof->childAlloc;
		uint32_t idx = prof_find_or_add(prof, code, length, "(block)");
		prof->currentIdx = idx;
		prof->childUs = 0;
		prof->childAlloc = 0;
		uint64_t t0 = as3_gc_now_us ? as3_gc_now_us() : 0;
		size_t a0 = as3_allocated;
		uint32_t s0 = vm->steps, cs0 = vm->compiledSteps;
		run_to(vm, vm->length, false, &returned);
		uint64_t dt = (as3_gc_now_us ? as3_gc_now_us() : 0) - t0;
		uint64_t da = as3_allocated >= a0 ? (uint64_t)(as3_allocated - a0) : 0;
		if (idx != UINT32_MAX) {
			Avm1BodyStat *b = &prof->bodies[idx];
			b->calls++;
			b->exclusiveUs += dt > prof->childUs ? dt - prof->childUs : 0;
			b->allocBytes += da > prof->childAlloc ? da - prof->childAlloc : 0;
			b->steps += vm->steps - s0;
			b->compiledSteps += vm->compiledSteps - cs0;
		}
		prof->currentIdx = prevIdx;
		prof->childUs = prevChildUs + dt;
		prof->childAlloc = prevChildAlloc + da;
	} else {
		run_guarded(vm, NULL, &returned);
	}
	AS3_STORE_WB(As3Dict *, vm->blockClip, savedBlockClip);
	vm->blockDepth = savedBlockDepth;
	vm->depth--;
	movie_enter(vm, savedFrom);
	activeVm = savedVm;
	AS3_STORE_WB(As3List *, vm->constantPool, savedPool);
	if (vm->stack->length > savedLen) {
		List_setLength(vm->stack, savedLen, ANY_UNDEF);
	}
	vm->stackBase = savedBase;
	AS3_STORE_WB(As3Dict *, vm->scope, savedScope);
	AS3_STORE_WB_ANY(vm->thisArg, savedThis);
	AS3_STORE_WB_ANY(vm->baseClip, savedClip);
	AS3_STORE_WB(Any *, vm->registers, savedRegs);
	vm->registerCount = savedRegCount;
	vm->code = savedCode;
	vm->at = savedAt;
	vm->length = savedLength;
	AS3_STORE_WB_ANY(vm->returnValue, savedReturn);
	vm->returned = savedReturned;
	drain_actions(vm);
}

static int frame_of(Avm1Timeline *t, Any v)
{
	if (v.tag == ANY_T_NUM) {
		return AS3_INT(v.u.n);
	}
	if (v.tag == ANY_T_STR && t->labels != NULL) {
		for (int i = 0; i < t->count; i++) {
			if (t->labels[i] != NULL && strcmp(t->labels[i], v.u.s) == 0) {
				return i + 1;
			}
		}
		for (int i = 0; i < t->count; i++) { /* AVM1's labels are the same in capitals and small letters */
			const char *x = t->labels[i], *y = v.u.s;
			while (x != NULL && *x != 0 && tolower((unsigned char)*x) == tolower((unsigned char)*y)) {
				x++, y++;
			}
			if (x != NULL && *x == 0 && *y == 0) {
				return i + 1;
			}
		}
	}
	/* Concatenating a prefix and an animation index can leave a decimal
	   string. Preserve explicit labels and reject partially numeric names. */
	if (v.tag == ANY_T_STR && v.u.s != NULL) {
		int frame = 0;
		for (const char *c = v.u.s; *c; c++) {
			if (*c < '0' || *c > '9') {
				return 0;
			}
			if (frame < 65536) {
				frame = frame * 10 + (*c - '0');
			}
		}
		return frame;
	}
	return 0;
}

/* the frame a goto's argument names, and whose: *clip becomes the clip a path leads to. A whole number is a frame. Any other value
   is text: a label or a frame number, after "path:" or "path." when it has one ("/menu:2", "_parent.door.open"). So
   gotoAndStop(2.5) asks for frame 5 of a clip named "2" and does nothing (Ruffle: movie_clip.rs goto_frame; the order of the
   steps is IsaacRecomp's frameFromValue). 0: no such frame */
static int goto_frame(Avm1 *vm, Any *clip, Any v)
{
	Avm1Timeline *t = timeline_of(*clip);
	bool whole = v.tag == ANY_T_NUM && v.u.n == as3_floor(v.u.n);
	if (t == NULL || whole || (v.tag != ANY_T_NUM && v.tag != ANY_T_STR)) {
		return t == NULL ? 0 : frame_of(t, v);
	}
	const char *text = any_String(v);
	int frame = frame_of(t, any_str(text)); /* (a label may have a dot in it) */
	const char *dot = strrchr(text, '.'), *colon = strrchr(text, ':');
	const char *cut = colon != NULL && (dot == NULL || colon > dot) ? colon : dot;
	if (frame > 0 || cut == NULL || cut == text) {
		return frame;
	}
	char path[256];
	size_t n = (size_t)(cut - text);
	if (n >= sizeof path) {
		return 0;
	}
	memcpy(path, text, n);
	path[n] = 0;
	As3Dict *scope = vm->scope;
	AS3_STORE_WB(As3Dict *, vm->scope, clip->u.p); /* the path starts at the clip that is told to go */
	Any target = var_get(vm, path);
	AS3_STORE_WB(As3Dict *, vm->scope, scope);
	t = timeline_of(target);
	if (t == NULL) {
		return 0;
	}
	*clip = target;
	return frame_of(t, any_str(as3_strdup(cut + 1)));
}

/* A packaged movie has finished loading before its first frame. */
static Any clip_bytes(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	Avm1Timeline *t = timeline_of(thisArg);
	Avm1Loaded *saved = movie_enter(vm, t != NULL ? t->from : NULL);
	uint32_t bytes = vm->movieBytes;
	movie_enter(vm, saved);
	return any_num(bytes);
}

static Any step_clip(Avm1 *vm, Any clip, int delta)
{
	Avm1Timeline *t = timeline_of(clip);
	if (t != NULL) {
		timeline_set_playing(t, false);
		int target = t->current + delta;
		if (target >= 1 && target <= t->count) {
			Avm1Clip_gotoAndStop(vm, clip, target);
		}
	}
	return ANY_UNDEF;
}

static Any clip_next(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)argc, (void)args;
	return step_clip(vm, clip, 1);
}

static Any clip_prev(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)argc, (void)args;
	return step_clip(vm, clip, -1);
}

/* MovieClip.getBounds returns edges in the requested clip's coordinate space. */
static Any clip_bounds(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	Any d = display_of(clip);
	if (d.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any space = argc > 0 ? display_of(args[0]) : d;
	if (space.tag != ANY_T_OBJ) {
		space = d;
	}
	Any rect = dyn_callv(d, "getBounds", 1, &space);
	if (rect.tag != ANY_T_OBJ && rect.tag != ANY_T_RECT) {
		return ANY_UNDEF;
	}
	Any x = dyn_get(rect, "x"), y = dyn_get(rect, "y");
	return any_obj(Dict_of(4, "xMin", x, "yMin", y,
		"xMax", any_num(any_to_num(x) + any_to_num(dyn_get(rect, "width"))),
		"yMax", any_num(any_to_num(y) + any_to_num(dyn_get(rect, "height")))));
}

/* one point through a display object's localToGlobal or globalToLocal (a Point value in, a Point out) */
static bool display_point(Any disp, const char *method, Number *x, Number *y)
{
	struct { Number x, y; } in = {*x, *y}; /* flash.h Point: two Numbers */
	Any pt = any_point(&in);
	Any out = dyn_callv(disp, method, 1, &pt);
	if (out.tag != ANY_T_POINT) {
		return false;
	}
	*x = ((const Number *)out.u.p)[0];
	*y = ((const Number *)out.u.p)[1];
	return true;
}

/* MovieClip.localToGlobal(pt) / globalToLocal(pt) (Flash 5): the point object's own x and y go into the
   other space, in place; the call returns undefined. Like Flash (Ruffle movie_clip.rs local_to_global),
   x and y are read without conversion: a point whose own x or y is not a Number stays as it is.
   "Global" is the Stage's space in Flash: the space _level0, the top clip, is placed in (its _x and _y
   count). Here the top clip's display object can sit in a translated document, so the point goes through
   that display object's parent and not through the AS3 stage.
   ADAPTATION: Flash keeps the point in twips (1/20 pixel); here it stays a Number, so a result can differ
   from Flash's below 1/20 pixel. */
static Any clip_point_space(Any clip, int argc, const Any *args, bool toGlobal)
{
	Any d = display_of(clip);
	if (d.tag != ANY_T_OBJ || argc < 1 || !is_dict(args[0])) {
		return ANY_UNDEF;
	}
	Any px = Dict_gets(args[0].u.p, "x"), py = Dict_gets(args[0].u.p, "y");
	if (px.tag != ANY_T_NUM || py.tag != ANY_T_NUM) {
		return ANY_UNDEF;
	}
	Any top = clip;
	int guard = 0;
	for (Any up = Dict_gets(clip.u.p, "_parent"); is_dict(up) && guard++ < 1000; up = Dict_gets(up.u.p, "_parent")) {
		top = up;
	}
	Any root = display_of(top);
	Any space = root.tag == ANY_T_OBJ ? dyn_get(root, "parent") : ANY_UNDEF; /* null: on no stage */
	Number x = px.u.n, y = py.u.n;
	bool ok;
	if (toGlobal) {
		ok = display_point(d, "localToGlobal", &x, &y) &&
			(space.tag != ANY_T_OBJ || display_point(space, "globalToLocal", &x, &y));
	} else {
		ok = (space.tag != ANY_T_OBJ || display_point(space, "localToGlobal", &x, &y)) &&
			display_point(d, "globalToLocal", &x, &y);
	}
	if (ok) {
		obj_set(args[0], "x", any_num(x));
		obj_set(args[0], "y", any_num(y));
	}
	return ANY_UNDEF;
}

static Any clip_localToGlobal(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_point_space(clip, argc, args, true);
}

static Any clip_globalToLocal(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_point_space(clip, argc, args, false);
}

static Any clip_hit(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	Any d = display_of(clip);
	if (d.tag != ANY_T_OBJ || argc < 1) {
		return any_bool(false);
	}
	if (argc == 1) {
		Any other = display_of(args[0]);
		static As3DynSite objTest;
		return other.tag == ANY_T_OBJ ? dyn_callv_site(&objTest, AS3_SCOPE_ALL, d, "hitTestObject", 1, &other) : any_bool(false);
	}
	/* the point is in _root's space, not the Stage's as the documentation says (Flash 32: avm1_hittest_shape_stale_matrix of
	   SWFRecomp-CC; IsaacRecomp met it as blood that hurt far from where it lay): _root moved or scaled moves it too */
	Any top = clip;
	int guard = 0;
	for (Any up = Dict_gets(clip.u.p, "_parent"); is_dict(up) && guard++ < 1000; up = Dict_gets(up.u.p, "_parent")) {
		top = up;
	}
	Number x = any_to_num(args[0]), y = any_to_num(args[1]);
	Any root = display_of(top);
	if (!isfinite(x) || !isfinite(y) || (root.tag == ANY_T_OBJ && !display_point(root, "localToGlobal", &x, &y))) {
		return any_bool(false);
	}
	bool shapes = argc > 2 && any_to_bool(args[2]);
	Any at[] = {any_num(x), any_num(y), any_bool(shapes)};
	static As3DynSite pointTest, shapeTest;
	return shapes ? dyn_callv_site(&shapeTest, AS3_SCOPE_ALL, d, "hitShapeAt", 2, at) : dyn_callv_site(&pointTest, AS3_SCOPE_ALL, d, "hitTestPoint", 3, at);
}

static Any clip_next_depth(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	As3List *kids = Dict_gets(clip.u.p, "@childlist").u.p;
	int next = 0;
	for (uint32_t i = 0; kids && i < kids->length; i++) {
		Any child = List_get(kids, (int32_t)i);
		if (is_dict(child) && Dict_gets(child.u.p, "@alive").tag != ANY_T_UNDEF) {
			int depth = AS3_INT(any_to_num(Dict_gets(child.u.p, "@depth")));
			if (depth >= next && depth < INT32_MAX) {
				next = depth + 1;
			}
		}
	}
	return any_num(next);
}

static Any clip_play(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		timeline_set_playing(t, true);
	}
	return ANY_UNDEF;
}

static Any clip_stop(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		timeline_set_playing(t, false);
	}
	return ANY_UNDEF;
}

static Any clip_gotoAndStop(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	int frame = argc > 0 ? goto_frame(vm, &thisArg, args[0]) : 1;
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		if (frame == 0) {
			return ANY_UNDEF;
		}
		frame = frame < 1 ? 1 : frame > t->count ? t->count : frame;
		timeline_set_playing(t, false);
		if (frame != t->current) {
			t->current = frame;
			goto_run_frame(vm, thisArg, t);
		}
	}
	return ANY_UNDEF;
}

static Any clip_gotoAndPlay(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	int frame = argc > 0 ? goto_frame(vm, &thisArg, args[0]) : 1;
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		if (frame == 0) {
			return ANY_UNDEF;
		}
		frame = frame < 1 ? 1 : frame > t->count ? t->count : frame;
		timeline_set_playing(t, true);
		if (frame != t->current) {
			t->current = frame;
			goto_run_frame(vm, thisArg, t);
		}
	}
	return ANY_UNDEF;
}

/* AVM1 draws on MovieClip itself. Reuse the Sprite's AS3 Graphics object,
   converting AS2 opacity percentages at the boundary. */
static Any clip_draw(Any clip, const char *method, int argc, const Any *args, int minimum, int alpha)
{
	Any display = display_of(clip);
	if (display.tag != ANY_T_OBJ || argc < minimum) {
		return ANY_UNDEF;
	}
	Any graphics = dyn_get(display, "graphics");
	if (graphics.tag == ANY_T_OBJ) {
		Any converted[8];
		if (argc > 8) {
			argc = 8;
		}
		if (alpha >= 0 && argc > alpha) {
			memcpy(converted, args, (size_t)argc * sizeof(Any));
			converted[alpha] = any_num(any_to_num(args[alpha]) / 100);
			args = converted;
		}
		dyn_callv(graphics, method, argc, args);
	}
	return ANY_UNDEF;
}

static Any clip_clear(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "clear", argc, args, 0, -1);
}

static Any clip_beginFill(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "beginFill", argc, args, 1, 1);
}

static Any clip_endFill(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "endFill", argc, args, 0, -1);
}

static Any clip_moveTo(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "moveTo", argc, args, 2, -1);
}

static Any clip_lineTo(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "lineTo", argc, args, 2, -1);
}

static Any clip_curveTo(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "curveTo", argc, args, 4, -1);
}

static Any clip_lineStyle(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "lineStyle", argc, args, 0, 2);
}

static Any clip_construct(Avm1 *vm, Any receiver, int argc, const Any *args)
{
	(void)argc, (void)args;
	if (is_dict(receiver)) {
		if (timeline_of(receiver) != NULL) { /* super() of a registerClass class: the clip is there, with its place and pictures */
			return receiver;
		}
		return clip_setup(vm, receiver.u.p, ANY_UNDEF, "", ANY_UNDEF);
	}
	return Avm1Clip_new(vm, ANY_UNDEF, "");
}

/* a SWF's timelines by character id */
static const Avm1ClipData **library_of(const Avm1ClipData *clips, int count, int *size)
{
	*size = 0;
	for (int i = 0; i < count; i++) {
		if (clips[i].id >= *size && clips[i].id <= 65535) {
			*size = clips[i].id + 1;
		}
	}
	if (*size == 0) {
		return NULL;
	}
	size_t bytes = (size_t)*size * sizeof(const Avm1ClipData *);
	const Avm1ClipData **library = as3_alloc(bytes);
	memset(library, 0, bytes);
	for (int i = 0; i < count; i++) {
		if (clips[i].id >= 0 && clips[i].id < *size) {
			library[clips[i].id] = &clips[i];
		}
	}
	return library;
}

/* a clip plays this timeline from now on */
static void clip_timeline_of(Any clip, const Avm1ClipData *data)
{
	Avm1Clip_setTimeline(clip, data->frameCount, data->frameFirst, data->code, data->length, data->labels, data->places, data->placeCount);
	Avm1Timeline *t = timeline_of(clip);
	if (t != NULL) {
		t->clipId = data->id;
		t->blockInit = data->blockInit;
		t->sounds = data->sounds;
		t->soundCount = data->soundCount;
		t->streamStartFrame = data->streamStartFrame;
		t->streamVoice = -1;
	}
}

#include "avm1_load.inc"
#include "avm1_flash.inc"
#include "avm1_xml.inc"

Any Avm1Clip_new(Avm1 *vm, Any parent, const char *name)
{
	return clip_setup(vm, Dict_new(), parent, name, ANY_UNDEF);
}

static Any clip_setup(Avm1 *vm, As3Dict *clip, Any parent, const char *name, Any artwork)
{
	As3Dict *proto = vm->clipProto;
	if (proto == NULL) {
		proto = Dict_new();
		Dict_set(proto, any_str("getBytesLoaded"), make_native("getBytesLoaded", clip_bytes));
		Dict_set(proto, any_str("getBytesTotal"), make_native("getBytesTotal", clip_bytes));
		Dict_set(proto, any_str("getBounds"), make_native("getBounds", clip_bounds));
		/* ADAPTATION: Flash's getRect leaves out the strokes; the AS3 layer's getRect is its getBounds too */
		Dict_set(proto, any_str("getRect"), make_native("getRect", clip_bounds));
		Dict_set(proto, any_str("localToGlobal"), make_native("localToGlobal", clip_localToGlobal));
		Dict_set(proto, any_str("globalToLocal"), make_native("globalToLocal", clip_globalToLocal));
		Dict_set(proto, any_str("hitTest"), make_native("hitTest", clip_hit));
		Dict_set(proto, any_str("getNextHighestDepth"), make_native("getNextHighestDepth", clip_next_depth));
		Dict_set(proto, any_str("nextFrame"), make_native("nextFrame", clip_next));
		Dict_set(proto, any_str("prevFrame"), make_native("prevFrame", clip_prev));
		Dict_set(proto, any_str("play"), make_native("play", clip_play));
		Dict_set(proto, any_str("stop"), make_native("stop", clip_stop));
		Dict_set(proto, any_str("gotoAndStop"), make_native("gotoAndStop", clip_gotoAndStop));
		Dict_set(proto, any_str("gotoAndPlay"), make_native("gotoAndPlay", clip_gotoAndPlay));
		Dict_set(proto, any_str("createEmptyMovieClip"), make_native("createEmptyMovieClip", clip_createEmpty));
		Dict_set(proto, any_str("removeMovieClip"), make_native("removeMovieClip", clip_remove));
		Dict_set(proto, any_str("attachMovie"), make_native("attachMovie", clip_attach));
		Dict_set(proto, any_str("createTextField"), make_native("createTextField", clip_createTextField));
		Dict_set(proto, any_str("removeTextField"), make_native("removeTextField", clip_removeTextField));
		Dict_set(proto, any_str("getDepth"), make_native("getDepth", clip_getDepth));
		Dict_set(proto, any_str("getBeginIndex"), make_native("getBeginIndex", clip_getBeginIndex));
		Dict_set(proto, any_str("getEndIndex"), make_native("getEndIndex", clip_getEndIndex));
		Dict_set(proto, any_str("getCaretIndex"), make_native("getCaretIndex", clip_getCaretIndex));
		Dict_set(proto, any_str("duplicateMovieClip"), make_native("duplicateMovieClip", clip_duplicate));
		Dict_set(proto, any_str("swapDepths"), make_native("swapDepths", clip_swapDepths));
		Dict_set(proto, any_str(PROTO), any_obj(vm->objectProto)); /* Object.prototype at the root */
		flash_clip_methods(proto);
		Dict_set(proto, any_str("clear"), make_native("clear", clip_clear));
		Dict_set(proto, any_str("beginFill"), make_native("beginFill", clip_beginFill));
		Dict_set(proto, any_str("endFill"), make_native("endFill", clip_endFill));
		Dict_set(proto, any_str("moveTo"), make_native("moveTo", clip_moveTo));
		Dict_set(proto, any_str("lineTo"), make_native("lineTo", clip_lineTo));
		Dict_set(proto, any_str("curveTo"), make_native("curveTo", clip_curveTo));
		Dict_set(proto, any_str("lineStyle"), make_native("lineStyle", clip_lineStyle));
		/* what a clip answers when nobody set them; not listed by for (in) */
		As3Dict *hidden = Dict_new();
		static const char *const yes[] = {"enabled", "useHandCursor"};
		for (unsigned i = 0; i < sizeof yes / sizeof *yes; i++) {
			Dict_set(proto, any_str(yes[i]), any_bool(true));
			Dict_set(hidden, any_str(yes[i]), any_bool(true));
		}
		Dict_set(proto, any_str(DONT_ENUM), any_obj(hidden));
		AS3_STORE_WB(As3Dict *, vm->clipProto, proto);
		Any ctor = make_native("MovieClip", clip_construct);
		Dict_set(proto, any_str("constructor"), ctor);
		dyn_set(ctor, "prototype", any_obj(proto));
		Dict_set(vm->global, any_str("MovieClip"), ctor);
		static const char *const kinds[] = {"TextField", "Button"}; /* (set_kind) */
		for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; i++) {
			As3Dict *own = Dict_new();
			Any made = make_native(kinds[i], clip_construct);
			Dict_set(own, any_str(PROTO), any_obj(proto));
			Dict_set(own, any_str("constructor"), made);
			dyn_set(made, "prototype", any_obj(own));
			Dict_set(vm->global, any_str(kinds[i]), made);
		}
		if (vm->url != NULL) {
			Dict_set(proto, any_str("_url"), any_str(vm->url)); /* the same for every clip: all of them came from this SWF */
		}
	}
	Dict_set(clip, any_str(PROTO), any_obj(proto));
	Dict_set(clip, any_str("_name"), any_str(as3_strdup(name))); /* a caller's buffer is not a GC string */
	Dict_set(clip, any_str("_currentframe"), any_num(1));
	Dict_set(clip, any_str("_totalframes"), any_num(0));
	Dict_set(clip, any_str("@children"), any_obj(Dict_new())); /* depth -> clip placed there */
	Dict_set(clip, any_str("@childlist"), any_obj(List_new())); /* the same, in placing order */
	Dict_set(clip, any_str("@alive"), any_bool(true));
	if (parent.tag == ANY_T_OBJ) {
		Dict_set(clip, any_str("_parent"), parent);
		Any root = obj_get(parent, "_root");
		Dict_set(clip, any_str("_root"), root.tag == ANY_T_UNDEF ? parent : root);
	} else {
		Dict_set(clip, any_str("_parent"), ANY_NULL);
		Dict_set(clip, any_str("_root"), any_obj(clip));
	}
	/* A static, anonymous shape is already a display object. It has no instance
	   timeline, mouse handlers or children of its own. */
	if (artwork.tag == ANY_T_OBJ) {
		Dict_set(clip, any_str(DISPLAY), artwork);
		return any_obj(clip);
	}
	/* the visible side: an AS3 MovieClip, when the program has one (the runtime names no class
	   in its types; it is looked up) */
	const As3Class *mcClass = as3_class_named("MovieClip");
	if (mcClass != NULL) {
		Any d = as3_newv(mcClass, 0, NULL);
		if (d.tag == ANY_T_OBJ) {
			Dict_set(clip, any_str(DISPLAY), d);
			Dict_set(clip, any_str("@vm"), any_raw(vm));
			dyn_set(d, "@avm1clip", any_obj(clip));
			static const char *const HEARD[] = {"mouseDown", "mouseUp", "mouseOver", "mouseOut"};
			for (int i = 0; i < 4 && parent.tag != ANY_T_OBJ; i++) {
				Any args[2] = { any_str(HEARD[i]), any_fn3(d.u.p, (void *)avm1_on_mouse, avm1_on_mouse) };
				dyn_callv(d, "addEventListener", 2, args);
			}
			if (parent.tag != ANY_T_OBJ) {
				dyn_set(d, "nativeIsMovie", any_bool(true)); /* those four are the player's (MovieClip.nativeHears; Avm1Movie_hears asks the movie) */
			}
		}
	}
	return any_obj(clip);
}

void Avm1Clip_setTimeline(Any clip, int frameCount, const int32_t *frameFirst,
	const unsigned char *const *code, const uint32_t *length, const char *const *labels,
	const Avm1Place *places, int placeCount)
{
	if (!is_dict(clip)) {
		return;
	}
	Avm1Timeline *t = as3_alloc(sizeof *t);
	memset(t, 0, sizeof *t); /* the collector hands out used blocks: placed, waits, kidsWait, starting... must start false */
	t->count = frameCount;
	t->displayed = 0;
	t->current = 1;
	t->playing = true;
	t->removedChildren = false;
	t->alive = Dict_gets(clip.u.p, "@alive").tag != ANY_T_UNDEF;
	Any kl = Dict_gets(clip.u.p, "@childlist");
	AS3_STORE_WB(As3List *, t->kidList, kl.tag == ANY_T_OBJ ? (As3List *)kl.u.p : NULL);
	Any par = Dict_gets(clip.u.p, "_parent");
	AS3_STORE_WB(Avm1Timeline *, t->parent, timeline_of(par));
	AS3_STORE_WB(Avm1Loaded *, t->from, t->parent != NULL ? t->parent->from : NULL);
	Any ev = Dict_gets(clip.u.p, "@events");
	t->place = ev.tag == ANY_T_RAW ? (const Avm1Place *)ev.u.p : NULL;
	t->hasEnterEvent = place_has_enter_frame(t->place);
	t->hasOnEnterFrame = Dict_has(clip.u.p, "onEnterFrame");
	t->hasActiveChild = false;
	t->subtreeActive = true;
	t->first = frameFirst;
	t->code = code;
	t->length = length;
	t->labels = labels;
	t->places = places;
	t->placeCount = placeCount;
	t->streamVoice = -1;
	Dict_set(clip.u.p, any_str(CLIP_TIMELINE), any_raw(t));
	Dict_set(clip.u.p, any_str("_framesloaded"), any_num(frameCount));
	Dict_set(clip.u.p, any_str("_totalframes"), any_num(frameCount));
	activate_up(t);
}

void Avm1Clip_gotoAndStop(Avm1 *vm, Any clip, int frame)
{
	Avm1Timeline *t = timeline_of(clip);
	if (t == NULL) {
		return;
	}
	t->current = frame < 1 ? 1 : frame > t->count ? t->count : frame;
	timeline_set_playing(t, false);
	run_frame(vm, clip, t);
}

void Avm1Clip_gotoAndPlay(Avm1 *vm, Any clip, int frame)
{
	Avm1Timeline *t = timeline_of(clip);
	if (t == NULL) {
		return;
	}
	t->current = frame < 1 ? 1 : frame > t->count ? t->count : frame;
	timeline_set_playing(t, true);
	run_frame(vm, clip, t);
}

static void advance_clip(Avm1 *vm, Any clip, Avm1Timeline *t, bool forceAll)
{
	if (!forceAll && !t->subtreeActive) {
		return;
	}
	vm->advanceVisits++;
	As3List *kidList = t->kidList != NULL ? t->kidList : Dict_gets(clip.u.p, "@childlist").u.p;
	uint32_t before = kidList->length; /* a child placed now has just run its frame 1: it waits */
	if (t->playing && t->count > 1) {
		t->current = t->current < t->count ? t->current + 1 : 1;
		run_frame(vm, clip, t);
	}
	if (t->hasEnterEvent && t->place != NULL) {
		const Avm1Place *place = t->place;
		for (int i = 0; i < place->eventCount; i++) {
			const Avm1Event *event = &place->events[i];
			if (event->flags & 2) {
				run_block(vm, clip, event->code, event->length);
			}
		}
	}
	if (t->hasOnEnterFrame || forceAll) {
		Any fn = obj_get(clip, "onEnterFrame");
		if (is_function(fn)) {
			Any out;
			if (vm->depth == 0) {
				vm->steps = 0;
			}
			call_value(vm, fn, clip, 0, NULL, &out);
		} else if (!forceAll) {
			t->hasOnEnterFrame = false;
		}
	}
	bool childStillActive = false;
	if (forceAll || t->hasActiveChild) {
		for (uint32_t i = 0; i < before; i++) {
			Any kid = LIST_AT(kidList, (int32_t)i);
			if (kid.tag == ANY_T_OBJ) {
				Avm1Timeline *kt = timeline_of(kid);
				if (kt != NULL && kt->alive) {
					if (forceAll || kt->subtreeActive) {
						advance_clip(vm, kid, kt, forceAll);
					}
					if (kt->alive && kt->subtreeActive) {
						childStillActive = true;
					}
				}
			}
		}
		for (uint32_t i = before; i < kidList->length; i++) {
			Any kid = LIST_AT(kidList, (int32_t)i);
			if (kid.tag == ANY_T_OBJ) {
				Avm1Timeline *kt = timeline_of(kid);
				if (kt != NULL && kt->alive && kt->subtreeActive) {
					childStillActive = true;
				}
			}
		}
	} else if (kidList->length > before) {
		for (uint32_t i = before; i < kidList->length; i++) {
			Any kid = LIST_AT(kidList, (int32_t)i);
			if (kid.tag == ANY_T_OBJ) {
				Avm1Timeline *kt = timeline_of(kid);
				if (kt != NULL && kt->alive && kt->subtreeActive) {
					childStillActive = true;
				}
			}
		}
	}
	/* Removals can happen inside a sibling's frame script. Keep the traversal stable until
	   all old children have had their turn, then release the dead clips, including new ones. */
	if (t->removedChildren) {
		uint32_t kept = 0;
		for (uint32_t i = 0; i < kidList->length; i++) {
			Any kid = List_get(kidList, (int32_t)i);
			if (kid.tag == ANY_T_OBJ && Dict_gets(kid.u.p, "@alive").tag != ANY_T_UNDEF) {
				if (kept != i) {
					List_set(kidList, (int32_t)kept, kid);
				}
				kept++;
			}
		}
		List_setLength(kidList, kept, ANY_UNDEF);
		t->removedChildren = false;
	}
	t->hasActiveChild = childStillActive;
	bool selfActive = (t->playing && t->count > 1) || t->hasEnterEvent || t->hasOnEnterFrame || t->removedChildren;
	t->subtreeActive = selfActive || childStillActive;
}

bool Avm1Clip_advance(Avm1 *vm, Any clip)
{
	Avm1Timeline *t = timeline_of(clip);
	if (t == NULL) {
		return false;
	}
	Avm1 *savedVm = activeVm;
	activeVm = vm;
	bool forceAll = vm->protoHasEnterFrame ||
		(vm->clipProto != NULL && Dict_has(vm->clipProto, "onEnterFrame")) ||
		(vm->objectProto != NULL && Dict_has(vm->objectProto, "onEnterFrame"));
	advance_clip(vm, clip, t, forceAll);
	activeVm = savedVm;
	return true;
}

/* ---- a movie from the C data avm1c.py writes ---------------------------------------------------- */

Any Avm1Movie_new(Avm1 *vm, const Avm1ClipData *clips, int count)
{
	if (vm->program != NULL && vm->program->hints != NULL && vm->program->hintCount > 0) {
		static const uint32_t *skippedHints = NULL;
		if (skippedHints != vm->program->hints) {
			skippedHints = vm->program->hints;
			as3_gc_skip_root(vm->program->hints, (size_t)vm->program->hintCount * sizeof(uint32_t));
		}
	}
	vm->movie = clips;
	vm->movieCount = count;
	AS3_STORE_WB(const Avm1ClipData **, vm->library, library_of(clips, count, &vm->librarySize));
	const Avm1ClipData *rootData = NULL;
	for (int i = 0; i < count; i++) {
		if (clips[i].id == 0) {
			rootData = &clips[i];
			break;
		}
	}
	if (rootData == NULL) {
		return ANY_UNDEF;
	}
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "_root");
	clip_timeline_of(root, rootData);
	Avm1Clip_gotoAndPlay(vm, root, 1); /* a movie starts playing its frame 1 */
	return root;
}

void Avm1Movie_mouse(Avm1 *vm, Any root, bool down)
{
	bool told = vm->mouseTold[down];
	vm->mouseTold[down] = false;
	if (!told) {
		mouse_tell(vm, root, down);
	}
}

static void mouse_tell(Avm1 *vm, Any clip, bool down)
{
	if (!is_dict(clip) || Dict_gets(clip.u.p, "@alive").tag == ANY_T_UNDEF) {
		return;
	}
	As3List *kids = Dict_gets(clip.u.p, "@childlist").u.p;
	uint32_t count = kids ? kids->length : 0;
	clip_event(vm, clip, down ? 0x10 : 0x20);
	call_handler(vm, clip, down ? "onMouseDown" : "onMouseUp");
	for (uint32_t i = 0; i < count; i++) {
		mouse_tell(vm, List_get(kids, (int32_t)i), down);
	}
	if (Dict_gets(clip.u.p, "_parent").tag != ANY_T_OBJ) { /* the root, after all of its clips */
		host_tell(vm, "Mouse", down ? "onMouseDown" : "onMouseUp");
	}
}

static void movie_mouse_move(Avm1 *vm, Any clip)
{
	if (!alive(clip)) {
		return;
	}
	Any list = Dict_gets(clip.u.p, "@childlist");
	As3List *kids = list.tag == ANY_T_OBJ ? list.u.p : NULL;
	uint32_t count = kids != NULL ? kids->length : 0;
	clip_event(vm, clip, 0x08);
	call_handler(vm, clip, "onMouseMove");
	for (uint32_t i = 0; i < count; i++) {
		movie_mouse_move(vm, List_get(kids, (int32_t)i));
	}
}

void Avm1Movie_mouseMove(Avm1 *vm, Any root)
{
	if (everMouseMove) { /* (most movies never ask, and every clip would be looked at for each move) */
		movie_mouse_move(vm, root);
	}
	host_tell(vm, "Mouse", "onMouseMove");
}

/* clip events that the player causes: mouse down, up, move, key down, up, the mouse on the clip, keyPress (SWF19 ClipEventFlags) */
#define PLAYER_EVENTS (0x08u | 0x10u | 0x20u | 0x40u | 0x80u | (uint32_t)MOUSE_FLAGS | 0x20000u)

static const char *clip_hears(Any clip)
{
	if (!alive(clip)) {
		return NULL;
	}
	Any disp = Dict_gets(clip.u.p, DISPLAY);
	const bool shown = disp.tag != ANY_T_OBJ || any_to_bool(dyn_get(disp, "visible"));
	if (shown && button_mode(clip)) {
		return "button";
	}
	Any events = Dict_gets(clip.u.p, "@events");
	if (events.tag == ANY_T_RAW) {
		const Avm1Place *place = events.u.p;
		for (int i = 0; i < place->eventCount; i++) {
			if (place->events[i].flags & PLAYER_EVENTS & ~(uint32_t)MOUSE_FLAGS) { /* (these come to a hidden clip too) */
				return "onClipEvent";
			}
		}
	}
	static const char *const handlers[] = {"onMouseDown", "onMouseUp", "onMouseMove", "onKeyDown", "onKeyUp"};
	for (unsigned i = 0; i < sizeof handlers / sizeof *handlers; i++) {
		if (is_function(obj_get(clip, handlers[i]))) {
			return handlers[i];
		}
	}
	Any list = shown ? Dict_gets(clip.u.p, "@childlist") : ANY_UNDEF;
	As3List *kids = list.tag == ANY_T_OBJ ? list.u.p : NULL;
	for (uint32_t i = 0; kids != NULL && i < kids->length; i++) {
		const char *what = clip_hears(List_get(kids, (int32_t)i));
		if (what != NULL) {
			return what;
		}
	}
	return NULL;
}

const char *Avm1Movie_hears(Avm1 *vm, Any root)
{
	const bool read = keyRead;
	keyRead = false;
	if (read) {
		return "Key.isDown";
	}
	static const char *const hosts[] = {"Key", "Mouse"};
	for (int i = 0; i < 2; i++) {
		Any host = Dict_gets(vm->global, hosts[i]);
		Any list = is_dict(host) ? broadcaster_list(host) : ANY_UNDEF;
		if (list.tag == ANY_T_OBJ && ((As3List *)list.u.p)->length > 0) {
			return hosts[i];
		}
	}
	return clip_hears(root);
}

/* the number of a key in a button's on(keyPress): its character, or one of the keys that write none */
static uint32_t button_key(uint32_t keyCode, uint32_t charCode)
{
	static const uint8_t keys[][2] = {{37, 1}, {39, 2}, {36, 3}, {35, 4}, {45, 5}, {46, 6}, {8, 8}, {13, 13}, {38, 14}, {40, 15}, {33, 16},
		{34, 17}, {9, 18}, {27, 19}};
	for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) {
		if (keys[i][0] == keyCode) {
			return keys[i][1];
		}
	}
	return charCode >= 32 && charCode < 127 ? charCode : 0;
}

/* one clip and what is in it. press: the button_key of a key that went down, taken (0) by the first button that wants it */
static void movie_key(Avm1 *vm, Any clip, uint32_t flags, uint32_t *press)
{
	if (!alive(clip)) {
		return;
	}
	Any list = Dict_gets(clip.u.p, "@childlist"), btn = Dict_gets(clip.u.p, "@button");
	const Avm1ButtonData *bd = btn.tag == ANY_T_RAW && *press != 0 ? btn.u.p : NULL;
	for (int i = 0; bd != NULL && i < bd->recordCount; i++) {
		if ((uint32_t)(bd->conditions[i] >> 9) == *press) {
			*press = 0;
			run_block(vm, Dict_gets(clip.u.p, "_parent"), bd->code[i], bd->length[i]);
			break;
		}
	}
	clip_event(vm, clip, flags);
	As3List *kids = list.tag == ANY_T_OBJ ? list.u.p : NULL;
	uint32_t count = kids != NULL ? kids->length : 0;
	for (uint32_t i = 0; i < count; i++) {
		movie_key(vm, List_get(kids, (int32_t)i), flags, press);
	}
}

void Avm1Movie_key(Avm1 *vm, Any root, uint32_t keyCode, uint32_t charCode, bool down)
{
	Avm1 *savedVm = activeVm;
	activeVm = vm;
	vm->lastKey = keyCode;
	vm->lastChar = charCode;
	uint32_t press = down ? button_key(keyCode, charCode) : 0;
	movie_key(vm, root, down ? 0x40 : 0x80, &press);
	host_tell(vm, "Key", down ? "onKeyDown" : "onKeyUp");
	activeVm = savedVm;
}

/* the volume and pan that a timeline sound's envelope has now: straight lines between its points, as Flash mixes them (Ruffle's
   EnvelopeSignal; IsaacRecomp, audio.cpp envStep). ADAPTATION: once a frame, not at every sample */
static void fade_voice(Avm1 *vm, const Avm1SoundEvent *ev, int voice, Number ms)
{
	Number at = ms * 44.1, side[2];
	int next = 0;
	while (next < ev->levelCount && ev->levels[next][0] <= at) {
		next++;
	}
	const uint32_t *b = ev->levels[next < ev->levelCount ? next : ev->levelCount - 1], *a = next > 0 ? ev->levels[next - 1] : b;
	for (int i = 0; i < 2; i++) {
		Number from = a[i + 1], to = b[i + 1];
		side[i] = (b[0] > a[0] ? from + (to - from) * (at - a[0]) / (b[0] - a[0]) : to) / 32768;
	}
	Number most = side[0] > side[1] ? side[0] : side[1];
	if (vm->sound->setVolume != NULL) {
		vm->sound->setVolume(voice, most * 100);
	}
	if (vm->sound->setPan != NULL) {
		vm->sound->setPan(voice, most > 0 ? (side[1] - side[0]) / most * 100 : 0);
	}
}

static void fade_start(Avm1 *vm, const Avm1SoundEvent *ev, int voice)
{
	int free = 0;
	fade_voice(vm, ev, voice, 0);
	for (int i = 0; i < (int)(sizeof vm->fading / sizeof *vm->fading); i++) {
		free = vm->fading[i].event == NULL ? i : free;
	}
	vm->fading[free].event = ev;
	vm->fading[free].voice = voice;
	vm->fading[free].start = as3_getTimer();
}

static void fade_sounds(Avm1 *vm)
{
	for (int i = 0; vm->sound != NULL && i < (int)(sizeof vm->fading / sizeof *vm->fading); i++) {
		const Avm1SoundEvent *ev = vm->fading[i].event;
		if (ev == NULL) {
			continue;
		}
		Number ms = as3_getTimer() - vm->fading[i].start;
		bool over = vm->sound->finished != NULL && vm->sound->finished(vm->fading[i].voice);
		if (!over) {
			fade_voice(vm, ev, vm->fading[i].voice, ms);
		}
		if (over || ms * 44.1 >= ev->levels[ev->levelCount - 1][0]) {
			vm->fading[i].event = NULL;
		}
	}
}

static void poll_sounds(Avm1 *vm)
{
	if (vm == NULL || vm->sound == NULL || vm->sound->finished == NULL ||
		vm->activeSounds == NULL || vm->activeSounds->length == 0) {
		return;
	}
	Any doneStack[16];
	Any *done = doneStack;
	int doneCount = 0;
	int doneCap = (int)(sizeof doneStack / sizeof doneStack[0]);
	for (int32_t i = (int32_t)vm->activeSounds->length - 1; i >= 0; i--) {
		Any snd = LIST_AT(vm->activeSounds, (uint32_t)i);
		if (!is_dict(snd)) {
			remove_active_sound(vm, snd);
			continue;
		}
		int voice = (int)any_to_num(Dict_gets(snd.u.p, "@voice"));
		if (voice < 0) {
			remove_active_sound(vm, snd);
			continue;
		}
		if (vm->sound->finished(voice)) {
			if (vm->sound->stop != NULL) {
				vm->sound->stop(voice);
			}
			Dict_set(snd.u.p, any_str("@voice"), any_num(-1));
			Dict_set(snd.u.p, any_str("@ended"), any_bool(true));
			remove_active_sound(vm, snd);
			if (doneCount == doneCap) {
				int newCap = doneCap * 2;
				Any *bigger = as3_alloc(sizeof(Any) * (size_t)newCap);
				for (int j = 0; j < doneCount; j++) {
					AS3_STORE_WB_ANY(bigger[j], done[j]);
				}
				done = bigger;
				doneCap = newCap;
			}
			AS3_STORE_WB_ANY(done[doneCount], snd);
			doneCount++;
		}
	}
	if (doneCount > 0) {
		Avm1 *savedVm = activeVm;
		activeVm = vm;
		for (int i = doneCount - 1; i >= 0; i--) {
			call_handler(vm, done[i], "onSoundComplete");
		}
		activeVm = savedVm;
	}
}

bool Avm1Movie_advance(Avm1 *vm, Any movie)
{
	if (++vm->soonAge >= AVM1_TOLD && vm->soonTold != NULL) { /* (what was told may have been let go since) */
		vm->soonAge = 0;
		memset(vm->soonTold, 0, AVM1_IDS / 4);
	}
	if (vm->soonDirty) {
		/* Keep the cycle guard for the entire advance. The display layer
		   handles repeats across advances using its own eviction clock.
		   Never turn speculative guesses into periodic requests. */
		memset(vm->soonVisited, 0, AVM1_IDS / 8);
		vm->soonDirty = false;
	}
	Avm1Timeline *root = vm->soon != NULL && vm->soonAge % 16 == 0 ? timeline_of(movie) : NULL;
	if (root != NULL) {
		tell_likely(vm, root, 2);
	}
	bool ok = Avm1Clip_advance(vm, movie);
	run_timers(vm);
	drain_actions(vm);
	sync_bound_texts(vm);
	fade_sounds(vm);
	poll_sounds(vm);
	return ok;
}

void Avm1Movie_setSymbols(Avm1 *vm, const Avm1Symbol *symbols, int count)
{
	vm->symbols = symbols;
	vm->symbolCount = count;
}

void Avm1Movie_setButtons(Avm1 *vm, const Avm1ButtonData *buttons, int count)
{
	vm->buttons = buttons;
	vm->buttonCount = count;
}

void Avm1Movie_setTextVars(Avm1 *vm, const Avm1TextVar *vars, int count)
{
	vm->textVars = vars;
	vm->textVarCount = count;
}

