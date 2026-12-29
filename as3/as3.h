/* Minimal AS3 runtime used by the line-by-line translation.
 *
 * Conventions (see tools/as2c/README.md):
 *   Number           -> double (AS3 Number is an IEEE double)
 *   int / uint       -> int32_t / uint32_t, conversions through AS3_INT/AS3_UINT
 *   obj.method(a)    -> Class_method(obj, a)            (non-virtual / final)
 *   method(a)        -> V_Root_method(obj, a)           (virtual dispatch through GameVT)
 *   super.method(a)  -> SUPER(Parent_method(self, a))
 *   x is T           -> as3_is(x, &T_class)
 *   x as T           -> (T *)x  (only after an `is` check or where AS3 casts)
 */
#ifndef FLASHPORTER_AS3_H
#define FLASHPORTER_AS3_H
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
/* Exact AS3 Number -> int/uint coercion (vendor/engine, found through -Ivendor). */
#include "engine/adapters/flash/numeric.h"
#include "plain.h" /* AS3_PLAIN */
#include "words.h" /* as3_load4 */

typedef double Number;

#define AS3_INT(v) kg_as3_int((double)(v))
#define AS3_UINT(v) kg_as3_uint((double)(v))
/* AS3 `a >> n` (signed) and `a >>> n` on 32-bit values. */
#define AS3_SAR(v, n) kg_as3_sar((uint32_t)(v), (unsigned)(n))
#define AS3_SHR(v, n) kg_as3_shr((uint32_t)(v), (unsigned)(n))

/* Marks a `super.xxx()` call so the static comparison tool can tell it apart
   from an ordinary call of an inherited method. It has no runtime effect. */
#define SUPER(call) call

/* Array literal with its length, used for addAnimation frame lists. */
#define ARR(...) ((const int32_t[]){__VA_ARGS__}), \
	(uint32_t)(sizeof((const int32_t[]){__VA_ARGS__}) / sizeof(int32_t))

/* Number.MIN_VALUE. Flash: 4.9e-324, a denormal. The 3DS FPU runs in flush-to-zero mode: a denormal is 0
   there, and code that starts a value at MIN_VALUE and waits for it to be > 0 never goes on (Flixel's
   FlxCamera.fade: _fxFadeAlpha = Number.MIN_VALUE; Mode stayed on its menu forever in Azahar,
   2026-11-20). The smallest normal number is > 0 on every FPU. */
#if defined(__3DS__) || defined(__arm__)
#define AS3_NUMBER_MIN_VALUE 2.2250738585072014e-308
#else
#define AS3_NUMBER_MIN_VALUE 4.9406564584124654e-324
#endif

static inline uint32_t as3_fnv1a_str(const char *s)
{
	uint32_t h = 2166136261u;
	for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
		h = (h ^ *p) * 16777619u;
	}
	return h;
}

static inline bool as3_streq(const char *a, const char *b)
{
	if (a == b) {
		return true;
	}
	if (a == NULL || b == NULL) {
		return false;
	}
	if (a[0] != b[0]) { /* most names differ at once: no call (a search of animation names, 2026-11-26) */
		return false;
	}
	return strcmp(a, b) == 0;
}

/* a * b without overflow: false when it does not fit in size_t (32-bit on the 3DS: a length of an
   Array or a bitmap's pixels is checked against this before it is allocated, 2026-12-07) */
static inline bool as3_size_mul(size_t a, size_t b, size_t *out)
{
	if (a != 0 && b > SIZE_MAX / a) {
		return false;
	}
	*out = a * b;
	return true;
}

static inline Number Math_max(Number a, Number b) { return (a > b || isnan(a)) ? a : b; }
static inline Number Math_min(Number a, Number b) { return (a < b || isnan(a)) ? a : b; }
static inline Number Math_abs(Number a) { return fabs(a); }
/* AS3 Math.random(): seeded xorshift, defined in as3/as3rt.c (ADAPTATION: Flash's generator is not
   documented); a game may define its own with AS3_GAME_MATH_RANDOM. */
Number Math_random(void);
uint32_t Math_random_where(void); /* as3rt.c: the generator's state, to compare two runs (flash_port.h Flash_stateHash) */
/* floor without the C library's call (the ARM11 has no instruction for it: 6 % of Level Up!'s time, Azahar,
   2026-12-03). The same value, the same -0 and NaN. Called as as3_floor everywhere (as2c emits it too):
   no macro hides the library's floor. */
static inline double as3_floor(double x)
{
	if (!(x > -2147483648.0 && x < 2147483647.0)) {
		return (floor)(x);
	}
	double t = (double)(int32_t)x; /* toward zero */
	return t == x ? x : t > x ? t - 1.0 : t;
}

/* AS3 Math.round: halves round up. Not as3_floor(a + 0.5): that sum is rounded first, and
   0.49999999999999994 became 1, 4503599627370497 (2^52 + 1) 4503599627370498. -0.5 <= a < 0 gives -0. */
static inline Number Math_round(Number a)
{
	Number f = as3_floor(a);
	Number r = (a - f >= 0.5) ? f + 1 : f;
	return (r == 0 && (a < 0 || signbit(a))) ? -0.0 : r;
}
/* AS3 Math.pow: as C's pow, except that pow(1, NaN) and pow(+-1, +-Infinity) are NaN (C: 1) */
static inline Number Math_pow(Number a, Number b)
{
	if (isnan(b) || (fabs(a) == 1 && isinf(b))) {
		return NAN;
	}
	return pow(a, b);
}
static inline Number Math_sqrt(Number a) { return sqrt(a); }
static inline Number Math_atan2(Number y, Number x) { return atan2(y, x); }
#define Math_PI 3.141592653589793
/* the other Math constants (Math.E was in the converter's model but had no definition: a game using it
   did not compile, 2026-11-22) */
#define Math_E 2.718281828459045
#define Math_LN2 0.6931471805599453
#define Math_LN10 2.302585092994046
#define Math_LOG2E 1.4426950408889634
#define Math_LOG10E 0.4342944819032518
#define Math_SQRT1_2 0.7071067811865476
#define Math_SQRT2 1.4142135623730951
/* Array.sort / sortOn options */
#define Array_CASEINSENSITIVE 1u
#define Array_DESCENDING 2u
#define Array_UNIQUESORT 4u
#define Array_RETURNINDEXEDARRAY 8u
#define Array_NUMERIC 16u

/* AS3 `%` on Number is fmod. */
static inline Number as3_mod(Number a, Number b)
{
	/* two whole numbers > 0 (a tile's place in its sheet): no fmod, which the console computes bit by bit. 0 may be -0 */
	if (a > 0 && a <= 4294967295.0 && b > 0 && b <= 4294967295.0) {
		uint32_t x = (uint32_t)a, y = (uint32_t)b;
		if ((Number)x == a && (Number)y == b) {
			return (Number)(x % y);
		}
	}
	return fmod(a, b);
}
/* a / b as a function call: for a constant 0 divisor, which C refuses at compile time */
static inline Number as3_div(Number a, Number b) { return a / b; }

/* ---- Class objects, `new`, `is` --------------------------------------- */

typedef struct As3GcRef {
	uint16_t offset;
	uint8_t kind; /* 0 = pointer (void *), 1 = Any */
} As3GcRef;
extern const As3GcRef as3_gc_no_refs[1];

typedef struct As3Class {
	const char *name;
	const struct As3Class *super;
	/* `new ObjectClass()` for classes with a zero-argument constructor (NULL: none) */
	void *(*construct)(void);
	/* the virtual methods of a translated class: a table made by tools/as2c (NULL = none) */
	const void *gvt;
	const As3GcRef *gcRefs; /* NULL: conservative scan; non-NULL: exact refs (may have gcRefCount == 0) */
	uint16_t gcRefCount;
	const char *qualified; /* "package::Name", what getQualifiedClassName says; NULL: a class of the empty package */
} As3Class;

/* First field of every translated object. */
#define AS3_OBJECT_FIELDS const As3Class *klass;

typedef struct As3Object {
	AS3_OBJECT_FIELDS
} As3Object;

static inline bool as3_is(const void *object, const As3Class *klass)
{
	if (object == NULL) {
		return false;
	}
	for (const As3Class *k = ((const As3Object *)object)->klass; k != NULL; k = k->super)
		if (k == klass) {
			return true;
		}
	return false;
}

extern size_t as3_allocated; /* bytes taken with as3_alloc since the start (as3/as3gc.c) */

/* ---- memory (as3/as3gc.c): blocks of as3_alloc are freed by a collector (the platform turns it
   on: platform/flash). Read the rules at the top of as3gc.c before keeping a pointer
   to such a block anywhere else than in another block, a global or a local variable. */
enum {
	AS3_GC_ATOMIC = 1, /* the block holds no pointers (pixels, text): not scanned */
	AS3_GC_ANYS = 2,   /* the block is an array of AnyBox (as3rt.h, a list's items): only the values whose tag
	                      is a pointer are followed. An Array of numbers is then not scanned word by word
	                      (Level Up!: 11 MB of them, half of a 200 ms collection), and no number keeps a
	                      block alive. */
	AS3_GC_WEAK = 4,   /* a weak cell: its first word points to a block without keeping it alive; the
	                      collection sets it to NULL when that block dies (as3rt.c NativeWeak) */
	AS3_GC_NEW = 8,    /* the nursery (as3gc.c): a block that may be YOUNG, freed by a minor collection: every
	                      pointer stored into an older block must go through the barrier that notes the place
	                      (AS3_STORE_WB, AS3_STORE_WB_ANY, list_put). as3_alloc_obj: translated objects */
	AS3_GC_OBJ = 16    /* translated As3Class instance: exact pointer/Any scanning via klass->gcRefs */
};
void *as3_gc_alloc(size_t size, unsigned flags);
void as3_gc_no_room(size_t size); /* the heap cannot hold this at all (the arithmetic would overflow): the
                                    collector's out-of-memory path, which reports and ends the program */
void as3_gc_register_kind(const As3Class *klass); /* a layer's runtime class: the nursery probe counts it apart */
void as3_free(void *p);                  /* a block given back at once (never free() it) */
void *as3_realloc(void *p, size_t size); /* a bigger copy; the old block is given back */
void *as3_gc_grow(void *p, size_t size); /* a bigger Any block (a list's items) grown in place when it can; the
                                            old pointer is invalid at once: only for a block with ONE owner */
/* a large block whose ONE owner has let go of it: its memory goes back now, not at the next collection (a song's
   5 MB that the next 5 MB could not wait for). Does nothing for a small block, or while a marking goes on (its
   index lists the block): the collection frees those. No weak cell may point to p */
void as3_gc_drop(void *p);
/* Same ownership rules as drop. During urgent packing, true means the waiting
   block is already secured. Return from the hook immediately in that case. */
bool as3_gc_dropForRequest(void *p);
void as3_gc_set_finalizer(void *p, void (*finalize)(void *)); /* called before the collector frees it */
void as3_gc_add_root(const void *start, size_t bytes);         /* platform: global variables */
size_t as3_gc_root_bytes(void); /* of the global variables, how much every collection reads */
void as3_gc_skip_root(const void *start, size_t bytes);        /* a global table with no pointer to a block: not scanned (a large one: AS3_PLAIN, plain.h) */
#define AS3_SKIP_ROOT_ONCE(table) do { static bool _as3_sr_; if (!_as3_sr_) { _as3_sr_ = true; as3_gc_skip_root((table), sizeof(table)); } } while (0)
void as3_gc_set_stack_base(const void *base);                   /* platform: a local of main() */
void as3_gc_collect(void);
void as3_gc_safe_point(void); /* Port_frame, between frames: collects when enough was allocated */
void as3_gc_why_alive(const void *klass, void *file); /* diagnosis: who keeps objects of a class alive */
void as3_gc_referrers(const void *klass, void *file); /* diagnosis: what kinds of blocks point to them */
void as3_gc_each(const void *klass, void (*fn)(void *object, void *arg), void *arg); /* diagnosis: every live object of a class */
void as3_gc_root_path(const void *klass, void *file); /* diagnosis: the chain from a global to one of them */
/* ... klass NULL: to a block of data (a string, pixels) of this many bytes or more */
extern size_t as3_gc_rootPathSize;
extern bool as3_gc_rootPathItems; /* ... true: to an Array's items (boxed values) of that many bytes or more instead */
extern bool (*as3_gc_rootPathPick)(const void *object); /* ... with a class: only the objects this accepts (NULL: all) */
extern bool as3_gc_enabled;
extern size_t as3_gc_threshold, as3_gc_sinceLast;
extern uint32_t as3_gc_runs, as3_gc_lastFreedKB, as3_gc_lastLiveKB, as3_gc_lastMs;
extern uint32_t as3_gc_lastPartMs[3], as3_gc_lastBlocks; /* full: sort, mark, sweep ms; incremental: begin, longest step, end ms; blocks */
extern uint32_t (*as3_gc_now_ms)(void);
/* platform: the free memory of the heap in KB (may stay NULL). The collector also runs when it gets low:
   the rule "after as many new bytes as were live" let Fearless (42 MB live) fill the 3DS heap to 1 MB
   free before each collection (2026-11-21). */
extern uint32_t (*as3_gc_free_kb)(void);
extern size_t as3_gc_poolFreeBytes; /* bytes in free slots of the pool */
extern void (*as3_gc_oom_hook)(void); /* platform: more about the heap, written before an OUT OF MEMORY ends the program */
/* THE TWO-ENDED HEAP (as3gc.c): the platform gives the top of its heap, the variable that limits malloc's growth
   (the 3DS: newlib's sbrk reads fake_heap_end at every call) and how to read the end of malloc's memory now
   (sbrk(0)), before the first allocation. The pool's superblocks then come from the top down and malloc's
   memory from the bottom up: the two no longer cut each other's holes. as3_gc_region_bytes: what the pool
   took that way (malloc's own counts, mallinfo, do not include it). */
void as3_gc_heap_region(char *top, char **mallocLimit, char *(*mallocTop)(void));
/* platform: malloc's own lock taken (true) and given back, around the look at mallocTop and the move of the limit: another
   thread's malloc (flash/readahead.c, on a core of its own on the New 3DS) could grow between the two, into the superblock
   just taken. NULL where only one thread allocates */
extern void (*as3_gc_malloc_lock)(bool take);
extern uint32_t as3_gc_finalSteps; /* tests (@final_spread): places of the finalizer table passed over in look-ups */
size_t as3_gc_region_bytes(void);
size_t as3_gc_region_free_bytes(void); /* of them, superblocks nothing is in (a large block can take them: region_run) */
/* the platform's heap map (that hook): what malloc'd memory [p, p + n) holds, 'P' the collector's pool, 'B' one
   of its large blocks, '?' other C memory */
char as3_gc_memory_kind(const void *p, size_t n);
/* THE THIRD PLACE, for huge blocks (platform; may stay NULL). The heap's free memory is never in one piece for long:
   Level Up!'s song asked for 6 MB with 46 MB free in holes, the largest of 2 MB (3DS, 2026-12-04). The 3DS has a second
   memory, the linear one (pictures, sounds), with 11-25 MB of it free in nearly every game. A block of AS3_GC_HUGE or
   more is made there first, so that it neither looks for room between the others nor leaves a hole of its size;
   a smaller one (AS3_GC_SPARE_MIN) only when the heap has no place for it (a ByteArray from 128 KB on is in pages of
   64 KB: bytes.c).
   alloc: aligned to 8 bytes, NULL when there is none; back: so many bytes of that memory go back right after (a block
   that grows on in it); last: false = only when much stays free, true = the program ends without it. has: is p in
   that memory */
#define AS3_GC_HUGE ((size_t)1 << 20)
#define AS3_GC_SPARE_MIN ((size_t)16 * 1024) /* before a collection at once. After it, a block of any size goes there: with a
   least size the program ended with this memory still free, twice (@gc_huge) */
extern void *(*as3_gc_spare_alloc)(size_t bytes, size_t back, bool last);
extern void (*as3_gc_spare_free)(void *p);
extern bool (*as3_gc_spare_has)(const void *p);
/* A block made of many holes of the heap (platform/common/joined.h; may stay NULL): after the third place, before a collection at
   once (last false: only while much stays free) and again after it (last true). Given back through as3_gc_spare_free, known by
   as3_gc_spare_has. AS3_GC_JOINED_MIN: a smaller one is not worth it, unless it is asked for the last time: Battle Panic ended for
   64152 bytes with 13 MB free (Azahar, 64 MB, 2026-12-24, @joined). At an address of AS3_GC_JOINED_ALIGN: the pool grows from it too */
#define AS3_GC_JOINED_ALIGN ((size_t)16 * 1024)
#define AS3_GC_JOINED_MIN ((size_t)64 * 1024)
#define AS3_GC_JOINED_LAST ((size_t)8 * 1024)
extern void *(*as3_gc_joined_alloc)(size_t bytes, bool last);
/* the platform, when that memory runs short for its own things: the dead blocks that wait to be given back, at once;
   false: there was none */
bool as3_gc_spare_give(void);
extern uint32_t as3_gc_brokenHeads; /* large blocks whose head something wrote over: left alone since */
extern uint32_t as3_gc_spareMade; /* blocks made there so far */
/* engine: give back what can be made again (caches), called when memory ran out, before the last try */
extern void (*as3_gc_squeeze_hook)(void);
/* platform: no room after that either, the next thing is OUT OF MEMORY: objects the program can make again let go of (it may run
   translated code; not called inside itself). true: some were, a collection and one more try follow. Asked with step 3, then 0, then,
   when that made no room, with step 2 (a few times, while it helps), with step 1 and with step 4 */
extern bool (*as3_gc_last_hook)(int step);
/* for step 2: a block (atomic: of numbers), or NULL when there is no room (never a collection, never OUT OF MEMORY) */
void *as3_gc_try(size_t size, bool atomic);
void *as3_gc_tryAs(size_t size, unsigned flags); /* the same, with as3_gc_alloc's flags */
/* inside the hook: did the stack or a register hold an address in from .. to when the block was asked for? What a function
   that waits for the block works on must stay */
bool as3_gc_on_stack(const void *from, const void *to);
extern uint32_t as3_gc_stackWalks; /* how often that walked the whole stack (tests) */
/* where the memory is, one line (as3gc.c): big blocks, dead ones waiting, the pool, the collector's tables */
void as3_gc_memory_text(char *out, size_t n);
/* runtime.log at an OUT OF MEMORY: what points into the blocks of `least` bytes or more (as3gc.c) */
void as3_gc_big_holders(size_t least);
/* words outside the stack that were addresses inside a large block of data, not of its start: they do not keep it (as3gc.c
   INSIDE_BIG). On a 64-bit PC such a word is almost surely a real pointer, which the engine must not keep there */
extern uint32_t as3_gc_insideWords;
void as3_gc_census(void *file); /* diagnosis: the live heap by class / kind / source line (FILE *; as3gc.c) */
/* why the last collection was done (or ended) at once, in one pause: "no room for a big block", ...;
   "" when it went in pieces as paced */
extern const char *as3_gc_cause;
extern bool as3_gc_tell; /* diagnosis (PC, FLASH_GC_LOG): a line for each collection at once, also when a frame has many */
extern void (*as3_gc_stackHook)(void); /* diagnosis (PC): prints the calls that led to a large allocation (AS3_BIG_ALLOC) */
extern uint32_t as3_gc_stress; /* tests: collect every N allocations (0 = off) */

/* INCREMENTAL collection (as3gc.c, 2026-11-22): the marking is spread over the frames, a few ms at each
   safe point, instead of one pause (Snailiad: 0.41 s every 3.4 s on the 3DS). Only where EVERY store of a
   pointer into a block goes through the write barrier below: translated games (platform/flash turns it on;
   tools/as2c/emit.py wraps their field stores, as3rt.c its lists, objects, XML, closures). Off by default:
   the translator tests' own main and FLASH_GC_FULL=1 (PC) collect in one piece.
   The rule while as3_gc_marking: a pointer stored into a block (not a local, not a global) is passed to
   as3_gc_shade first. A block made during the marking is marked at once and scanned before the end (what
   is copied into it by memcpy needs nothing). Globals and the stack are scanned again at the end.
   AS3_GC_VERIFY=1 (PC): each incremental collection is checked against a full marking: a block the
   barrier missed is reported by name (a missing barrier). */
extern uint32_t as3_gc_lastEndMs[3]; /* the last end: roots + rescans, the rest of the marking, the sweep (ms) */
extern size_t as3_gc_lastEndWords;   /* ... the words its rest of the marking scanned */
/* the last incremental collection in all: the frames it marked over (its steps), the time of its beginning, steps
   and end together (ms), the words it scanned */
extern uint32_t as3_gc_lastMarkFrames, as3_gc_lastMarkMs;
extern uint32_t as3_gc_lastFloatKB, as3_gc_lastBeginKB; /* ... what was made while it marked (it counts as live), what had been made when it began */
extern size_t as3_gc_lastMarkWords;
extern bool as3_gc_incremental;
extern bool as3_gc_marking;
extern bool as3_gc_verify;
void as3_gc_shade(const void *p);
#ifdef AS3_GC_PROBE
void as3_gc_probe_store(const void *slot, const void *p);
void *as3_gc_probe_assign_ptr(void *slot, const void *p);
#endif
static inline void *as3_wb_ptr(const void *p)
{
#ifdef AS3_GC_PROBE
	if (p != NULL) {
		as3_gc_probe_store(NULL, p);
	}
#endif
	if (as3_gc_marking && p != NULL) {
		as3_gc_shade(p);
	}
	return (void *)p;
}
/* the write barrier for a pointer of type T: x->f = AS3_WB(T, value). It does not note the place (the
   nursery): only for a block made in this frame, or one given to as3_gc_remember_block */
#define AS3_WB(T, p) ((T)as3_wb_ptr((const void *)(p)))
/* THE NURSERY (as3gc.c): stores into blocks note the written place (the store buffer) while young blocks may
   be pointed to from older ones; the next minor collection scans the blocks that hold those places */
extern bool as3_gc_nursery;        /* the platform: young blocks and minor collections */
extern bool as3_gc_failTables;     /* tests (@weak_full, @final_full): the weak and finalizer tables cannot grow */
extern bool as3_gc_tablesNeedReserve; /* tests (@gc_table_reserve): the collector's tables cannot grow while any of its reserves (the reserve, the table reserve) is held: both must be given up */
extern size_t as3_gc_tableMost;     /* tests (@gc_list_pieces): the largest piece of memory a collector's list gets; 0: no limit */
extern size_t as3_gc_poolMost;      /* tests (@gc_pool_pieces): the largest piece malloc has for the pool; 0: no limit */
extern bool as3_gc_failBig;         /* tests (@heap_region): malloc has no room for a large block */
extern size_t as3_gc_failOver;      /* tests (@sheets): nor for one of more than this many bytes; 0: no such limit */
extern bool as3_gc_failPool;        /* tests (@gc_pool_last): the pool finds no room to grow */
extern bool as3_gc_noPageIndex;    /* tests (run_tests.py @find_nopage): the marking without its page index */
extern bool as3_gc_remembering;    /* nursery on and no major marking (as3gc.c) */
extern size_t as3_gc_nurseryBytes; /* a minor collection after this many young bytes */
extern uint32_t as3_gc_minorStress; /* tests: a minor collection at every N-th allocation (AS3_GC_VERIFY checks each) */
extern uint32_t as3_gc_minors, as3_gc_lastMinorMs, as3_gc_lastMinorKeptKB, as3_gc_lastMinorFreedKB;
extern uint64_t (*as3_gc_now_us)(void);  /* the platform: a clock in microseconds, for the parts below */
extern uint64_t as3_gc_minorPartUs[9];    /* summed: index, globals, stack, fresh runtime blocks, noted places, young, weak, sweep, the rest */
extern uint32_t as3_gc_minorCardKB;       /* scanned in cards (parts of big blocks), in all */
extern uint64_t as3_gc_madeBytes[6];      /* made: pool young, pool old with pointers, pool old atomic, big young, big old, big old atomic */
extern uint32_t as3_gc_lastNurseryChunks[5]; /* the last minor: nursery chunks, their slots, empty ones, became ordinary, untouched since the one before */
extern uint32_t as3_gc_minorPartN;        /* ... over this many minor collections (the platform clears both) */
extern uint32_t as3_gc_lastMinorCounts[4];  /* ... fresh runtime blocks, noted places, old blocks scanned, young blocks */
extern void **as3_gc_storeTop, **as3_gc_storeEnd;
extern uintptr_t as3_gc_newStart, as3_gc_newSize; /* the young block made last: stores into it are not noted */
void as3_gc_note_place(const void *slot);           /* as3gc.c: noted unless it is in a young block */
void as3_gc_remember_block(const void *p); /* a block C code wrote without the barrier: scanned by the next minor */
void as3_gc_minor_at_safe_point(void);    /* tests: a minor collection as at the safe point (no C function filling a block) */
/* the place of a store, noted when it is in an OLD block (the next minor collection scans that block). A store
   into a young block is not noted: the minor collection scans it if it lives. Snailiad noted ~80 000 places a minor
   collection, 20-50 ms on the 3DS, nearly all of them in new nodes of Flixel's collision tree (2026-11-27). The
   young block made last is tested here (a constructor filling its object), the others in as3_gc_note_place */
static inline void as3_gc_note_store(const void *slot)
{
	if (as3_gc_remembering && (uintptr_t)slot - as3_gc_newStart >= as3_gc_newSize) {
		as3_gc_note_place(slot);
	}
}
/* field = p with the barrier and the place noted. The field and the new value are each evaluated once, like
   the ordinary assignment (memcpy: the field may be any pointer type) */
static inline void *as3_store_ptr(void *slot, const void *p)
{
	if (p != NULL) {
		as3_gc_note_store(slot);
		if (as3_gc_marking) {
			as3_gc_shade(p);
		}
	}
	memcpy(slot, &p, sizeof p);
	return (void *)p;
}
/* obj->field = p (as2c: obj an instance of a translated class, a block of the collector): whether obj is young is read from
   its own header, the flags right before it (as3gc_internal.h GcHeader: its last word, the header a multiple of 8 bytes),
   instead of finding its block among the pool's chunks (as3_gc_note_place, pool_find). Young, small and live: not noted
   (a minor collection scans a young block that lives); anything else is decided by as3_gc_note_place as before. Kingdom's
   collision tree stores into its new nodes and list items: as3_gc_note_place was 3 % of the console's time (Azahar
   profile, 2026-12-10). The bits are as3gc_internal.h's GC_SMALL | GC_SLOT_LIVE | GC_YOUNG (as3gc.c checks them). */
#define AS3_GC_YOUNG_SLOT 0x64000000u
/* ... GC_NOTED | GC_FRESH: the next minor collection scans the whole block already. GROW CUBE's timeline stores into the same
   1500 lists and objects again and again: 10 400 noted places in 10 frames, a collection of 12 ms for them (Azahar, 2026-12-18) */
#define AS3_GC_TOLD 0x0000C000u
static inline void *as3_store_field(const void *obj, void *slot, const void *p)
{
	if (p != NULL) {
		if (as3_gc_remembering && (uintptr_t)slot - as3_gc_newStart >= as3_gc_newSize &&
			(((const uint32_t *)obj)[-1] & AS3_GC_YOUNG_SLOT) != AS3_GC_YOUNG_SLOT && !(((const uint32_t *)obj)[-1] & AS3_GC_TOLD)) {
			as3_gc_note_place(slot);
		}
		if (as3_gc_marking) {
			as3_gc_shade(p);
		}
	}
	memcpy(slot, &p, sizeof p);
	return (void *)p;
}
#ifdef AS3_GC_PROBE
#define AS3_STORE_WB(T, field, p) ((T)as3_gc_probe_assign_ptr(&(field), (const void *)(p)))
#define AS3_STORE_FIELD(T, obj, field, p) AS3_STORE_WB(T, field, p)
#else
#define AS3_STORE_WB(T, field, p) ((T)as3_store_ptr((void *)&(field), (const void *)(p)))
#define AS3_STORE_FIELD(T, obj, field, p) ((T)as3_store_field((const void *)(obj), (void *)&(field), (const void *)(p)))
#endif
/* an engine array written every frame without the barrier (the GPU's commands, flash/gpu.c): the block
   *slot points to is scanned again, whole, at the end of each incremental collection */
void as3_gc_rescan_at_end(void *const *slot);
/* the platform wants memory back soon (the GPU's video memory): a collection now, or one begun (incremental) */
void as3_gc_request(void);
extern void (*as3_gc_aside)(void); /* called once by the next safe point at which no marking goes on (as3rt.c NativeWeak_globalAside) */
extern bool as3_gc_asked; /* from inside a frame: as3_gc_request at the next safe point (when no marking goes on) */
extern void (*as3_gc_report)(const char *line); /* platform: where memory errors are written (runtime.log) */
void as3_gc_check_all(const char *when);        /* AS3_GC_CHECK builds: verify every block now */
/* a reference the collector must not see (it would keep the block alive): a cache entry */
#define AS3_HIDE(p) ((p) ? ~(uintptr_t)(p) : (uintptr_t)0)
#define AS3_UNHIDE(T, v) ((v) ? (T)~(uintptr_t)(v) : (T)0)

static inline void *as3_alloc_plain(size_t size)
{
	return as3_gc_alloc(size, 0);
}
#define as3_alloc_atomic(size) as3_gc_alloc((size), AS3_GC_ATOMIC)
/* Memory profile: build with -DAS3_ALLOC_STATS (PC: set PORT_CFLAGS=-DAS3_ALLOC_STATS for
   tools/port.py host/check/debug) and every as3_alloc counts its bytes per source line;
   as3_alloc_report(file) prints the lines that took the most. */
#ifdef AS3_ALLOC_STATS
void *as3_alloc_at(size_t size, const char *file, int line);
extern uint32_t as3_alloc_site; /* the line of the allocation in progress (index in FlxU.c's table) */
void as3_alloc_live_reset(void);
void as3_alloc_live_add(uint32_t site, size_t bytes); /* as3gc.c: what a collection kept */
#define as3_alloc(size) as3_alloc_at((size), __FILE__, __LINE__)
#define as3_alloc_obj(size) (as3_alloc_site_of(__FILE__, __LINE__), as3_gc_alloc((size), AS3_GC_NEW))
#define as3_alloc_class_obj(size) (as3_alloc_site_of(__FILE__, __LINE__), as3_gc_alloc((size), AS3_GC_NEW | AS3_GC_OBJ))
#define as3_alloc_atomic_young(size) (as3_alloc_site_of(__FILE__, __LINE__), as3_gc_alloc((size), AS3_GC_ATOMIC | AS3_GC_NEW))
#undef as3_alloc_atomic
#define as3_alloc_atomic(size) (as3_alloc_site_of(__FILE__, __LINE__), as3_gc_alloc((size), AS3_GC_ATOMIC))
void as3_alloc_site_of(const char *file, int line);
void as3_alloc_site_added(uint32_t site, size_t size); /* the bytes of the block just allocated */
const char *as3_alloc_site_name(uint32_t site); /* "file:line" of a site (as3gc.c block_name) */
#else
#define as3_alloc(size) as3_alloc_plain(size)
/* an object or closure scope of translated code: may be young (AS3_GC_NEW) */
#define as3_alloc_obj(size) as3_gc_alloc((size), AS3_GC_NEW)
/* translated As3Class instance with exact reference map (AS3_GC_OBJ) */
#define as3_alloc_class_obj(size) as3_gc_alloc((size), AS3_GC_NEW | AS3_GC_OBJ)
/* no pointers inside, may be young: every store of its address into a block goes through as3_store_ptr
   (flash.c: a bitmap's pixels) */
#define as3_alloc_atomic_young(size) as3_gc_alloc((size), AS3_GC_ATOMIC | AS3_GC_NEW)
#endif
void as3_alloc_report(void *file); /* FILE *; does nothing without AS3_ALLOC_STATS */

/* ---- Array of object references (AS3 Array used as a member list) ----- */

typedef struct As3Array {
	void **items;
	uint32_t length;   /* AS3 Array.length */
	uint32_t capacity; /* storage only, not visible to AS3 code */
} As3Array;

static inline void As3Array_set_length(As3Array *a, uint32_t length)
{
	if (length > a->capacity) {
		uint32_t capacity = a->capacity ? a->capacity : 8;
		while (capacity < length) {
			if (capacity > UINT32_MAX / 2) { /* doubling would wrap (a length over 2^31): the exact length is the last try */
				capacity = length;
				break;
			}
			capacity *= 2;
		}
		size_t bytes = 0;
		if (!as3_size_mul(capacity, sizeof(void *), &bytes)) {
			as3_gc_no_room(capacity); /* the 32-bit size_t cannot hold it (a length over 2^29 items) */
		}
		void **items = as3_realloc(a->items, bytes); /* not realloc: the collector must see the items */
		if (items == NULL) {
			as3_gc_no_room(bytes);
		}
		memset(items + a->capacity, 0, (capacity - a->capacity) * sizeof(void *));
		a->items = items;
		a->capacity = capacity;
	}
	if (length < a->length && a->items != NULL && (size_t)(a->length - length) <= a->capacity) {
		memset(a->items + length, 0, (size_t)(a->length - length) * sizeof(void *));
	}
	a->length = length;
}

/* Reading past the end yields undefined -> null for object references. */
static inline void *As3Array_get(const As3Array *a, uint32_t index)
{
	return index < a->length ? a->items[index] : NULL;
}

/* Writing past the end extends length to index+1, as in AS3. */
static inline void As3Array_set(As3Array *a, uint32_t index, void *value)
{
	if (index == UINT32_MAX) {
		return; /* index + 1 would wrap to 0 and write out of bounds */
	}
	if (index >= a->length) {
		As3Array_set_length(a, index + 1);
	}
	as3_store_ptr(&a->items[index], value); /* the barrier (as3gc.c) */
}

static inline int32_t As3Array_indexOf(const As3Array *a, const void *value)
{
	for (uint32_t i = 0; i < a->length; i++)
		if (a->items[i] == value) {
			return (int32_t)i;
		}
	return -1;
}

/* ---- String, Array of values, RegExp (PlayState progress strings) ----
 * Spelled so the static comparison reads them as the AS3 expressions:
 *   AS3_CAT(a, b, c)      a + b + c          (String concatenation)
 *   AS3_STR(n)            n                  (int -> String, implicit in AS3)
 *   AS3_BOX(n)            n                  (int stored in an Array)
 *   AS3_ARRAY()           []
 *   AS3_LIST(a, b)        [a, b]             (fixed-size value array)
 *   As3Array_push(&a, v)  a.push(v)
 *   As3Array_join(&a, s)  a.join(s)          (Array of AS3_BOX ints)
 *   AS3_REGEX("D(\\d+)")  /D(\d+)/
 *   As3String_match(s, r) s.match(r)         (Array of captured Strings; empty if none)
 * Strings are heap copies and never freed (a few per in-game day). */
#define AS3_ARRAY() ((As3Array){0})
#define AS3_LIST(...) {__VA_ARGS__} /* [a, b, ...] as a C array initialiser */
#define AS3_BOX(v) ((void *)(intptr_t)(int32_t)(v))
#define AS3_REGEX(pattern) (pattern)

static inline void As3Array_push(As3Array *a, void *value)
{
	As3Array_set(a, a->length, value);
}

static inline char *as3_strdup(const char *s)
{
	size_t n = strlen(s) + 1;
	char *p = as3_alloc_atomic_young(n);
	memcpy(p, s, n);
	return p;
}

/* String(int) */
static inline char *as3_str_int(long v)
{
	char b[24];
	snprintf(b, sizeof b, "%ld", v);
	return as3_strdup(b);
}
#define AS3_STR(v) _Generic((v), char *: as3_strdup, const char *: as3_strdup, default: as3_str_int)(v)

/* a String operand of `+` whose other operand is a number: when it is null the add is a number
   addition (null -> 0), so it adds nothing to the text (emit.py cat_parts) */
static inline const char *as3_str_or_empty(const char *s)
{
	return s != NULL ? s : "";
}

/* Strings are UTF-8; a lone UTF-16 surrogate (String.fromCharCode(0xD83D), a charAt in the middle of
   an emoji) is kept as its 3-byte form (WTF-8). When a high one (ED A0..AF xx) ends a text and a low one
   (ED B0..BF xx) starts the next, the two are one character outside the BMP: written as its 4 bytes,
   so String.fromCharCode(0xD83D, 0xDE00) is the same text as the emoji, as in AS3. q: the end of what
   is written, start: the start of the buffer. */
static inline void as3_surrogate_join(char **q, const char *start, const char **part, size_t *k)
{
	const unsigned char *s = (const unsigned char *)*part;
	unsigned char *e = (unsigned char *)*q;
	if (*k < 3 || s[0] != 0xED || (s[1] & 0xF0) != 0xB0 || e - (const unsigned char *)start < 3 ||
		e[-3] != 0xED || (e[-2] & 0xF0) != 0xA0) {
		return;
	}
	uint32_t hi = 0xD000u | ((e[-2] & 0x3Fu) << 6) | (e[-1] & 0x3Fu);
	uint32_t lo = 0xD000u | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
	uint32_t c = 0x10000u + ((hi - 0xD800u) << 10) + (lo - 0xDC00u);
	e -= 3;
	e[0] = (unsigned char)(0xF0 | (c >> 18)), e[1] = (unsigned char)(0x80 | ((c >> 12) & 63));
	e[2] = (unsigned char)(0x80 | ((c >> 6) & 63)), e[3] = (unsigned char)(0x80 | (c & 63));
	*q = (char *)(e + 4);
	*part += 3;
	*k -= 3;
}

static inline char *as3_cat_n(int n, const char *const *parts)
{
	size_t len = 1;
	for (int i = 0; i < n; i++)
		len += strlen(parts[i] ? parts[i] : "null");
	char *p = as3_alloc_atomic_young(len), *q = p;
	for (int i = 0; i < n; i++) {
		const char *part = parts[i] ? parts[i] : "null"; /* AS3: "a" + null is "anull" */
		size_t k = strlen(part);
		if ((unsigned char)part[0] == 0xED) {
			as3_surrogate_join(&q, p, &part, &k);
		}
		memcpy(q, part, k);
		q += k;
	}
	*q = 0;
	return p;
}
#define AS3_CAT(...) as3_cat_n((int)(sizeof((const char *[]){__VA_ARGS__}) / sizeof(const char *)), \
	(const char *const[]){__VA_ARGS__})

/* `s += ...` on a local String that only this function holds (as2c emit.py owned_string): the string it
   made last time (p, len) is grown in place while its block has room, else copied into a block twice as
   big. Without it a loop that builds a text piece by piece copies everything so far every time:
   quadratic (Flixel's FlxTilemap.arrayToCSV, ~940 MB in one frame for a Robot Wants Kitty level). */
typedef struct As3StrOwn {
	char *p;
	size_t len;
} As3StrOwn;
size_t as3_gc_size(const void *p); /* the bytes asked for this block (as3/as3gc.c) */
bool as3_gc_is_live(const void *p); /* p is the payload of a live collector block; p may be gone long ago */
/* raw deflate data -> exactly outLen bytes at out (as3/bytes.c). false: bad data, or another length */
bool as3_inflate_into(const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen);
/* the same with data that comes in pieces: read gives the next bytes, at most n, 0 at the end (main thread only). A picture's
   compressed file needs no block of its own then */
bool as3_inflate_read(size_t (*read)(void *arg, uint8_t *to, size_t n), void *arg, uint8_t *out, size_t outLen);
/* the same on a thread beside the main one, which brings its own as3_inflate_work() bytes */
size_t as3_inflate_work(void);
bool as3_inflate_apart(void *work, const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen);
void as3_gc_test_marking(bool begin); /* tests: an incremental collection begins / is brought to its end now */
bool as3_gc_reached(const void *p); /* no marking goes on, or this one has reached the object p (it lives); false: not known
                                       yet, and to store or trace p now would keep it alive */
bool as3_gc_doomed(const void *p);  /* p is dead, waiting for the lazy sweep (its finalizer has not run yet):
                                       C code walking its own list of objects must not touch what it points to */
extern uint32_t as3_str_epoch; /* changes when a string may have changed or been freed (as3rt.c str_info) */
static inline char *as3_cat_own(As3StrOwn *o, int n, const char *const *parts)
{
	size_t add = 0;
	for (int i = 1; i < n; i++)
		add += strlen(parts[i] ? parts[i] : "null");
	bool mine = o->p != NULL && parts[0] == o->p;
	if (mine && o->len + add + 1 <= as3_gc_size(o->p)) {
		char *q = o->p + o->len;
		for (int i = 1; i < n; i++) {
			const char *part = parts[i] ? parts[i] : "null";
			size_t k = strlen(part);
			if ((unsigned char)part[0] == 0xED) {
				as3_surrogate_join(&q, o->p, &part, &k);
			}
			memcpy(q, part, k);
			q += k;
		}
		*q = 0;
		o->len = (size_t)(q - o->p);
		/* (no as3_str_epoch++: what str_info knew of this string fails its "still ends where it did" check
		   by itself. Counting up here made every cached string count again at every piece: a loop that
		   reads one long string's length while it builds another, Snailiad's save cipher, was quadratic,
		   5-8 s on the 3DS, audit 2026-11-26) */
		return o->p;
	}
	const char *first = parts[0] ? parts[0] : "null";
	size_t len0 = mine ? o->len : strlen(first);
	size_t len = len0 + add, cap = len + 1 < 32 ? 32 : (len + 1) * 2;
	char *p = as3_alloc_atomic_young(cap), *q = p;
	memcpy(q, first, len0);
	q += len0;
	for (int i = 1; i < n; i++) {
		const char *part = parts[i] ? parts[i] : "null";
		size_t k = strlen(part);
		if ((unsigned char)part[0] == 0xED) {
			as3_surrogate_join(&q, p, &part, &k);
		}
		memcpy(q, part, k);
		q += k;
	}
	*q = 0;
	o->p = p;
	o->len = (size_t)(q - p);
	return p;
}
#define AS3_CAT_OWN(o, ...) as3_cat_own((o), (int)(sizeof((const char *[]){__VA_ARGS__}) / sizeof(const char *)), \
	(const char *const[]){__VA_ARGS__})

static inline char *As3Array_join(const As3Array *a, const char *sep)
{
	char *s = as3_strdup("");
	for (uint32_t i = 0; i < a->length; i++)
		s = i ? AS3_CAT(s, sep, AS3_STR((long)(intptr_t)a->items[i])) : AS3_STR((long)(intptr_t)a->items[i]);
	return s;
}

/* parseInt(s, radix): the leading integer in that radix, NaN when there is none (or s is null). radix 0
   (none given): 10, or 16 after "0x"; outside 2..36: NaN. The radix was not taken at all: parseInt("7f",
   16) gave 7, and SharedObject's ByteArray (hex) came back wrong (T_SharedObjectBytes, 2026-11-23). */
/* s past its leading white space: ASCII tab, line feed, vertical tab, form feed, carriage return and space,
   and in UTF-8 the other spaces of ECMAScript 3 (U+00A0, U+1680, U+2000..U+200A, U+2028, U+2029, U+202F,
   U+205F, U+3000, U+FEFF). parseInt skipped only " \t\n\r": parseInt("\u2000" + "123") was NaN, 123 in
   Flash (Ruffle's test avm2/parse_int) */
static inline const char *as3_skip_space(const char *s)
{
	for (;;) {
		const unsigned char *u = (const unsigned char *)s;
		if (*u == ' ' || (*u >= '\t' && *u <= '\r')) {
			s++;
			continue;
		}
		if (u[0] == 0xC2 && u[1] == 0xA0) {
			s += 2;
			continue;
		}
		if (u[0] >= 0xE1 && u[0] <= 0xEF && u[1] >= 0x80 && u[2] >= 0x80) {
			unsigned c = (u[0] & 0x0Fu) << 12 | (u[1] & 0x3Fu) << 6 | (u[2] & 0x3Fu);
			if (c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F ||
					c == 0x205F || c == 0x3000 || c == 0xFEFF) {
				s += 3;
				continue;
			}
		}
		return s;
	}
}

static inline Number parseIntRadix(const char *s, int32_t radix)
{
	if (radix != 0 && (radix < 2 || radix > 36)) {
		return NAN;
	}
	if (s == NULL) {
		/* parseInt(null), parseInt(undefined) (a String argument: null): the text "null", as Flash
		   (parseInt(undefined, 32) is 785077, the "null" of base 32: Ruffle's test avm2/parse_int) */
		s = "null";
	}
	s = as3_skip_space(s);
	bool neg = *s == '-';
	if (*s == '-' || *s == '+') {
		s++;
	}
	if ((radix == 0 || radix == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		radix = 16, s += 2; /* AS3: "0x1F" is 31 */
	} else if (radix == 0) {
		radix = 10;
	}
	Number v = 0;
	int digits = 0;
	for (;; s++, digits++) {
		int d = (*s >= '0' && *s <= '9') ? *s - '0' : (*s >= 'a' && *s <= 'z') ? *s - 'a' + 10 : (*s >= 'A' && *s <= 'Z') ? *s - 'A' + 10 : 99;
		if (d >= radix) {
			break;
		}
		v = v * radix + d;
	}
	if (digits == 0) {
		return NAN;
	}
	return neg ? -v : v;
}

static inline Number parseInt(const char *s)
{
	return parseIntRadix(s, 0);
}

/* String.match(RegExp) for the patterns the game uses: literal characters
   and capture groups "(\\d)" / "(\\d+)". Result [0] = whole match, [k] = group
   k, as AS3; an empty Array when nothing matches. */
static inline As3Array *As3String_match(const char *s, const char *re)
{
	As3Array *out = as3_alloc(sizeof *out);
	for (const char *start = s; *start; start++) {
		const char *p = start, *r = re;
		As3Array groups = AS3_ARRAY();
		bool ok = true;
		while (*r && ok) {
			if (strncmp(r, "(\\d+)", 5) == 0 || strncmp(r, "(\\d)", 4) == 0) {
				bool many = r[3] == '+';
				const char *g = p;
				while (*p >= '0' && *p <= '9' && (many || p == g))
					p++;
				ok = p > g;
				char *cap = as3_alloc((size_t)(p - g) + 1);
				memcpy(cap, g, (size_t)(p - g));
				As3Array_push(&groups, cap);
				r += many ? 5 : 4;
			} else {
				ok = *p++ == *r++;
			}
		}
		if (ok) {
			char *whole = as3_alloc((size_t)(p - start) + 1);
			memcpy(whole, start, (size_t)(p - start));
			As3Array_push(out, whole);
			for (uint32_t k = 0; k < groups.length; k++)
				As3Array_push(out, groups.items[k]);
			as3_free(groups.items);
			return out;
		}
		as3_free(groups.items);
	}
	return out;
}

#endif
