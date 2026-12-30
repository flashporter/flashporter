/* Memory collector for as3_alloc (conservative mark and sweep).
 *
 * Flash frees objects nobody references any more; C does not. A game translated by tools/as2c
 * allocates all the time (strings, arrays, a new BitmapData for every text change...), so without
 * this the 3DS runs out of memory after a few rooms (Anodyne: about 10 MB per room).
 *
 * How it works:
 *   - every as3_alloc block has a small header and is listed in `blocks`;
 *   - as3_gc_collect() marks every block that can be reached from the ROOTS: the program's global
 *     variables (data + bss, given by the platform with as3_gc_add_root) and the stack. Any word
 *     that has the value of an address inside a block counts as a reference ("conservative": it
 *     may keep a dead block alive, it never frees a live one). A large block without pointers is
 *     the exception: outside the stack only a word near its start counts (INSIDE_BIG);
 *   - reached blocks are scanned the same way, except ATOMIC ones (pixels, strings: no pointers);
 *   - every block not reached is freed; a block with a finaliser (BitmapData: its GPU texture)
 *     gets it called first.
 * It only runs at a SAFE POINT: Port_frame calls as3_gc_safe_point() between two frames, when
 * the stack is almost empty and the display list of the last frame has been drawn.
 *
 * Rules for the engine's C code when the collector is on:
 *   - a pointer to an as3_alloc block must be kept where the collector looks: in another
 *     as3_alloc block, a global/static variable, or a local variable. NOT in malloc memory.
 *   - a global or an object that keeps a large block of data (INSIDE_BIG: pixels, sound) keeps the
 *     address of its START, not of a place further in.
 *   - give such a block back with as3_free, never with free.
 *   - a reference that must NOT keep the block alive (a cache of GPU surfaces) is stored hidden
 *     (AS3_HIDE / AS3_UNHIDE).
 * platform/flash switches it on for every game. */
#include "as3.h"
#include "as3rt.h"
#include "as3gc_internal.h"
#ifdef PORT_FRAME_TRACE
#include "../platform/common/frame_trace.h"
#endif
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__3DS__) || defined(_3DS)
#include <malloc.h> /* memalign */
#endif

size_t as3_allocated; /* bytes taken with as3_alloc since the start */
uint32_t as3_str_epoch;   /* as3.h: counts up when blocks are given back (cached string facts expire) */
const As3GcRef as3_gc_no_refs[1] = {{0, 0}};

#if defined(_MSC_VER)
#define NO_ASAN __declspec(no_sanitize_address)
#elif defined(__clang__) || defined(__GNUC__)
#define NO_ASAN __attribute__((no_sanitize_address))
#else
#define NO_ASAN
#endif

#ifdef AS3_GC_PROBE
static uint64_t probeBlocks, probeBytes, probeBig, probeBigBytes;
#endif

enum { GC_LIVE = 0xA53C0DE5u, GC_DEAD = 0xDEADB10Cu };

/* a block in use (a pool slot: its flag; a large block: its magic) */
static inline bool is_live(const GcHeader *h)
{
	return (h->flags & GC_SMALL) ? (h->flags & GC_SLOT_LIVE) != 0 : big_of(h)->magic == GC_LIVE;
}

/* The finalizers of pool blocks (flag GC_FINAL), by payload address: chains from a table of fixed size, the entries in pieces of 6 KB, the
   next piece made ahead. It was one table that doubled: when no memory was left for the double and it was full, a new finalizer was
   dropped. A dead BitmapData then stayed in the lists of pictures, and its memory, somebody else's by then, was read and written as a
   picture (Battle Panic, 7500 pictures, Azahar, 64 MB, 2026-12-24, @final_many) */
typedef struct FinalEntry {
	uintptr_t key;
	void (*fn)(void *);
	uint32_t next; /* in its chain, or in the free ones: 1 + the entry's number */
} FinalEntry;
#define FINAL_HEADS 4096u
#define FINAL_PIECE 512u
#define FINAL_PIECES 512u
static AS3_PLAIN uint32_t finalHead[FINAL_HEADS];
static AS3_PLAIN FinalEntry *finalPiece[FINAL_PIECES];
#define FINAL(i) (finalPiece[((i) - 1) / FINAL_PIECE][((i) - 1) % FINAL_PIECE])
static uint32_t finalMade, finalFree;
/* A finalizer runs: it must not allocate (the sweep's lists are being rebuilt), and a collection
   asked for inside one does not start. The finalizers here (BitmapData's texture, sounds) only give
   resources back. */
static bool inFinalizer;

uint32_t as3_gc_finalSteps; /* as3.h */
static inline uint32_t final_hash(uintptr_t key)
{
	/* the high bits folded in: blocks a power of two apart differ only there (@final_spread) */
	uint32_t h = (uint32_t)(key >> 3) * 2654435761u;
	return (h ^ h >> 15) & (FINAL_HEADS - 1);
}

static void *gc_table_grow(void *p, size_t bytes, const char *what);
static void final_put(const void *p, void (*fn)(void *))
{
	uint32_t i = finalFree;
	if (i != 0) {
		finalFree = FINAL(i).next;
	} else {
		const uint32_t piece = finalMade / FINAL_PIECE;
		for (uint32_t k = piece; k < FINAL_PIECES && k <= piece + 1; k++) {
			if (finalPiece[k] == NULL && !as3_gc_failTables) {
				finalPiece[k] = malloc(FINAL_PIECE * sizeof(FinalEntry));
			}
		}
		if (piece == FINAL_PIECES) {
			fprintf(stderr, "more than %u blocks with a finalizer\n", (unsigned)finalMade);
			abort();
		}
		if (finalPiece[piece] == NULL) {
			finalPiece[piece] = gc_table_grow(NULL, FINAL_PIECE * sizeof(FinalEntry), "finalizer table");
		}
		i = ++finalMade;
	}
	uint32_t *head = &finalHead[final_hash((uintptr_t)p)];
	FINAL(i) = (FinalEntry){(uintptr_t)p, fn, *head};
	*head = i;
}

/* the finalizer of p, taken out of the table (NULL: none) */
void (*final_take(const void *p))(void *)
{
	for (uint32_t *at = &finalHead[final_hash((uintptr_t)p)]; *at != 0; at = &FINAL(*at).next) {
		const uint32_t i = *at;
		if (FINAL(i).key == (uintptr_t)p) {
			void (*fn)(void *) = FINAL(i).fn;
			*at = FINAL(i).next;
			FINAL(i) = (FinalEntry){0, NULL, finalFree};
			finalFree = i;
			return fn;
		}
		as3_gc_finalSteps++;
	}
	return NULL;
}

/* all blocks outside the pool, BLOCK(i): in pieces of 8 KB, which find room where one table of all did not (Battle Panic: "the collector's
   block index could not grow to 32 KB", Azahar, 64 MB, 2026-12-24, @gc_block_pieces) */
AS3_PLAIN GcHeader **blockPiece[BLOCK_PIECES];
uint32_t blockCount;
static uint32_t blockCap;
/* the blocks by address, for the lookup of a candidate pointer (build_index), in pieces too: made with those of the index, for a collection
   runs when no memory is left and asks for none (@gc_sorted_room) */
static AS3_PLAIN GcHeader **sortedPiece[BLOCK_PIECES];
#define SORTED(i) (sortedPiece[(i) / BLOCK_PIECE][(i) % BLOCK_PIECE])
size_t as3_gc_sinceLast;           /* bytes allocated since the last collection */
size_t as3_gc_threshold = 6u << 20; /* collect after this many new bytes */
bool as3_gc_enabled;
uint32_t as3_gc_runs;
uint32_t as3_gc_lastFreedKB, as3_gc_lastLiveKB, as3_gc_lastMs;
/* the last collection's parts in ms (as3.h: full: sort/mark/sweep; incremental: begin/longest step/end); blocks */
uint32_t as3_gc_lastPartMs[3], as3_gc_lastBlocks;

/* the runtime classes a layer registered (as3_gc_register_kind): the Flash layer registers its own, so the
   collector knows no Flash name (the nursery probe uses them, as3.h) */
static const As3Class *nativeKinds[16];
static unsigned nativeKindCount;

void as3_gc_register_kind(const As3Class *klass)
{
	if (klass != NULL && nativeKindCount < sizeof nativeKinds / sizeof nativeKinds[0]) {
		nativeKinds[nativeKindCount++] = klass;
	}
}


uint32_t (*as3_gc_now_ms)(void); /* platform: a clock in ms, for as3_gc_lastMs (may stay NULL) */
uint32_t (*as3_gc_free_kb)(void);
void (*as3_gc_oom_hook)(void);
void (*as3_gc_squeeze_hook)(void);
/* collect between frames below this much free memory, inside a frame below LOW_FREE_IN_FRAME_KB (looked
   at every FREE_CHECK_EVERY allocations: the platform's count walks malloc's lists) */
#define LOW_FREE_KB (24u * 1024u)
#define LOW_FREE_IN_FRAME_KB (as3_gc_incremental ? 3u * 1024u : 8u * 1024u)
/* (incremental: lower. Its collection runs while the program allocates; at 8 MB it was ended inside a frame
   in one piece every other time in Snailiad's play, 100-180 ms frames. A failed allocation still collects
   and tries again, so this is not what keeps the program from running out.) */
#define FREE_CHECK_EVERY 4096u
size_t as3_gc_poolFreeBytes; /* bytes in free slots of the pool (counted as free memory) */
/* The platform's count walks malloc's lists (3% of GROW CUBE's time, asked every frame when memory is not plenty): counted
   at every FREE_KB_EVERY-th question, after a collection, and whenever little could be left; between these the last count
   less what the program has made since. */
#define FREE_KB_EVERY 16u
/* THE POOL'S FREE SLOTS BEFORE NEW MEMORY. Young blocks want chunks of their own, so the pool grew while megabytes of its
   slots stood free: Super Mario 63 on a console with 64 MB had 7.4 MB of them, and no 256 KB in one piece for a picture
   (2026-12-22). While less than TIGHT_KB is free outside the pool and it has TIGHT_SLOTS of free slots, a young block that
   finds no nursery slot takes an ordinary one, as an old block (@gc_tight) */
#define TIGHT_KB 10240u
#define TIGHT_SLOTS (2u << 20)
static bool poolTight;
static uint32_t free_kb(void)
{
	static uint32_t counted, asked;
	static size_t at; /* as3_gc_sinceLast when it was counted */
	size_t made = as3_gc_sinceLast - at;
	uint32_t left = as3_gc_sinceLast < at || made / 1024u >= counted ? 0 : counted - (uint32_t)(made / 1024u);
	if (++asked % FREE_KB_EVERY != 0 && left > 2u * LOW_FREE_IN_FRAME_KB) {
		return left;
	}
	asked = 0;
	at = as3_gc_sinceLast;
	counted = as3_gc_free_kb();
	poolTight = counted < TIGHT_KB && as3_gc_poolFreeBytes >= TIGHT_SLOTS;
	counted += (uint32_t)(as3_gc_poolFreeBytes / 1024u);
	return counted;
}

/* TESTS ONLY: when not 0, a collection runs every as3_gc_stress allocations (not only at the safe
   point between frames). A block that C code keeps where the collector does not look (malloc
   memory, a hidden pointer) is then freed while still in use, and the address sanitizer or a
   wrong test output shows it at once instead of after an hour of play. */
uint32_t as3_gc_stress;

static struct { const char *start, *end; } roots[16];
static int rootCount;
/* HOLES in the roots: global tables that hold no pointer to a block (as3_gc_skip_root), by address */
#define HOLES_MAX 64
static struct { const char *start, *end; } holes[HOLES_MAX];
static int holeCount;
static const char *stackBase;

static inline GcHeader *header_of(const void *p)
{
	return (GcHeader *)((char *)p - HDR);
}
/* as3.h as3_store_field reads the flags as the word right before a block, with these bits */
_Static_assert(AS3_GC_YOUNG_SLOT == (GC_SMALL | GC_SLOT_LIVE | GC_YOUNG), "as3.h AS3_GC_YOUNG_SLOT: the flags of a young pool block");
_Static_assert(offsetof(GcHeader, flags) + sizeof(uint32_t) == HDR, "as3.h as3_store_field: the flags are the header's last word");

void (*as3_gc_report)(const char *line);

static void report(const char *line)
{
	if (as3_gc_report != NULL) {
		as3_gc_report(line);
	}
	fprintf(stderr, "%s\n", line);
}

static const char *block_name(GcHeader *h, char *buf, size_t n);

#if defined(__GNUC__) || defined(__clang__)
#define CALLER() __builtin_return_address(0)
#else
#define CALLER() ((void *)0)
#endif

/* a pointer handed to as3_free / as3_realloc / as3_gc_set_finalizer that is not a live block */
static void bad_pointer(const char *what, const void *p, void *caller)
{
	char line[200];
	GcHeader *h = header_of(p);
	bool small = (h->flags & GC_SMALL) != 0;
	uint32_t magic = small ? h->flags : big_of(h)->magic;
	bool dead = small ? !(h->flags & GC_SLOT_LIVE) : magic == GC_DEAD;
	snprintf(line, sizeof line, "GC ERROR: %s(%p) called from %p: %s (%s %08x)", what, p, caller,
		dead ? "the block was already given back (double free / use after free)"
		     : "not a block of as3_alloc (malloc memory? a pointer into the middle of a block?)",
		small ? "flags" : "magic", (unsigned)magic);
	report(line);
	abort();
}

#ifdef AS3_GC_CHECK
static bool tail_ok(const GcHeader *h)
{
	const unsigned char *t = (const unsigned char *)payload(h) + h->size;
	for (int i = 0; i < TAIL; i++)
		if (t[i] != CANARY) {
			return false;
		}
	return true;
}

static void broken_block(const char *when, GcHeader *h, const char *what)
{
	char name[96], line[300];
	snprintf(line, sizeof line, "GC ERROR (%s): block %p, %s: %s", when, (void *)payload(h), block_name(h, name, sizeof name), what);
	report(line);
#ifdef AS3_ALLOC_STATS
	{
		snprintf(line, sizeof line, "  made at %s", as3_alloc_site_name(h->site));
		report(line);
	}
#endif
}

/* blocks given back, kept POISONed until the next collection */
static GcHeader **quarantine;
static uint32_t quarantineCount, quarantineCap;
static size_t quarantineBytes;

static void bury(GcHeader *h)
{
	big_of(h)->magic = GC_DEAD;
	if (quarantineCount == quarantineCap && quarantineBytes + h->size <= (8u << 20)) {
		/* (the old list stays when realloc fails, as pool_grow) */
		uint32_t cap = quarantineCap ? quarantineCap * 2 : 4096;
		GcHeader **grown = realloc(quarantine, cap * sizeof *grown);
		if (grown != NULL) {
			quarantine = grown;
			quarantineCap = cap;
		}
	}
	if (quarantineBytes + h->size > (8u << 20) || quarantineCount == quarantineCap) {
		free(big_of(h)); /* the quarantine is full: give it back now (no check for this one) */
		return;
	}
	memset(payload(h), POISON, h->size);
	quarantine[quarantineCount++] = h;
	quarantineBytes += h->size;
}

static void empty_quarantine(const char *when)
{
	for (uint32_t i = 0; i < quarantineCount; i++) {
		GcHeader *h = quarantine[i];
		const unsigned char *b = (const unsigned char *)payload(h);
		for (size_t k = 0; k < h->size; k++)
			if (b[k] != POISON) {
				char line[200];
				snprintf(line, sizeof line, "GC ERROR (%s): a block of %u bytes was written after it was given back (offset %u)",
					when, (unsigned)h->size, (unsigned)k);
				report(line);
				break;
			}
		if (big_of(h)->magic != GC_DEAD || !tail_ok(h)) {
			char line[160];
			snprintf(line, sizeof line, "GC ERROR (%s): the header or end of a block given back was overwritten", when);
			report(line);
		}
		free(big_of(h));
	}
	quarantineCount = 0;
	quarantineBytes = 0;
}
#define GIVE_BACK(h) bury(h)
#else
static void big_give_back(GcHeader *h);
#define GIVE_BACK(h) big_give_back(h)
#endif

void as3_gc_check_all(const char *when)
{
#ifdef AS3_GC_CHECK
	for (uint32_t i = 0; i < blockCount; i++) {
		GcHeader *h = BLOCK(i);
		if (big_of(h)->magic != GC_LIVE || big_of(h)->index != i) {
			broken_block(when, h, "its header was overwritten (a write before the start of the block, or past the end of the one before)");
		} else if (!tail_ok(h)) {
			broken_block(when, h, "something wrote past its end");
		}
	}
#else
	(void)when;
#endif
}


/* Blocks a collection found dead, given back to malloc a part every frame (as3_gc_safe_point) instead
   of all at once: nothing can reach them any more (their finalizers ran, their magic is GC_DEAD), only
   the free() calls wait. Kingdom drops ~150 000 small blocks between two collections; freeing them in
   the sweep took ~240 ms on the 3DS, a pause every ~3 s of play (runtime.log 2026-11-21). */
static GcHeader **dead;
static uint32_t deadCount, deadCap;
/* big blocks a minor collection freed while a major marking goes on: its address index still lists them (find
   reads their header), so their memory goes only when the marking ends (mark_end) */
/* A LIST OF BLOCKS IN PIECES of 4 KB, which find room in the heap's holes: a list in one piece had to grow when memory was short, and
   each of them in turn was where a game ended with megabytes free (Happy Wheels, Immortall, Battle Panic; @gc_minor_pieces) */
#define WORK_PIECE 1000u
typedef struct WorkPiece WorkPiece;
struct WorkPiece {
	WorkPiece *next;
	uint32_t n;
	GcHeader *h[WORK_PIECE];
};
typedef struct BlockList {
	WorkPiece *first, *last;
	uint32_t count;
} BlockList;
/* every block of it, PIECE_BLOCK; those added meanwhile too */
#define EACH_BLOCK(list) for (WorkPiece *piece = (list)->first; piece != NULL; piece = piece->next) for (uint32_t inPiece = 0; inPiece < piece->n; inPiece++)
#define PIECE_BLOCK (piece->h[inPiece])
static void list_push(BlockList *list, GcHeader *h);
static void list_clear(BlockList *list);
static BlockList deadIndexed;

static void give_back_dead(uint32_t most)
{
	while (deadCount > 0 && most-- > 0)
		GIVE_BACK(dead[--deadCount]);
}

void (*as3_gc_stackHook)(void); /* as3.h */
const char *as3_gc_cause = ""; /* as3.h: why the last collection ended at once ("" = paced, in pieces) */

bool as3_gc_failBig; /* tests: malloc has no room for a large block */
size_t as3_gc_failOver; /* as3.h */
bool as3_gc_failPool; /* tests: nor the pool for a new chunk */
#ifdef GC_POOL
static void sweep_step(uint32_t most);
static uint32_t sweepCursor = UINT32_MAX; /* next chunk to sweep (sweep_step); UINT32_MAX: none left */

uint32_t classSize[64];   /* slot bytes of each class */
static uint8_t classOf8[POOL_MAX / 8 + 1]; /* (bytes + 7) / 8 -> class */
static int classCount;
static GcHeader *freeList[64];
/* the last slot of each free list. A sweep puts the free slots of a SPARSE chunk (under a quarter used) at
   the end, those of the fuller ones in front: the new blocks fill the full chunks, the sparse ones empty
   and go back (whole superblocks back to the system, see aligned_chunk) */
static GcHeader *freeTail[64];
/* THE NURSERY'S CHUNKS: young small blocks (as3gc.c the nursery) are made only in chunks of their own, from these
   free lists, and old ones never are. A minor collection sweeps these chunks in order: the young slots it did not
   reach and the free ones are chained again, a chunk more than half old becomes an ordinary one. Freeing each
   dead young block on its own was 7-9 ms of each minor collection in Snailiad (~30 000 blocks, Azahar,
   2026-11-27). Remade from the chunks after a major collection (lazy sweep) and at each minor one. */
static GcHeader *nurseryFree[64];
static bool poolGotYoung; /* pool_alloc: the block is in a nursery chunk */
static uint32_t nurseryLazy; /* nursery chunks left to sweep by the last minor collection */
static void nursery_sweep_chunk(struct Chunk *c);
static void nursery_sweep_cls(int cls);
static void nursery_finish(void);
Chunk **chunks;
uint32_t chunkCount;
static uint32_t chunkCap;
static uint32_t poolLive;        /* live small blocks */
static uintptr_t poolLo = UINTPTR_MAX, poolHi;

/* chunk table: key = address >> CHUNK_SHIFT. 32-bit: two levels (a direct table of 16 KB chunks would be
   1 MB): 4 MB regions, each a leaf of 256 entries made when a chunk is there (malloc memory, not a root);
   64-bit (the PC): open addressing */
#if UINTPTR_MAX == 0xFFFFFFFFu
#define LEAF_SHIFT 22
#define LEAF_SIZE ((size_t)1 << (LEAF_SHIFT - CHUNK_SHIFT))
static Chunk **direct[(size_t)1 << (32 - LEAF_SHIFT)];
static uint32_t leafCount;
static Chunk *chunk_at(uintptr_t v)
{
	Chunk **leaf = direct[v >> LEAF_SHIFT];
	return leaf != NULL ? leaf[(v >> CHUNK_SHIFT) & (LEAF_SIZE - 1)] : NULL;
}
static bool table_put(uintptr_t key, Chunk *c)
{
	Chunk ***leaf = &direct[key >> (LEAF_SHIFT - CHUNK_SHIFT)];
	if (*leaf == NULL) {
		if ((*leaf = calloc(LEAF_SIZE, sizeof **leaf)) == NULL) {
			return false;
		}
		leafCount++;
	}
	(*leaf)[key & (LEAF_SIZE - 1)] = c;
	return true;
}
static void table_remove(uintptr_t key)
{
	Chunk **leaf = direct[key >> (LEAF_SHIFT - CHUNK_SHIFT)];
	if (leaf != NULL) {
		leaf[key & (LEAF_SIZE - 1)] = NULL;
	}
}
#else
static uintptr_t *hashKey;
static Chunk **hashVal;
static uint32_t hashCap, hashUsed;
static inline uint32_t hash_of(uintptr_t key)
{
	return (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> 40) & (hashCap - 1);
}
static Chunk *chunk_at(uintptr_t v)
{
	if (hashCap == 0) {
		return NULL;
	}
	uintptr_t key = v >> CHUNK_SHIFT;
	for (uint32_t i = hash_of(key);; i = (i + 1) & (hashCap - 1)) {
		if (hashVal[i] == NULL) {
			return NULL;
		}
		if (hashKey[i] == key) {
			return hashVal[i];
		}
	}
}
static bool table_put(uintptr_t key, Chunk *c);
static bool table_grow(void)
{
	uint32_t oldCap = hashCap;
	uintptr_t *oldKey = hashKey;
	Chunk **oldVal = hashVal;
	uint32_t cap = oldCap ? oldCap * 2 : 1024;
	uintptr_t *k = calloc(cap, sizeof *k);
	Chunk **v = calloc(cap, sizeof *v);
	if (k == NULL || v == NULL) {
		free(k), free(v);
		return false;
	}
	hashKey = k, hashVal = v, hashCap = cap, hashUsed = 0;
	for (uint32_t i = 0; i < oldCap; i++)
		if (oldVal[i] != NULL) {
			table_put(oldKey[i], oldVal[i]);
		}
	free(oldKey), free(oldVal);
	return true;
}
static bool table_put(uintptr_t key, Chunk *c)
{
	if ((hashUsed + 1) * 2 > hashCap && !table_grow()) {
		return false;
	}
	uint32_t i = hash_of(key);
	while (hashVal[i] != NULL)
		i = (i + 1) & (hashCap - 1);
	hashKey[i] = key, hashVal[i] = c, hashUsed++;
	return true;
}
static void table_remove(uintptr_t key)
{
	uint32_t i = hash_of(key);
	while (hashVal[i] != NULL && hashKey[i] != key)
		i = (i + 1) & (hashCap - 1);
	if (hashVal[i] == NULL) {
		return;
	}
	hashVal[i] = NULL, hashUsed--;
	/* linear probing: move the following entries of the run back where a lookup finds them */
	for (uint32_t j = (i + 1) & (hashCap - 1); hashVal[j] != NULL; j = (j + 1) & (hashCap - 1)) {
		uintptr_t k = hashKey[j];
		Chunk *c = hashVal[j];
		hashVal[j] = NULL, hashUsed--;
		table_put(k, c);
	}
}
#endif

Super *supers;
uint32_t superCount;
static uint32_t superCap;

static void *aligned_block(size_t bytes)
{
	if (as3_gc_poolMost && bytes > as3_gc_poolMost) {
		return NULL;
	}
#if defined(_WIN32)
	return _aligned_malloc(bytes, CHUNK_BYTES);
#elif defined(__3DS__) || defined(_3DS)
	return memalign(CHUNK_BYTES, bytes);
#else
	void *p = NULL;
	return posix_memalign(&p, CHUNK_BYTES, bytes) == 0 ? p : NULL;
#endif
}

/* THE TWO-ENDED HEAP (as3.h as3_gc_heap_region): the pool's superblocks come from the top of the heap down,
   malloc's blocks (the large ones, the program's C memory) from the bottom up, and the line between them
   moves. Taken from malloc, the 256 KB superblocks went into the holes the large blocks left and cut them
   up: Snailiad's NEW GAME had 17-34 MB free and no room for 1 MB (the heap map: pool and large blocks
   side by side over the whole heap, Azahar, 2026-12-02). The region holds superblocks only: a new one is
   a free one of the region (the highest: the bottom one frees first) or the one below its bottom, while
   that stays above malloc's top; malloc's limit (newlib's sbrk: fake_heap_end) follows the bottom down, and
   up again when the bottom superblocks are given back. Without a region (the PC) or when the region has no
   room: malloc, as before. */
#define REGION_MAX_FREE 2048u
static char *regionTop, *regionFloor;  /* the region is [regionFloor, regionTop) */
static char **regionMallocLimit;       /* the platform's malloc limit, kept at regionFloor */
static char *(*regionMallocTop)(void); /* where malloc's memory ends now */
static AS3_PLAIN char *regionFree[REGION_MAX_FREE]; /* the region's superblocks given back, above its bottom */
static uint32_t regionFreeCount;

void as3_gc_heap_region(char *top, char **mallocLimit, char *(*mallocTop)(void))
{
	top = (char *)((uintptr_t)top & ~(uintptr_t)(SUPER_BYTES - 1));
	regionTop = regionFloor = top;
	regionMallocLimit = mallocLimit, regionMallocTop = mallocTop;
	regionFreeCount = 0;
	if (regionMallocLimit != NULL) {
		*regionMallocLimit = regionFloor;
	}
}

size_t as3_gc_region_bytes(void)
{
	return (size_t)(regionTop - regionFloor);
}

/* entry i taken out; the place left is emptied: the array is in the globals the collector scans, and an old address in
   it, the inside of a large block now (region_run), kept that block alive for ever (@heap_region) */
static void region_unlist(uint32_t i)
{
	regionFree[i] = regionFree[--regionFreeCount];
	regionFree[regionFreeCount] = NULL;
}

static void *region_take(void)
{
	if (regionTop == NULL) {
		return NULL;
	}
	if (regionFreeCount > 0) { /* the highest: the ones near the bottom free first and give the line back */
		uint32_t best = 0;
		for (uint32_t i = 1; i < regionFreeCount; i++)
			if (regionFree[i] > regionFree[best]) {
				best = i;
			}
		char *p = regionFree[best];
		region_unlist(best);
		return p;
	}
	char *below = regionFloor - SUPER_BYTES;
	if (as3_gc_malloc_lock != NULL) {
		as3_gc_malloc_lock(true);
	}
	bool room = below < regionFloor && regionMallocTop != NULL && below >= regionMallocTop();
	if (room) {
		regionFloor = below;
		if (regionMallocLimit != NULL) {
			*regionMallocLimit = regionFloor;
		}
	}
	if (as3_gc_malloc_lock != NULL) {
		as3_gc_malloc_lock(false);
	}
	return room ? below : NULL;
}

static bool region_has(const void *p)
{
	return regionTop != NULL && (const char *)p >= regionFloor && (const char *)p < regionTop;
}

static void region_give(char *p)
{
	if (p != regionFloor) {
		if (regionFreeCount < REGION_MAX_FREE) {
			regionFree[regionFreeCount++] = p;
			return;
		}
		/* (no room to list it: it stays the pool's, unused) */
		return;
	}
	regionFloor += SUPER_BYTES;
	for (bool moved = true; moved;) { /* the free ones that are now the bottom go back to malloc too */
		moved = false;
		for (uint32_t i = 0; i < regionFreeCount; i++)
			if (regionFree[i] == regionFloor) {
				region_unlist(i);
				regionFloor += SUPER_BYTES;
				moved = true;
				break;
			}
	}
	if (regionMallocLimit != NULL) {
		*regionMallocLimit = regionFloor;
	}
}

/* A LARGE BLOCK IN THE REGION. When a world dies the pool's superblocks between the few that stay are free, but they are
   above the line: malloc cannot use them, and a block of 1 MB found no room with 20 MB of them there. A large block
   malloc has no room for takes the free superblocks that lie next to each other (whole ones: up to 256 KB of it is
   unused, so only then). big_give_back gives them back one by one. */
static uint32_t region_index(const char *p)
{
	uint32_t i = 0;
	while (i < regionFreeCount && regionFree[i] != p)
		i++;
	return i;
}

static uint32_t supers_for(size_t bytes)
{
	return (uint32_t)((bytes + SUPER_BYTES - 1) / SUPER_BYTES);
}

static bool blocks_room(bool must);
static char *region_run(size_t bytes)
{
	if (!blocks_room(false)) { /* (as in big_calloc) */
		return NULL;
	}
	uint32_t need = supers_for(bytes);
	char *best = NULL;
	for (uint32_t i = 0; i < regionFreeCount; i++) { /* the lowest run: the pool keeps to the top */
		char *p = regionFree[i];
		if (best != NULL && p > best) {
			continue;
		}
		uint32_t n = 1;
		while (n < need && region_index(p + (size_t)n * SUPER_BYTES) < regionFreeCount)
			n++;
		if (n == need) {
			best = p;
		}
	}
	for (uint32_t n = 0; best != NULL && n < need; n++)
		region_unlist(region_index(best + (size_t)n * SUPER_BYTES));
	return best;
}

size_t as3_gc_region_free_bytes(void)
{
	return (size_t)regionFreeCount * SUPER_BYTES;
}

static bool spare_has(const void *p);
static bool spare_put(void *p);
static char *joined_take(size_t bytes, bool last);

/* A SUPERBLOCK MADE OF THE HEAP'S HOLES (as3_gc_joined_alloc), when malloc has not one chunk in one piece. Without it each few frames
   ended in a collection at once, for the pool had no room with megabytes free in small holes: Battle Panic's battle, 170 ms every
   tenth frame with 8 MB free (Azahar, 64 MB, 2026-12-24, @joined). After a refusal it is asked again only when more was made */
#define JOINED_ASK_AGAIN ((size_t)256 << 10)
#define JOINED_POOL_AFTER ((size_t)4 << 20) /* more made since the last collection: a collection first, it gives more than that */
#define JOINED_POOL_KEEP_KB 5120u /* ... and so much stays free for the pictures: without the two a level's loading stood still for 43 s */
static char *joined_super(uint32_t *count)
{
	static size_t refusedAt;
	static uint32_t refusedRun;
	static bool refused;
	if (refused && refusedRun == as3_gc_runs && as3_allocated - refusedAt < JOINED_ASK_AGAIN) {
		return NULL;
	}
	if (as3_gc_sinceLast > JOINED_POOL_AFTER) {
		return NULL;
	}
	/* (too little free is a refusal as well: the platform's count walks malloc's holes, thousands of them then. Asked for each row of
	   each picture that was packed it was half of a frame of 30 s: Battle Panic, Azahar, 2026-12-24, @joined_refused) */
	const bool enough = as3_gc_free_kb == NULL || as3_gc_free_kb() >= JOINED_POOL_KEEP_KB;
	for (uint32_t n = SUPER_CHUNKS; enough && CHUNK_BYTES * n >= AS3_GC_JOINED_MIN; n /= 2) {
		char *p = joined_take(CHUNK_BYTES * n, false);
		if (p != NULL) {
			refused = false;
			*count = n;
			return p;
		}
	}
	refused = true;
	refusedAt = as3_allocated;
	refusedRun = as3_gc_runs;
	return NULL;
}

static void free_super(void *p)
{
	if (spare_put(p)) {
		return;
	}
	if (region_has(p)) {
		region_give(p);
		return;
	}
#if defined(_WIN32)
	_aligned_free(p);
#else
	free(p);
#endif
}

static inline uint32_t bits_set(uint32_t v)
{
	uint32_t n = 0;
	for (; v != 0; v &= v - 1)
		n++;
	return n;
}

static void pool_range_grew(void);
static void *aligned_chunk(void)
{
	/* the FULLEST superblock with a free chunk: the emptier ones get emptier and go back to the system
	   whole (release_empty_supers), where a large block can use the memory. Taking the first one with a
	   free chunk kept the chunks spread over all of them: Snailiad's title held 7 superblocks with 5 MB
	   of free chunks in them, none empty (runtime.log memory line, 2026-11-22) */
	uint32_t best = UINT32_MAX, bestFree = UINT32_MAX;
	for (uint32_t i = 0; i < superCount; i++)
		if (supers[i].freeMask != 0) {
			uint32_t f = bits_set(supers[i].freeMask);
			if (f < bestFree) {
				best = i, bestFree = f;
			}
		}
	if (best != UINT32_MAX) {
		uint32_t k = 0;
		while (!(supers[best].freeMask & (1u << k)))
			k++;
		supers[best].freeMask &= ~(1u << k);
		return supers[best].base + (size_t)k * CHUNK_BYTES;
	}
	if (superCount == superCap) {
		uint32_t cap = superCap ? superCap * 2 : 16;
		Super *grown = realloc(supers, cap * sizeof *grown);
		if (grown == NULL) {
			return NULL;
		}
		supers = grown, superCap = cap;
	}
	/* no room for a whole superblock (the free memory is in holes of less than 1 MB: Snailiad on the
	   3DS, 10 MB free, OUT OF MEMORY for 24 bytes, 2026-11-22): as many chunks in one piece as there is room for, down to one,
	   and POOL_TAIL bytes less than whole chunks: malloc's own word before the next block then has room in front of the next
	   16 KB line. With whole chunks no two could stand side by side, and each lone chunk left a hole of its own size: 518 of
	   them held 9 of Immortall's 37 MB, and it ran out of memory (Azahar, 2026-12-23, @gc_pool_pieces) */
	uint32_t count = SUPER_CHUNKS;
	bool tail = false;
	char *base = region_take(); /* the two-ended heap: from the top (above) */
	if (base == NULL) {
		base = aligned_block(SUPER_BYTES);
	}
	while (base == NULL && count > 1) {
		count /= 2;
		tail = true;
		base = aligned_block(CHUNK_BYTES * count - POOL_TAIL);
	}
	if (base == NULL) {
		base = joined_super(&count);
		tail = false;
	}
	if (base == NULL) {
		return NULL;
	}
	const uint32_t all = (1u << count) - 1u;
	supers[superCount].base = base;
	supers[superCount].all = all;
	supers[superCount].count = count;
	supers[superCount].tail = tail;
	supers[superCount].freeMask = all & ~1u;
	superCount++;
	if ((uintptr_t)base < poolLo) {
		poolLo = (uintptr_t)base;
	}
	if ((uintptr_t)base + SUPER_SIZE(supers[superCount - 1]) > poolHi) {
		poolHi = (uintptr_t)base + SUPER_SIZE(supers[superCount - 1]);
	}
	pool_range_grew();
	return base;
}

/* the bytes of a chunk the pool may use: the last one of a piece from a heap of holes ends POOL_TAIL early */
static size_t chunk_room(const char *data)
{
	for (uint32_t i = 0; i < superCount; i++)
		if (supers[i].tail && data == supers[i].base + SUPER_SIZE(supers[i]) - CHUNK_BYTES) {
			return CHUNK_BYTES - POOL_TAIL;
		}
	return CHUNK_BYTES;
}

static void free_chunk_memory(void *p)
{
	for (uint32_t i = 0; i < superCount; i++)
		if ((char *)p >= supers[i].base && (char *)p < supers[i].base + SUPER_SIZE(supers[i])) {
			supers[i].freeMask |= 1u << (uint32_t)(((char *)p - supers[i].base) / CHUNK_BYTES);
			return;
		}
}

/* superblocks with every chunk free go back to the system, `keep` of them stay */
static void release_empty_supers(uint32_t keep)
{
	for (uint32_t i = 0; i < superCount;) {
		if (supers[i].freeMask == supers[i].all) {
			if (keep > 0) {
				keep--;
				i++;
				continue;
			}
			free_super(supers[i].base);
			supers[i] = supers[--superCount];
			continue;
		}
		i++;
	}
	poolLo = UINTPTR_MAX, poolHi = 0;
	for (uint32_t i = 0; i < superCount; i++) {
		uintptr_t b = (uintptr_t)supers[i].base;
		poolLo = b < poolLo ? b : poolLo;
		poolHi = b + SUPER_SIZE(supers[i]) > poolHi ? b + SUPER_SIZE(supers[i]) : poolHi;
	}
}

static void pool_init(void)
{
	if (classCount != 0) {
		return;
	}
	/* slots from the header plus 8 bytes up to POOL_MAX: 8 bytes apart up to 128 (a Rectangle, 32 bytes
	   and the header, took a 48-byte slot with 16-byte steps), then about 1/8 apart (at most ~12 % lost
	   to rounding); every slot a multiple of 8, so each payload stays 8-aligned */
	uint32_t size = (uint32_t)((HDR + 8 + 7) & ~(size_t)7);
	while (size <= POOL_MAX && classCount < 64) {
		classSize[classCount++] = size;
		uint32_t step = size < 128 ? 8 : (size / 8 + 15) & ~15u;
		size += step;
	}
	if (classSize[classCount - 1] != POOL_MAX && classCount < 64) {
		classSize[classCount++] = POOL_MAX;
	}
	int c = 0;
	for (uint32_t k = 0; k <= POOL_MAX / 8; k++) {
		while (c < classCount - 1 && classSize[c] < k * 8)
			c++;
		classOf8[k] = (uint8_t)c;
	}
}

/* No chunk could be had although the memory was collected for one: until the pool grows again its blocks go into malloc's holes one by one
   (as3_gc_alloc), without another collection for each */
static bool poolDry;
static bool poolLastDry;
static size_t poolLastDryAt;
static size_t holesLeft; /* ... so many bytes of them: some of the free memory stays for the collector's own lists and for larger blocks */
#define HOLES_KEEP_KB 3072u
static bool holes_open(void)
{
	const uint32_t kb = as3_gc_free_kb != NULL ? as3_gc_free_kb() : UINT32_MAX / 1024u;
	holesLeft = kb > HOLES_KEEP_KB ? (size_t)(kb - HOLES_KEEP_KB) * 1024u : 0;
	return poolDry = holesLeft > 0;
}
static char *spare_take(size_t bytes, size_t back, bool last, size_t least);
static void *aligned_chunk_spare(void)
{
	if (as3_gc_failPool || as3_gc_spare_alloc == NULL) {
		return NULL;
	}
	if (superCount == superCap) {
		uint32_t cap = superCap ? superCap * 2 : 16;
		Super *grown = realloc(supers, cap * sizeof *grown);
		if (grown == NULL) {
			return NULL;
		}
		supers = grown, superCap = cap;
	}
	uint32_t count = 4; /* 64 KB (< LINEAR_SMALL_BLOCK so linear keeps its 2 MB GPU reserve) */
	char *base = NULL;
	while (count >= 1) {
		char *p = spare_take(CHUNK_BYTES * count, 0, false, 0);
		if (p != NULL) {
			if (((uintptr_t)p & (CHUNK_BYTES - 1u)) == 0) {
				base = p;
				break;
			}
			spare_put(p);
			return NULL;
		}
		if (count == 1) {
			break;
		}
		count /= 2;
	}
	if (base == NULL) {
		return NULL;
	}
	const uint32_t all = (1u << count) - 1u;
	supers[superCount].base = base;
	supers[superCount].all = all;
	supers[superCount].count = count;
	supers[superCount].tail = false;
	supers[superCount].freeMask = all & ~1u;
	superCount++;
	if ((uintptr_t)base < poolLo) {
		poolLo = (uintptr_t)base;
	}
	if ((uintptr_t)base + SUPER_SIZE(supers[superCount - 1]) > poolHi) {
		poolHi = (uintptr_t)base + SUPER_SIZE(supers[superCount - 1]);
	}
	pool_range_grew();
	return base;
}

static bool pool_grow_data(int cls, bool nursery, char *data)
{
	if (data == NULL) {
		return false;
	}
	Chunk *c = malloc(sizeof *c);
	if (c != NULL && chunkCount == chunkCap) {
		/* the table and its size change only when realloc gave the bigger one: on failure the old
		   table stays (it was overwritten with NULL while chunkCount still counted it: audit AUD-037) */
		uint32_t cap = chunkCap ? chunkCap * 2 : 256;
		Chunk **grown = realloc(chunks, cap * sizeof *grown);
		if (grown == NULL) {
			free(c);
			c = NULL;
		} else {
			chunks = grown;
			chunkCap = cap;
		}
	}
	if (c == NULL || !table_put((uintptr_t)data >> CHUNK_SHIFT, c)) {
		free(c);
		free_chunk_memory(data);
		return false;
	}
	c->data = data;
	c->slot = classSize[cls];
	c->slots = (uint32_t)(chunk_room(data) / c->slot);
	c->used = 0;
	c->recip = (uint32_t)((((uint64_t)1 << 32) + c->slot - 1) / c->slot);
	c->cls = (uint8_t)cls;
	c->unswept = false;
	c->nursery = nursery;
	c->minorLazy = false;
	c->first = c->last = NULL;
#ifdef AS3_GC_PROBE
	c->probeCards = 0;
#endif
	chunks[chunkCount++] = c;
	GcHeader **list = nursery ? nurseryFree : freeList;
	if (!nursery && freeList[cls] == NULL) {
		freeTail[cls] = (GcHeader *)(data + (size_t)(c->slots - 1) * c->slot);
	}
	for (uint32_t i = c->slots; i-- > 0;) {
		GcHeader *h = (GcHeader *)(data + (size_t)i * c->slot);
		h->flags = GC_SMALL;
		*(GcHeader **)payload(h) = list[cls];
		list[cls] = h;
	}
	as3_gc_poolFreeBytes += (size_t)c->slots * c->slot;
	poolDry = false;
	poolLastDry = false;
	return true;
}

/* a new chunk of class `cls`, its slots on the free list (the nursery's when `nursery`) */
static bool pool_grow(int cls, bool nursery)
{
	return pool_grow_data(cls, nursery, as3_gc_failPool ? NULL : aligned_chunk());
}

/* a zeroed small block of `size` bytes (payload), or NULL when no chunk could be made */
static bool sweep_chunk(uint32_t ci);

static GcHeader *pool_alloc(size_t size, bool young)
{
	pool_init();
	int cls = classOf8[(HDR + size + 7) / 8];
	/* (poolTight: no search of the chunks for each block; the safe points sweep the nursery's, and give its slots back) */
	if (young && (nurseryFree[cls] != NULL || !poolTight || freeList[cls] == NULL)) {
		/* in a nursery chunk: an unswept one of this size first, else a new one, else an ordinary slot (old) */
		if (nurseryFree[cls] == NULL && sweepCursor != UINT32_MAX) {
			for (uint32_t i = sweepCursor; i < chunkCount && nurseryFree[cls] == NULL; i++)
				if (chunks[i]->unswept && chunks[i]->nursery && chunks[i]->cls == (uint8_t)cls && sweep_chunk(i)) {
					i--;
				}
		}
		if (nurseryFree[cls] == NULL && nurseryLazy > 0) {
			nursery_sweep_cls(cls);
		}
		if (nurseryFree[cls] != NULL || pool_grow(cls, true)) {
			GcHeader *h = nurseryFree[cls];
			nurseryFree[cls] = *(GcHeader **)payload(h);
			memset(h, 0, HDR + size);
			h->flags = GC_SMALL | GC_SLOT_LIVE | ((uint32_t)cls << CLASS_SHIFT);
			as3_gc_poolFreeBytes -= classSize[cls];
			poolLive++;
			poolGotYoung = true;
			return h;
		}
	}
	poolGotYoung = false;
	/* no free slot of this size: the unswept chunks of THIS size are swept until one gives some. Sweeping
	   the next chunks whatever their size (sweep_step) swept most of the pool inside one frame when this
	   size's chunks came last: ~110 ms after every collection in Snailiad (52 MB live, 2026-11-26). The
	   others are swept a few at each safe point. */
	if (freeList[cls] == NULL && sweepCursor != UINT32_MAX) {
		for (uint32_t i = sweepCursor; i < chunkCount && freeList[cls] == NULL; i++)
			if (chunks[i]->unswept && !chunks[i]->nursery && chunks[i]->cls == (uint8_t)cls && sweep_chunk(i)) {
				i--; /* the chunk went back: another one is at this place now */
			}
	}
	if (freeList[cls] == NULL && !pool_grow(cls, false)) {
		/* no memory for a new chunk: the rest of the sweep gives the empty chunks of other sizes back */
		if (sweepCursor == UINT32_MAX) {
			return NULL;
		}
		finish_sweep();
		if (freeList[cls] == NULL && !pool_grow(cls, false)) {
			return NULL;
		}
	}
	GcHeader *h = freeList[cls];
	freeList[cls] = *(GcHeader **)payload(h);
	if (freeList[cls] == NULL) {
		freeTail[cls] = NULL;
	}
	memset(h, 0, HDR + size);
	h->flags = GC_SMALL | GC_SLOT_LIVE | ((uint32_t)cls << CLASS_SHIFT);
	as3_gc_poolFreeBytes -= classSize[cls];
	poolLive++;
	return h;
}

static void pool_free(GcHeader *h)
{
	Chunk *c = chunk_at((uintptr_t)h);
	if (h->flags & GC_FINAL) {
		final_take(payload(h)); /* given back by hand: its finalizer is not called (as before) */
	}
	h->flags &= ~(GC_SLOT_LIVE | GC_FINAL | GC_MARK | GC_YOUNG | (uint32_t)AS3_GC_ATOMIC | AS3_GC_ANYS | AS3_GC_WEAK | AS3_GC_OBJ);
	int cls = (int)((h->flags & CLASS_MASK) >> CLASS_SHIFT);
	if (c != NULL && c->nursery) {
		c->first = NULL;
		*(GcHeader **)payload(h) = nurseryFree[cls];
		nurseryFree[cls] = h;
	} else {
		if (freeList[cls] == NULL) {
			freeTail[cls] = h;
		}
		*(GcHeader **)payload(h) = freeList[cls];
		freeList[cls] = h;
	}
	as3_gc_poolFreeBytes += classSize[cls];
	poolLive--;
}

/* the live small block whose payload holds address v, NULL if none (v is in no chunk, or in a free slot) */
static inline GcHeader *pool_find(uintptr_t v)
{
	if (v < poolLo || v >= poolHi) {
		return NULL;
	}
	Chunk *c = chunk_at(v);
	if (c == NULL) {
		return NULL;
	}
	uint32_t off = (uint32_t)(v - (uintptr_t)c->data);
	uint32_t i = (uint32_t)(((uint64_t)off * c->recip) >> 32);
	if (i >= c->slots) {
		return NULL; /* the unused end of the chunk */
	}
	GcHeader *h = (GcHeader *)(c->data + (size_t)i * c->slot);
	if (!(h->flags & GC_SLOT_LIVE) || ((h->flags & GC_YOUNG) && c->minorLazy)) {
		return NULL; /* free, or young in a chunk the last minor collection left to sweep: dead */
	}
	uintptr_t start = (uintptr_t)payload(h);
	return v >= start && v < start + h->size + (h->size == 0) ? h : NULL;
}
#endif

#ifdef GC_POOL
/* LAZY SWEEP of the pool: a collection only marks; the chunks are swept afterwards, a few at a time
   (sweep_step): when a size class has no free slot left, and every frame at the safe point. All of them
   before the next collection marks (finish_sweep). The sweep was half of a collection's pause (Level Up!:
   74 of 161 ms every ~4 s on the 3DS, 2026-11-21). */
static uint32_t sweepFreeSlots[64];        /* free slots per class found so far in this sweep */
static size_t sweepFreed;
static bool sweepAllBack; /* give_back_all: every chunk left empty goes back, none kept for its class */

/* sweeps chunk ci: its dead get their finalizers and go to the free list. true: the chunk was empty
   and went back (another chunk moved to place ci) */
static bool sweep_chunk(uint32_t ci)
{
	Chunk *c = chunks[ci];
	uint32_t used = 0;
	GcHeader *first = NULL, *last = NULL;
	for (uint32_t i = 0; i < c->slots; i++) {
		GcHeader *h = (GcHeader *)(c->data + (size_t)i * c->slot);
		if (h->flags & GC_SLOT_LIVE) {
			if (h->flags & GC_MARK) {
				h->flags &= ~GC_MARK;
				used++;
				continue;
			}
			if (h->flags & GC_FINAL) {
				void (*fin)(void *) = final_take(payload(h));
				if (fin != NULL) {
					inFinalizer = true;
					fin(payload(h));
					inFinalizer = false;
				}
			}
			sweepFreed += h->size;
			h->flags &= ~(GC_SLOT_LIVE | GC_FINAL | (uint32_t)AS3_GC_ATOMIC | AS3_GC_ANYS | AS3_GC_WEAK | AS3_GC_OBJ);
			poolLive--;
		}
		*(GcHeader **)payload(h) = NULL;
		if (last != NULL) {
			*(GcHeader **)payload(last) = h;
		} else {
			first = h;
		}
		last = h;
	}
	c->used = used;
	c->unswept = false;
	c->first = NULL;
	if (c->nursery) {
		if (used == 0 && sweepAllBack) {
			table_remove((uintptr_t)c->data >> CHUNK_SHIFT);
			free_chunk_memory(c->data);
			free(c);
			chunks[ci] = chunks[--chunkCount];
			return true;
		}
		if (last != NULL) {
			*(GcHeader **)payload(last) = nurseryFree[c->cls];
			nurseryFree[c->cls] = first;
			as3_gc_poolFreeBytes += (size_t)(c->slots - used) * c->slot;
		}
		return false;
	}
	if (used == 0 && (sweepAllBack || sweepFreeSlots[c->cls] >= c->slots)) {
		/* a chunk left empty goes back when its class keeps another chunk's worth of free slots */
		table_remove((uintptr_t)c->data >> CHUNK_SHIFT);
		free_chunk_memory(c->data);
		free(c);
		chunks[ci] = chunks[--chunkCount];
		return true;
	}
	if (last != NULL && used * 4u < c->slots && freeTail[c->cls] != NULL) {
		*(GcHeader **)payload(freeTail[c->cls]) = first; /* sparse: used last */
		freeTail[c->cls] = last;
		sweepFreeSlots[c->cls] += c->slots - used;
		as3_gc_poolFreeBytes += (size_t)(c->slots - used) * c->slot;
	} else if (last != NULL) {
		if (freeList[c->cls] == NULL) {
			freeTail[c->cls] = last;
		}
		*(GcHeader **)payload(last) = freeList[c->cls];
		freeList[c->cls] = first;
		sweepFreeSlots[c->cls] += c->slots - used;
		as3_gc_poolFreeBytes += (size_t)(c->slots - used) * c->slot;
	}
	return false;
}

/* sweeps up to `most` chunks; at the end the empty superblocks go back */
static void sweep_step(uint32_t most)
{
	while (sweepCursor != UINT32_MAX && most > 0) {
		if (sweepCursor >= chunkCount) {
			sweepCursor = UINT32_MAX;
			release_empty_supers(1);
			return;
		}
		if (chunks[sweepCursor]->unswept) {
			most--;
			if (sweep_chunk(sweepCursor)) {
				continue; /* another chunk is at this place now */
			}
		}
		sweepCursor++;
	}
}

void finish_sweep(void)
{
	sweep_step(UINT32_MAX);
	nursery_finish();
}
#endif

void *(*as3_gc_spare_alloc)(size_t bytes, size_t back, bool last); /* as3.h */
void (*as3_gc_spare_free)(void *p);
bool (*as3_gc_spare_has)(const void *p);
static bool spare_has(const void *p)
{
	return as3_gc_spare_has != NULL && as3_gc_spare_has(p);
}

/* (not in the check builds: their quarantine gives memory back with free) */
uint32_t as3_gc_spareMade;
static uint32_t spareHeld; /* blocks there now, the dead ones not given back yet too */
static bool blocks_room(bool must); /* (without the pool too) */
static char *spare_take(size_t bytes, size_t back, bool last, size_t least)
{
#ifdef AS3_GC_CHECK
	(void)bytes, (void)back, (void)last, (void)least;
	return NULL;
#else
	if (as3_gc_spare_alloc == NULL || bytes < least || !blocks_room(false)) {
		return NULL;
	}
	char *p = as3_gc_spare_alloc(bytes, back, last);
	if (p != NULL) {
		spareHeld++;
		as3_gc_spareMade++;
	}
	return p;
#endif
}

void *(*as3_gc_joined_alloc)(size_t bytes, bool last); /* as3.h */
static char *joined_take(size_t bytes, bool last)
{
#ifdef AS3_GC_CHECK
	(void)bytes, (void)last;
	return NULL;
#else
	char *p = as3_gc_joined_alloc != NULL && bytes >= (last ? AS3_GC_JOINED_LAST : AS3_GC_JOINED_MIN) && blocks_room(false) ? as3_gc_joined_alloc(bytes, last) : NULL;
	spareHeld += p != NULL;
	return p;
#endif
}

/* a block of that memory goes back there; false: it is not from there */
static bool spare_put(void *p)
{
	if (spareHeld == 0 || !spare_has(p)) {
		return false;
	}
	spareHeld--;
	as3_gc_spare_free(p);
	return true;
}

/* as3.h */
bool as3_gc_spare_give(void)
{
	bool any = false;
	for (uint32_t i = 0; spareHeld > 0 && i < deadCount;) {
		GcHeader *h = dead[i];
		if (!spare_has(big_of(h))) {
			i++;
			continue;
		}
		dead[i] = dead[--deadCount]; /* the last one is at this place now: looked at next */
		GIVE_BACK(h);
		any = true;
	}
	return any;
}

#ifndef AS3_GC_CHECK
static void big_give_back(GcHeader *h)
{
	char *base = (char *)big_of(h);
	if (spare_put(base)) {
		return;
	}
#ifdef GC_POOL
	if (region_has(base)) {
		for (uint32_t n = supers_for(BIGX + HDR + h->size + TAIL); n > 0; n--)
			region_give(base + (size_t)(n - 1) * SUPER_BYTES);
		return;
	}
#endif
	free(base);
}
#endif

void (*as3_gc_malloc_lock)(bool take); /* as3.h */
bool (*as3_gc_last_hook)(int step); /* as3.h */
static bool lastInside;
static bool tryOnly; /* as3_gc_try */
/* the registers and the stack as they were when the block was asked for: what as3_gc_on_stack looks at. (The hook's own
   frames hold the address asked about.) */
NO_ASAN static bool words_name(const char *w, const char *end, uintptr_t lo, uintptr_t hi)
{
	for (; w + sizeof(uintptr_t) <= end; w += sizeof(uintptr_t)) {
		uintptr_t v = *(const uintptr_t *)(const void *)w;
		if (v >= lo && v < hi) {
			return true;
		}
	}
	return false;
}
static jmp_buf lastRegs;
static const char *lastTop;
/* What the stack's words name, a bit for every 256 bytes (many places share one): the stack is walked again only for a place whose bit is
   set. Every picture of 3600 walked it: 16 % of that frame of 30 s (@embed_in_work) */
#define SEEN_BITS 32768u
static uint8_t stackSeen[SEEN_BITS / 8];
static bool stackLooked;
uint32_t as3_gc_stackWalks; /* as3.h */
NO_ASAN static void words_seen(const char *w, const char *end)
{
	for (; w + sizeof(uintptr_t) <= end; w += sizeof(uintptr_t)) {
		const uintptr_t k = (*(const uintptr_t *)(const void *)w >> 8) & (SEEN_BITS - 1);
		stackSeen[k >> 3] |= (uint8_t)(1u << (k & 7));
	}
}
static bool maybe_named(uintptr_t lo, uintptr_t hi)
{
	if (!stackLooked) {
		stackLooked = true;
		memset(stackSeen, 0, sizeof stackSeen);
		words_seen((const char *)&lastRegs, (const char *)&lastRegs + sizeof lastRegs);
		words_seen(lastTop, stackBase);
		as3_gc_stackWalks++;
	}
	if (hi <= lo) {
		return false;
	}
	const uintptr_t first = lo >> 8, last = (hi - 1) >> 8;
	if (last - first >= SEEN_BITS) {
		return true;
	}
	for (uintptr_t k = first; k <= last; k++) {
		if (stackSeen[(k & (SEEN_BITS - 1)) >> 3] & (1u << (k & 7))) {
			return true;
		}
	}
	return false;
}
/* A large allocation may be waiting for step 2. Only a successful allocation
   can end a batch early. The ordinary retry still handles the other banks. */
static struct {
	size_t bytes, released;
	unsigned attempts;
	char *base;
} packingFor;

static bool last_room_made(int step)
{
	if (as3_gc_last_hook == NULL || lastInside || !as3_gc_enabled || inFinalizer) {
		return false;
	}
	volatile char here = 0;
	setjmp(lastRegs);
	lastTop = (const char *)(((uintptr_t)&here + sizeof(uintptr_t) - 1) & ~(uintptr_t)(sizeof(uintptr_t) - 1));
	lastInside = true;
	stackLooked = false;
	bool made = as3_gc_last_hook(step);
	lastInside = false;
	lastTop = NULL;
	return made;
}

static bool last_for_block(int step, size_t bytes, char **base)
{
	if (step != 2 || lastInside) {
		return last_room_made(step);
	}
	packingFor.bytes = bytes;
	packingFor.released = 0;
	packingFor.attempts = 0;
	bool made = last_room_made(step);
	*base = packingFor.base;
	packingFor.base = NULL;
	packingFor.bytes = 0;
	return made || *base != NULL;
}

/* as3.h */
bool as3_gc_on_stack(const void *from, const void *to)
{
	if (lastTop == NULL || stackBase == NULL || !maybe_named((uintptr_t)from, (uintptr_t)to)) {
		return false;
	}
	as3_gc_stackWalks++;
	return (words_name((const char *)&lastRegs, (const char *)&lastRegs + sizeof lastRegs, (uintptr_t)from, (uintptr_t)to) ||
			words_name(lastTop, stackBase, (uintptr_t)from, (uintptr_t)to));
}

/* AS3_HEAP_KB=30000 (PC): no large block that would make more than that of them and the pool, so that what a game does when a
   console's memory is full runs here too, under the address sanitizer (the pool itself is not stopped) */
static bool over_limit(size_t bytes)
{
#if defined(__3DS__)
	(void)bytes;
	return false;
#else
	static long limit = -1;
	if (limit < 0) {
		const char *e = getenv("AS3_HEAP_KB");
		limit = e != NULL ? atol(e) : 0;
	}
	if (limit == 0) {
		return false;
	}
	size_t held = bytes;
	for (uint32_t i = 0; i < blockCount; i++) {
		held += (BLOCK(i)->flags & GC_SMALL) != 0 ? 0 : BIGX + HDR + BLOCK(i)->size + TAIL;
	}
	for (uint32_t i = 0; i < deadCount; i++) {
		held += BIGX + HDR + dead[i]->size + TAIL;
	}
#ifdef GC_POOL
	held += (size_t)chunkCount * CHUNK_BYTES;
#endif
	return held / 1024 > (size_t)limit;
#endif
}

/* room in the index for one block more. `must`: with the collector's reserves, or OUT OF MEMORY */
static void *gc_table_grow(void *p, size_t bytes, const char *what);
static bool blocks_room(bool must)
{
	if (blockCount < blockCap) {
		return true;
	}
	const size_t bytes = BLOCK_PIECE * sizeof(GcHeader *);
	const uint32_t at = blockCap / BLOCK_PIECE;
	if (at == BLOCK_PIECES) {
		if (must) {
			fprintf(stderr, "more than %u blocks outside the pool\n", (unsigned)blockCap);
			abort();
		}
		return false;
	}
	GcHeader ***const made[2] = {&blockPiece[at], &sortedPiece[at]};
	for (int k = 0; k < 2; k++) { /* (the first one stays when there is no room for the second: it is asked for again) */
		if (*made[k] == NULL && (*made[k] = must ? gc_table_grow(NULL, bytes, "block index") : malloc(bytes)) == NULL) {
			return false;
		}
	}
	blockCap += BLOCK_PIECE;
	return true;
}

/* (a block the index has no room for is one there is no room for: what is done to make some comes next, as for the block itself) */
static char *big_calloc(size_t bytes)
{
	return !blocks_room(false) || as3_gc_failBig || (as3_gc_failOver != 0 && bytes > as3_gc_failOver) || over_limit(bytes) ? NULL : calloc(1, bytes);
}

/* a big block from wherever there is room now; clear */
static char *joined_take(size_t bytes, bool last);
static char *big_room(size_t bytes)
{
#ifdef PORT_FRAME_TRACE
	FT_START(ftRetry, FT_HEAP_RETRY, 0, 0, bytes, 0);
#endif
	char *base = big_calloc(bytes);
#ifdef GC_POOL
	if (base == NULL && (base = region_run(bytes)) != NULL) {
		memset(base, 0, bytes);
	}
#endif
	if (base == NULL) {
		base = joined_take(bytes, true);
	}
#ifdef PORT_FRAME_TRACE
	FT_STOP(ftRetry, base ? FT_OK : FT_FAILED, base ? bytes : 0);
#endif
	return base;
}

/* After a collection made for a block malloc could not give: sweep the whole pool now (it is swept a
   little at a time otherwise), every chunk left empty back to its superblock and every empty superblock
   back to malloc. Without this the pool's dead stayed in 31 MB of superblocks scattered over the heap,
   20 MB free in holes and no room for 4 MB (Snailiad entering the game on the 3DS, 2026-11-22). */
static void sweep_all_back(void)
{
	give_back_dead(UINT32_MAX);
#ifdef GC_POOL
	sweepAllBack = true;
	finish_sweep();
	sweepAllBack = false;
	release_empty_supers(0);
#endif
}

static void give_back_all(void)
{
	if (as3_gc_squeeze_hook != NULL) {
		as3_gc_squeeze_hook(); /* the engine's caches (decoded embedded images) */
	}
	sweep_all_back();
}

static void mark(GcHeader *h);
static BlockList survivors; /* the small young blocks a minor collection reached (mark) */
static size_t paceLastSince; /* as3_gc_safe_point: as3_gc_sinceLast at the last one (pacing an incremental collection) */
/* the OLD heap's growth: blocks old at birth and young ones a minor collection kept. The pacing of a major marking
   counted every new byte: Snailiad makes ~90 KB a frame and keeps ~6 (Azahar, 2026-11-27), so its marking was
   paced as if memory ran out 13 times faster, 7.4 ms a frame for 120 frames (35-45 fps for 2 s) */
static size_t oldMade, paceLastOld;
/* The live memory the next collection's beginning and limit are reckoned from: without what the old heap grew by while the last
   one marked (all of it counts as marked, most of it is dead already). With it Hack Slash Crawl, which makes 1 MB a frame and
   keeps 20 MB, was thought to keep more after every collection, the next one began later, and out of memory came in the
   dungeon (Azahar, 2026-12-23; T: @gc_float) */
static size_t cycleOldAt;
static uint32_t paceLiveKB;
uint32_t as3_gc_lastFloatKB, as3_gc_lastBeginKB; /* the last collection: what was made while it marked; the bytes made before it began */
static void work_drop_dead(void);
static GcHeader **fresh; /* the incremental marking's blocks made during it (defined with born) */
static uint32_t freshCount, freshCap;
static WorkPiece *freshAside;
static void born(GcHeader *h);
static inline void nursery_note(GcHeader *h, unsigned flags);
static void minor_collect(bool safePoint);
static void big_since_index(GcHeader *h);
static void fresh_to_todo(void);
static void incremental_begin(void);
static void incremental_step(size_t budget, bool safePoint, uint32_t maxMs);
/* tests (as3_gc_stress with as3_gc_incremental): a marking step this big at every N-th allocation, so the
   program runs between the steps of every collection and a missing barrier shows (AS3_GC_VERIFY) */
#define STRESS_STEP_WORDS 64u

/* the weak cells (AS3_GC_WEAK): cleared after each mark when what they point to was not reached */
static AS3_PLAIN GcHeader **weakPiece[BLOCK_PIECES]; /* in pieces, as the block index */
#define WEAK(i) (weakPiece[(i) / BLOCK_PIECE][(i) % BLOCK_PIECE])
static uint32_t weakCount;

/* false: no weak cell but an ordinary block; the caller tells the nursery so (@weak_full_young) */
static bool weak_add(GcHeader *h)
{
	const uint32_t piece = weakCount / BLOCK_PIECE;
	if (piece < BLOCK_PIECES && weakPiece[piece] == NULL && !as3_gc_failTables) {
		weakPiece[piece] = malloc(BLOCK_PIECE * sizeof(GcHeader *));
	}
	if (piece == BLOCK_PIECES || weakPiece[piece] == NULL) {
		/* not in the list: a STRONG cell (its target kept, as for a strong reference). It was neither
		   cleared nor followed: its target was freed and NativeWeak_get handed out the freed block
		   (code scan KS-48) */
		h->flags &= ~AS3_GC_WEAK;
		return false;
	}
	WEAK(weakCount) = h;
	weakCount++;
	return true;
}

/* Memory kept back for the collector itself: when an allocation fails, the collection that could free
   memory needs some (its address table: 4 bytes a block, twice). Robot Wants Kitty failed there on the 3DS
   ("no room to collect": OUT OF MEMORY with 75 MB free a frame before, 2026-11-21). Given up just
   before that collection, taken again at the next safe point. */
#define RESERVE_BYTES (4u << 20)
/* in pieces of RESERVE_PIECE: one block of 4 MB could not be had again in a heap cut into smaller holes,
   so after its first use there was none (Snailiad, 2026-11-22) */
#define RESERVE_PIECE (256u << 10)
static void *reserve[RESERVE_BYTES / RESERVE_PIECE];
static uint32_t reserveHeld;

static void reserve_give_up(void)
{
	for (uint32_t i = 0; i < reserveHeld; i++)
		free(reserve[i]);
	reserveHeld = 0;
}

/* THE TABLE RESERVE: memory only the collector's own tables get (gc_table_grow), never an allocation of the
   program. The reserve above goes to the program's allocations in a rush (rush): Snailiad's NEW GAME builds
   the new world in one long frame while the old one still lives, the rush used the reserve up, no safe point
   came to take it again, and the collection that would have freed the old world could not grow a 32 KB
   list: OUT OF MEMORY (Azahar, 2026-12-02). Taken first at a safe point, in pieces made one after the
   other (freed together they are one hole again). */
#define TABLE_RESERVE_BYTES (1u << 20)
#define TABLE_RESERVE_PIECE (256u << 10)
static void *tableReserve[TABLE_RESERVE_BYTES / TABLE_RESERVE_PIECE];
static uint32_t tableReserveHeld;

/* one piece more, up to all of them (at a safe point): the table reserve first */
static void reserve_take(void)
{
	if (tableReserveHeld < TABLE_RESERVE_BYTES / TABLE_RESERVE_PIECE) {
		if ((tableReserve[tableReserveHeld] = malloc(TABLE_RESERVE_PIECE)) != NULL) {
			tableReserveHeld++;
		}
		return;
	}
	if (reserveHeld < RESERVE_BYTES / RESERVE_PIECE && (reserve[reserveHeld] = malloc(RESERVE_PIECE)) != NULL) {
		reserveHeld++;
	}
}

/* a collector table (its own lists: the block index, the marking list, the survivors ...) grown to `bytes`.
   Memory short: the reserve goes back to malloc and the growth is tried again, then the table reserve
   (both are taken again at safe points once no marking goes on). Each of these was realloc then abort()
   at once, with the reserve held: Snailiad's NEW GAME during a loaded game builds the new world while the
   old one still lives, and a minor collection inside PlayState_setup could not grow its list (abort in
   mark, Azahar, 2026-12-02, @gc_table_reserve). Only when there is no room even then: OUT OF MEMORY in
   the log, then abort. */
static void *gc_table_try(void *p, size_t bytes)
{
	void *grown = as3_gc_tablesNeedReserve && (reserveHeld || tableReserveHeld) ? NULL : realloc(p, bytes);
	if (grown == NULL && reserveHeld) {
		reserve_give_up();
		grown = as3_gc_tablesNeedReserve && tableReserveHeld ? NULL : realloc(p, bytes);
	}
	if (grown == NULL && tableReserveHeld) {
		for (uint32_t i = 0; i < tableReserveHeld; i++)
			free(tableReserve[i]);
		tableReserveHeld = 0;
		grown = realloc(p, bytes);
	}
	return grown;
}

static void *gc_table_grow(void *p, size_t bytes, const char *what)
{
	if (as3_gc_tableMost && bytes > as3_gc_tableMost) {
		printf("the collector's %s asked for %lu bytes in one piece\n", what, (unsigned long)bytes);
		abort();
	}
	void *grown = gc_table_try(p, bytes);
	if (grown == NULL) {
		char line[160];
		snprintf(line, sizeof line, "OUT OF MEMORY: the collector's %s could not grow to %lu KB", what,
			(unsigned long)(bytes / 1024));
		report(line);
		if (as3_gc_oom_hook != NULL) {
			as3_gc_oom_hook();
		}
		abort();
	}
	return grown;
}

/* one of the collector's lists of blocks with room for more. Twice the size when malloc has that, else a quarter more, else a
   little: twice a 256 KB list asked for 512 KB in one piece, and Happy Wheels ended there with 5 MB free in holes
   (Azahar, 2026-12-23, @gc_list_pieces). `must`: with the reserves then, or OUT OF MEMORY */
static bool list_grow(GcHeader ***list, uint32_t *cap, uint32_t first, bool must, const char *what)
{
	const uint32_t steps[3] = { *cap ? *cap : first, *cap / 4, 256 };
	for (int i = 0; i < 3; i++) {
		size_t bytes = ((size_t)*cap + steps[i]) * sizeof **list;
		if (steps[i] == 0 || as3_gc_failTables || (as3_gc_tablesNeedReserve && (reserveHeld || tableReserveHeld)) || (as3_gc_tableMost && bytes > as3_gc_tableMost)) {
			continue;
		}
		GcHeader **grown = realloc(*list, bytes);
		if (grown != NULL) {
			*list = grown, *cap += steps[i];
			return true;
		}
	}
	if (must) {
		uint32_t more = *cap ? *cap / 4 + 256 : first;
		*list = gc_table_grow(*list, ((size_t)*cap + more) * sizeof **list, what);
		*cap += more;
	}
	return must;
}

/* THE MARKING'S WORK IN PIECES. How many blocks wait to be scanned depends on the program (a chain holds one, a large Array
   all of its own), and one list for them had to be one piece of memory, asked for when memory is short: that is when a
   collection runs. The list stops growing at WORK_MOST; what it has no room for waits in pieces of 4 KB, which fit in the holes. */
#define WORK_MOST 16384u

static WorkPiece *spareTake; /* pieces kept for the next list, SPARE_PIECES at most: a minor collection a frame fills and empties some */
static uint32_t spareTakes;
#define SPARE_PIECES 16u

static void list_push(BlockList *list, GcHeader *h)
{
	WorkPiece *p = list->last;
	if (p == NULL || p->n == WORK_PIECE) {
		if (spareTake != NULL) {
			p = spareTake;
			spareTake = p->next;
			spareTakes--;
		} else {
			p = gc_table_grow(NULL, sizeof *p, "block list");
		}
		p->n = 0;
		p->next = NULL;
		if (list->last != NULL) {
			list->last->next = p;
		} else {
			list->first = p;
		}
		list->last = p;
	}
	p->h[p->n++] = h;
	list->count++;
}

static void list_clear(BlockList *list)
{
	for (WorkPiece *p = list->first; p != NULL;) {
		WorkPiece *next = p->next;
		if (spareTakes < SPARE_PIECES) {
			p->next = spareTake;
			spareTake = p;
			spareTakes++;
		} else {
			free(p);
		}
		p = next;
	}
	*list = (BlockList){NULL, NULL, 0};
}

static bool list_replace(BlockList *list, const GcHeader *from, GcHeader *to)
{
	bool found = false;
	EACH_BLOCK(list) {
		if (PIECE_BLOCK == from) {
			PIECE_BLOCK = to, found = true;
		}
	}
	return found;
}

static void list_remove(BlockList *list, const GcHeader *h)
{
	for (WorkPiece *p = list->first; p != NULL; p = p->next) {
		uint32_t n = 0;
		for (uint32_t i = 0; i < p->n; i++) {
			if (p->h[i] != h) {
				p->h[n++] = p->h[i];
			}
		}
		list->count -= p->n - n;
		p->n = n;
	}
}

/* NO ROOM FOR A PIECE EITHER: what waits is dropped, and that something was is noted. Every block that was dropped is marked, so the
   marking finds them again without any memory: when its list is empty it scans the marked blocks once more (todo_again). It was OUT OF
   MEMORY for 4 KB: the table reserve is taken at safe points only, and Battle Panic builds a battle in one frame of 13 seconds, with
   several collections in it (3 of 192 runs, Azahar, 64 MB, 2026-12-24, @mark_lost) */
static bool todoLost, freshLost;
static void put_aside(WorkPiece **aside, GcHeader **from, uint32_t n)
{
	while (n > 0) {
		WorkPiece *p = as3_gc_failTables ? NULL : gc_table_try(NULL, sizeof *p);
		if (p == NULL) {
			*(aside == &freshAside ? &freshLost : &todoLost) = true;
			return;
		}
		p->n = n < WORK_PIECE ? n : WORK_PIECE;
		n -= p->n;
		memcpy(p->h, from + n, p->n * sizeof *from);
		p->next = *aside;
		*aside = p;
	}
}

static void drop_pieces(WorkPiece **aside)
{
	while (*aside != NULL) {
		WorkPiece *p = *aside;
		*aside = p->next;
		free(p);
	}
}

/* room for one more in a work list: it grows, or its last half goes aside */
static void work_full(GcHeader ***list, uint32_t *count, uint32_t *cap, uint32_t first, WorkPiece **aside)
{
	if (*cap < WORK_MOST && list_grow(list, cap, first, *cap < WORK_PIECE, "marking list")) {
		return;
	}
	*count = *cap / 2;
	put_aside(aside, *list + *count, *cap - *count);
}

/* did the last collection forced by a big block free less than this? (the ladder of a big block) */
static bool forcedPoor;
#define FORCED_LITTLE_KB 3072u
#define FORCED_AGAIN (8u << 20)

/* RUSH: memory ran short in an incremental program (no room for a pool chunk or a large block). Ending
   the collection at once in this frame was a pause of 150-450 ms every few seconds (Snailiad in Mare
   Carelina on the 3DS, 2026-11-22). Instead the reserve goes back to malloc, the allocation is tried
   again, and the collection (begun now if none is going on) is paced to end within RUSH_FRAMES frames.
   The reserve is taken again when that collection has ended. Only when this does not give the room is
   the collection ended at once. */
static bool paceRush;
#define RUSH_FRAMES 6u
/* the longest marking step at a safe point (as3_gc_safe_point), and in a rush */
#define STEP_MS 8u
#define RUSH_STEP_MS 0u /* none: a rush must end before memory is out (a limit of 16 ms ended it inside a
                           frame instead, 93-123 ms, "no room for a pool chunk": Snailiad, 2026-11-26) */
/* SHORT AFTER: how many bytes had been made since the last collection when an allocation last failed.
   The heap's free memory is in holes: a pool chunk or a big block found none at 20-28 MB "free" in
   Snailiad (Mare Carelina, 2026-11-26), so pacing by free memory alone ended in a rush every ~150
   frames. A level of free memory as the limit instead was never left (the holes stayed): the
   collection ran all the time, 8 ms a frame, 40 fps. The bytes made are what a collection gives
   back: from then on the collections are paced to end before 3/4 of this many, and begun early
   enough (as3_gc_safe_point). It grows a little after every collection that ended without running
   short. */
static size_t shortAfter;
static uint32_t markRate = 20000; /* marking words per ms, measured (incremental_step) */

static bool rush(void)
{
	if (as3_gc_free_kb != NULL && as3_gc_sinceLast > (1u << 20)) {
		shortAfter = shortAfter == 0 || as3_gc_sinceLast < shortAfter ? as3_gc_sinceLast : shortAfter;
	}
	if (!as3_gc_incremental || !as3_gc_enabled || reserveHeld == 0) {
		return false;
	}
	reserve_give_up();
	if (!as3_gc_marking) {
		incremental_begin();
	}
	if (!as3_gc_marking) {
		return false;
	}
	paceRush = true;
	return true;
}

/* A frame may make far more garbage than a collection between frames lets through: Robot Wants Kitty
   builds its level map as a string with `s += ...` in a loop, 65 000 ever longer copies, ~940 MB in
   ONE frame (as3.h as3_cat_n, PC AS3_ALLOC_STATS). Flash collects whenever it needs to; so does this
   now: past IN_FRAME_LIMIT new bytes the collection runs inside the allocation (the stack is scanned,
   as in the tests' --gc-stress, which collect every 500 allocations) and the dead go back at once. */
#define IN_FRAME_LIMIT ((size_t)24u << 20)
/* the new bytes at which that happens: IN_FRAME_LIMIT, or twice what the last collection kept alive
   (whichever is more). An incremental collection is paced to end before it (as3_gc_safe_point). */
static size_t in_frame_limit(void)
{
	size_t twice = (size_t)paceLiveKB * 1024u * 2u;
	return twice > IN_FRAME_LIMIT ? twice : IN_FRAME_LIMIT;
}
/* ... and one more, for a frame that makes very much (a level, a song): before the pool of small blocks grows
   into the last of the memory that is in one piece, what the frame has made since its last collection is looked
   at first. Counted are the bytes between malloc's end and the region and the region's free superblocks, not
   the holes inside malloc's memory: LevelUp's two frames of music made 900 000 small blocks, the pool grew from
   34 to 54 MB of dead ones, and no 4 MB were left in one piece with 17 MB free (3DS, 2026-12-04) */
#define FRAME_BURST ((size_t)8u << 20)
#define ROOM_LEFT_MIN ((size_t)6u << 20)
static size_t sinceSafePoint; /* as3_gc_sinceLast at the last safe point, 0 after a collection inside a frame */
#ifdef GC_POOL
static bool burst_without_room(void)
{
	if (as3_gc_sinceLast < sinceSafePoint) {
		sinceSafePoint = 0; /* a collection since */
	}
	if (regionTop == NULL || regionMallocTop == NULL || as3_gc_sinceLast - sinceSafePoint < FRAME_BURST) {
		return false;
	}
	char *end = regionMallocTop();
	size_t room = end < regionFloor ? (size_t)(regionFloor - end) : 0;
	return room + as3_gc_region_free_bytes() < ROOM_LEFT_MIN;
}
#else
static bool burst_without_room(void)
{
	return false;
}
#endif
/* the cause written to runtime.log: which limit it was (PF-22: it always said "24 MB") */
static char inFrameCause[64];

/* The end: what was asked, what lives, and how much is free, then the platform's view of its heap
   (as3_gc_oom_hook): is the memory gone or only cut into holes too small for the block? (Snailiad
   entering the game on the 3DS: 4 MB asked, 62 MB live, 19 MB free in holes, 2026-11-22) */
static void out_of_memory(size_t size)
{
	char line[200];
	unsigned long poolKB = 0, supersN = 0;
#ifdef GC_POOL
	poolKB = (unsigned long)(as3_gc_poolFreeBytes / 1024u);
	supersN = superCount;
#endif
	snprintf(line, sizeof line, "OUT OF MEMORY: %lu bytes asked, %lu KB live; free %lu KB, pool free slots %lu KB in %lu superblocks",
		(unsigned long)size, (unsigned long)as3_gc_lastLiveKB, (unsigned long)(as3_gc_free_kb ? as3_gc_free_kb() : 0),
		poolKB, supersN);
	report(line);
	{
		char mem[400];
		as3_gc_memory_text(mem, sizeof mem);
		report(mem);
	}
	as3_alloc_report(NULL); /* -DAS3_ALLOC_STATS builds: the source lines that hold the memory (stderr) */
#ifdef AS3_ALLOC_STATS
	{
		/* the large blocks there now (live or not collected yet), by source line: what fills the heap
		   between two collections (the totals above count no atomic blocks: strings, pixels) */
		enum { TOP = 32 };
		uint32_t site[TOP] = {0}, count[TOP] = {0};
		size_t bytes[TOP] = {0};
		for (uint32_t i = 0; i < blockCount; i++) {
			GcHeader *h = BLOCK(i);
			int k = 0;
			while (k < TOP && count[k] != 0 && site[k] != h->site)
				k++;
			if (k == TOP) {
				continue;
			}
			site[k] = h->site, count[k]++, bytes[k] += h->size;
		}
		fprintf(stderr, "large blocks there now, by source line (first %d lines seen):\n", TOP);
		for (int k = 0; k < TOP && count[k] != 0; k++)
			fprintf(stderr, "  %6lu blocks %8lu KB  %s\n", (unsigned long)count[k], (unsigned long)(bytes[k] / 1024),
				as3_alloc_site_name(site[k]));
	}
#endif
	as3_gc_big_holders(1024u * 1024u);
	if (as3_gc_oom_hook != NULL) {
		as3_gc_oom_hook();
	}
	abort();
}

void as3_gc_no_room(size_t size)
{
	out_of_memory(size);
}

/* as3_gc_alloc's rare parts, out of its way: the tests' stresses ... */
static void alloc_stress(void)
{
	if (as3_gc_minorStress != 0 && as3_gc_remembering) {
		/* tests: a minor collection at every N-th allocation, inside the program (not a safe point) */
		static uint32_t minorCount;
		if (++minorCount % as3_gc_minorStress == 0) {
			minor_collect(false);
		}
	}
	if (as3_gc_stress != 0 && as3_gc_enabled) {
		static uint32_t count;
		if (++count % as3_gc_stress == 0) {
			if (!as3_gc_incremental) {
				as3_gc_collect();
			} else if (!as3_gc_marking) {
				incremental_begin();
			} else {
				incremental_step(STRESS_STEP_WORDS, false, 0);
			}
		}
	}
}

/* ... and the collections inside a frame (as3_gc_enabled, 1 MB made at least) */
static void alloc_checks(void)
{
	if (as3_gc_sinceLast >= in_frame_limit()) {
		snprintf(inFrameCause, sizeof inFrameCause, "in a frame: %lu MB made (%s)",
			(unsigned long)(as3_gc_sinceLast >> 20),
			in_frame_limit() > IN_FRAME_LIMIT ? "twice the last live" : "the 24 MB limit");
		as3_gc_cause = inFrameCause;
		as3_gc_collect();
		give_back_dead(UINT32_MAX);
	} else if (as3_gc_sinceLast >= FRAME_BURST && burst_without_room()) {
		as3_gc_cause = "in a frame: much made, little room in one piece";
		as3_gc_collect();
		sweep_all_back();
	} else if (as3_gc_free_kb != NULL) {
		static uint32_t count;
		if (++count % FREE_CHECK_EVERY == 0 && free_kb() < LOW_FREE_IN_FRAME_KB) {
			give_back_dead(UINT32_MAX);
			if (free_kb() < LOW_FREE_IN_FRAME_KB) {
				as3_gc_cause = "in a frame: little free";
				as3_gc_collect();
				give_back_dead(UINT32_MAX);
			}
		}
	}
}

#define LITTLE_MADE (2u << 20) /* so little since the last collection: another one is for later */
static const int lastSteps[] = {3, 0, 2, 2, 2, 1, 4, 4, 4, 4, 4, 4}; /* (4: the pictures the program made go to the card, a few megabytes a time; 3: no work at all; step 2 more than once: the first pictures packed make room to pack the next ones) */
/* The steps were needed AGAIN AND AGAIN, with little made between: what they give is a drop in the sea, so the step that gives much comes
   first, without a collection before it (@gc_last_again). Battle Panic packed one picture ten thousand times in a frame of 115 s (Azahar,
   64 MB, 2026-12-24) */
#define STEPS_WINDOW ((size_t)4 << 20)
#define DRY_FOR ((size_t)1 << 20)
static bool step4Dry;
static size_t step4DryAt;
static bool steps_again(void)
{
	static size_t windowAt;
	static uint32_t times;
	if (as3_allocated - windowAt > STEPS_WINDOW) {
		windowAt = as3_allocated;
		times = 0;
	}
	if (++times <= 3) {
		return false;
	}
	if (step4Dry) {
		if (as3_allocated - step4DryAt < DRY_FOR) {
			return false;
		}
		step4Dry = false;
	}
	if (last_room_made(4)) {
		return true;
	}
	step4Dry = true;
	step4DryAt = as3_allocated;
	return false;
}

/* THE ROUND FOUND NOTHING: a collection and all the steps, and the block went where the last ones go (spare_take). Until a megabyte more is
   made the next blocks go there at once: Battle Panic collected for each of its pictures of 25 KB, "0 KB made, 1 KB freed", 140 ms every
   time, 77 s in one frame (Azahar, 64 MB, 2026-12-25, @gc_dry) */
static bool roundDry;
static size_t roundDryAt;
static char *last_place(size_t bytes, bool found)
{
	char *base = spare_take(bytes, 0, true, 0);
	if (base != NULL) {
		memset(base, 0, bytes);
	}
	if (found && base != NULL) {
		roundDry = true;
		roundDryAt = as3_allocated;
	}
	return base;
}

#ifdef GC_POOL
/* A SMALL BLOCK ALONE IN A HOLE, when the pool has no room: a chunk needs 16 KB at an address of 16 KB, and a heap in holes below 32 KB has
   none: Battle Panic ended, OUT OF MEMORY for 2184 bytes, with 9.7 MB free (Azahar, 64 MB, 2026-12-24, @gc_pool_holes). Not when the
   blocks' index has no room for it */
static char *hole_for(size_t size)
{
	const size_t bytes = BIGX + HDR + size + TAIL;
	if (!poolDry && !tryOnly) {
		return NULL;
	}
	if (poolDry && holesLeft < bytes) {
		poolDry = false;
		return NULL;
	}
	char *base = blockCount < blockCap || blocks_room(false) ? big_calloc(bytes) : NULL;
	if (base != NULL && poolDry) {
		holesLeft -= bytes;
	}
	return base;
}

/* no room for the pool either: the pictures go for a small block as they do for a large one. Before 2026-12-23 the program ended here with
   megabytes of pictures that could have been read again. A block of the pool, or NULL and *alone: in a hole */
static GcHeader *pool_last(size_t size, bool young, char **alone)
{
	GcHeader *s = NULL;
	bool step4Empty = false;
	for (size_t k = 0; s == NULL && *alone == NULL && k < sizeof lastSteps / sizeof *lastSteps; k++) {
		int step = lastSteps[k];
		if (step == 4 && step4Empty) {
			continue;
		}
		if (!last_room_made(step)) {
			if (step == 4) {
				step4Empty = true;
			}
			continue;
		}
		if (step == 4) { /* (their blocks went back at once) */
			give_back_all();
			if ((s = pool_alloc(size, young && as3_gc_remembering)) != NULL) {
				break;
			}
		}
		as3_gc_cause = "no room for a pool chunk, pictures given away";
		as3_gc_collect();
		give_back_all();
		s = pool_alloc(size, young && as3_gc_remembering);
		if (s == NULL && holes_open()) {
			*alone = hole_for(size);
		}
	}
	if (s == NULL && *alone == NULL) {
		pool_init();
		int cls = classOf8[(HDR + size + 7) / 8];
		if (pool_grow_data(cls, false, aligned_chunk_spare())) {
			s = pool_alloc(size, false);
		}
	}
	if (s == NULL && *alone == NULL) {
		*alone = big_calloc(BIGX + HDR + size + TAIL); /* (the last bytes, whatever they were kept for) */
		if (*alone == NULL) {
			out_of_memory(size);
		}
		poolLastDry = true;
		poolLastDryAt = as3_allocated;
	}
	return s;
}
#endif

void *as3_gc_alloc(size_t size, unsigned flags)
{
	char *base = NULL;
	/* the tests' stresses and the in-frame checks behind one test each: every allocation passes here (2026-12-10) */
	if ((as3_gc_minorStress | as3_gc_stress) != 0) {
		alloc_stress();
	}
	/* every check below needs 1 MB made since the last collection (IN_FRAME_LIMIT 24 MB, FRAME_BURST 8 MB) */
	if (as3_gc_enabled && as3_gc_sinceLast >= (1u << 20)) {
		alloc_checks();
	}
#ifdef GC_POOL
	if (size <= (size_t)POOL_MAX - HDR) {
		bool young = as3_gc_remembering && (flags & AS3_GC_NEW);
		GcHeader *s = pool_alloc(size, young);
		if (s == NULL) {
			give_back_dead(UINT32_MAX);
			s = pool_alloc(size, young);
		}
		if (s == NULL && rush()) {
			s = pool_alloc(size, young && as3_gc_remembering);
		}
		if (s == NULL && (poolDry || tryOnly) && (base = hole_for(size)) == NULL && tryOnly) {
			return NULL;
		}
		if (s == NULL && base == NULL && poolLastDry) {
			if (as3_allocated - poolLastDryAt < (256u << 10)) {
				base = blockCount < blockCap || blocks_room(false) ? big_calloc(BIGX + HDR + size + TAIL) : NULL;
			} else {
				poolLastDry = false;
			}
		}
		if (s == NULL && base == NULL && steps_again()) {
			give_back_all();
			s = pool_alloc(size, young && as3_gc_remembering);
			if (s == NULL && holes_open()) {
				base = hole_for(size);
			}
		}
		if (s == NULL && base == NULL) {
			reserve_give_up();
			if (as3_gc_enabled) {
				as3_gc_cause = "no room for a pool chunk";
				as3_gc_collect();
			}
			give_back_all();
			s = pool_alloc(size, young && as3_gc_remembering);
			if (s == NULL) {
				base = holes_open() ? hole_for(size) : NULL;
			}
		}
		if (s == NULL && base == NULL) {
			s = pool_last(size, young, &base);
		}
		if (base != NULL) {
			goto alone;
		}
		s->size = size;
#ifdef AS3_ALLOC_STATS
		s->site = as3_alloc_site;
		if (s->site != 0) {
			as3_alloc_site_added(s->site, size);
		}
		as3_alloc_site = 0;
#endif
		s->flags |= flags & (AS3_GC_ATOMIC | AS3_GC_ANYS | AS3_GC_WEAK | AS3_GC_OBJ);
		if ((flags & AS3_GC_WEAK) && !weak_add(s)) {
			flags &= ~(unsigned)AS3_GC_WEAK;
		}
		if (as3_gc_remembering && (flags & AS3_GC_NEW) && poolGotYoung) {
			nursery_note(s, flags); /* young: not marked at birth even while a major marking goes on (as3gc.c the nursery) */
		} else {
			if (as3_gc_marking) {
				born(s); /* made during an incremental marking: it lives (scanned at the next safe point or the end) */
			}
			if (as3_gc_remembering) {
				nursery_note(s, flags & ~(unsigned)AS3_GC_NEW);
			}
		}
#ifdef AS3_GC_PROBE
		s->flags |= GC_YOUNG;
		probeBlocks++, probeBytes += size;
#endif
		as3_allocated += size;
		as3_gc_sinceLast += size;
		as3_gc_madeBytes[(s->flags & GC_YOUNG) ? 0 : (flags & AS3_GC_ATOMIC) ? 2 : 1] += size;
		if (!(s->flags & GC_YOUNG)) {
			oldMade += size;
		}
		return payload(s);
	}
#endif
#if defined(__3DS__) && defined(PORT_BIG_ALLOC)
	/* the same on the console: PORT_CFLAGS=-DPORT_BIG_ALLOC=<bytes>, the calls in runtime.log */
	if (size >= (size_t)(PORT_BIG_ALLOC) && as3_gc_stackHook != NULL) {
		fprintf(stderr, "BIG ALLOC %lu bytes\n", (unsigned long)size);
		as3_gc_stackHook();
	}
#endif
#ifndef __3DS__
	{
		/* PC diagnosis: AS3_BIG_ALLOC=<bytes> prints every allocation at least that large, with the call
		   stack in the address-sanitizer build (port.py debug): who asks for the blocks that do not fit
		   on the 3DS (Snailiad: OUT OF MEMORY, 4 MB asked, entering the game, 2026-11-22) */
		static long bigAt = -2;
		if (bigAt == -2) {
			const char *e = getenv("AS3_BIG_ALLOC");
			bigAt = e ? atol(e) : -1;
		}
		if (bigAt >= 0 && size >= (size_t)bigAt) {
			fprintf(stderr, "BIG ALLOC %lu bytes (last live %lu KB)\n", (unsigned long)size, (unsigned long)as3_gc_lastLiveKB);
#if defined(__SANITIZE_ADDRESS__)
			void __sanitizer_print_stack_trace(void);
			__sanitizer_print_stack_trace();
#else
			static int shown;
			/* the 4-8 KB ones (strings, lists), or exactly the size AS3_BIG_ONLY names, however large */
			const char *only = getenv("AS3_BIG_ONLY");
			if (as3_gc_stackHook != NULL && (only != NULL ? size == (size_t)atol(only) : size < 8192) && shown++ < (only != NULL ? 2000 : 20)) {
				as3_gc_stackHook(); /* the PC runner: where it was asked (platform/host/sampler.c) */
			}
#endif
		}
	}
#endif
	if (size > (size_t)UINT32_MAX - BIGX - HDR - TAIL || size > SIZE_MAX - BIGX - HDR - TAIL) {
		out_of_memory(size);
	}
	size_t bytes = BIGX + HDR + size + TAIL;
	base = spare_take(bytes, 0, false, AS3_GC_HUGE);
	if (base != NULL) {
		memset(base, 0, bytes);
	} else {
		base = big_calloc(bytes);
	}
	if (base == NULL) {
		/* out of memory: free what is dead and try once more */
		give_back_dead(UINT32_MAX);
		base = big_calloc(bytes);
	}
#ifdef GC_POOL
	if (base == NULL && (base = region_run(bytes)) != NULL) { /* the pool's free superblocks */
		memset(base, 0, bytes);
	}
#endif
	/* a large one there too before a collection at once, while much stays free: the pages of a large ByteArray
	   (bytes.c) would stop the game for one each */
	if (base == NULL && (base = spare_take(bytes, 0, false, AS3_GC_SPARE_MIN)) != NULL) {
		memset(base, 0, bytes);
	}
	if (base == NULL) { /* the heap's holes put together (it is clear) */
		base = joined_take(bytes, false);
	}
	if (base == NULL && tryOnly) {
		base = joined_take(bytes, true);
		if (base == NULL) {
			return NULL;
		}
	}
	if (base == NULL && rush()) {
		base = big_calloc(bytes);
	}
	if (base == NULL) {
#ifdef PORT_FRAME_TRACE
		FT_START(ftRecovery, FT_HEAP_RECOVERY, 0, 0, bytes, size);
#endif
		reserve_give_up();
		/* First what is no work: the reserve just given up, the pictures whose packed form is still there, the dead of the last
		   collection that wait to be swept, and a moment after a collection the caches as well: it could free only what was made since.
		   Happy Wheels' level start collected 133 times in one frame for blocks of 50 to 700 KB, 100 ms each, and many of them freed
		   nothing (Azahar, 64 MB, 2026-12-23) */
		base = big_room(bytes);
		if (base == NULL && as3_gc_enabled && last_room_made(3)) {
			base = big_room(bytes);
		}
		if (base == NULL && as3_gc_enabled && !as3_gc_marking) {
			sweep_all_back();
			base = big_room(bytes);
			if (base == NULL && as3_gc_sinceLast < LITTLE_MADE && as3_gc_squeeze_hook != NULL) {
				as3_gc_squeeze_hook();
				base = big_room(bytes);
			}
		}
		if (base == NULL && roundDry) {
			roundDry = as3_allocated - roundDryAt < DRY_FOR;
			base = roundDry ? last_place(bytes, false) : NULL;
		}
		/* THE LAST FORCED COLLECTION FOUND LITTLE, and not much was made since: the pictures out of sight first, a collection only
		   when that is not enough. Relic of War, full of live objects, collected three times in every frame of a battle, 290 ms
		   each, for blocks of pictures it reads again and again: one frame a second (Azahar, 64 MB, 2026-12-23) */
		if (base == NULL && steps_again()) {
			give_back_all();
			base = big_room(bytes);
		}
		if (base == NULL && as3_gc_enabled && forcedPoor && as3_gc_sinceLast < FORCED_AGAIN) {
			for (size_t k = 0; base == NULL && k < sizeof lastSteps / sizeof *lastSteps; k++) {
				/* Keep cheap releases, then finish the active mark. Packing
				   cannot drop pixels yet and returning pictures to files
				   would force collection itself. Retry the full ladder below. */
				if (lastSteps[k] == 2 && as3_gc_marking) {
					break;
				}
				if (lastSteps[k] != 4 && last_for_block(lastSteps[k], bytes, &base)) {
					if (base != NULL) {
						break;
					}
					give_back_all();
					base = big_room(bytes);
				}
			}
		}
		if (base == NULL) {
			if (as3_gc_enabled) {
				as3_gc_cause = "no room for a big block";
				as3_gc_collect();
				forcedPoor = as3_gc_lastFreedKB < FORCED_LITTLE_KB;
			}
			give_back_all();
			base = big_room(bytes);
		}
		bool step4Empty = false;
		for (size_t k = 0; base == NULL && k < sizeof lastSteps / sizeof *lastSteps; k++) {
			int step = lastSteps[k];
			if (step == 4 && (base = last_place(bytes, true)) != NULL) { /* (nothing to write for a block that has room there) */
				break;
			}
			if (step == 4 && step4Empty) {
				continue;
			}
			if (!last_for_block(step, bytes, &base)) {
				if (step == 4) {
					step4Empty = true;
				}
				continue;
			}
			if (base != NULL) {
				break;
			}
			if (step == 4) {
				give_back_all();
			}
			if (step >= 2 && (base = big_room(bytes)) != NULL) {
				break; /* (the pixels of the packed ones went back at once) */
			}
			as3_gc_cause = "no room for a big block, pictures given away";
			as3_gc_collect();
			give_back_all();
			base = big_room(bytes);
		}
		if (base == NULL && (base = last_place(bytes, true)) == NULL) {
			out_of_memory(size);
		}
#ifdef PORT_FRAME_TRACE
		FT_STOP(ftRecovery, base ? FT_OK : FT_FAILED, base ? bytes : 0);
#endif
	}
	GcHeader *h;
#ifdef GC_POOL
alone:
#endif
	h = (GcHeader *)(base + BIGX);
	blocks_room(true);
	h->size = (uint32_t)size;
#ifdef AS3_ALLOC_STATS
	h->site = as3_alloc_site;
	if (h->site != 0) {
		as3_alloc_site_added(h->site, size);
	}
	as3_alloc_site = 0;
#endif
	h->flags = flags & (AS3_GC_ATOMIC | AS3_GC_ANYS | AS3_GC_WEAK | AS3_GC_OBJ);
	if ((flags & AS3_GC_WEAK) && !weak_add(h)) {
		flags &= ~(unsigned)AS3_GC_WEAK;
	}
	big_of(h)->magic = GC_LIVE;
#ifdef AS3_GC_CHECK
	memset(payload(h) + size, CANARY, TAIL);
#endif
	big_of(h)->index = blockCount;
	BLOCK(blockCount) = h;
	blockCount++;
#ifdef AS3_GC_PROBE
	h->flags |= GC_YOUNG;
	probeBlocks++, probeBytes += size, probeBig++, probeBigBytes += size;
#endif
	as3_allocated += size;
	as3_gc_sinceLast += size;
	as3_gc_madeBytes[(as3_gc_remembering && (flags & AS3_GC_NEW) && !as3_gc_marking) ? 3 : (flags & AS3_GC_ATOMIC) ? 5 : 4] += size;
	if (!(as3_gc_remembering && (flags & AS3_GC_NEW) && !as3_gc_marking)) {
		oldMade += size;
	}
	if (as3_gc_remembering && (flags & AS3_GC_NEW) && !as3_gc_marking) {
		nursery_note(h, flags); /* young (the next minor collection's index has it) */
	} else {
		if (as3_gc_marking) {
			born(h); /* made during an incremental marking: it lives (scanned at the next safe point or the end) */
			big_since_index(h); /* not young: a minor collection during this marking could not find it */
		}
		if (as3_gc_remembering) {
			nursery_note(h, flags & ~(unsigned)AS3_GC_NEW);
		}
	}
	return payload(h);
}

/* as3.h */
void *as3_gc_tryAs(size_t size, unsigned flags)
{
	tryOnly = true;
	void *p = as3_gc_alloc(size, flags);
	tryOnly = false;
	return p;
}
void *as3_gc_try(size_t size, bool atomic)
{
	return as3_gc_tryAs(size, atomic ? AS3_GC_ATOMIC : 0);
}

static void unlist(GcHeader *h)
{
	blockCount--;
	GcHeader *last = BLOCK(blockCount);
	BLOCK(big_of(h)->index) = last;
	big_of(last)->index = big_of(h)->index;
}

/* The block at place i of the list has a head that something wrote over: it is said which, with the block before it in memory (the usual
   writer), and it goes out of the list. Its memory is lost; to call its finalizer or to give it back would end the program */
uint32_t as3_gc_brokenHeads; /* as3.h */
static void broken_head(uint32_t i)
{
	GcHeader *h = BLOCK(i), *before = NULL;
	for (uint32_t k = 0; k < blockCount; k++) {
		if (BLOCK(k) < h && (before == NULL || BLOCK(k) > before)) {
			before = BLOCK(k);
		}
	}
	uint32_t w[4];
	memcpy(w, big_of(h), sizeof w);
	char line[300];
	snprintf(line, sizeof line, "GC ERROR: the head of a large block (%p) was written over: %08x %08x %08x %08x; the block before it: %p, %u bytes",
		(void *)payload(h), (unsigned)w[0], (unsigned)w[1], (unsigned)w[2], (unsigned)w[3], before != NULL ? (void *)payload(before) : NULL,
		before != NULL ? (unsigned)before->size : 0u);
	if (as3_gc_brokenHeads++ < 8) {
		report(line);
	}
	GcHeader *last = BLOCK(--blockCount);
	BLOCK(i) = last;
	if (i < blockCount) {
		big_of(last)->index = i;
	}
}

void as3_free(void *p)
{
	if (p == NULL) {
		return;
	}
	GcHeader *h = header_of(p);
	if (!is_live(h)) {
		bad_pointer("as3_free", p, CALLER());
	}
#ifdef AS3_GC_CHECK
	if (!tail_ok(h)) {
		broken_block("as3_free", h, "something wrote past its end");
	}
#endif
	/* With the collector on, a block is NOT given back here: the caller cannot know that nobody
	   else still points to it, and a write through such a pointer would land in malloc's own
	   bookkeeping. Cases where that can happen:
	     - a BitmapData the game disposes and still holds (Flash keeps it, dispose may come twice);
	     - a SoundChannel or colour transform the game still references;
	     - C code like `list->items[i] = f(list)` where f makes the list grow: the compiler may
	       read list->items BEFORE the call (translated code uses List_set, which is safe).
	   The collection frees the block once nothing points to it. */
	if (as3_gc_enabled) {
		return;
	}
	as3_str_epoch++;
#ifdef GC_POOL
	if (h->flags & GC_SMALL) {
		pool_free(h);
		return;
	}
#endif
	big_of(h)->magic = GC_DEAD; /* a second as3_free of it is reported (if the memory was not reused yet) */
	unlist(h);
	GIVE_BACK(h);
}

void *as3_realloc(void *p, size_t size)
{
	if (p == NULL) {
		return as3_gc_alloc(size, 0);
	}
	GcHeader *h = header_of(p);
	if (!is_live(h)) {
		bad_pointer("as3_realloc", p, CALLER());
	}
	void (*fin)(void *) = NULL;
#ifdef GC_POOL
	if (h->flags & GC_SMALL) {
		if (h->flags & GC_FINAL) {
			fin = final_take(p);
			h->flags &= ~GC_FINAL;
		}
	} else
#endif
	{
		fin = big_of(h)->finalize;
		big_of(h)->finalize = NULL;
	}
	void *q = as3_gc_alloc(size, h->flags & (AS3_GC_ATOMIC | AS3_GC_ANYS | AS3_GC_WEAK | AS3_GC_OBJ));
	memcpy(q, p, h->size < size ? h->size : size);
	if (fin != NULL) {
		as3_gc_set_finalizer(q, fin);
	}
	as3_free(p);
	return q;
}

/* A large block made bigger in place when malloc can (realloc), else moved, the old one given back AT
   ONCE: only for a block that ONE owner points to and re-reads after the call (a list's items,
   list_reserve). The usual way (as3_realloc: a new block, the old one left to the collection) left
   holes of 2 + 1 + 0.5 ... MB behind each growing list, too small for its next doubling: Snailiad's
   world map (4 lists of 262 144 tiles) ended with 19 MB free in holes and no room for 4 MB (3DS OUT
   OF MEMORY entering the game, 2026-11-22). Small (pool) blocks and the check builds use the usual way. */
#define POOL_MAX_BIG_GROW 4096u
#ifdef GC_POOL
#define GC_SMALL_FLAG GC_SMALL
#else
#define GC_SMALL_FLAG 0u
#endif
static void nursery_moved(GcHeader *from, GcHeader *to);
static void nursery_forget(GcHeader *h);
void *as3_gc_grow(void *p, size_t size)
{
	if (p == NULL) {
		return as3_gc_alloc(size, AS3_GC_ANYS);
	}
	GcHeader *h = header_of(p);
	if (!is_live(h)) {
		bad_pointer("as3_gc_grow", p, CALLER());
	}
	size_t old = h->size;
	if (size <= old) {
		return p;
	}
#if !defined(AS3_GC_CHECK)
#ifdef GC_POOL
	bool small = (h->flags & GC_SMALL) != 0 || region_has(big_of(h)) || spare_has(big_of(h)); /* (not malloc's to grow) */
#else
	bool small = spare_has(big_of(h));
#endif
	/* not while an incremental marking goes on: the block would move under the marking's address index */
	if ((h->flags & GC_SMALL_FLAG) == 0 && HDR + size > POOL_MAX_BIG_GROW && !as3_gc_marking) {
		/* into the huge blocks' place, or on in it: the old memory goes back at once */
		size_t back = spare_has(big_of(h)) ? BIGX + HDR + old + TAIL : 0;
		char *base = spare_take(BIGX + HDR + size + TAIL, back, false, AS3_GC_HUGE);
		if (base != NULL) {
			memcpy(base, big_of(h), BIGX + HDR + old);
			big_give_back(h);
		} else if (!small) {
			base = realloc(big_of(h), BIGX + HDR + size + TAIL);
		}
		if (base == NULL && !small) {
			give_back_dead(UINT32_MAX);
			base = realloc(big_of(h), BIGX + HDR + size + TAIL);
		}
		if (base != NULL) {
			GcHeader *g = (GcHeader *)(base + BIGX);
			memset(payload(g) + old, 0, size - old);
			g->size = (uint32_t)size;
			BLOCK(big_of(g)->index) = g;
			if (as3_gc_nursery) {
				nursery_moved(h, g);
			}
#ifdef AS3_GC_PROBE
			if (g->flags & GC_YOUNG) {
				probeBytes += size - old;
				probeBigBytes += size - old;
			}
#endif
			as3_allocated += size - old;
			as3_gc_sinceLast += size - old;
			oldMade += size - old;
			return payload(g);
		}
		/* no room even after giving back the dead: the usual way (a collection may make some) */
	}
#endif
	void (*fin)(void *) = NULL;
#ifdef GC_POOL
	if (h->flags & GC_SMALL) {
		if (h->flags & GC_FINAL) {
			fin = final_take(p);
			h->flags &= ~GC_FINAL;
		}
	} else
#endif
	{
		fin = big_of(h)->finalize;
		big_of(h)->finalize = NULL;
	}
	void *q = as3_gc_alloc(size, h->flags & (AS3_GC_ATOMIC | AS3_GC_ANYS | AS3_GC_WEAK | AS3_GC_OBJ));
	memcpy(q, p, old);
	if (fin != NULL) {
		as3_gc_set_finalizer(q, fin);
	}
	as3_gc_drop(p); /* (while a marking goes on: the collection) */
	return q;
}

/* as3.h */
static size_t drop_block(void *p)
{
	if (p == NULL) {
		return 0;
	}
	GcHeader *h = header_of(p);
	if (!is_live(h)) {
		bad_pointer("as3_gc_drop", p, CALLER());
	}
	if ((h->flags & (GC_SMALL_FLAG | (uint32_t)AS3_GC_WEAK)) != 0 || as3_gc_marking || big_of(h)->finalize != NULL) {
		return 0;
	}
	const size_t bytes = BIGX + HDR + h->size + TAIL;
	nursery_forget(h);
	as3_gc_sinceLast = as3_gc_sinceLast > h->size ? as3_gc_sinceLast - h->size : 0;
	as3_str_epoch++;
	big_of(h)->magic = GC_DEAD;
	unlist(h);
	GIVE_BACK(h);
	return bytes;
}

void as3_gc_drop(void *p)
{
	(void)drop_block(p);
}

bool as3_gc_dropForRequest(void *p)
{
	size_t bytes = drop_block(p);
	if (bytes == 0 || packingFor.bytes == 0 || packingFor.base != NULL || packingFor.attempts >= 4) {
		return false;
	}
	/* Avoid a heap search per small sheet. Adjacent holes may coalesce. Never
	   count a deferred drop, or assume that free space belongs to one bank. */
	packingFor.released += bytes;
	if (packingFor.released < packingFor.bytes) {
		return false;
	}
	packingFor.released = 0;
	packingFor.attempts++;
#ifdef PORT_FRAME_TRACE
	FT_START(ftFit, FT_HEAP_RETRY, 0, 0, packingFor.bytes, 1);
#endif
	packingFor.base = big_calloc(packingFor.bytes);
#ifdef PORT_FRAME_TRACE
	FT_STOP(ftFit, packingFor.base ? FT_OK : FT_FAILED, packingFor.base ? packingFor.bytes : 0);
#endif
	return packingFor.base != NULL;
}

size_t as3_gc_size(const void *p)
{
	return header_of(p)->size;
}

/* asked about blocks that may be gone, so nothing of the block is read before it is known: its memory may be no memory any more (the pages
   of a hole, platform/common/joined.h). A large one is looked for among all the large ones, first where it was the last time: the builds
   with BITMAP_CHECK ask at each pixel (@gc_live_gone) */
bool as3_gc_is_live(const void *p)
{
	if (p == NULL) {
		return false;
	}
	const GcHeader *h = header_of(p);
#ifdef GC_POOL
	const Chunk *c = chunk_at((uintptr_t)h);
	if (c != NULL) {
		const size_t at = (size_t)((uintptr_t)h - (uintptr_t)c->data);
		return at % c->slot == 0 && at / c->slot < c->slots && is_live(h);
	}
#endif
	static uint32_t was[64]; /* places in the index, not addresses */
	uint32_t *const at = &was[((uintptr_t)h >> 4 ^ (uintptr_t)h >> 12) % 64];
	if (*at < blockCount && BLOCK(*at) == h) {
		return true;
	}
	for (uint32_t i = 0; i < blockCount; i++) {
		if (BLOCK(i) == h) {
			*at = i;
			return true;
		}
	}
	return false;
}

bool as3_gc_reached(const void *p)
{
	return !as3_gc_marking || p == NULL || (header_of(p)->flags & (GC_MARK | GC_YOUNG)) != 0;
}

/* p is dead but not given back yet. The pool is swept LAZILY: after a collection a dead small block
   stays "live" until its chunk is swept, and only then runs its finalizer, while the dead LARGE blocks
   it pointed to are already dead (and given back over the next frames). C code that walks its own list
   of objects (flash.c's packList: a dead BitmapData whose pixels were already freed) asks this first.
   Found 2026-11-23: SplitScreen / Kingdom / Anodyne crashed in pack_now under collector stress. */
bool as3_gc_doomed(const void *p)
{
	if (p == NULL) {
		return false;
	}
	GcHeader *h = header_of(p);
	if (!is_live(h)) {
		return true;
	}
#ifdef GC_POOL
	if (h->flags & GC_SMALL) {
		Chunk *c = chunk_at((uintptr_t)h);
		if (c == NULL) {
			return false;
		}
		if ((h->flags & GC_YOUNG) && c->minorLazy) {
			return true; /* hidden as dead by pool_find until the lazy minor sweep */
		}
		if (!as3_gc_marking) {
			return c->unswept && !(h->flags & GC_MARK);
		}
	}
#endif
	return false;
}

/* the young pool blocks given a finalizer since the last minor collection: it runs their finalizers when they
   die (minor_collect), before it frees big blocks they may point to, not later in a lazy sweep */
static BlockList youngFinal;

void as3_gc_set_finalizer(void *p, void (*finalize)(void *))
{
	if (p == NULL) {
		return;
	}
	GcHeader *h = header_of(p);
	if (!is_live(h)) {
		bad_pointer("as3_gc_set_finalizer", p, CALLER());
	}
	if (!(h->flags & GC_SMALL)) {
		big_of(h)->finalize = finalize;
		return;
	}
	/* a pool block: the table */
	if (h->flags & GC_FINAL) {
		final_take(p);
		h->flags &= ~GC_FINAL;
	}
	if (finalize != NULL) {
		final_put(p, finalize);
		h->flags |= GC_FINAL;
		if (h->flags & GC_YOUNG) {
			list_push(&youngFinal, h);
		}
	}
}

void as3_gc_add_root(const void *start, size_t bytes)
{
#if defined(GC_POOL) && UINTPTR_MAX == 0xFFFFFFFFu
	AS3_SKIP_ROOT_ONCE(direct); /* tables from malloc */
	_Static_assert(AS3_GC_TOLD == (GC_NOTED | GC_FRESH), "as3.h AS3_GC_TOLD");
#endif
	if (rootCount < 16) {
		roots[rootCount].start = start;
		roots[rootCount].end = (const char *)start + bytes;
		rootCount++;
	}
}

/* as3.h: a global table that never holds a pointer to a block is not scanned (a minor collection scans the
   globals every time: Snailiad's 584 KB of .data + .bss were 4-5 ms of each, and 363 KB of them a sound table and
   a cache of class lookups, 2026-11-27). A pointer to a block stored there would not keep it alive. */
void as3_gc_skip_root(const void *start, size_t bytes)
{
	if (holeCount == HOLES_MAX || bytes == 0) {
		return; /* scanned: more work, never a lost block */
	}
	int i = holeCount++;
	for (; i > 0 && holes[i - 1].start > (const char *)start; i--)
		holes[i] = holes[i - 1];
	holes[i].start = start;
	holes[i].end = (const char *)start + bytes;
}

void as3_gc_set_stack_base(const void *base)
{
	stackBase = base;
}

/* ---- marking -------------------------------------------------------------------------------- */

static uint32_t sortedCount;  /* ... how many (blockCount grows while a marking goes on, the index does not) */
/* the blocks in the third place (as3.h as3_gc_spare_alloc) are after them in `sorted`, by address too. That memory is
   hundreds of MB away from the heap: in one index with the others, its pages would hold many blocks each */
static uint32_t spareCount;
static uintptr_t spareLo, spareHi;
static uintptr_t lowest, highest;
#ifdef GC_POOL
/* the pool grew while a major marking goes on: the new chunks are in its range (a young block in one is not
   marked at birth: the marking must find it) */
static void pool_range_grew(void)
{
	if (as3_gc_marking) {
		lowest = poolLo < lowest ? poolLo : lowest;
		highest = poolHi > highest ? poolHi : highest;
	}
}
#endif
static uintptr_t largeLo, largeHi; /* the address range of the large (malloc) blocks */
/* page index: pageFirst[k] = how many blocks start before lowest + k * PAGE. A candidate pointer
   is then searched only among the blocks of its own page (a few) instead of all of them (100 000+):
   this is most of the time of a collection */
static unsigned pageShift;     /* page size = 1 << pageShift: 4 KB, or more when the blocks are spread
                                 over a wide address range (64-bit PC: gigabytes apart) */
static uint32_t *pageFirst;
static uint32_t pageCount;
static GcHeader **todo;       /* blocks reached but not scanned yet */
static uint32_t todoCount, todoCap;
static WorkPiece *todoAside;  /* more of them (work_full) */

#define PIECE_AT(table, i) ((table)[(i) / BLOCK_PIECE][(i) % BLOCK_PIECE])
/* n blocks of a table in pieces from `from` on, by address, without any memory: a heap sort */
static void heap_sift(GcHeader ***table, uint32_t from, uint32_t at, uint32_t n)
{
	for (uint32_t child; (child = at * 2 + 1) < n; at = child) {
		child += child + 1 < n && PIECE_AT(table, from + child) < PIECE_AT(table, from + child + 1);
		GcHeader *h = PIECE_AT(table, from + at);
		if (h >= PIECE_AT(table, from + child)) {
			return;
		}
		PIECE_AT(table, from + at) = PIECE_AT(table, from + child);
		PIECE_AT(table, from + child) = h;
	}
}

static void heap_sort(GcHeader ***table, uint32_t from, uint32_t n)
{
	for (uint32_t i = n / 2; i-- > 0;) {
		heap_sift(table, from, i, n);
	}
	for (uint32_t k = n; k-- > 1;) {
		GcHeader *h = PIECE_AT(table, from);
		PIECE_AT(table, from) = PIECE_AT(table, from + k);
		PIECE_AT(table, from + k) = h;
		heap_sift(table, from, 0, k);
	}
}

/* blocks by address: a radix sort (12 bits per pass over the offset from the lowest block). qsort of
   150 000 blocks took 0.2 to 2.2 SECONDS on the 3DS (a collection pause the player sees); this is a
   few passes over the array. Falls back to qsort when there is no memory for the second array. */
static void sort_by_address(uint32_t from, uint32_t n) /* of `sorted` */
{
	if (n < 2) {
		return;
	}
	static AS3_PLAIN GcHeader **tmpPiece[BLOCK_PIECES];
	const uint32_t pieces = (n + BLOCK_PIECE - 1) / BLOCK_PIECE;
	for (uint32_t k = 0; k < pieces; k++) {
		if ((tmpPiece[k] = as3_gc_failTables ? NULL : malloc(BLOCK_PIECE * sizeof(GcHeader *))) == NULL) {
			while (k-- > 0) {
				free(tmpPiece[k]);
			}
			heap_sort(sortedPiece, from, n);
			return;
		}
	}
	uintptr_t lo = (uintptr_t)SORTED(from), hi = lo;
	for (uint32_t i = 1; i < n; i++) {
		uintptr_t v = (uintptr_t)SORTED(from + i);
		lo = v < lo ? v : lo;
		hi = v > hi ? v : hi;
	}
	/* the low bits every block shares (malloc aligns to 8) carry no order: skipped. With 12-bit digits a
	   3DS heap (~26 bits of range) is sorted in 2 passes instead of 3 (sort: 96 ms of a 355 ms
	   collection in Kingdom, 2026-11-21) */
	uintptr_t any = 0;
	for (uint32_t i = 0; i < n; i++)
		any |= (uintptr_t)SORTED(from + i) - lo;
	unsigned low = 0;
	while (low < 8 && any != 0 && ((any >> low) & 1) == 0)
		low++;
	uintptr_t range = (hi - lo) >> low;
	static AS3_PLAIN uint32_t count[4096];
	GcHeader ***src = sortedPiece, ***dst = tmpPiece;
	uint32_t s0 = from, d0 = 0; /* where each begins */
	unsigned width = (unsigned)(sizeof(uintptr_t) * 8);
	for (unsigned shift = low; shift < width && (shift == low || (range >> (shift - low)) != 0); shift += 12) {
		memset(count, 0, sizeof count);
		for (uint32_t i = 0; i < n; i++)
			count[(((uintptr_t)PIECE_AT(src, s0 + i) - lo) >> shift) & 4095]++;
		uint32_t sum = 0;
		for (int k = 0; k < 4096; k++) {
			uint32_t c = count[k];
			count[k] = sum;
			sum += c;
		}
		for (uint32_t i = 0; i < n; i++) {
			GcHeader *h = PIECE_AT(src, s0 + i);
			const uint32_t to = d0 + count[(((uintptr_t)h - lo) >> shift) & 4095]++;
			PIECE_AT(dst, to) = h;
		}
		GcHeader ***swap = src;
		const uint32_t swap0 = s0;
		src = dst, dst = swap;
		s0 = d0, d0 = swap0;
	}
	for (uint32_t i = 0; src != sortedPiece && i < n; i++) {
		SORTED(from + i) = PIECE_AT(src, s0 + i);
	}
	for (uint32_t k = 0; k < pieces; k++) {
		free(tmpPiece[k]);
	}
}

/* ... among sorted[lo..hi), and the one before lo (a block that begins on an earlier page) */
static inline GcHeader *find_among(uintptr_t v, uint32_t lo, uint32_t hi)
{
	while (lo < hi) { /* the last block that starts at or before v */
		uint32_t mid = (lo + hi) / 2;
		if ((uintptr_t)payload(SORTED(mid)) <= v) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	if (lo == 0) {
		return NULL;
	}
	GcHeader *h = SORTED(lo - 1);
	uintptr_t start = (uintptr_t)payload(h);
	return v >= start && v < start + h->size + (h->size == 0) && big_of(h)->magic == GC_LIVE ? h : NULL;
}

/* the block that contains address v (its payload, from the first byte to one past the end), or NULL */
static GcHeader *find(uintptr_t v)
{
#ifdef GC_POOL
	GcHeader *small = pool_find(v);
	if (small != NULL) {
		return small;
	}
#endif
	if (spareCount > 0 && v >= spareLo && v < spareHi) {
		GcHeader *h = find_among(v, sortedCount, sortedCount + spareCount); /* few: no page index */
		if (h != NULL) {
			return h;
		}
		/* on: elsewhere than on the 3DS the two memories may lie between each other (@gc_huge: pieces of malloc's) */
	}
	if (v < largeLo || v >= largeHi) {
		return NULL;
	}
	/* the index's own count: blockCount changes while a marking goes on (new blocks, a minor collection
	   freeing young ones), and without the page index (its malloc failed) the search read past `sorted`
	   or missed its last blocks (code scan KS-01, pool check @find_nopage) */
	uint32_t lo = 0, hi = sortedCount;
	if (pageFirst != NULL) {
		uint32_t k = (uint32_t)((v - largeLo) >> pageShift);
		lo = pageFirst[k];
		hi = pageFirst[k + 1]; /* every block before lo starts below v, none from hi on does */
	}
	return find_among(v, lo, hi);
}

static size_t markedBytes; /* the live bytes of this collection (mark) */
/* the bit mark() sets: GC_MARK; GC_VMARK while verify_marks makes its own full marking */
static uint32_t markBit = GC_MARK;
static GcHeader *scanning;   /* the block being scanned (verify_marks names who points to a missed block) */
static GcHeader *missedChild, *missedParent;
static uint32_t missedCount;

static bool minorMode;   /* a minor collection marks: only young blocks */
static bool minorVerify; /* AS3_GC_VERIFY after a minor: the full marking that checks it */
static void mark(GcHeader *h)
{
	if (minorMode && !(h->flags & GC_YOUNG)) {
		return;
	}
	/* an incremental major marking leaves the young blocks to the minor collections: they find the live ones
	   (from the roots, the noted stores, the fresh runtime blocks) and give them to it (born), one runs before
	   it ends (mark_end). Traced, the ~90 KB a frame Snailiad makes and drops were marked and scanned too: a
	   marking spread over 1384 frames scanned 64 M words instead of 13 M (Azahar, 2026-11-27) */
	if (markBit == GC_MARK && as3_gc_marking && as3_gc_remembering && (h->flags & GC_YOUNG)) {
		return;
	}
	if (h->flags & markBit) {
		return;
	}
	h->flags |= markBit;
	if (markBit == GC_MINOR) {
		/* a minor collection: its small survivors are listed (made old without sweeping their chunks) */
		if (h->flags & GC_SMALL) {
			list_push(&survivors, h);
		}
	} else if (markBit == GC_VMARK && minorVerify) {
		/* a young block the minor collection did not keep, reached from a block that lives */
		if ((h->flags & GC_YOUNG) && !(h->flags & GC_MINOR) && scanning != NULL && missedCount++ == 0) {
			missedChild = h, missedParent = scanning;
		}
	} else if (markBit == GC_VMARK) {
		/* a missed store: a MARKED block (the incremental marking kept it) points to an unmarked one. What the
		   roots or the stack reach directly does not count: they were scanned again at the end, and the stack
		   now holds stale words of other calls (conservative: they reach dead blocks, which point on to more) */
		if (!(h->flags & GC_MARK) && scanning != NULL && (scanning->flags & GC_MARK) && missedCount++ == 0) {
			missedChild = h, missedParent = scanning;
		}
	} else {
		markedBytes += h->size;
	}
	if (h->flags & (AS3_GC_ATOMIC | AS3_GC_WEAK)) {
		return;
	}
	if (todoCount == todoCap) {
		work_full(&todo, &todoCount, &todoCap, 1024, &todoAside);
	}
	todo[todoCount++] = h;
}

/* A LARGE BLOCK WITHOUT POINTERS (pixels) is kept by a word in a global or an object only when that word is an address
   in its first INSIDE_HEAD bytes; the stack keeps it with any address inside. On the 3DS such a block is a tenth of the
   heap's addresses, and small whole numbers in four bytes (09080706, 0c00070b) are addresses there: Fear Less unpacks an
   8.5 MB picture every two seconds, and each of the nine dead copies was held by a few such words of the fonts, of tables
   and of points, not one by a pointer: OUT OF MEMORY after a minute (Azahar, 2026-12-17, @gc_inside). */
#define INSIDE_BIG (64u * 1024u)
#define INSIDE_HEAD 4096u
static bool scanningStack;
uint32_t as3_gc_insideWords; /* as3.h */

static inline bool only_inside(const GcHeader *h, uintptr_t v)
{
	return h->size >= INSIDE_BIG && (h->flags & AS3_GC_ATOMIC) != 0 && !scanningStack && v - (uintptr_t)payload((GcHeader *)h) >= INSIDE_HEAD;
}

NO_ASAN static void scan(const char *start, const char *end)
{
	const uintptr_t *w = (const uintptr_t *)(((uintptr_t)start + sizeof(uintptr_t) - 1) & ~(uintptr_t)(sizeof(uintptr_t) - 1));
	for (; (const char *)(w + 1) <= end; w++) {
		uintptr_t v = *w;
#if UINTPTR_MAX > 0xFFFFFFFFu
		/* a boxed pointer (as3rt.h AnyBox, ANYBOX_IS_PTR) in a block scanned word by word: a short list
		   keeps its items inside its own block (as3rt.c list_new_with). On a 32-bit console the low word of
		   the box is the pointer itself */
		if (ANYBOX_IS_PTR((uint64_t)v >> 47)) {
			v &= ((uintptr_t)1 << 47) - 1;
		}
#endif
		if (v < lowest || v >= highest) {
			continue;
		}
		GcHeader *h = find(v);
		if (h == NULL) {
			continue;
		}
		if (only_inside(h, v)) {
			if (as3_gc_insideWords++ < 8 && as3_gc_verify) { /* the PC's check runs: who keeps it so? */
				char line[200], name[96];
				snprintf(line, sizeof line, "GC: %s%p holds an address %lu bytes into a block of %lu bytes of data: that does not keep it",
					scanning != NULL ? "an object, " : "a global, ", (void *)w, (unsigned long)(v - (uintptr_t)payload(h)), (unsigned long)h->size);
				report(line);
				if (scanning != NULL) {
					report(block_name(scanning, name, sizeof name));
				}
			}
			continue;
		}
		mark(h);
	}
}

/* an AS3_GC_ANYS block (a list's items, as3rt.h AnyBox): the pointer of each value with a pointer tag.
   A boxed value is a Number when its top 13 bits are not all 0; else (tag << 47) | pointer. */
NO_ASAN static void scan_anys(const char *start, size_t bytes)
{
	const uint64_t *a = (const uint64_t *)start;
	size_t n = bytes / sizeof *a;
	for (size_t i = 0; i < n; i++) {
		uint64_t b = a[i];
		if (b >> 51) {
			continue; /* a Number */
		}
		uint32_t t = (uint32_t)(b >> 47);
		if (!ANYBOX_IS_PTR((uint64_t)t)) {
			continue;
		}
		uintptr_t v = (uintptr_t)(b & (((uint64_t)1 << 47) - 1));
		if (v < lowest || v >= highest) {
			continue;
		}
		GcHeader *h = find(v);
		if (h != NULL) {
			mark(h);
		}
	}
}

NO_ASAN static void scan_stack(void)
{
	jmp_buf regs; /* callee-saved registers land here, on the stack that is scanned */
	setjmp(regs);
	volatile char here = 0;
	const char *top = (const char *)&here;
	scanningStack = true; /* a loop over pixels may have only its running pointer left */
	if (stackBase != NULL && top < stackBase) {
		scan(top, stackBase);
	}
	scan((const char *)&regs, (const char *)&regs + sizeof regs);
	scanningStack = false;
}

/* ---- a collection: mark_begin (the address index, the roots), the marking (blocks from `todo`: at once,
   or a part at each safe point while as3_gc_marking), mark_end (the roots and the stack again, the rest,
   then the sweep) ------------------------------------------------------------------------------------ */
bool as3_gc_incremental;
bool as3_gc_marking;
bool as3_gc_verify;
static size_t cycleWork;      /* about the words scanned in this collection */
static size_t lastCycleWork;  /* ... in the last one (the size of an incremental step) */
static uint32_t cycleT0, cycleSortedMs, cycleBeginMs, cycleStepsMs, cycleStepMaxMs;
static uint32_t cycleSteps, cycleStepSumMs; /* the safe-point steps of this incremental marking, their time in all */
uint32_t as3_gc_lastMarkFrames, as3_gc_lastMarkMs; /* as3.h */
size_t as3_gc_lastMarkWords;

static inline uint32_t now_ms(void)
{
	return as3_gc_now_ms ? as3_gc_now_ms() : 0;
}

NO_ASAN static void scan_obj(GcHeader *h)
{
	if (!is_live(h)) {
		return;
	}
	if (h->size < sizeof(void *)) {
		scan(payload(h), payload(h) + h->size);
		return;
	}
	const char *base = payload(h);
	const As3Class *k = *(const As3Class *const *)base;
	if (k == NULL) {
		return;
	}
	if (k->gcRefs == NULL) {
		scan(base, base + h->size);
		return;
	}
	const As3GcRef *refs = k->gcRefs;
	uint16_t n = k->gcRefCount;
	for (uint16_t i = 0; i < n; i++) {
		uintptr_t v;
		if (refs[i].kind == 0) {
			v = *(const uintptr_t *)(base + refs[i].offset);
		} else {
			const Any *a = (const Any *)(base + refs[i].offset);
			if (a->tag < ANY_T_STR) {
				continue;
			}
			v = (uintptr_t)a->u.p;
		}
		if (v < lowest || v >= highest) {
			continue;
		}
		GcHeader *c = find(v);
		if (c != NULL) {
			mark(c);
		}
	}
}

static void scan_block(GcHeader *h)
{
	scanning = h;
	if (h->flags & AS3_GC_ANYS) {
		scan_anys(payload(h), h->size);
		cycleWork += h->size / sizeof(uintptr_t) + 8;
	} else if (h->flags & AS3_GC_OBJ) {
		scan_obj(h);
		const As3Class *k = h->size >= sizeof(void *) ? *(const As3Class *const *)payload(h) : NULL;
		cycleWork += (k != NULL && k->gcRefs != NULL ? (size_t)k->gcRefCount : h->size / sizeof(uintptr_t)) + 4;
	} else {
		scan(payload(h), payload(h) + h->size);
		cycleWork += h->size / sizeof(uintptr_t) + 8; /* + the cost of the block itself */
	}
	scanning = NULL;
}

/* a block larger than this is scanned a slice at a time (drain): partBlock, from partOff on */
#define SLICE_BYTES (32u * 1024u)
static GcHeader *partBlock;
static size_t partOff;

/* a block that is marked may be one of those dropped (put_aside): scanned again, and at once what that finds */
static void scan_again(GcHeader *h)
{
	if ((h->flags & markBit) && !(h->flags & (AS3_GC_ATOMIC | AS3_GC_WEAK))) {
		scan_block(h);
		while (todoCount > 0) {
			scan_block(todo[--todoCount]);
		}
	}
}
static void todo_again(void)
{
	todoLost = false; /* (true again when something is dropped now: then once more. Each time more blocks are marked, so it ends) */
	for (uint32_t i = 0; i < blockCount; i++) {
		scan_again(BLOCK(i));
	}
#ifdef GC_POOL
	for (uint32_t ci = 0; ci < chunkCount; ci++) {
		const Chunk *c = chunks[ci];
		for (uint32_t i = 0; i < c->slots; i++) {
			GcHeader *h = (GcHeader *)(c->data + (size_t)i * c->slot);
			if ((h->flags & GC_SLOT_LIVE) && !((h->flags & GC_YOUNG) && c->minorLazy)) {
				scan_again(h);
			}
		}
	}
#endif
}

/* is there a block in todo? A piece put aside comes back when it is empty */
static bool todo_more(void)
{
	while (todoCount == 0 && (todoAside != NULL || todoLost)) {
		if (todoAside == NULL) {
			todo_again();
			continue;
		}
		if (todoCap < WORK_PIECE) {
			list_grow(&todo, &todoCap, 1024, true, "marking list");
		}
		WorkPiece *p = todoAside;
		todoAside = p->next;
		memcpy(todo, p->h, p->n * sizeof *todo);
		todoCount = p->n;
		free(p);
	}
	return todoCount > 0;
}

/* blocks from todo until about `budget` words were scanned; true: nothing is left */
static uint32_t drainDeadline; /* incremental_step: stop at this time (now_ms) as well; 0 = no limit */

static bool drain(size_t budget)
{
	size_t start = cycleWork;
	uint32_t pieces = 0;
	for (;;) {
		if (drainDeadline != 0 && (++pieces & 7u) == 0 && (int32_t)(now_ms() - drainDeadline) >= 0) {
			return partBlock == NULL && todoCount == 0 && todoAside == NULL && !todoLost;
		}
		if (partBlock != NULL) {
			/* a large block a slice at a time: one Array of Snailiad's world map is 2 MB, one step of 50 ms
			   on the 3DS (Azahar, 2026-11-22). It neither moves nor goes during the marking; what is written
			   into the part already scanned goes through the barrier, the rest is scanned after */
			size_t n = partBlock->size - partOff;
			if (n > SLICE_BYTES) {
				n = SLICE_BYTES;
			}
			scanning = partBlock;
			if (partBlock->flags & AS3_GC_ANYS) {
				scan_anys(payload(partBlock) + partOff, n);
				partOff += n;
				cycleWork += n / sizeof(uintptr_t);
			} else if (partBlock->flags & AS3_GC_OBJ) {
				scan_obj(partBlock);
				partOff = partBlock->size;
				cycleWork += n / sizeof(uintptr_t);
			} else {
				scan(payload(partBlock) + partOff, payload(partBlock) + partOff + n);
				partOff += n;
				cycleWork += n / sizeof(uintptr_t);
			}
			scanning = NULL;
			if (partOff >= partBlock->size) {
				partBlock = NULL;
			}
			if (cycleWork - start >= budget) {
				return partBlock == NULL && todoCount == 0 && todoAside == NULL && !todoLost;
			}
			continue;
		}
		if (todoCount == 0 && !todo_more()) {
			return true;
		}
		if (cycleWork - start >= budget) {
			return false;
		}
		GcHeader *h = todo[--todoCount];
		if (h->size > SLICE_BYTES) {
			partBlock = h, partOff = 0;
			continue;
		}
		scan_block(h);
	}
}

/* the global variables, without the holes */
static void scan_globals(void)
{
	for (int i = 0; i < rootCount; i++) {
		const char *at = roots[i].start, *end = roots[i].end;
		for (int k = 0; k < holeCount; k++) {
			if (holes[k].end <= at || holes[k].start >= end) {
				continue;
			}
			if (holes[k].start > at) {
				scan(at, holes[k].start);
			}
			at = holes[k].end;
		}
		if (at < end) {
			scan(at, end);
		}
	}
}

size_t as3_gc_root_bytes(void)
{
	size_t bytes = 0;
	for (int i = 0; i < rootCount; i++) {
		bytes += (size_t)(roots[i].end - roots[i].start);
		for (int k = 0; k < holeCount; k++) {
			const char *from = holes[k].start > roots[i].start ? holes[k].start : roots[i].start;
			const char *till = holes[k].end < roots[i].end ? holes[k].end : roots[i].end;
			if (from < till) {
				bytes -= (size_t)(till - from);
			}
		}
	}
	return bytes;
}

static void scan_roots(void)
{
	scan_globals();
	scan_stack();
}

/* The write barrier (as3.h): a pointer stored into a block while the marking goes on. Marked now if it was
   not: the block it was stored into may have been scanned already, and its old place may be overwritten
   before that is scanned (it would then be reached from nowhere the marking still looks). */
void as3_gc_shade(const void *p)
{
	uintptr_t v = (uintptr_t)p;
	if (!as3_gc_marking || v < lowest || v >= highest) {
		return; /* not in a block that was there when the marking began (the newer ones are marked) */
	}
	GcHeader *h = find(v);
	if (h != NULL) {
		mark(h);
	}
}

static void verify_marks(void);

static void *const *endSlots[16];
static int endSlotCount;

void as3_gc_rescan_at_end(void *const *slot)
{
	for (int i = 0; i < endSlotCount; i++)
		if (endSlots[i] == slot) {
			return;
		}
	if (endSlotCount < 16) {
		endSlots[endSlotCount++] = slot;
	} else {
		abort(); /* more than this: make the table bigger */
	}
}

static void rescan_end_slots(void)
{
	for (int i = 0; i < endSlotCount; i++) {
		void *p = *endSlots[i];
		if (p == NULL) {
			continue;
		}
		GcHeader *h = header_of(p);
		if (!is_live(h)) {
			continue;
		}
		mark(h);
		scan_block(h); /* again, whole: it was written without the barrier since it was scanned */
	}
}

#ifdef AS3_GC_PROBE
/* NURSERY MEASUREMENT (diagnosis, PC): would a young generation pay off? Build with PORT_CFLAGS=-DAS3_GC_PROBE;
   AS3_GC_PROBE_KB=<window of new small blocks> (default 1024), AS3_GC_PROBE_FILE=<file> (default stderr). Every new block is YOUNG.
   The collection is in one piece and runs at the safe point after each window of new bytes; it counts the
   window's blocks it found alive (what a minor collection of a nursery that size would keep and promote), and
   the old blocks that point to a young small block. This is a snapshot of live references.
   Instrumented stores report their destination. Destinations outside the pool and stores without a
   destination are reported separately. The counts do not include uninstrumented writes or copies. */
static bool probeOn;
static bool probeKinds;
static size_t probeWindow = (size_t)1024u << 10;
static FILE *probeOut;
static uint64_t probeStores, probePoolStores, probeYoungStores;
static uint64_t probeKnownDest, probeOldPoolWrites, probeOutsidePoolWrites, probeUnknownWrites, probeCards;
static uint32_t probeFrames, probeWindows;
static struct {
	uint64_t blocks, bytes, kept, keptBytes, oldDirty, oldDirtyBytes, stores, youngStores, frames, oldLiveBytes, roots;
} probeSum;

static inline bool probe_young_pool(const GcHeader *h)
{
	return h != NULL && (h->flags & (GC_SMALL | GC_YOUNG)) == (GC_SMALL | GC_YOUNG);
}

void as3_gc_probe_store(const void *slot, const void *p)
{
	probeStores++;
	if (slot != NULL) {
		probeKnownDest++;
	}
#ifdef GC_POOL
	GcHeader *h = pool_find((uintptr_t)p);
	if (h != NULL) {
		probePoolStores++;
		if (!probe_young_pool(h)) {
			return;
		}
		probeYoungStores++;
		if (slot == NULL) {
			probeUnknownWrites++;
			return;
		}
		uintptr_t dst = (uintptr_t)slot;
		GcHeader *owner = pool_find(dst);
		if (owner == NULL) {
			probeOutsidePoolWrites++;
			return;
		}
		if (!probe_young_pool(owner)) {
			Chunk *chunk = chunk_at(dst);
			uint64_t bit = (uint64_t)1 << ((dst - (uintptr_t)chunk->data) >> 8);
			probeOldPoolWrites++;
			if (!(chunk->probeCards & bit)) {
				chunk->probeCards |= bit;
				probeCards++;
			}
		}
	}
#else
	(void)p;
#endif
}

void *as3_gc_probe_assign_ptr(void *slot, const void *value)
{
	if (value != NULL) {
		as3_gc_probe_store(slot, value);
		if (as3_gc_marking) {
			as3_gc_shade(value);
		}
	}
	void *p = (void *)value;
	memcpy(slot, &p, sizeof p);
	return p;
}

static void probe_total(void)
{
	if (probeWindows == 0) {
		return;
	}
	fprintf(probeOut, "PROBE TOTAL window %lu KB, %lu windows, %lu frames: made %llu blocks %llu KB, kept %llu blocks "
		"(%.1f %%) %llu KB (%.1f %%); old blocks pointing to young %llu (%llu KB) a window on average %.0f (%.0f KB); "
		"old live %.0f KB a window on average; pointer stores %.0f a frame, of a young block %.0f a frame; roots %llu KB\n",
		(unsigned long)(probeWindow >> 10), (unsigned long)probeWindows, (unsigned long)probeSum.frames,
		(unsigned long long)probeSum.blocks, (unsigned long long)(probeSum.bytes >> 10), (unsigned long long)probeSum.kept,
		probeSum.blocks ? 100.0 * (double)probeSum.kept / (double)probeSum.blocks : 0.0, (unsigned long long)(probeSum.keptBytes >> 10),
		probeSum.bytes ? 100.0 * (double)probeSum.keptBytes / (double)probeSum.bytes : 0.0,
		(unsigned long long)probeSum.oldDirty, (unsigned long long)(probeSum.oldDirtyBytes >> 10),
		(double)probeSum.oldDirty / probeWindows, (double)probeSum.oldDirtyBytes / 1024.0 / probeWindows,
		(double)probeSum.oldLiveBytes / 1024.0 / probeWindows,
		probeSum.frames ? (double)probeSum.stores / (double)probeSum.frames : 0.0,
		probeSum.frames ? (double)probeSum.youngStores / (double)probeSum.frames : 0.0,
		(unsigned long long)(probeSum.roots >> 10));
	fflush(probeOut);
}

static void probe_init(void)
{
	static bool done;
	if (done) {
		return;
	}
	done = true;
	probeOn = true;
	probeKinds = getenv("AS3_GC_PROBE_KINDS") != NULL;
	const char *kb = getenv("AS3_GC_PROBE_KB"), *file = getenv("AS3_GC_PROBE_FILE");
	if (kb != NULL && atol(kb) > 0) {
		probeWindow = (size_t)atol(kb) << 10;
	}
	probeOut = file != NULL ? fopen(file, "w") : NULL;
	if (probeOut == NULL) {
		probeOut = stderr;
	}
	as3_gc_incremental = false; /* blocks made while marking would be counted as kept */
	as3_gc_nursery = false;     /* it marks every block young itself */
	atexit(probe_total);
}

/* does this (old, live) block hold a pointer to a young block? */
NO_ASAN static bool probe_points_young(GcHeader *h)
{
	if (h->flags & (AS3_GC_ATOMIC | AS3_GC_WEAK)) {
		return false;
	}
	if (h->flags & AS3_GC_ANYS) {
		const uint64_t *items = (const uint64_t *)payload(h);
		for (size_t i = 0; i < h->size / sizeof *items; i++) {
			uint64_t b = items[i];
			uint32_t tag = (uint32_t)(b >> 47);
			if ((b >> 51) || !ANYBOX_IS_PTR((uint64_t)tag)) {
				continue;
			}
			uintptr_t v = (uintptr_t)(b & ANYBOX_PTR);
			if (v >= lowest && v < highest) {
				GcHeader *t = find(v);
				if (probe_young_pool(t) && (t->flags & GC_MARK)) {
					return true;
				}
			}
		}
		return false;
	}
	const uintptr_t *w = (const uintptr_t *)payload(h);
	size_t n = h->size / sizeof(uintptr_t);
	for (size_t i = 0; i < n; i++) {
		uintptr_t v = w[i];
#if UINTPTR_MAX > 0xFFFFFFFFu
		if (ANYBOX_IS_PTR((uint64_t)v >> 47)) {
			v &= ((uintptr_t)1 << 47) - 1;
		}
#endif
		if (v < lowest || v >= highest) {
			continue;
		}
		GcHeader *t = find(v);
		if (probe_young_pool(t) && (t->flags & GC_MARK)) {
			return true;
		}
	}
	return false;
}

static uint64_t probeKeptBig, probeKeptBigBytes;

/* what the young (small) blocks of a window are: could a nursery of translated class objects only take them? */
enum { YK_GEN, YK_RTOBJ, YK_ITEMS, YK_ATOMIC, YK_OTHER, YK_KINDS };
static const char *const youngKindName[YK_KINDS] = { "translated class objects", "runtime objects (Array, Object, Function, XML, "
	"ByteArray, Point, Rectangle, BitmapData, Bitmap)", "list items", "strings, pixels, short items (no pointers)", "other blocks with pointers" };
static uint64_t youngKindBlocks[YK_KINDS], youngKindBytes[YK_KINDS], youngKindKept[YK_KINDS];

static int young_kind(GcHeader *h)
{
	static const As3Class *const runtime[] = {&As3List_class, &As3Dict_class, &As3Xml_class, &As3Closure_class, &As3Bytes_class};
	if (h->flags & AS3_GC_ATOMIC) {
		return YK_ATOMIC;
	}
	if (h->flags & AS3_GC_ANYS) {
		return YK_ITEMS;
	}
	const void *first = h->size >= sizeof(void *) ? *(const void *const *)payload(h) : NULL;
	if (first != NULL) {
		for (unsigned k = 0; k < sizeof runtime / sizeof runtime[0]; k++)
			if (runtime[k] == first) {
				return YK_RTOBJ;
			}
		for (unsigned k = 0; k < nativeKindCount; k++)
			if (nativeKinds[k] == first) {
				return YK_RTOBJ;
			}
		for (int k = 0; As3_classTable[k] != NULL; k++)
			if (As3_classTable[k] == first) {
				return YK_GEN;
			}
	}
	return YK_OTHER;
}

static void probe_young_kind(GcHeader *h)
{
	if (!(h->flags & GC_YOUNG) || !(h->flags & GC_SMALL)) {
		return;
	}
	int k = young_kind(h);
	youngKindBlocks[k]++;
	youngKindBytes[k] += h->size;
	if (h->flags & GC_MARK) {
		youngKindKept[k] += h->size;
	}
}
/* what the marking scans (live blocks after a collection): by kind, the words, and the words that point into a block */
enum { PK_ATOMIC, PK_ANYS, PK_SMALL, PK_BIG, PK_KINDS };
static const char *const probeKindName[PK_KINDS] = { "atomic (not scanned)", "list items (AnyBox)", "small plain", "big plain" };
static uint64_t probeKindBlocks[PK_KINDS], probeKindBytes[PK_KINDS], probeKindWords[PK_KINDS], probeKindHits[PK_KINDS];
static uint64_t probeAnysNumbers; /* AnyBox items that hold a Number or a short value (no pointer) */
static uint64_t probeAnysClean, probeAnysCleanBytes, probeAnysZero; /* list item blocks with no pointer item at all; zero items */

NO_ASAN static void probe_kind(GcHeader *h)
{
	int k = (h->flags & AS3_GC_ATOMIC) ? PK_ATOMIC : (h->flags & AS3_GC_ANYS) ? PK_ANYS : (h->flags & GC_SMALL) ? PK_SMALL : PK_BIG;
	probeKindBlocks[k]++;
	probeKindBytes[k] += h->size;
	if (h->flags & (AS3_GC_ATOMIC | AS3_GC_WEAK)) {
		return;
	}
	if (k == PK_ANYS) {
		const uint64_t *a = (const uint64_t *)payload(h);
		size_t n = h->size / sizeof *a;
		probeKindWords[k] += h->size / sizeof(uintptr_t);
		bool anyPtr = false;
		for (size_t i = 0; i < n; i++) {
			uint64_t b = a[i];
			uint32_t t = (uint32_t)(b >> 47);
			if (b == 0) {
				probeAnysZero++;
			}
			if ((b >> 51) || !ANYBOX_IS_PTR((uint64_t)t)) {
				probeAnysNumbers++;
				continue;
			}
			anyPtr = true;
			uintptr_t v = (uintptr_t)(b & (((uint64_t)1 << 47) - 1));
			if (v >= lowest && v < highest && find(v) != NULL) {
				probeKindHits[k]++;
			}
		}
		if (!anyPtr) {
			probeAnysClean++, probeAnysCleanBytes += h->size;
		}
		return;
	}
	const uintptr_t *w = (const uintptr_t *)payload(h);
	size_t n = h->size / sizeof(uintptr_t);
	probeKindWords[k] += n;
	for (size_t i = 0; i < n; i++) {
		uintptr_t v = w[i];
#if UINTPTR_MAX > 0xFFFFFFFFu
		if (ANYBOX_IS_PTR((uint64_t)v >> 47)) {
			v &= ((uintptr_t)1 << 47) - 1;
		}
#endif
		if (v >= lowest && v < highest && find(v) != NULL) {
			probeKindHits[k]++;
		}
	}
}

static void probe_block(GcHeader *h, uint64_t *kept, uint64_t *keptBytes, uint64_t *dirty, uint64_t *dirtyBytes, uint64_t *oldLive)
{
	if (!(h->flags & GC_MARK)) {
		return;
	}
	if (probeKinds) {
		probe_kind(h);
	}
	if (h->flags & GC_YOUNG) {
		(*kept)++;
		*keptBytes += h->size;
		if (!(h->flags & GC_SMALL)) {
			probeKeptBig++, probeKeptBigBytes += h->size;
		}
	}
	if (!probe_young_pool(h)) {
		*oldLive += h->size;
		if (probe_points_young(h)) {
			(*dirty)++;
			*dirtyBytes += h->size;
		}
	}
}

/* mark_end, after the marking: the window's survivors, the old blocks that point to them; all of them old now */
static void probe_count(void)
{
	if (!probeOn) {
		return;
	}
	uint64_t kept = 0, keptBytes = 0, dirty = 0, dirtyBytes = 0, oldLive = 0, rootBytes = 0;
	for (uint32_t i = 0; i < blockCount; i++)
		probe_block(BLOCK(i), &kept, &keptBytes, &dirty, &dirtyBytes, &oldLive);
#ifdef GC_POOL
	for (uint32_t ci = 0; ci < chunkCount; ci++)
		for (uint32_t i = 0; i < chunks[ci]->slots; i++) {
			GcHeader *h = (GcHeader *)(chunks[ci]->data + (size_t)i * chunks[ci]->slot);
			if (h->flags & GC_SLOT_LIVE) {
				probe_young_kind(h);
				probe_block(h, &kept, &keptBytes, &dirty, &dirtyBytes, &oldLive);
			}
		}
	for (uint32_t ci = 0; ci < chunkCount; ci++) {
		chunks[ci]->probeCards = 0;
		for (uint32_t i = 0; i < chunks[ci]->slots; i++)
			((GcHeader *)(chunks[ci]->data + (size_t)i * chunks[ci]->slot))->flags &= ~GC_YOUNG;
	}
#endif
	for (uint32_t i = 0; i < blockCount; i++)
		BLOCK(i)->flags &= ~GC_YOUNG;
	for (int i = 0; i < rootCount; i++)
		rootBytes += (uint64_t)(roots[i].end - roots[i].start);
	probeWindows++;
	if (probeKinds) {
		for (int k = 0; k < PK_KINDS; k++)
			fprintf(probeOut, "KINDS %lu %s: %llu blocks %llu KB, %llu words scanned, %llu of them point into a block\n",
				(unsigned long)probeWindows, probeKindName[k], (unsigned long long)probeKindBlocks[k], (unsigned long long)(probeKindBytes[k] >> 10),
				(unsigned long long)probeKindWords[k], (unsigned long long)probeKindHits[k]);
		fprintf(probeOut, "KINDS %lu list items without a pointer: %llu (zero: %llu); item blocks without any pointer: %llu, %llu KB; roots %llu words\n",
			(unsigned long)probeWindows, (unsigned long long)probeAnysNumbers, (unsigned long long)probeAnysZero,
			(unsigned long long)probeAnysClean, (unsigned long long)(probeAnysCleanBytes >> 10), (unsigned long long)(rootBytes / sizeof(uintptr_t)));
		memset(probeKindBlocks, 0, sizeof probeKindBlocks), memset(probeKindBytes, 0, sizeof probeKindBytes);
		memset(probeKindWords, 0, sizeof probeKindWords), memset(probeKindHits, 0, sizeof probeKindHits);
		probeAnysNumbers = probeAnysClean = probeAnysCleanBytes = probeAnysZero = 0;
	}
	{
		static uint64_t framesSoFar;
		framesSoFar += probeFrames;
		fprintf(probeOut, "YKIND %lu frame %llu:", (unsigned long)probeWindows, (unsigned long long)framesSoFar);
		for (int k = 0; k < YK_KINDS; k++)
			fprintf(probeOut, " %llu %llu %llu;", (unsigned long long)youngKindBlocks[k], (unsigned long long)youngKindBytes[k],
				(unsigned long long)youngKindKept[k]);
		fprintf(probeOut, "\n");
		memset(youngKindBlocks, 0, sizeof youngKindBlocks), memset(youngKindBytes, 0, sizeof youngKindBytes);
		memset(youngKindKept, 0, sizeof youngKindKept);
	}
	fprintf(probeOut, "PROBE %lu: %lu frames, made %llu blocks %llu KB, kept %llu blocks %llu KB (%.1f %% of the bytes), "
		"old live %llu KB, old blocks pointing to young %llu (%llu KB), stores %llu (pool %llu, young %llu); big made %llu %llu KB kept %llu %llu KB%s%s\n",
		(unsigned long)probeWindows, (unsigned long)probeFrames, (unsigned long long)probeBlocks, (unsigned long long)(probeBytes >> 10),
		(unsigned long long)kept, (unsigned long long)(keptBytes >> 10), probeBytes ? 100.0 * (double)keptBytes / (double)probeBytes : 0.0,
		(unsigned long long)(oldLive >> 10), (unsigned long long)dirty, (unsigned long long)(dirtyBytes >> 10),
		(unsigned long long)probeStores, (unsigned long long)probePoolStores, (unsigned long long)probeYoungStores,
		(unsigned long long)probeBig, (unsigned long long)(probeBigBytes >> 10), (unsigned long long)probeKeptBig,
		(unsigned long long)(probeKeptBigBytes >> 10), as3_gc_cause[0] ? ", cause: " : "", as3_gc_cause);
	probeSum.blocks += probeBlocks, probeSum.bytes += probeBytes, probeSum.kept += kept, probeSum.keptBytes += keptBytes;
	probeSum.oldDirty += dirty, probeSum.oldDirtyBytes += dirtyBytes, probeSum.stores += probeStores;
	probeSum.youngStores += probeYoungStores, probeSum.frames += probeFrames, probeSum.oldLiveBytes += oldLive, probeSum.roots = rootBytes;
	fprintf(probeOut, "DEST %lu: known %llu, old pool to young %llu (%llu cards), outside pool to young %llu, unknown to young %llu\n",
		(unsigned long)probeWindows, (unsigned long long)probeKnownDest,
		(unsigned long long)probeOldPoolWrites, (unsigned long long)probeCards,
		(unsigned long long)probeOutsidePoolWrites, (unsigned long long)probeUnknownWrites);
	probeBlocks = probeBytes = probeStores = probePoolStores = probeYoungStores = 0;
	probeKnownDest = probeOldPoolWrites = probeOutsidePoolWrites = probeUnknownWrites = probeCards = 0;
	probeBig = probeBigBytes = probeKeptBig = probeKeptBigBytes = 0;
	probeFrames = 0;
}
#endif

static GC_NOINLINE void build_index(void);
static void mark_begin(bool incremental)
{
	cycleT0 = now_ms();
#ifdef GC_POOL
	finish_sweep(); /* the marks of the last collection go, its dead are given back */
#endif
	markedBytes = 0;
	cycleWork = 0;
#ifdef AS3_GC_CHECK
	as3_gc_check_all("collection");
	empty_quarantine("collection");
#endif
	build_index();
	if (incremental) {
		as3_gc_marking = true;
	}
	todoCount = 0;
	drop_pieces(&todoAside);
	partBlock = NULL;
	scan_roots();
}

/* the big blocks by address (find), and the address range of all blocks */
static GC_NOINLINE void build_index(void)
{
	for (uint32_t i = 0; i < blockCount; i += BLOCK_PIECE) {
		memcpy(sortedPiece[i / BLOCK_PIECE], blockPiece[i / BLOCK_PIECE], (blockCount - i < BLOCK_PIECE ? blockCount - i : BLOCK_PIECE) * sizeof(GcHeader *));
	}
	sortedCount = blockCount;
	spareCount = 0;
	if (spareHeld > 0) { /* (none in most games) */
		for (uint32_t i = 0; i < sortedCount;) {
			GcHeader *h = SORTED(i);
			if (spare_has(big_of(h))) {
				sortedCount--;
				SORTED(i) = SORTED(sortedCount);
				SORTED(sortedCount) = h;
				spareCount++;
			} else {
				i++;
			}
		}
		sort_by_address(sortedCount, spareCount);
	}
	sort_by_address(0, sortedCount);
	as3_gc_lastBlocks = blockCount;
#ifdef GC_POOL
	as3_gc_lastBlocks += poolLive;
#endif
	cycleSortedMs = now_ms();
	if (sortedCount > 0) {
		lowest = (uintptr_t)SORTED(0); /* its header, not its payload: these are globals, and the collector scans those: the block at the lowest
		                                  address, and all it points to, was never freed (@heap_region, 2026-12-03) */
		const GcHeader *top = SORTED(sortedCount - 1);
		highest = (uintptr_t)top + top->size + HDR + 1; /* (its payload's address by itself stayed in the caller's frame, where the scan of the
		                                                   stack found it: this block was never freed, @font_pixels) */
	} else {
		lowest = UINTPTR_MAX, highest = 0;
	}
	largeLo = lowest, largeHi = highest;
	/* at most about 2 pages per block, so the index stays small whatever the address range */
	pageShift = 12;
	while (sortedCount > 0 && ((highest - lowest) >> pageShift) > (uintptr_t)sortedCount * 2u + 1024u)
		pageShift++;
	pageCount = sortedCount > 0 ? (uint32_t)((highest - lowest) >> pageShift) + 1 : 0;
	pageFirst = sortedCount > 0 && !as3_gc_noPageIndex ? malloc(((size_t)pageCount + 1) * sizeof *pageFirst) : NULL;
	if (pageFirst != NULL) { /* without it find() searches all blocks: slower, same result */
		uint32_t j = 0;
		for (uint32_t k = 0; k <= pageCount; k++) {
			uintptr_t pageStart = largeLo + ((uintptr_t)k << pageShift);
			while (j < sortedCount && (uintptr_t)payload(SORTED(j)) < pageStart)
				j++;
			pageFirst[k] = j;
		}
	}
	if (spareCount > 0) {
		GcHeader *first = SORTED(sortedCount), *last = SORTED(sortedCount + spareCount - 1);
		spareLo = (uintptr_t)first; /* (its header: see lowest) */
		spareHi = (uintptr_t)payload(last) + last->size + 1;
		lowest = spareLo < lowest ? spareLo : lowest;
		highest = spareHi > highest ? spareHi : highest;
	}
#ifdef GC_POOL
	if (poolHi > poolLo) {
		lowest = poolLo < lowest ? poolLo : lowest;
		highest = poolHi > highest ? poolHi : highest;
	}
#endif
}

static void nursery_after_major(void);
/* the end of the marking (rescan: the roots and the stack again, an incremental one), the sweep */
uint32_t as3_gc_lastEndMs[3]; /* an incremental collection's end: roots + rescans, the rest of the marking, the sweep */
size_t as3_gc_lastEndWords;   /* ... the words the rest of the marking scanned */

/* the objects written since the display tree was last looked at (as3rt.h as3_shownLog) that die now: AS3_SHOWN_GONE. With more writes than the
   log holds, or a game that never asks, there is nothing to read in it */
static void shown_forget(bool minor)
{
	if (as3_displayStamp - as3_shownRead >= AS3_SHOWN_LOG) {
		return;
	}
	for (uint32_t at = as3_shownRead + 1; at != as3_displayStamp + 1; at++) {
		uintptr_t p = ~as3_shownLog[at % AS3_SHOWN_LOG] & ~(uintptr_t)1;
		GcHeader *t = p > AS3_SHOWN_GONE && p >= lowest && p < highest ? find(p) : NULL;
		if (t != NULL && (minor ? (t->flags & GC_YOUNG) && !(t->flags & GC_MINOR) : !(t->flags & GC_MARK))) {
			as3_shownLog[at % AS3_SHOWN_LOG] = ~AS3_SHOWN_GONE;
		}
	}
}

static void mark_end(bool rescan)
{
	if (paceRush && as3_gc_cause[0] == 0) {
		as3_gc_cause = "memory short: ended within a few frames (rush), not at once";
	} else if (!paceRush && as3_gc_cause[0] == 0 && shortAfter != 0) {
		shortAfter += shortAfter / 32u; /* paced to its end without running short: a little more room next time */
	}
	paceRush = false;
	uint32_t e0 = now_ms();
	if (as3_gc_marking && as3_gc_remembering) {
		minor_collect(false); /* the young blocks the marking left (mark): the live ones are given to it */
	}
#ifdef GC_POOL
	nursery_finish(); /* the young slots the last minor collection left: freed before the end of the marking */
#endif
	if (rescan) {
		scan_roots(); /* globals and locals are written without the barrier */
		rescan_end_slots();
		fresh_to_todo();
	}
	uint32_t e1 = now_ms();
	size_t w0 = cycleWork;
	drain(SIZE_MAX);
	as3_gc_lastEndWords = cycleWork - w0;
	as3_gc_lastEndMs[0] = e1 - e0;
	as3_gc_lastEndMs[1] = now_ms() - e1;
	if (as3_gc_verify && rescan) {
		verify_marks();
	}
#ifdef AS3_GC_PROBE
	probe_count(); /* (needs the index: before it goes below) */
#endif
	uint32_t t0 = cycleT0, tSorted = cycleSortedMs;
	{
		uint32_t keep = 0;
		for (uint32_t i = 0; i < weakCount; i++) {
			GcHeader *w = WEAK(i);
			if (!(w->flags & GC_MARK)) {
				continue; /* the cell itself dies */
			}
			uintptr_t *slot = (uintptr_t *)payload(w);
			if (*slot != 0 && *slot >= lowest && *slot < highest) {
				GcHeader *t = find(*slot);
				if (t != NULL && !(t->flags & GC_MARK)) {
					*slot = 0;
				}
			}
			WEAK(keep) = w;
			keep++;
		}
		weakCount = keep;
	}
	shown_forget(false);
	sortedCount = spareCount = 0;
	free(pageFirst);
	pageFirst = NULL;
	/* the big blocks minor collections freed during the marking: no index lists them now */
	EACH_BLOCK(&deadIndexed) {
		GcHeader *h = PIECE_BLOCK;
		if (deadCount == deadCap) {
			uint32_t cap = deadCap ? deadCap * 2 : 4096;
			GcHeader **grown = realloc(dead, cap * sizeof *grown);
			if (grown == NULL) {
				GIVE_BACK(h);
				continue;
			}
			dead = grown, deadCap = cap;
		}
		dead[deadCount++] = h;
	}
	list_clear(&deadIndexed);
	nursery_after_major();
	as3_gc_marking = false; /* from here, new blocks are not marked: the sweep below must not keep them... */
	uint32_t tMarked = now_ms();
	/* sweep (...it only looks at the blocks there now; the pool's new ones are in swept chunks) */
	size_t freed = 0, live = 0;
#ifdef GC_POOL
	/* the pool: swept lazily (sweep_step); the free lists are made again from the chunks */
	for (int k = 0; k < classCount; k++)
		freeList[k] = freeTail[k] = nurseryFree[k] = NULL;
	memset(sweepFreeSlots, 0, sizeof sweepFreeSlots);
	as3_gc_poolFreeBytes = 0;
	for (uint32_t ci = 0; ci < chunkCount; ci++)
		chunks[ci]->unswept = true, chunks[ci]->first = NULL;
	sweepCursor = 0;
#endif
	for (uint32_t i = 0; i < blockCount;) {
		GcHeader *h = BLOCK(i);
		if (big_of(h)->magic != GC_LIVE) {
			broken_head(i); /* (the last block is at place i now) */
			continue;
		}
		if (h->flags & GC_MARK) {
			h->flags &= ~GC_MARK;
			live += h->size;
			i++;
			continue;
		}
		if (big_of(h)->finalize != NULL) {
			inFinalizer = true;
			big_of(h)->finalize(payload(h));
			inFinalizer = false;
		}
		freed += h->size;
		big_of(h)->magic = GC_DEAD;
		unlist(h); /* the last block moves to place i: look at it next */
		if (deadCount == deadCap) {
			uint32_t cap = deadCap ? deadCap * 2 : 4096;
			GcHeader **grown = realloc(dead, cap * sizeof *grown);
			if (grown == NULL) {
				GIVE_BACK(h); /* no room to wait: now */
				continue;
			}
			dead = grown, deadCap = cap;
		}
		dead[deadCount++] = h;
	}
#ifdef AS3_ALLOC_STATS
#ifdef GC_POOL
	finish_sweep();
#endif
	as3_alloc_live_reset();
	for (uint32_t i = 0; i < blockCount; i++)
		as3_alloc_live_add(BLOCK(i)->site, BLOCK(i)->size);
#ifdef GC_POOL
	for (uint32_t ci = 0; ci < chunkCount; ci++)
		for (uint32_t i = 0; i < chunks[ci]->slots; i++) {
			GcHeader *h = (GcHeader *)(chunks[ci]->data + (size_t)i * chunks[ci]->slot);
			if (h->flags & GC_SLOT_LIVE) {
				as3_alloc_live_add(h->site, h->size);
			}
		}
#endif
#endif
#ifdef GC_POOL
	/* the pool's dead are counted when they are swept: estimated here from what was marked */
	{
		size_t before = (size_t)as3_gc_lastLiveKB * 1024u + as3_gc_sinceLast;
		live = markedBytes;
		freed = before > live ? before - live : 0;
	}
#endif
	as3_gc_sinceLast = 0;
	as3_gc_runs++;
	as3_str_epoch++;
	as3_gc_lastFreedKB = (uint32_t)(freed / 1024);
	/* A productive full cycle supersedes the old forced result. Otherwise
	   sinceLast resets while forcedPoor survives across scenes, so the
	   next failed request can run all three urgent packing batches even
	   during marking, when drop_block cannot release a single sheet. */
	if (as3_gc_lastFreedKB >= FORCED_LITTLE_KB) {
		forcedPoor = false;
	}
	as3_gc_lastLiveKB = (uint32_t)(live / 1024);
	uint32_t floatKB = rescan ? (uint32_t)((oldMade - cycleOldAt) / 1024) : 0;
	as3_gc_lastFloatKB = floatKB;
	paceLiveKB = as3_gc_lastLiveKB > floatKB ? as3_gc_lastLiveKB - floatKB : 0;
	lastCycleWork = cycleWork;
	if (rescan) {
		/* incremental: the pauses (the longest is lastMs): its beginning, the steps (all of them), its end */
		uint32_t endMs = now_ms() - cycleStepsMs; /* (cycleStepsMs: the end's own start, set by the caller) */
		as3_gc_lastEndMs[2] = endMs - as3_gc_lastEndMs[0] - as3_gc_lastEndMs[1];
		as3_gc_lastPartMs[0] = cycleBeginMs;
		as3_gc_lastPartMs[1] = cycleStepMaxMs;
		as3_gc_lastMarkFrames = cycleSteps;
		as3_gc_lastMarkMs = cycleBeginMs + cycleStepSumMs + endMs;
		as3_gc_lastMarkWords = cycleWork;
		as3_gc_lastPartMs[2] = endMs;
		as3_gc_lastMs = cycleBeginMs > endMs ? cycleBeginMs : endMs;
		if (cycleStepMaxMs > as3_gc_lastMs) {
			as3_gc_lastMs = cycleStepMaxMs;
		}
	} else {
		as3_gc_lastMs = now_ms() - t0;
		as3_gc_lastPartMs[0] = tSorted - t0;
		as3_gc_lastPartMs[1] = tMarked - tSorted;
		as3_gc_lastPartMs[2] = now_ms() - tMarked;
	}
}

/* AS3_GC_VERIFY: after an incremental marking, a full one from the roots with its own bit. A block it
   reaches that the incremental one did not mark would be freed while in use: a pointer was stored without
   the barrier. Reported with the block that points to it (where the store was), then the program stops. */
static void verify_marks(void)
{
	size_t savedBytes = markedBytes;
	markBit = GC_VMARK;
	missedCount = 0;
	missedChild = missedParent = NULL;
	scan_roots();
	while (todo_more())
		scan_block(todo[--todoCount]);
	markBit = GC_MARK;
	markedBytes = savedBytes;
	for (uint32_t i = 0; i < blockCount; i++)
		BLOCK(i)->flags &= ~GC_VMARK;
#ifdef GC_POOL
	for (uint32_t ci = 0; ci < chunkCount; ci++)
		for (uint32_t i = 0; i < chunks[ci]->slots; i++)
			((GcHeader *)(chunks[ci]->data + (size_t)i * chunks[ci]->slot))->flags &= ~GC_VMARK;
#endif
	if (missedCount > 0) {
		char line[600], a[96], b[96], where[160] = "";
		if (missedParent != NULL) {
			/* the word of the parent that points into the child, and the field there (reflection), if any */
			uintptr_t lo = (uintptr_t)payload(missedChild), hi = lo + missedChild->size + (missedChild->size == 0);
			const uintptr_t *w = (const uintptr_t *)payload(missedParent);
			for (size_t k = 0; k < missedParent->size / sizeof(uintptr_t); k++) {
				uintptr_t v = w[k];
#if UINTPTR_MAX > 0xFFFFFFFFu
				if (ANYBOX_IS_PTR((uint64_t)v >> 47)) {
					v &= ((uintptr_t)1 << 47) - 1;
				}
#endif
				if (v < lo || v >= hi) {
					continue;
				}
				size_t off = k * sizeof(uintptr_t);
				const char *field = NULL;
				const As3Class *matched = NULL;
				if (missedParent->size >= sizeof(void *)) {
					const void *klass = *(const void *const *)payload(missedParent);
					for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL; ci++) {
						if (ci->klass == klass) {
							matched = ci->klass;
							break;
						}
					}
				}
				for (const As3Class *k2 = matched; k2 != NULL && field == NULL; k2 = k2->super) {
					for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL && field == NULL; ci++) {
						if (ci->klass == k2) {
							for (uint32_t f = 0; f < ci->fieldCount; f++) {
								if (ci->fields[f].address == NULL && ci->fields[f].offset == off) {
									field = ci->fields[f].name;
								}
							}
						}
					}
				}
				snprintf(where, sizeof where, ", at offset %u%s%s", (unsigned)off, field ? ": field " : "", field ? field : "");
				break;
			}
		}
		snprintf(line, sizeof line, "GC VERIFY: %lu live blocks were not marked by the incremental marking (a store "
			"without the write barrier, as3.h AS3_WB): the first, %s, is pointed to by %s%s", (unsigned long)missedCount,
			block_name(missedChild, a, sizeof a), missedParent ? block_name(missedParent, b, sizeof b) : "a global or the stack",
			where);
		report(line);
		abort();
	}
}

/* ---- the NURSERY (2026-11-27) ------------------------------------------------------------------
   Most blocks die young: a game makes ~120 KB of them a frame (Snailiad: Flixel's collision tree) and keeps
   ~1 KB; a collection marked the whole old heap again for them every ~138 frames, ~7.5 ms of every frame
   (Azahar). A MINOR collection marks only the young blocks, from the roots, the old blocks written since
   the last one, and the blocks the runtime made since then; the young ones it does not reach are freed,
   those it reaches become old (nothing moves: the collector is conservative). A major collection (the one
   above) runs as before when the old heap has grown; while it marks there is no minor collection, and at
   its end every young block is old.
   YOUNG are the blocks made with AS3_GC_NEW (as3.h as3_alloc_obj: the objects and closure scopes of
   translated code, whose every store goes through AS3_STORE_WB / AS3_STORE_WB_ANY / a list's put, which
   note the written place: the STORE BUFFER). Every other block the runtime makes is old at once, and is
   scanned whole by the next minor collection (FRESH OLD): the runtime's C code fills its new blocks without
   the barrier (a closure's `this`, a list's copied items). A store into an OLDER runtime block without the
   barrier would lose a young block: AS3_GC_VERIFY checks every minor collection with a full marking. */
bool as3_gc_nursery;            /* as3.h: the platform turns it on */
bool as3_gc_noPageIndex;        /* as3.h: a test of find() without the page index (its malloc failed) */
size_t as3_gc_tableMost;       /* as3.h: tests: the largest piece of memory a collector's list gets */
size_t as3_gc_poolMost;        /* as3.h: tests: the largest piece malloc has for the pool */
bool as3_gc_failTables;         /* as3.h: tests: the weak cell list and the finalizer table cannot grow */
bool as3_gc_tablesNeedReserve; /* as3.h: tests: the collector's tables cannot grow while a reserve is held */
bool as3_gc_remembering;        /* as3.h: nursery on and no major marking: stores are noted */
size_t as3_gc_nurseryBytes = (size_t)1u << 20; /* as3.h: a minor collection after this many young bytes */
uint32_t as3_gc_minorStress; /* as3.h: tests */
uint32_t as3_gc_minors, as3_gc_lastMinorMs, as3_gc_lastMinorKeptKB, as3_gc_lastMinorFreedKB;
uint64_t (*as3_gc_now_us)(void);    /* as3.h: the platform's clock in microseconds (may stay NULL) */
uint64_t as3_gc_minorPartUs[9];     /* as3.h: summed over the minor collections since the platform cleared it */
uint32_t as3_gc_minorCardKB;        /* as3.h: scanned in cards, in all */
uint64_t as3_gc_madeBytes[6];       /* as3.h: made, by kind (the platform clears it) */
uint32_t as3_gc_lastNurseryChunks[5]; /* as3.h */
uint32_t as3_gc_minorPartN;         /* as3.h: ... how many */
static inline uint64_t now_us(void)
{
	return as3_gc_now_us ? as3_gc_now_us() : 0;
}
uint32_t as3_gc_lastMinorCounts[4]; /* as3.h: fresh runtime blocks, noted places, old blocks scanned, young blocks */
void **as3_gc_storeTop, **as3_gc_storeEnd; /* as3.h: the store buffer (written places), its end */
uintptr_t as3_gc_newStart, as3_gc_newSize;  /* as3.h: the young block made last */
#define STORE_CHUNK_CAP 2048u /* (8 KB: 64 KB in one piece was OUT OF MEMORY with 2 MB free in holes, Battle Panic, Azahar, 64 MB, 2026-12-24) */
typedef struct StoreChunk {
	struct StoreChunk *next;
	void **top;
	void *slots[STORE_CHUNK_CAP];
} StoreChunk;
static void **storeBase;
static StoreChunk *storeCur, *storeFull, *storeSpare;
static size_t storeFullCount;
static BlockList young, freshOld, remembered; /* young: the BIG young blocks (the small ones are in nursery chunks) */
static uint32_t youngSmall; /* young blocks in nursery chunks (runtime.log) */
static size_t youngSmallBytes;
static size_t youngBytes;
/* THE WORK OF A MINOR COLLECTION is the old blocks made and the places noted since the last one, whatever the young
   bytes: on the 3DS ~1 us a block and ~0.3 us a place, and ~4 ms for the globals and the rest. Pathfinding's path
   search left 20 000 blocks and 45 000 places per 1 MB of young ones: 38 ms, a lost picture or two every 1.4 s
   (2026-12-03). At this many units (a block is 3, a place 1; ~7 ms) the next safe point does it already. */
#define MINOR_WORK_MAX 22000u
static size_t minor_work(void)
{
	return (size_t)freshOld.count * 3u + storeFullCount + (size_t)(as3_gc_storeTop - storeBase);
}

static BlockList bigSince;
static void big_since_index(GcHeader *h)
{
	list_push(&bigSince, h);
}

/* the block that holds address v: the index (the major marking's, or the minor collection's own), else the big
   blocks made since the major marking's index */
static GcHeader *find_holder(uintptr_t v)
{
	GcHeader *h = v >= lowest && v < highest ? find(v) : NULL;
	if (h != NULL || !as3_gc_marking) {
		return h;
	}
	EACH_BLOCK(&bigSince) {
		GcHeader *b = PIECE_BLOCK;
		uintptr_t start = (uintptr_t)payload(b);
		if (v >= start && v < start + b->size) {
			return b;
		}
	}
	return NULL;
}

/* into freshOld; a pool block once (until the next minor collection at a safe point) */
static void fresh_push(GcHeader *h)
{
	if (!(h->flags & GC_FRESH)) {
		h->flags |= h->flags & GC_SMALL ? GC_FRESH : 0;
		list_push(&freshOld, h);
	}
}

/* the pool block at v, if there is one still, may be noted again */
static inline void untold(uintptr_t v, uint32_t flag)
{
#ifdef GC_POOL
	GcHeader *h = pool_find(v);
	if (h != NULL) {
		h->flags &= ~flag;
	}
#else
	(void)v, (void)flag;
#endif
}

/* young: AS3_GC_NEW, a pool block, or a big one made while no major marking goes on (in the index the next minor
   collection builds, or in the marking's if one begins) */
static inline void nursery_note(GcHeader *h, unsigned flags)
{
	if (flags & AS3_GC_NEW) {
		h->flags |= GC_YOUNG;
		youngBytes += h->size;
		as3_gc_newStart = (uintptr_t)payload(h);
		as3_gc_newSize = h->size;
		if (h->flags & GC_SMALL) {
			youngSmall++, youngSmallBytes += h->size;
		} else {
			list_push(&young, h);
		}
	} else if (!(flags & (AS3_GC_ATOMIC | AS3_GC_WEAK))) {
		fresh_push(h);
	}
}

/* as3_gc_grow moved a big block (realloc): the lists point to its new place, and it is scanned by the next
   minor collection (the written places noted in it are gone) */
static void nursery_moved(GcHeader *from, GcHeader *to)
{
	/* every entry: a block is in freshOld once per as3_gc_remember_block. Only the first was changed, and the
	   next minor collection read the freed old place through the others (code scan KS-50, @gc_grow_twice) */
	bool found = list_replace(&young, from, to);
	found = list_replace(&freshOld, from, to) || found;
	if (!found && !(to->flags & AS3_GC_ATOMIC) && as3_gc_remembering) {
		fresh_push(to);
	}
}

/* as3_gc_drop gives a big block back: out of the lists (a place noted in it is found in no block any more) */
static void nursery_forget(GcHeader *h)
{
	list_remove(&young, h);
	list_remove(&freshOld, h);
	if (as3_gc_newStart == (uintptr_t)payload(h)) {
		as3_gc_newSize = 0; /* another block may be made at this address */
	}
}

/* as3.h as3_gc_note_store: the place is noted unless it is in a young block of the pool (a big block, or no pool:
   noted; the minor collection finds the block) */
void as3_gc_store_full(void);
void as3_gc_note_place(const void *slot)
{
#ifdef GC_POOL
	GcHeader *h = pool_find((uintptr_t)slot);
	if (h != NULL) {
		if (h->flags & (GC_YOUNG | GC_NOTED | GC_FRESH)) {
			return;
		}
		h->flags |= GC_NOTED;
	}
#endif
	if (as3_gc_storeTop == as3_gc_storeEnd) {
		as3_gc_store_full();
	}
	*as3_gc_storeTop++ = (void *)slot;
}

/* the store buffer is full: chain a fresh 64 KB chunk (avoids large contiguous realloc failures
   on a fragmented arena; a minor collection empties and recycles the chunks at the next safe point) */
void as3_gc_store_full(void)
{
	if (storeCur != NULL) {
		storeCur->top = as3_gc_storeTop;
		storeFullCount += (size_t)(as3_gc_storeTop - storeCur->slots);
		storeCur->next = storeFull;
		storeFull = storeCur;
	}
	StoreChunk *c = storeSpare;
	if (c != NULL) {
		storeSpare = c->next;
	} else {
		c = gc_table_grow(NULL, sizeof *c, "store list");
	}
	c->next = NULL;
	c->top = c->slots;
	storeCur = c;
	storeBase = c->slots;
	as3_gc_storeTop = c->slots;
	as3_gc_storeEnd = c->slots + STORE_CHUNK_CAP;
}

/* as3.h: a block written without the barrier (C code): scanned whole by the next minor collection */
void as3_gc_remember_block(const void *p)
{
	if (as3_gc_remembering && p != NULL) {
		fresh_push(header_of(p));
	}
}

/* safePoint: between frames. Inside the program (tests' as3_gc_minorStress) the runtime blocks made since the
   last safe point stay FRESH: the C function that made one may still be filling it without the barrier */
static void nursery_clear(bool safePoint)
{
	list_clear(&young);
	youngSmall = 0;
	youngSmallBytes = 0;
	if (safePoint) {
		EACH_BLOCK(&freshOld) {
			untold((uintptr_t)payload(PIECE_BLOCK), GC_FRESH);
		}
		list_clear(&freshOld);
	}
	for (StoreChunk *c = storeFull; c != NULL; ) {
		StoreChunk *next = c->next;
		for (void **at = c->slots; at < c->top; at++) {
			untold((uintptr_t)*at, GC_NOTED);
		}
		c->next = storeSpare;
		storeSpare = c;
		c = next;
	}
	storeFull = NULL;
	storeFullCount = 0;
	for (void **at = storeBase; at < as3_gc_storeTop; at++) {
		untold((uintptr_t)*at, GC_NOTED);
	}
	/* Keep at most 2 spare chunks to avoid hoarding memory after a spike. */
	int kept = 0;
	StoreChunk **pp = &storeSpare;
	while (*pp != NULL) {
		if (kept < 2) {
			kept++;
			pp = &(*pp)->next;
		} else {
			StoreChunk *drop = *pp;
			*pp = drop->next;
			free(drop);
		}
	}
	as3_gc_newSize = 0; /* the young block made last is old now */
	youngBytes = 0;
	as3_gc_storeTop = storeBase;
}

static void nursery_after_major(void)
{
	/* the young blocks: old now. The marking traced them like any block (stores into old blocks go through its
	   barrier, the stack and the globals are scanned again at its end), so an unmarked one is dead and is swept
	   by it */
	EACH_BLOCK(&young) {
		PIECE_BLOCK->flags &= ~GC_YOUNG;
	}
#ifdef GC_POOL
	for (uint32_t ci = 0; ci < chunkCount; ci++)
		if (chunks[ci]->nursery) {
			for (uint32_t i = 0; i < chunks[ci]->slots; i++)
				((GcHeader *)(chunks[ci]->data + (size_t)i * chunks[ci]->slot))->flags &= ~GC_YOUNG;
		}
#endif
	nursery_clear(true);
	list_clear(&youngFinal); /* old now: their finalizers run when a major collection sweeps them */
	list_clear(&bigSince);
	as3_gc_remembering = as3_gc_nursery && as3_gc_enabled; /* the blocks made from now on are young again */
}

static bool is_live_block(GcHeader *h)
{
#ifdef GC_POOL
	if (h->flags & GC_SMALL) {
		return (h->flags & GC_SLOT_LIVE) != 0;
	}
#endif
	return big_of(h)->magic == GC_LIVE;
}

/* an old block that may point to young ones: scanned (once a minor collection) */
static void remember_scan(GcHeader *h)
{
	if (h->flags & (GC_YOUNG | GC_REMEMBERED | (uint32_t)AS3_GC_ATOMIC | AS3_GC_WEAK)) {
		return;
	}
	h->flags |= GC_REMEMBERED;
	list_push(&remembered, h);
	scan_block(h);
}

/* CARDS: a noted place in a big block (from CARD_MIN bytes) scans only the CARD bytes around it, not the whole
   block: one store into Snailiad's 2 MB world map scanned all of it, 15-29 ms of a minor collection (Azahar,
   2026-11-27). C code that moves values inside a block (List_shift, splice...) gives the block to
   as3_gc_remember_block: a value stored this time may have left its card. */
#define CARD 256u
#define CARD_MIN 1024u
static uint64_t cardBytes; /* scanned in cards (runtime.log) */
static void remember_card(GcHeader *h, uintptr_t place, uintptr_t *lo, uintptr_t *hi)
{
	if (h->flags & (GC_YOUNG | GC_REMEMBERED | (uint32_t)AS3_GC_ATOMIC | AS3_GC_WEAK)) {
		return; /* young (the minor collection scans it if it lives), scanned whole already, no pointers */
	}
	size_t off = (size_t)(place - (uintptr_t)payload(h)) & ~(size_t)(CARD - 1);
	size_t n = h->size - off < CARD ? h->size - off : CARD;
	*lo = (uintptr_t)payload(h) + off, *hi = *lo + n; /* inside this block only */
	scanning = h;
	if (h->flags & AS3_GC_ANYS) {
		scan_anys(payload(h) + off, n);
	} else if (h->flags & AS3_GC_OBJ) {
		scan_obj(h);
		*lo = (uintptr_t)payload(h), *hi = *lo + h->size;
	} else {
		scan(payload(h) + off, payload(h) + off + n);
	}
	scanning = NULL;
	cardBytes += n;
}

/* THE RANGES SCANNED IN THIS MINOR COLLECTION, by the 64 bytes a place is in (the last one there): a place in one needs
   nothing more. A game that writes several lists in turn (Papervision3D: a face goes into the render list, its path and
   its points) went back to the same few cards for every store (Big Pixel Racing, Azahar 2026-12-22) */
#define RANGE_SHIFT 6
#define RANGE_SLOTS 1024u
static AS3_PLAIN struct {
	uintptr_t lo, hi;
} rangeDone[RANGE_SLOTS];

static void remember_places(void **at, void **end)
{
	for (; at < end; at++) {
		uintptr_t place = (uintptr_t)*at;
		uint32_t slot = (uint32_t)(place >> RANGE_SHIFT) & (RANGE_SLOTS - 1);
		if (place - rangeDone[slot].lo < rangeDone[slot].hi - rangeDone[slot].lo) {
			continue;
		}
		GcHeader *h = find_holder(place); /* NULL: a global or a local (scanned as a root) */
		if (h == NULL) {
			continue;
		}
		uintptr_t lo = (uintptr_t)payload(h), hi = lo + h->size;
		if (!(h->flags & GC_SMALL) && h->size >= CARD_MIN) {
			remember_card(h, place, &lo, &hi);
		} else {
			remember_scan(h); /* whole: the other places in it need no search (an object's fields, a short list) */
		}
		/* a large range (a block with nothing to scan) is noted where the place is only */
		uintptr_t from = hi - lo <= CARD_MIN ? lo : place, to = hi - lo <= CARD_MIN ? hi : place + 1;
		for (uintptr_t line = from >> RANGE_SHIFT; line <= (to - 1) >> RANGE_SHIFT; line++) {
			rangeDone[line & (RANGE_SLOTS - 1)].lo = lo;
			rangeDone[line & (RANGE_SLOTS - 1)].hi = hi;
		}
	}
}

/* AS3_GC_VERIFY: after a minor collection's marking, a full one from the GLOBALS (not the stack: it holds
   stale words of other calls, which reach dead blocks). A young block it reaches from a block that the minor
   collection did not keep would be freed while in use: a store not noted (a C store without the barrier
   into an older runtime block). Reported with the block that points to it, then the program stops. */
static void verify_minor(void)
{
	size_t savedBytes = markedBytes;
	markBit = GC_VMARK;
	minorVerify = true;
	missedCount = 0;
	missedChild = missedParent = NULL;
	scan_globals();
	while (todo_more())
		scan_block(todo[--todoCount]);
	minorVerify = false;
	markBit = GC_MARK;
	markedBytes = savedBytes;
	for (uint32_t i = 0; i < blockCount; i++)
		BLOCK(i)->flags &= ~GC_VMARK;
#ifdef GC_POOL
	for (uint32_t ci = 0; ci < chunkCount; ci++)
		for (uint32_t i = 0; i < chunks[ci]->slots; i++)
			((GcHeader *)(chunks[ci]->data + (size_t)i * chunks[ci]->slot))->flags &= ~GC_VMARK;
#endif
	if (missedCount > 0) {
		char line[600], a[96], b[96];
		snprintf(line, sizeof line, "GC VERIFY (minor): %lu live young blocks were not kept by the minor collection (a store "
			"not noted: C code without the barrier, as3.h as3_gc_remember_block): the first, %s, is pointed to by %s",
			(unsigned long)missedCount, block_name(missedChild, a, sizeof a), missedParent ? block_name(missedParent, b, sizeof b) : "a global");
		report(line);
		abort();
	}
}

static GcHeader **minorTodo;
static uint32_t minorTodoCap;

#ifdef GC_POOL
static bool nsMarking, nsMarkedDead; /* nursery_sweep_chunk: a major marking goes on; it had reached a dead one */
static size_t nsKept, nsFreed;

/* a nursery chunk, slot by slot: the young ones the minor collection did not reach are freed (GC_MINOR: reached;
   after a lazy minor collection none is, its survivors are old already); the free slots are chained again */
static void nursery_sweep_chunk(Chunk *c)
{
	if (c->minorLazy) {
		c->minorLazy = false;
		nurseryLazy--;
	}
	/* No block was made in it since its last sweep: the first slot of its chain would have been the first taken. The chain is
	   as it was, only what follows it is another one. A third of Kingdom's nursery, gone through slot by slot for nothing
	   (2026-12-17) */
	if (c->first != NULL && !(c->first->flags & GC_SLOT_LIVE)) {
		*(GcHeader **)payload(c->last) = nurseryFree[c->cls];
		nurseryFree[c->cls] = c->first;
		as3_gc_lastNurseryChunks[2] += c->used == 0;
		as3_gc_lastNurseryChunks[4]++;
		return;
	}
	c->first = NULL;
	uint32_t used = 0;
	GcHeader *first = NULL, *last = NULL;
	char *at = c->data;
	for (uint32_t i = 0; i < c->slots; i++, at += c->slot) {
		GcHeader *h = (GcHeader *)at;
		uint32_t f = h->flags;
		if (f & GC_SLOT_LIVE) {
			if (!(f & GC_YOUNG)) { /* old: one that lived through an earlier collection */
				used++;
				continue;
			}
			if (f & GC_MINOR) {
				h->flags = f & ~(GC_MINOR | GC_YOUNG);
				if (nsMarking && !(f & GC_MARK)) {
					born(h); /* old now: the major marking must scan it too */
				}
				nsKept += h->size;
				used++;
				continue;
			}
			if (f & GC_MARK) { /* reached by the major marking earlier: out of its lists (minor_collect) */
				nsMarkedDead = true;
				markedBytes -= markedBytes > h->size ? h->size : markedBytes;
			}
			if (f & GC_FINAL) {
				void (*fin)(void *) = final_take(payload(h));
				h->flags &= ~GC_FINAL;
				if (fin != NULL) {
					fin(payload(h));
				}
			}
			nsFreed += h->size;
			h->flags &= ~(GC_SLOT_LIVE | GC_FINAL | GC_MARK | GC_YOUNG | (uint32_t)AS3_GC_ATOMIC | AS3_GC_ANYS | AS3_GC_WEAK | AS3_GC_OBJ);
			poolLive--;
			as3_gc_poolFreeBytes += c->slot;
		}
		/* chained: the link of the last one is written after the loop (no NULL first, then the next one's place) */
		if (last != NULL) {
			*(GcHeader **)payload(last) = h;
		} else {
			first = h;
		}
		last = h;
	}
	c->used = used;
	bool old = used * 2u > c->slots; /* more than half old: an ordinary chunk from now on */
	as3_gc_lastNurseryChunks[2] += used == 0;
	as3_gc_lastNurseryChunks[3] += old;
	if (old) {
		c->nursery = false;
	}
	if (last == NULL) {
		return;
	}
	if (old) {
		if (freeList[c->cls] == NULL) {
			freeTail[c->cls] = last;
		}
		*(GcHeader **)payload(last) = freeList[c->cls];
		freeList[c->cls] = first;
	} else {
		*(GcHeader **)payload(last) = nurseryFree[c->cls];
		nurseryFree[c->cls] = first;
		c->first = first, c->last = last;
	}
}

/* up to `most` of the chunks the last minor collection left (each safe point) */
static void nursery_sweep_step(uint32_t most)
{
	nsMarking = false;
	nsMarkedDead = false;
	for (uint32_t ci = 0; nurseryLazy > 0 && most > 0 && ci < chunkCount; ci++)
		if (chunks[ci]->minorLazy) {
			nursery_sweep_chunk(chunks[ci]);
			most--;
		}
	if (nsMarkedDead) { /* young blocks a major marking had reached (before the minor collection) and that died */
		work_drop_dead();
		if (partBlock != NULL && !is_live_block(partBlock)) {
			partBlock = NULL;
		}
	}
}

static void nursery_sweep_cls(int cls)
{
	nsMarking = false;
	nsMarkedDead = false;
	for (uint32_t i = 0; nurseryFree[cls] == NULL && nurseryLazy > 0 && i < chunkCount; i++) {
		if (chunks[i]->minorLazy && chunks[i]->cls == (uint8_t)cls) {
			nursery_sweep_chunk(chunks[i]);
		}
	}
	if (nsMarkedDead) {
		work_drop_dead();
		if (partBlock != NULL && !is_live_block(partBlock)) {
			partBlock = NULL;
		}
	}
}

static void nursery_finish(void)
{
	if (nurseryLazy > 0) {
		nursery_sweep_step(UINT32_MAX);
	}
}
#endif

/* the incremental marking's list of blocks made during it (defined below, with born) */
static GcHeader **fresh;
static uint32_t freshCount, freshCap;

/* the entries of a list whose block is still live */
static uint32_t drop_dead(GcHeader **list, uint32_t n)
{
	uint32_t keep = 0;
	for (uint32_t i = 0; i < n; i++)
		if (is_live_block(list[i])) {
			list[keep++] = list[i];
		}
	return keep;
}

/* the freed blocks out of the marking's work */
static void work_drop_dead(void)
{
	todoCount = drop_dead(todo, todoCount);
	freshCount = drop_dead(fresh, freshCount);
	for (WorkPiece *p = todoAside; p != NULL; p = p->next)
		p->n = drop_dead(p->h, p->n);
	for (WorkPiece *p = freshAside; p != NULL; p = p->next)
		p->n = drop_dead(p->h, p->n);
}

static void minor_collect(bool safePoint)
{
	if (inFinalizer) { /* a finalizer may allocate; it must not collect again (the sweep is running) */
		return;
	}
	uint32_t t0 = now_ms();
	uint64_t u0 = now_us(), u1;
	bool marking = as3_gc_marking; /* a major marking goes on: its index and its lists are kept */
	as3_gc_lastMinorCounts[0] = freshOld.count;
	as3_gc_lastMinorCounts[1] = (uint32_t)(storeFullCount + (size_t)(as3_gc_storeTop - storeBase));
	as3_gc_lastMinorCounts[3] = young.count + youngSmall;
	if (!marking) {
#ifdef GC_POOL
		/* the nursery chunks the last major collection left unswept: their dead go first (their live old blocks
		   are marked, the dead ones not: the lazy sweep below could not tell them from what lives). The ordinary
		   chunks go on being swept a part a frame (sweep_step): the minor collection does not look at them */
		for (uint32_t ci = 0; sweepCursor != UINT32_MAX && ci < chunkCount; ci++)
			if (chunks[ci]->unswept && chunks[ci]->nursery && sweep_chunk(ci)) {
				ci--; /* the chunk went back: another one is at this place now */
			}
#endif
		build_index();
	}
	size_t savedWork = cycleWork;
	/* the major marking's work list and its block in slices are put aside: a minor collection has its own */
	GcHeader **majorTodo = todo, *majorPart = partBlock;
	uint32_t majorTodoCount = todoCount, majorTodoCap = todoCap;
	WorkPiece *majorAside = todoAside;
	const bool majorLost = todoLost;
	todoAside = NULL;
	todoLost = false;
	size_t majorPartOff = partOff;
	todo = minorTodo, todoCap = minorTodoCap, todoCount = 0;
	partBlock = NULL;
	minorMode = true;
	markBit = GC_MINOR;
	list_clear(&remembered);
#define MINOR_PART(i) (u1 = now_us(), as3_gc_minorPartUs[i] += u1 - u0, u0 = u1)
	MINOR_PART(0); /* the index */
	scan_globals();
	MINOR_PART(1);
	scan_stack();
	rescan_end_slots(); /* engine arrays written without the barrier (the GPU's commands) */
	MINOR_PART(2);
	EACH_BLOCK(&freshOld) {
		if (is_live_block(PIECE_BLOCK)) {
			remember_scan(PIECE_BLOCK);
		}
	}
	MINOR_PART(3);
	for (StoreChunk *c = storeFull; c != NULL; c = c->next) {
		remember_places(c->slots, c->top);
	}
	remember_places(storeBase, as3_gc_storeTop);
	memset(rangeDone, 0, sizeof rangeDone); /* a global: the addresses left in it would keep dead blocks alive (scan_globals) */
	MINOR_PART(4);
	as3_gc_lastMinorCounts[2] = remembered.count;
	drain(SIZE_MAX);
	minorMode = false;
	markBit = GC_MARK;
	MINOR_PART(5);
	/* the weak cells whose young block dies; a young weak cell that dies goes */
	{
		uint32_t keep = 0;
		for (uint32_t i = 0; i < weakCount; i++) {
			GcHeader *w = WEAK(i);
			if ((w->flags & GC_YOUNG) && !(w->flags & GC_MINOR)) {
				continue;
			}
			uintptr_t *slot = (uintptr_t *)payload(w);
			if (*slot != 0 && *slot >= lowest && *slot < highest) {
				GcHeader *t = find(*slot);
				if (t != NULL && (t->flags & GC_YOUNG) && !(t->flags & GC_MINOR)) {
					*slot = 0;
				}
			}
			WEAK(keep) = w;
			keep++;
		}
		weakCount = keep;
	}
	shown_forget(true);
	MINOR_PART(6);
	if (as3_gc_verify) {
		verify_minor();
	}
	/* the finalizers of the young blocks that die, now (see youngFinal) */
	EACH_BLOCK(&youngFinal) {
		GcHeader *h = PIECE_BLOCK;
		uint32_t f = h->flags;
		if ((f & (GC_SLOT_LIVE | GC_YOUNG | GC_FINAL)) == (GC_SLOT_LIVE | GC_YOUNG | GC_FINAL) && !(f & GC_MINOR)) {
			void (*fin)(void *) = final_take(payload(h));
			h->flags &= ~GC_FINAL;
			if (fin != NULL) {
				inFinalizer = true;
				fin(payload(h));
				inFinalizer = false;
			}
		}
	}
	list_clear(&youngFinal);
	size_t kept = 0, freed = 0;
	bool markedDead = false;
	EACH_BLOCK(&young) {
		GcHeader *h = PIECE_BLOCK;
		if (h->flags & GC_MINOR) {
			h->flags &= ~(GC_MINOR | GC_YOUNG);
			if (marking && !(h->flags & GC_MARK)) {
				born(h); /* old now: the major marking must scan it too (it may point to blocks not marked yet) */
			}
			kept += h->size;
			continue;
		}
		/* dead, even if the major marking reached it earlier (it was alive then): it goes out of the marking's
		   lists below. The minor collection sees every young block that lives: stores into old blocks are noted */
		if (h->flags & GC_MARK) {
			markedDead = true;
			markedBytes -= markedBytes > h->size ? h->size : markedBytes;
			h->flags &= ~GC_MARK;
		}
		freed += h->size;
#ifdef GC_POOL
		if (h->flags & GC_SMALL) {
			if (h->flags & GC_FINAL) {
				void (*fin)(void *) = final_take(payload(h));
				h->flags &= ~GC_FINAL;
				if (fin != NULL) {
					inFinalizer = true;
					fin(payload(h));
					inFinalizer = false;
				}
			}
			pool_free(h);
			continue;
		}
#endif
		if (big_of(h)->finalize != NULL) {
			inFinalizer = true;
			big_of(h)->finalize(payload(h));
			inFinalizer = false;
		}
		big_of(h)->magic = GC_DEAD;
		unlist(h);
		if (marking) { /* in the major marking's index: kept until it ends */
			list_push(&deadIndexed, h);
			continue;
		}
		if (deadCount == deadCap) {
			uint32_t cap = deadCap ? deadCap * 2 : 4096;
			GcHeader **grown = realloc(dead, cap * sizeof *grown);
			if (grown == NULL) {
				GIVE_BACK(h);
				continue;
			}
			dead = grown, deadCap = cap;
		}
		dead[deadCount++] = h;
	}
#ifdef GC_POOL
	/* the nursery chunks, slot by slot: the young ones not reached are freed; the free slots are chained again */
	for (int k = 0; k < classCount; k++)
		nurseryFree[k] = NULL; /* made again from the chunks, now or by their lazy sweep */
	memset(as3_gc_lastNurseryChunks, 0, sizeof as3_gc_lastNurseryChunks);
	{
		/* only the survivors now (old); the chunks are swept over the next safe points (nursery_sweep_step):
		   a young slot there is dead (pool_find does not see it), and no new block is made there before. A
		   dead one that a major marking had reached is dropped from its lists when its chunk is swept */
		EACH_BLOCK(&survivors) {
			GcHeader *h = PIECE_BLOCK;
			uint32_t f = h->flags;
			h->flags = f & ~(GC_MINOR | GC_YOUNG);
			if (marking && !(f & GC_MARK)) {
				born(h); /* old now: the major marking must scan it too (it may point to blocks not marked yet) */
			}
			kept += h->size;
		}
		for (uint32_t ci = 0; ci < chunkCount; ci++)
			if (chunks[ci]->nursery) {
				if (!chunks[ci]->minorLazy) { /* (one the last minor collection left: its dead are dead still) */
					nurseryLazy++;
				}
				chunks[ci]->minorLazy = true;
				as3_gc_lastNurseryChunks[0]++;
				as3_gc_lastNurseryChunks[1] += chunks[ci]->slots;
			}
		size_t keptSmall = 0;
		EACH_BLOCK(&survivors) {
			keptSmall += PIECE_BLOCK->size;
		}
		freed += youngSmallBytes > keptSmall ? youngSmallBytes - keptSmall : 0;
	}
	list_clear(&survivors);
#endif
	oldMade += kept; /* the young it kept are old now */
	MINOR_PART(7);
	EACH_BLOCK(&remembered) {
		PIECE_BLOCK->flags &= ~GC_REMEMBERED;
	}
	list_clear(&remembered);
	nursery_clear(safePoint);
	minorTodo = todo, minorTodoCap = todoCap;
	todoAside = majorAside;
	todoLost = majorLost;
	todo = majorTodo, todoCap = majorTodoCap, todoCount = majorTodoCount;
	partBlock = majorPart, partOff = majorPartOff;
	if (markedDead) {
		/* the young blocks freed above that the major marking had reached: out of its work lists */
		work_drop_dead();
		if (partBlock != NULL && !is_live_block(partBlock)) {
			partBlock = NULL;
		}
	}
	if (!marking) {
		sortedCount = spareCount = 0;
		free(pageFirst);
		pageFirst = NULL;
	}
	cycleWork = savedWork;
	as3_gc_sinceLast = as3_gc_sinceLast > freed ? as3_gc_sinceLast - freed : 0;
	as3_str_epoch++;
	as3_gc_minors++;
	as3_gc_lastMinorKeptKB = (uint32_t)(kept / 1024);
	as3_gc_lastMinorFreedKB = (uint32_t)(freed / 1024);
	as3_gc_lastMinorMs = now_ms() - t0;
	MINOR_PART(8);
	as3_gc_minorCardKB = (uint32_t)(cardBytes / 1024);
	as3_gc_minorPartN++;
#undef MINOR_PART
}

/* as3.h: tests (as3rt.c NativeGc_frameEnd) */
void as3_gc_minor_at_safe_point(void)
{
	if (as3_gc_remembering) {
		minor_collect(true);
	}
}

bool as3_gc_tell;
static void collect_now(void);
void as3_gc_collect(void)
{
	const uint32_t runs = as3_gc_runs;
	const unsigned long since = (unsigned long)(as3_gc_sinceLast / 1024);
#ifdef PORT_FRAME_TRACE
	FT_START(ftSync, FT_SYNC_COLLECTION, 0, 0, 0, as3_gc_marking ? 1 : 0);
#endif
	collect_now();
#ifdef PORT_FRAME_TRACE
	FT_STOP(ftSync, as3_gc_runs != runs ? FT_OK : FT_CANCELLED, as3_gc_runs != runs ? as3_gc_lastFreedKB : 0);
#endif
	if (as3_gc_tell && as3_gc_runs != runs) {
		fprintf(stderr, "collection %lu at once: %s; %lu KB made since the last one, %lu KB freed, %lu KB live\n", (unsigned long)as3_gc_runs,
			as3_gc_cause, since, (unsigned long)as3_gc_lastFreedKB, (unsigned long)as3_gc_lastLiveKB);
	}
}
static void collect_now(void)
{
	if (inFinalizer) { /* a finalizer may allocate; it must not collect again (the sweep is running) */
		return;
	}
	if (as3_gc_marking) { /* an incremental marking in progress: finished now */
		cycleStepsMs = now_ms();
		mark_end(true);
		return;
	}
#ifdef GC_POOL
	if (!as3_gc_enabled || (blockCount == 0 && poolLive == 0)) {
		return;
	}
#else
	if (!as3_gc_enabled || blockCount == 0) {
		return;
	}
#endif
	mark_begin(false);
	drain(SIZE_MAX);
	mark_end(false);
}

/* the platform wants memory back soon (the GPU ran short of video memory: dead bitmaps hold textures). In
   pieces when the collection is incremental: begun now if none is going on, else it goes on (the whole at
   once was a 132-413 ms pause in Snailiad's play on the 3DS, 2026-11-22) */
bool as3_gc_asked;
void (*as3_gc_aside)(void);
void as3_gc_request(void)
{
	if (!as3_gc_incremental) {
		as3_gc_collect();
	} else if (!as3_gc_marking && as3_gc_enabled) {
		incremental_begin();
	}
}

/* an incremental collection begins: the index and the roots now, the blocks over the next frames */
static void incremental_begin(void)
{
	mark_begin(true);
	as3_gc_cause = ""; /* paced, unless something ends it at once */
	paceLastSince = as3_gc_sinceLast; /* as3_gc_safe_point counts what each frame allocates from here */
	paceLastOld = cycleOldAt = oldMade;
	as3_gc_lastBeginKB = (uint32_t)(as3_gc_sinceLast / 1024);
	cycleBeginMs = now_ms() - cycleT0;
	cycleStepMaxMs = 0;
	cycleSteps = cycleStepSumMs = 0;
}

/* The blocks made during the marking: marked (they live through this collection), and scanned only at the
   next safe point or at the end, not by a step inside the frame (the tests' as3_gc_stress): the C code that
   made one may not have filled it yet. Dict_sets makes its new keys array, then its values array, THEN copies
   the old keys in: a step at the second allocation scanned the keys still empty, and the copied strings were
   lost (blockscometh's [stress] check, AS3_GC_VERIFY). */
static GcHeader **fresh;
static uint32_t freshCount, freshCap;
static WorkPiece *freshAside;

static void born(GcHeader *h)
{
	h->flags |= GC_MARK;
	markedBytes += h->size;
	if (h->flags & (AS3_GC_ATOMIC | AS3_GC_WEAK)) {
		return;
	}
	if (freshCount == freshCap) {
		work_full(&fresh, &freshCount, &freshCap, 1024, &freshAside);
	}
	fresh[freshCount++] = h;
}

/* the fresh blocks into `todo`: now they may be scanned */
static void fresh_to_todo(void)
{
	todoLost = todoLost || freshLost;
	freshLost = false;
	while (freshAside != NULL) {
		WorkPiece *p = freshAside;
		freshAside = p->next;
		p->next = todoAside;
		todoAside = p;
	}
	if (freshCount == 0) {
		return;
	}
	/* the two lists change places when nothing is left to do (the usual case at a safe point: the step
	   before drained it), else one copy. One pointer at a time with a room check each was 8 % of
	   Snailiad's play in Azahar: Flixel's quad tree makes tens of thousands of blocks a frame */
	/* the order of `todo` does not matter (a mark stack): the shorter list is added to the longer one */
	if (freshCount > todoCount) {
		GcHeader **swap = todo;
		uint32_t swapCap = todoCap, swapCount = todoCount;
		todo = fresh, todoCap = freshCap, todoCount = freshCount;
		fresh = swap, freshCap = swapCap, freshCount = swapCount;
		if (freshCount == 0) {
			return;
		}
	}
	if ((uint64_t)todoCount + freshCount > todoCap) {
		put_aside(&todoAside, fresh, freshCount);
		freshCount = 0;
		return;
	}
	memcpy(todo + todoCount, fresh, (size_t)freshCount * sizeof *fresh);
	todoCount += freshCount;
	freshCount = 0;
}

/* a part of the marking; the end when nothing is left. safePoint: between frames (the fresh blocks may be
   scanned); else inside the program (tests) */
static void incremental_step(size_t budget, bool safePoint, uint32_t maxMs)
{
	uint32_t t = now_ms();
	if (safePoint) {
		fresh_to_todo();
	}
	/* the end may come inside the program too: the fresh blocks are scanned then, and whatever is still being
	   copied into one is also still where it came from (reached), and no marking goes on afterwards */
	drainDeadline = maxMs != 0 && as3_gc_now_ms != NULL ? (t + maxMs ? t + maxMs : 1) : 0;
	size_t w0 = cycleWork;
	bool done = drain(budget);
	drainDeadline = 0;
	uint32_t ms = now_ms() - t;
	if (ms > cycleStepMaxMs) {
		cycleStepMaxMs = ms;
	}
	if (safePoint) {
		cycleSteps++;
	}
	cycleStepSumMs += ms;
	if (ms >= 2 && cycleWork > w0) { /* the marking speed, for how early a collection must begin */
		uint32_t rate = (uint32_t)((cycleWork - w0) / ms);
		markRate = (markRate * 3u + (rate > 1000u ? rate : 1000u)) / 4u;
	}
	if (done) {
		cycleStepsMs = now_ms();
		mark_end(true);
	}
}

void as3_gc_test_marking(bool begin)
{
	if (begin) {
		if (!as3_gc_marking) {
			incremental_begin();
		}
	} else {
		while (as3_gc_marking)
			incremental_step(SIZE_MAX, true, 0);
	}
}

/* ---- diagnosis: why is an object still alive? ------------------------------------------------
   as3_gc_why_alive(&PlayState_class, out): counts the live objects of that class (blocks whose first
   word is the class pointer) and prints a chain of references from a root to the OLDEST of them:
   each step names the block (its class, or its source line with AS3_ALLOC_STATS) and the offset of
   the reference in it. Slow; for tests only. */
static const char *block_name(GcHeader *h, char *buf, size_t n)
{
	const void *first = h->size >= sizeof(void *) ? *(const void *const *)payload(h) : NULL;
	for (int i = 0; As3_classTable[i] != NULL; i++)
		if (As3_classTable[i] == first) {
			snprintf(buf, n, "%s object", As3_classTable[i]->name);
			return buf;
		}
	/* engine classes (FlxSound, FlxGroup...) are in the reflection table, the runtime's own below */
	const As3Class *known[] = {&As3List_class, &As3Dict_class, &As3Xml_class, &As3Closure_class, &As3Bytes_class};
	for (unsigned i = 0; i < sizeof known / sizeof known[0]; i++)
		if (known[i] == first) {
			snprintf(buf, n, "%s (runtime)", known[i]->name);
			return buf;
		}
	for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL; ci++)
		if (ci->klass == first) {
			snprintf(buf, n, "%s object", ci->klass->name);
			return buf;
		}
#ifdef AS3_ALLOC_STATS
	snprintf(buf, n, "block of %u bytes%s from %s", (unsigned)h->size, (h->flags & AS3_GC_ATOMIC) ? " (atomic)" : "",
		as3_alloc_site_name(h->site));
#else
	snprintf(buf, n, "block of %u bytes%s", (unsigned)h->size, (h->flags & AS3_GC_ATOMIC) ? " (atomic)" : "");
#endif
	return buf;
}

/* a block or root range that holds a word pointing into `target` */
NO_ASAN static bool refers(const char *start, const char *end, GcHeader *target, size_t *offset)
{
	uintptr_t lo = (uintptr_t)payload(target), hi = lo + target->size + (target->size == 0);
	const uintptr_t *w = (const uintptr_t *)(((uintptr_t)start + sizeof(uintptr_t) - 1) & ~(uintptr_t)(sizeof(uintptr_t) - 1));
	for (; (const char *)(w + 1) <= end; w++)
		if (*w >= lo && *w < hi) {
			*offset = (size_t)((const char *)w - start);
			return true;
		}
	return false;
}

/* every live block (tests only: why_alive) in a new malloc array */
static GcHeader **all_blocks(uint32_t *n)
{
#ifdef GC_POOL
	finish_sweep();
#endif
	uint32_t total = blockCount;
#ifdef GC_POOL
	total += poolLive;
#endif
	GcHeader **a = malloc(((size_t)total + 1) * sizeof *a);
	*n = 0;
	if (a == NULL) {
		return NULL;
	}
	for (uint32_t i = 0; i < blockCount; i++)
		a[(*n)++] = BLOCK(i);
#ifdef GC_POOL
	for (uint32_t ci = 0; ci < chunkCount; ci++)
		for (uint32_t i = 0; i < chunks[ci]->slots && *n < total; i++) {
			GcHeader *h = (GcHeader *)(chunks[ci]->data + (size_t)i * chunks[ci]->slot);
			if (h->flags & GC_SLOT_LIVE) {
				a[(*n)++] = h;
			}
		}
#endif
	return a;
}

/* diagnosis: fn(object, arg) for every live object of `klass` (after a collection) */
void as3_gc_each(const void *klass, void (*fn)(void *object, void *arg), void *arg)
{
	as3_gc_collect();
	uint32_t n = 0;
	GcHeader **all = all_blocks(&n);
	if (all == NULL) {
		return;
	}
	for (uint32_t i = 0; i < n; i++)
		if (all[i]->size >= sizeof(void *) && *(const void *const *)payload(all[i]) == klass) {
			fn(payload(all[i]), arg);
		}
	free(all);
}

/* diagnosis (tests only, slow): for every live object of `klass`, the kind of block that points to it
   (block_name), counted: a growing count names what holds a leak. One pass over every block. */
static int by_ptr(const void *a, const void *b)
{
	uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b;
	return x < y ? -1 : x > y;
}

void as3_gc_referrers(const void *klass, void *out)
{
	FILE *f = out ? (FILE *)out : stderr;
	as3_gc_collect();
	uint32_t allCount = 0;
	GcHeader **all = all_blocks(&allCount);
	if (all == NULL) {
		return;
	}
	uintptr_t *targets = malloc(((size_t)allCount + 1) * sizeof *targets);
	uint32_t nt = 0;
	for (uint32_t i = 0; i < allCount; i++)
		if (all[i]->size >= sizeof(void *) && *(const void *const *)payload(all[i]) == klass) {
			targets[nt++] = (uintptr_t)payload(all[i]);
		}
	qsort(targets, nt, sizeof *targets, by_ptr);
	struct { char name[96]; uint32_t n; } kinds[64];
	int nk = 0;
	for (uint32_t i = 0; i < allCount; i++) {
		GcHeader *h = all[i];
		if (h->flags & AS3_GC_ATOMIC) {
			continue;
		}
		const uintptr_t *w = (const uintptr_t *)payload(h);
		size_t words = h->size / sizeof(uintptr_t);
		for (size_t k = 0; k < words; k++) {
			uintptr_t v = w[k];
			if (bsearch(&v, targets, nt, sizeof *targets, by_ptr) == NULL) {
				continue;
			}
			char name[96];
			block_name(h, name, sizeof name);
			int j = 0;
			while (j < nk && strcmp(kinds[j].name, name) != 0)
				j++;
			if (j == nk && nk < 64) {
				snprintf(kinds[nk].name, sizeof kinds[nk].name, "%s", name);
				kinds[nk++].n = 0;
			}
			if (j < nk) {
				kinds[j].n++;
			}
		}
	}
	fprintf(f, "referrers of %lu live %s objects:\n", (unsigned long)nt, ((const As3Class *)klass)->name);
	for (int j = 0; j < nk; j++)
		fprintf(f, "  %6lu  %s\n", (unsigned long)kinds[j].n, kinds[j].name);
	free(targets);
	free(all);
}

/* the shortest chain from a root (a global, or the stack) to the newest live object of `klass`:
   breadth-first over every block. as3_gc_why_alive goes backwards from the object and can circle in a
   cycle (Canabalt: PlayState -> FlxLayer -> FlxArray -> FlxButton -> closure -> PlayState). */
/* runtime.log at an OUT OF MEMORY: which words point into the blocks of `least` bytes or more, the first few of each:
   a global (its address: the .elf names it), an object, the stack. "start" is a word with the block's own address,
   "inside" one that only falls somewhere in it: in a block of megabytes often no pointer at all, and it keeps the
   block only on the stack (only_inside). */
static int holder_note(const char *what, uintptr_t at, uintptr_t v, uintptr_t start, int said)
{
	enum { SAY = 4 };
	if (said < SAY) {
		char line[200];
		snprintf(line, sizeof line, "      %s %08lx holds %08lx (%s)", what, (unsigned long)at, (unsigned long)v,
			v == start ? "start" : "inside");
		report(line);
	}
	return said + 1;
}

/* The big blocks by the kind of block that points to them (the first one found), asked at OUT OF MEMORY: nothing is allocated here.
   Hack Slash Crawl had 28 MB of them, 17 MB of it its pictures: this line says whose the rest is. */
static struct OwnerRow { char name[48]; uint32_t count, bytes; } owners[48];
static AS3_PLAIN uint8_t ownerSeen[2048]; /* a bit a block */

static void owner_add(const char *name, uintptr_t v)
{
	uint32_t lo = 0, hi = blockCount;
	while (lo < hi) {
		uint32_t mid = (lo + hi) / 2;
		if ((uintptr_t)payload(BLOCK(mid)) <= v) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	if (lo-- == 0 || v - (uintptr_t)payload(BLOCK(lo)) >= BLOCK(lo)->size || lo >= sizeof ownerSeen * 8 || (ownerSeen[lo / 8] >> (lo % 8) & 1) != 0) {
		return;
	}
	ownerSeen[lo / 8] |= (uint8_t)(1u << (lo % 8));
	size_t k = 0;
	while (k + 1 < sizeof owners / sizeof *owners && owners[k].count > 0 && strncmp(owners[k].name, name, sizeof owners[k].name - 1) != 0) {
		k++;
	}
	if (owners[k].count == 0) {
		snprintf(owners[k].name, sizeof owners[k].name, "%s", name);
	}
	owners[k].count++, owners[k].bytes += BLOCK(lo)->size;
}

static void owner_words(GcHeader *h)
{
	if (h->flags & AS3_GC_ATOMIC) {
		return;
	}
	char name[96] = "";
	const uintptr_t *w = (const uintptr_t *)payload(h);
	const uintptr_t first = (uintptr_t)payload(BLOCK(0)), last = (uintptr_t)payload(BLOCK(blockCount - 1)) + BLOCK(blockCount - 1)->size;
	for (size_t k = 0; k < h->size / sizeof *w; k++) {
		if (w[k] >= first && w[k] < last && (w[k] < (uintptr_t)w || w[k] >= (uintptr_t)w + h->size)) { /* (not one into itself) */
			if (name[0] == 0) {
				block_name(h, name, sizeof name);
			}
			owner_add(name, w[k]);
		}
	}
}

static void big_owners(void)
{
	if (blockCount == 0) {
		return;
	}
	memset(owners, 0, sizeof owners);
	memset(ownerSeen, 0, sizeof ownerSeen);
	heap_sort(blockPiece, 0, blockCount);
	for (uint32_t b = 0; b < blockCount; b++) {
		big_of(BLOCK(b))->index = b;
	}
	for (uint32_t b = 0; b < blockCount; b++) {
		owner_words(BLOCK(b));
	}
#ifdef GC_POOL
	for (uint32_t ci = 0; ci < chunkCount; ci++) {
		for (uint32_t i = 0; i < chunks[ci]->slots; i++) {
			GcHeader *h = (GcHeader *)(chunks[ci]->data + (size_t)i * chunks[ci]->slot);
			if (h->flags & GC_SLOT_LIVE) {
				owner_words(h);
			}
		}
	}
#endif
	for (int r = 0; r < rootCount; r++) {
		const char *from = (const char *)(((uintptr_t)roots[r].start + sizeof(uintptr_t) - 1) & ~(uintptr_t)(sizeof(uintptr_t) - 1));
		for (const uintptr_t *w = (const uintptr_t *)from; (const char *)(w + 1) <= roots[r].end; w++) {
			owner_add("a global", *w);
		}
	}
	uint32_t others = 0, otherBytes = 0;
	for (uint32_t b = 0; b < blockCount; b++) {
		if (b >= sizeof ownerSeen * 8 || (ownerSeen[b / 8] >> (b % 8) & 1) == 0) {
			others++, otherBytes += BLOCK(b)->size;
		}
	}
	for (int shown = 0; shown < 12; shown++) {
		size_t best = 0;
		for (size_t k = 1; k < sizeof owners / sizeof *owners; k++) {
			best = owners[k].bytes > owners[best].bytes ? k : best;
		}
		if (owners[best].bytes == 0) {
			break;
		}
		char line[160];
		snprintf(line, sizeof line, "      %5u KB in %u big blocks held by %s", (unsigned)(owners[best].bytes / 1024u), (unsigned)owners[best].count, owners[best].name);
		report(line);
		owners[best].bytes = 0;
	}
	char line[160];
	snprintf(line, sizeof line, "      %5u KB in %u big blocks held by the stack, or by nothing (not collected yet)", (unsigned)(otherBytes / 1024u), (unsigned)others);
	report(line);
	int n = snprintf(line, sizeof line, "         of them (bytes, * no pointers inside):");
	for (uint32_t b = 0; b < blockCount && n < (int)sizeof line - 12; b++) {
		if ((ownerSeen[b / 8 % sizeof ownerSeen] >> (b % 8) & 1) == 0) {
			n += snprintf(line + n, sizeof line - (size_t)n, " %u%s", (unsigned)BLOCK(b)->size, BLOCK(b)->flags & AS3_GC_ATOMIC ? "*" : "");
		}
	}
	report(line);
}

void as3_gc_big_holders(size_t least)
{
	uint32_t n = 0, shown = 0;
	GcHeader **all = all_blocks(&n);
	/* the big blocks by size: how many there are and their KB */
	static const uint32_t upTo[] = {16, 64, 256, 1024, UINT32_MAX};
	uint32_t count[5] = {0}, kb[5] = {0};
	for (uint32_t b = 0; b < blockCount; b++) {
		int k = 0;
		while (BLOCK(b)->size / 1024u >= upTo[k]) {
			k++;
		}
		count[k]++, kb[k] += BLOCK(b)->size / 1024u;
	}
	char sizes[200];
	snprintf(sizes, sizeof sizes, "   big blocks: <16K %u (%u KB), <64K %u (%u KB), <256K %u (%u KB), <1M %u (%u KB), larger %u (%u KB)", (unsigned)count[0],
		(unsigned)kb[0], (unsigned)count[1], (unsigned)kb[1], (unsigned)count[2], (unsigned)kb[2], (unsigned)count[3], (unsigned)kb[3],
		(unsigned)count[4], (unsigned)kb[4]);
	report(sizes);
	big_owners();
	for (uint32_t b = 0; all != NULL && b < n && shown < 12; b++) {
		const GcHeader *h = all[b];
		if (h->size < least) {
			continue;
		}
		shown++;
		char line[200];
		uintptr_t lo = (uintptr_t)payload(all[b]), hi = lo + h->size;
		snprintf(line, sizeof line, "   big block %08lx..%08lx, %lu KB, held by:", (unsigned long)lo, (unsigned long)hi, (unsigned long)(h->size / 1024u));
		report(line);
		int said = 0;
		for (int r = 0; r < rootCount; r++) {
			const char *from = (const char *)(((uintptr_t)roots[r].start + sizeof(uintptr_t) - 1) & ~(uintptr_t)(sizeof(uintptr_t) - 1));
			for (const uintptr_t *w = (const uintptr_t *)from; (const char *)(w + 1) <= roots[r].end; w++) {
				if (*w < lo || *w >= hi) {
					continue;
				}
				bool hole = false;
				for (int k = 0; k < holeCount; k++)
					hole = hole || ((const char *)w >= holes[k].start && (const char *)w < holes[k].end);
				if (!hole) {
					said = holder_note("global", (uintptr_t)w, *w, lo, said);
				}
			}
		}
		for (uint32_t i = 0; i < n; i++) {
			if (all[i]->flags & AS3_GC_ATOMIC) {
				continue;
			}
			const uintptr_t *w = (const uintptr_t *)payload(all[i]);
			for (size_t k = 0; k < all[i]->size / sizeof *w; k++)
				if (w[k] >= lo && w[k] < hi) {
					char name[96];
					block_name(all[i], name, sizeof name);
					said = holder_note(name, (uintptr_t)(w + k), w[k], lo, said);
				}
		}
		volatile char here = 0;
		const uintptr_t *w = (const uintptr_t *)((uintptr_t)&here & ~(uintptr_t)(sizeof *w - 1));
		for (; stackBase != NULL && (const char *)(w + 1) <= stackBase; w++)
			if (*w >= lo && *w < hi) {
				said = holder_note("stack", (uintptr_t)w, *w, lo, said);
			}
		if (said == 0) {
			report("      nothing: dead, not collected yet");
		}
	}
	free(all);
}

size_t as3_gc_rootPathSize = 4096; /* as3.h */
bool as3_gc_rootPathItems; /* as3.h */
bool (*as3_gc_rootPathPick)(const void *object);
void as3_gc_root_path(const void *klass, void *out)
{
	FILE *f = out ? (FILE *)out : stderr;
	as3_gc_collect();
	uint32_t n = 0;
	GcHeader **all = all_blocks(&n);
	if (all == NULL) {
		return;
	}
	qsort(all, n, sizeof *all, by_ptr);
	int32_t *parent = malloc((size_t)n * sizeof *parent);
	uint32_t *queue = malloc((size_t)n * sizeof *queue);
	uint32_t *off = malloc((size_t)n * sizeof *off);
	int32_t *rootOf = malloc((size_t)n * sizeof *rootOf);
	if (!parent || !queue || !off || !rootOf) {
		return;
	}
	for (uint32_t i = 0; i < n; i++)
		parent[i] = -2, rootOf[i] = -1;
	uint32_t qh = 0, qt = 0;
	/* the block that holds address v */
	#define BLOCK_OF(v, out_i) do { uint32_t lo_ = 0, hi_ = n; out_i = -1; \
		while (lo_ < hi_) { uint32_t mid_ = (lo_ + hi_) / 2; if ((uintptr_t)payload(all[mid_]) <= (v)) lo_ = mid_ + 1; else hi_ = mid_; } \
		if (lo_ > 0) { GcHeader *h_ = all[lo_ - 1]; uintptr_t s_ = (uintptr_t)payload(h_); \
			if ((v) >= s_ && (v) < s_ + h_->size + (h_->size == 0)) out_i = (int32_t)(lo_ - 1); } } while (0)
	for (int r = 0; r < rootCount; r++)
		for (const uintptr_t *w = (const uintptr_t *)(((uintptr_t)roots[r].start + 7) & ~(uintptr_t)7); (const char *)(w + 1) <= roots[r].end; w++) {
			int32_t bi;
			BLOCK_OF(*w, bi);
			if (bi >= 0 && parent[bi] == -2) {
				parent[bi] = -1, rootOf[bi] = r, off[bi] = (uint32_t)((const char *)w - roots[r].start);
				queue[qt++] = (uint32_t)bi;
			}
		}
	/* then the engine arrays rescanned at the end (as3_gc_rescan_at_end) and the stack: an object kept by
	   one of those had "no path" before (Snailiad's 240 text-line bitmaps, 2026-11-22) */
	for (int e = 0; e < endSlotCount; e++) {
		int32_t bi;
		BLOCK_OF((uintptr_t)*endSlots[e], bi);
		if (bi >= 0 && parent[bi] == -2) {
			parent[bi] = -1, rootOf[bi] = -2 - e, off[bi] = 0;
			queue[qt++] = (uint32_t)bi;
		}
	}
	{
		volatile char here = 0;
		const char *top = (const char *)&here;
		if (stackBase != NULL && top < stackBase) {
			for (const uintptr_t *w = (const uintptr_t *)(((uintptr_t)top + sizeof(uintptr_t) - 1) & ~(uintptr_t)(sizeof(uintptr_t) - 1));
				(const char *)(w + 1) <= stackBase; w++) {
				int32_t bi;
				BLOCK_OF(*w, bi);
				if (bi >= 0 && parent[bi] == -2) {
					parent[bi] = -1, rootOf[bi] = -100, off[bi] = (uint32_t)(stackBase - (const char *)w);
					queue[qt++] = (uint32_t)bi;
				}
			}
		}
	}
	int32_t targets[16], target = -1;
	uint32_t found = 0;
	while (qh < qt) {
		uint32_t i = queue[qh++];
		GcHeader *h = all[i];
		if (klass != NULL ? h->size >= sizeof(void *) && *(const void *const *)payload(h) == klass &&
				(as3_gc_rootPathPick == NULL || as3_gc_rootPathPick(payload(h))) :
			(h->flags & (as3_gc_rootPathItems ? AS3_GC_ANYS : AS3_GC_ATOMIC)) && h->size >= as3_gc_rootPathSize) {
			targets[found++ % 16] = target = (int32_t)i; /* the last ones reached: the newest, farthest */
		}
		if (h->flags & (AS3_GC_ATOMIC | AS3_GC_WEAK)) { /* (a weak cell holds nothing) */
			continue;
		}
		const uintptr_t *w = (const uintptr_t *)payload(h);
		for (size_t k = 0; k < h->size / sizeof(uintptr_t); k++) {
			int32_t bi;
			uintptr_t v = w[k];
#if UINTPTR_MAX > 0xFFFFFFFFu
			if (ANYBOX_IS_PTR((uint64_t)v >> 47)) { /* a boxed pointer (a list's items: as3rt.h AnyBox), as scan() reads it */
				v &= ((uintptr_t)1 << 47) - 1;
			}
#endif
			BLOCK_OF(v, bi);
			if (bi >= 0 && parent[bi] == -2) {
				parent[bi] = (int32_t)i, off[bi] = (uint32_t)(k * sizeof(uintptr_t));
				queue[qt++] = (uint32_t)bi;
			}
		}
	}
	#undef BLOCK_OF
	if (klass != NULL) {
		fprintf(f, "root path to a live %s (only globals followed; the stack is not):\n", ((const As3Class *)klass)->name);
	} else {
		fprintf(f, "root path to a live block of data (a string?) of %lu bytes or more (only globals followed):\n",
			(unsigned long)as3_gc_rootPathSize);
		if (target >= 0) {
			const unsigned char *c = (const unsigned char *)payload(all[target]);
			fprintf(f, "  it is %lu bytes and begins: \"", (unsigned long)all[target]->size);
			for (size_t k = 0; k < all[target]->size && k < 300 && c[k] != 0; k++)
				fputc(c[k] >= 32 && c[k] < 127 ? c[k] : '.', f);
			fprintf(f, "\"\n");
		}
	}
	char name[96];
	for (uint32_t one = 0; one < found && one < 16; one++) {
	if (found > 1) {
		fprintf(f, " %lu of %lu:\n", (unsigned long)one + 1, (unsigned long)found);
	}
	for (int32_t i = targets[one], depth = 0; i >= 0 && depth < 40; depth++) {
		{
			/* the field of the next line's object that holds this one (the reflection tables) */
			const char *field = NULL;
			if (parent[i] >= 0) {
				GcHeader *p = all[parent[i]];
				const void *k = p->size >= sizeof(void *) && !(p->flags & AS3_GC_ATOMIC) ? *(const void *const *)payload(p) : NULL;
				bool known = false; /* an object of a translated class (else its first word is no class) */
				for (const As3ClassInfo *ci = As3_reflectTable; ci != NULL && ci->klass != NULL && !known; ci++)
					known = ci->klass == k;
				for (const As3ClassInfo *ci = As3_reflectTable; known && ci != NULL && ci->klass != NULL && field == NULL; ci++)
					for (const As3Class *k2 = k; k2 != NULL && field == NULL; k2 = k2->super)
						if (ci->klass == k2) {
							for (uint32_t fi = 0; fi < ci->fieldCount; fi++)
								if (ci->fields[fi].address == NULL && ci->fields[fi].offset == off[i]) {
									field = ci->fields[fi].name;
								}
						}
			}
			fprintf(f, "  %s, reached at offset %lu%s%s of the next line\n", block_name(all[i], name, sizeof name), (unsigned long)off[i],
				field ? ", field " : "", field ? field : "");
		}
		if (parent[i] == -1 && rootOf[i] == -100) {
			fprintf(f, "  ROOT: the stack (%lu bytes below its base)\n", (unsigned long)off[i]);
			break;
		}
		if (parent[i] == -1 && rootOf[i] < 0) {
			fprintf(f, "  ROOT: an engine array rescanned at the end (as3_gc_rescan_at_end slot %ld)\n", -2L - rootOf[i]);
			break;
		}
		if (parent[i] == -1) {
			const char *where = roots[rootOf[i]].start + off[i];
			const char *field = NULL;
			for (const As3StaticInfo *si = As3_staticTable; si != NULL && si->name != NULL; si++)
				if ((const char *)si->address <= where && where < (const char *)si->address + si->size) {
					field = si->name;
					break;
				}
			fprintf(f, "  ROOT: %s%s (global %p)\n", field ? "static variable " : "a global not in the reflection tables",
				field ? field : "", (void *)where);
			break;
		}
		i = parent[i];
	}
	}
	free(parent), free(queue), free(off), free(rootOf), free(all);
}

void as3_gc_why_alive(const void *klass, void *out)
{
	FILE *f = out ? (FILE *)out : stderr;
	as3_gc_collect(); /* only live blocks remain */
	uint32_t allCount = 0;
	GcHeader **all = all_blocks(&allCount);
	if (all == NULL) {
		return;
	}
	GcHeader *oldest = NULL;
	uint32_t count = 0;
	for (uint32_t i = 0; i < allCount; i++)
		if (all[i]->size >= sizeof(void *) && *(const void *const *)payload(all[i]) == klass) {
			count++;
			if (oldest == NULL || (uintptr_t)all[i] < (uintptr_t)oldest) {
				oldest = all[i]; /* lowest address: usually the first made */
			}
		}
	fprintf(f, "why alive: %lu live objects of class %s\n", (unsigned long)count, ((const As3Class *)klass)->name);
	GcHeader *target = oldest;
	char name[96];
	for (int depth = 0; target != NULL && depth < 24; depth++) {
		size_t off = 0;
		bool found = false;
		for (int r = 0; r < rootCount && !found; r++)
			if (refers(roots[r].start, roots[r].end, target, &off)) {
			{
				const char *where = roots[r].start + off, *cls = NULL, *field = NULL;
				/* the static variables of the translated classes are listed with their names (classes.c) */
				for (const As3StaticInfo *si = As3_staticTable; si != NULL && si->name != NULL; si++)
					if ((const char *)si->address <= where && where < (const char *)si->address + si->size) {
						field = si->name;
						break;
					}
				(void)cls;
				if (field != NULL) {
					fprintf(f, "  <- ROOT: static variable %s\n", field);
				} else {
					fprintf(f, "  <- ROOT: global variable at %p (section %d + %u; not a static in the reflection tables)\n",
						(void *)where, r, (unsigned)off);
				}
			}
				found = true;
				target = NULL;
			}
		if (found) {
			break;
		}
		GcHeader *from = NULL;
		for (uint32_t i = 0; i < allCount && from == NULL; i++) {
			GcHeader *h = all[i];
			if (h == target || (h->flags & AS3_GC_ATOMIC)) {
				continue;
			}
			if (refers(payload(h), payload(h) + h->size, target, &off)) {
				from = h;
			}
		}
		if (from == NULL) {
			fprintf(f, "  <- (only the stack)\n");
			break;
		}
		fprintf(f, "  <- %s, at offset %u\n", block_name(from, name, sizeof name), (unsigned)off);
		target = from;
	}
	free(all);
}

static uint32_t perFrame; /* bytes a frame allocates while marking, running average (kept from one collection to the next) */

/* the bytes before 3/4 of shortAfter at which a collection begins: what the frames allocate while its
   marking (the last one's work) runs in steps of a quarter of STEP_MS at the measured speed, and 1 MB */
static size_t begin_margin(void)
{
	uint64_t frames = (uint64_t)lastCycleWork * 4u / ((uint64_t)markRate * STEP_MS) + 10u;
	uint64_t b = frames * (perFrame > 1024u ? perFrame : 1024u) + (1u << 20);
	return b > ((size_t)64u << 20) ? ((size_t)64u << 20) : (size_t)b;
}

void as3_gc_safe_point(void)
{
#ifdef AS3_GC_PROBE
	/* the nursery measurement: a collection in one piece after each window of new bytes, nothing else */
	probe_init();
	probeFrames++;
	/* the window counts the pool's blocks only: the large ones (pixels; on the PC most of them are its software
	   GPU player's) would go straight to the old generation */
	if (as3_gc_enabled && probeBytes - probeBigBytes >= probeWindow) {
		as3_gc_cause = "";
		as3_gc_collect();
	}
	give_back_dead(UINT32_MAX);
#ifdef GC_POOL
	finish_sweep();
#endif
	return;
#endif
	sinceSafePoint = as3_gc_sinceLast;
	as3_gc_remembering = as3_gc_nursery && as3_gc_enabled; /* minor collections go on during a major marking too */
	if (as3_gc_remembering && (youngBytes >= as3_gc_nurseryBytes || minor_work() >= MINOR_WORK_MAX)) {
		minor_collect(true); /* the young blocks first: what they free is not counted for the major collection below */
	}
	if (as3_gc_aside != NULL && !as3_gc_marking) {
		void (*now)(void) = as3_gc_aside;
		as3_gc_aside = NULL;
		now();
	}
	if (as3_gc_asked && !as3_gc_marking) {
		as3_gc_asked = false;
		as3_gc_request();
	}
	/* collect after as3_gc_threshold new bytes, or after as many new bytes as the last collection
	   kept alive, whichever is more: a collection costs about as much as the live memory, so this
	   keeps the time spent collecting in proportion to the time spent allocating */
	size_t limit = (size_t)paceLiveKB * 1024u;
	if (limit < as3_gc_threshold) {
		limit = as3_gc_threshold;
	}
	if (as3_gc_marking) {
		/* An incremental collection goes on: a part of it at every safe point. PACED: the end must come before the
		   free memory is down to LOW_FREE_IN_FRAME_KB, where an allocation would finish it inside a frame at once
		   (Snailiad: 100-300 ms frames). The frames left = (free - that) / what a frame allocates (measured, a
		   running average); this step does the work left (the last collection's, less what is done) / those
		   frames, half again for safety; at least 1/120 of it and 16 K words. Fixed shares were either too slow
		   (the end forced) or too big (steps of 18 ms: 35-45 fps while marking). */
		size_t made = oldMade - paceLastOld; /* what the old heap grew by (see oldMade) */
		paceLastOld = oldMade;
		paceLastSince = as3_gc_sinceLast;
		perFrame = perFrame == 0 ? (uint32_t)made : (uint32_t)((perFrame * 7u + (uint32_t)(made > 0x7FFFFFFu ? 0x7FFFFFFu : made)) / 8u);
		uint32_t f = as3_gc_free_kb != NULL ? free_kb() : UINT32_MAX;
		if (f < LOW_FREE_IN_FRAME_KB) {
			as3_gc_cause = "between frames: little free while marking";
			as3_gc_collect();
		} else {
			/* The work: the last collection's. The first one has none, so half the words of the memory it may
			   find alive (a step of 16 K words a frame left 1.2 M of 1.3 M words for the end in Kingdom). Past
			   that estimate a quarter of what is done is taken to be left: the steps keep pace with a heap
			   that has grown. */
			size_t work = lastCycleWork != 0 ? lastCycleWork :
				((size_t)as3_gc_lastLiveKB * 1024u + as3_gc_sinceLast) / sizeof(uintptr_t) / 2u;
			size_t left = work > cycleWork ? work - cycleWork : 0;
			if (left < cycleWork / 4u) {
				left = cycleWork / 4u;
			}
			size_t frames = as3_gc_free_kb == NULL ? 80u :
				(size_t)(f - LOW_FREE_IN_FRAME_KB) * 1024u / (perFrame > 1024u ? perFrame : 1024u);
			if (shortAfter != 0) { /* ... and before 3/4 of the bytes after which memory ran short last */
				size_t room = shortAfter / 4u * 3u;
				size_t toShort = (room > as3_gc_sinceLast ? room - as3_gc_sinceLast : 0) / (perFrame > 1024u ? perFrame : 1024u);
				if (toShort < frames) {
					frames = toShort;
				}
			}
			/* ... and before the allocations reach in_frame_limit(), where as3_gc_alloc ends it inside a frame:
			   with 75 MB free Kingdom's steps were paced for ~500 frames, the limit came after ~100, and the rest
			   of the marking took 39-62 ms in one frame (PF-07/PF-08, 2026-11-26). Three quarters of the frames
			   left, for safety. */
			size_t limit = in_frame_limit();
			size_t toLimit = (limit > as3_gc_sinceLast ? limit - as3_gc_sinceLast : 0) * 3u / 4u /
				(perFrame > 1024u ? perFrame : 1024u);
			if (toLimit < frames) {
				frames = toLimit;
			}
			if (frames < 1) {
				frames = 1;
			}
			if (paceRush && frames > RUSH_FRAMES) {
				frames = RUSH_FRAMES; /* memory ran short: this collection ends soon (rush) */
			}
			/* at least 1/240 of the work a frame (1/120 was ~7.4 ms a frame in Snailiad: frames dropped while it
			   marked; 2026-11-27) */
			size_t budget = left / frames * 3u / 2u, least = work / 240u + 16384u;
			/* a step also stops after STEP_MS (RUSH_STEP_MS while memory is short): without a time limit the
			   steps of a rush were 45-94 ms each, every ~150 frames, in Snailiad's Mare Carelina (52 MB live,
			   audit 2026-11-26). What a step leaves goes into the next frames' budgets. */
			incremental_step(budget > least ? budget : least, true, paceRush ? RUSH_STEP_MS : STEP_MS);
		}
	} else if (as3_gc_enabled && as3_gc_sinceLast >= limit) {
		as3_gc_incremental ? incremental_begin() : as3_gc_collect();
	} else if (as3_gc_enabled && as3_gc_incremental && shortAfter != 0 && as3_gc_sinceLast >= (1u << 20) &&
		as3_gc_sinceLast + begin_margin() >= shortAfter / 4u * 3u) {
		incremental_begin(); /* memory ran short before: early enough to end in small steps before that */
	} else if (as3_gc_enabled && as3_gc_free_kb != NULL && as3_gc_sinceLast >= (1u << 20) && free_kb() < LOW_FREE_KB) {
		give_back_dead(UINT32_MAX); /* the dead first: maybe that is enough */
		/* little memory left: collect once the new bytes since the last collection are as many as half of
		   what is still free (what a collection can win back). Every 1 MB was a full collection every ~14
		   frames in Snailiad's play on the 3DS (18 MB free, 73 KB a frame, 536 ms each: 20 fps); the
		   collections inside a frame (as3_gc_alloc, LOW_FREE_IN_FRAME_KB) and the retry when an allocation
		   fails still keep it from running out */
		uint32_t f = free_kb();
		if (f < LOW_FREE_IN_FRAME_KB || !as3_gc_incremental) {
			if (f < LOW_FREE_KB && (as3_gc_sinceLast / 1024u >= f / 2u || f < LOW_FREE_IN_FRAME_KB)) {
				as3_gc_cause = "between frames: little free";
				as3_gc_collect();
			}
		} else if (as3_gc_sinceLast / 1024u >= f / 4u) {
			incremental_begin(); /* earlier than a collection in one piece: the program allocates while it runs */
		}
	}
	if (as3_gc_enabled && !as3_gc_marking) { /* after a rush: once its collection has ended, a piece a frame */
		reserve_take();
	}
	/* a part of the dead blocks back to malloc: all of them within ~32 frames */
	give_back_dead(deadCount / 32 > 2048 ? deadCount / 32 : 2048);
#ifdef GC_POOL
	/* a 24th of the chunks left, at least 96 (1.5 MB): the sweep ends within ~30 frames, before the next
	   collection begins (that one sweeps the rest at once: 34-44 ms in Snailiad with 64 a frame), and
	   no frame sweeps 192 (3 MB, 4-6 ms of its safe point there, 2026-11-26). A size whose free list is
	   empty sweeps its own chunks (pool_alloc). */
	if (sweepCursor != UINT32_MAX) {
		uint32_t left = chunkCount > sweepCursor ? chunkCount - sweepCursor : 0;
		sweep_step(left / 24u > 96u ? left / 24u : 96u);
	}
	/* the nursery chunks the last minor collection left: all within ~6 frames (a minor collection every ~12 in
	   Snailiad; ~150 chunks, ~37 us each on the 3DS) */
	if (nurseryLazy > 0) {
		nursery_sweep_step(nurseryLazy / 6u + 4u);
	}
#endif
#ifdef AS3_GC_CHECK
	{
		static uint32_t frames;
		if (++frames % 16 == 0) {
			as3_gc_check_all("frame");
		}
	}
#endif
}

/* Where the memory is (runtime.log, every few seconds and before an OUT OF MEMORY): the live big blocks,
   the dead ones not given back yet, the pool's superblocks (chunks in use, chunks free inside them, free
   slots, chunks not swept yet) and the collector's own tables. Snailiad in Mare Carelina on the 3DS ran
   out with 70 MB live in a 99 MB heap (2026-11-22): this says where the other 29 MB were. */
void as3_gc_memory_text(char *out, size_t n)
{
	size_t bigBytes = 0, deadBytes = 0;
	uint32_t big = 0;
	for (uint32_t i = 0; i < blockCount; i++)
		if (!(BLOCK(i)->flags & GC_SMALL)) {
			big++;
			bigBytes += BIGX + HDR + BLOCK(i)->size + TAIL;
		}
	for (uint32_t i = 0; i < deadCount; i++)
		deadBytes += BIGX + HDR + dead[i]->size + TAIL;
	size_t tables = (size_t)blockCap * 2u * sizeof(GcHeader *) + (size_t)deadCap * sizeof *dead + (size_t)todoCap * sizeof *todo +
		(size_t)finalMade * sizeof(FinalEntry) + (size_t)weakCount * sizeof(GcHeader *) + (size_t)freshCap * sizeof *fresh +
		(size_t)pageCount * sizeof *pageFirst;
#ifdef GC_POOL
	size_t superBytes = 0, freeChunks = 0;
	uint32_t unswept = 0;
	for (uint32_t i = 0; i < superCount; i++) {
		superBytes += SUPER_SIZE(supers[i]);
		for (uint32_t k = 0; k < SUPER_CHUNKS; k++)
			if (supers[i].freeMask & supers[i].all & (1u << k)) {
				freeChunks++;
			}
	}
	for (uint32_t i = 0; i < chunkCount; i++)
		unswept += chunks[i]->unswept;
	tables += (size_t)chunkCap * sizeof *chunks + (size_t)chunkCount * sizeof(Chunk);
#if UINTPTR_MAX == 0xFFFFFFFFu
	tables += (size_t)leafCount * LEAF_SIZE * sizeof(Chunk *);
#endif
	snprintf(out, n, "memory: big %lu blocks %lu KB, dead waiting %lu (%lu KB); pool %lu KB in %lu superblocks: "
		"chunks used %lu (%lu unswept), free chunks %lu KB, free slots %lu KB, %lu small live; collector tables %lu KB, reserve %s",
		(unsigned long)big, (unsigned long)(bigBytes / 1024), (unsigned long)deadCount, (unsigned long)(deadBytes / 1024),
		(unsigned long)(superBytes / 1024), (unsigned long)superCount, (unsigned long)chunkCount, (unsigned long)unswept,
		(unsigned long)(freeChunks * CHUNK_BYTES / 1024), (unsigned long)(as3_gc_poolFreeBytes / 1024), (unsigned long)poolLive,
		(unsigned long)(tables / 1024), reserveHeld == RESERVE_BYTES / RESERVE_PIECE ? "held" : reserveHeld ? "partly held" : "given up");
#else
	snprintf(out, n, "memory: big %lu blocks %lu KB, dead waiting %lu (%lu KB); collector tables %lu KB",
		(unsigned long)big, (unsigned long)(bigBytes / 1024), (unsigned long)deadCount, (unsigned long)(deadBytes / 1024),
		(unsigned long)(tables / 1024));
#endif
}

