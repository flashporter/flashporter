/* What as3gc.c and its own file as3gc_census.c share: the collector's block and pool types and
   the internals the census reads. Internal, not the translated code's API (as3.h). */
#ifndef FLASHPORTER_AS3GC_INTERNAL_H
#define FLASHPORTER_AS3GC_INTERNAL_H
#include "as3.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* flags: AS3_GC_ATOMIC / ANYS / WEAK (as3.h), and */
enum {
	GC_MARK = 0x80000000u,
	GC_SMALL = 0x40000000u,     /* a block of the pool (its size class in CLASS_MASK) */
	GC_SLOT_LIVE = 0x20000000u, /* a pool slot in use (a large block has `magic` instead) */
	GC_FINAL = 0x10000000u,     /* a pool block with a finalizer (in the finalizer table) */
	GC_VMARK = 0x08000000u,     /* AS3_GC_VERIFY: reached by the full marking that checks an incremental one */
	GC_YOUNG = 0x04000000u,     /* the nursery (below): made since the last collection, not kept by one yet
	                               (AS3_GC_PROBE: every block made in the window) */
	GC_REMEMBERED = 0x02000000u, /* the nursery: an old block already scanned by this minor collection */
	GC_NOTED = 0x00008000u,     /* the nursery: an old pool block with a place in the store buffer. The next minor collection
	                               scans it whole: no other place in it is noted (as3.h AS3_GC_TOLD) */
	GC_FRESH = 0x00004000u,     /* the nursery: the block is in freshOld, scanned whole as well */
	GC_MINOR = 0x01000000u      /* the nursery: reached by this minor collection (GC_MARK is the major one's: a minor
	                               collection may run while a major marking goes on) */
};

/* The HEADER: the 8 bytes right before every block's payload. A large block (malloc, past the pool's
   sizes) has a GcBig before it, a pool block nothing more: the header was 24 bytes on the 3DS for every
   block, and with ~700 000 small blocks (Snailiad's game: rectangles, animations, small Arrays) that
   was ~16 MB, which the game needed (OUT OF MEMORY entering the game, 2026-11-22). */
typedef struct GcHeader {
#ifdef AS3_ALLOC_STATS
	uint32_t site;           /* as3_alloc_at: the source line (FlxU.c table) */
	uint32_t pad_;
#endif
	uint32_t size;
	uint32_t flags;
} GcHeader;

typedef struct GcBig {
	void (*finalize)(void *);
	uint32_t index;          /* place in `blocks` */
	uint32_t magic;          /* GC_LIVE while the block is in use: as3_free of anything else is reported */
} GcBig;

/* the payload starts HDR bytes after the header: a multiple of 8, so doubles stay 8-aligned */
#define HDR ((sizeof(GcHeader) + 7u) & ~(size_t)7u)
#define BIGX ((sizeof(GcBig) + 7u) & ~(size_t)7u)

/* ---- the small-block pool ------------------------------------------------------------------
   Blocks up to POOL_MAX bytes (header included) live in 64 KB chunks, each cut into slots of one size
   class, instead of one malloc each. A collection then needs no sorting to find the block a word points
   to (chunk table + slot arithmetic), the dead go straight back to their free list (no free() calls)
   and allocating is a list pop. Before this every block was a calloc: a collection sorted all of them
   by address and freed the dead one by one (Robot Wants Kitty: 427 000 blocks, sort 103 + mark 77 +
   sweep 53 = 233 ms every ~3 s on the 3DS, a visible stall; Level Up! 210 ms, 2026-11-21), and
   calloc/free were 8-16 % of a frame on the PC.
   Off in the check builds (AS3_GC_CHECK: tail canaries and quarantine) and under the address
   sanitizer, which must see every block on its own. */
#if !defined(AS3_GC_CHECK) && !defined(__SANITIZE_ADDRESS__) && !defined(AS3_GC_NO_POOL)
#define GC_POOL 1
#endif

#ifdef GC_POOL
/* 16 KB chunks, aligned to 16 KB. 64 KB ones needed a 64 KB-aligned hole: with the heap cut into smaller
   holes by strings and lists, the pool could not grow although 8 MB were free, and every such allocation
   was a whole collection in the frame (Snailiad in Mare Carelina on the 3DS: ~570 ms each second, then
   out of memory, 2026-11-22) */
#define CHUNK_SHIFT 14
#define CHUNK_BYTES ((size_t)1 << CHUNK_SHIFT)
#define POOL_MAX 4096u
enum { CLASS_SHIFT = 16, CLASS_MASK = 0xFFu << 16 };

typedef struct Chunk {
	char *data;         /* CHUNK_BYTES, aligned to CHUNK_BYTES */
	uint32_t slot;      /* bytes a slot */
	uint32_t slots;     /* slots in the chunk */
	uint32_t used;      /* live slots at its last sweep. Not counted between sweeps: nothing reads it then, and pool_alloc
	                       and pool_free looked the chunk up for it at every block (2026-12-10) */
	uint32_t recip;     /* ceil(2^32 / slot): offset -> slot index without a division (the ARM11 has none) */
	uint8_t cls;
	bool unswept;       /* marked by the last collection, its dead not given back yet (sweep_step) */
	bool nursery;       /* young blocks are made here (the nursery's free lists), and old ones that lived */
	bool minorLazy;     /* a minor collection left it to sweep: its young slots are dead (nursery_sweep_step) */
	GcHeader *first, *last; /* (a nursery chunk's) its free slots as its last sweep chained them; NULL: not known (nursery_sweep_chunk) */
#ifdef AS3_GC_PROBE
	uint64_t probeCards; /* one bit per 256 bytes of this 16 KiB pool chunk */
#endif
} Chunk;

/* Chunks come from SUPERBLOCKS of SUPER_CHUNKS chunks (256 KB; 1 MB with the 64 KB chunks before): one chunk per malloc scattered 64 KB
   blocks over the whole heap, and a large block (a 384x384 bitmap) found no room between them although
   34 MB were free (Canabalt on Azahar: OUT OF MEMORY, 2026-11-21). An empty chunk goes back to its
   superblock; a superblock with no chunk in use goes back to the system (one is kept for the next). */
#define SUPER_CHUNKS 16u
#define SUPER_BYTES (CHUNK_BYTES * SUPER_CHUNKS)
typedef struct Super {
	char *base;
	uint32_t freeMask; /* bit k: chunk k is free */
	uint32_t all;      /* its chunks: SUPER_CHUNKS of them, or fewer (a heap of holes: aligned_chunk) */
	uint8_t count;     /* how many */
	bool tail;         /* the last one ends POOL_TAIL bytes early */
} Super;
#define SUPER_SIZE(s) (CHUNK_BYTES * (s).count)
#define POOL_TAIL 16u
#endif

/* AS3_GC_CHECK (a test build: PORT_CFLAGS=-DAS3_GC_CHECK python tools/port.py build):
     - TAIL bytes with a known value after every block: a write past the end is found;
     - a block given back is filled with POISON and kept for one collection (the "quarantine"):
       a write into it afterwards (a pointer the collector could not see) is found;
     - every block is verified at each collection and every few frames.
   Each finding is written with as3_gc_report (runtime.log) and names the block (class or size,
   source line with AS3_ALLOC_STATS) and, for a bad as3_free, the address of the caller (addr2line). */
#ifdef AS3_GC_CHECK
enum { TAIL = 8, CANARY = 0xA5, POISON = 0xDD };
#else
enum { TAIL = 0 };
#endif

/* the internals of as3gc.c that as3gc_census.c reads */
/* a function whose variables must be gone when the stack is scanned: inside its caller an address of a block it looked at stays in a
   register, and that block lives for ever (@font_pixels) */
#if defined(_MSC_VER)
#define GC_NOINLINE __declspec(noinline)
#else
#define GC_NOINLINE __attribute__((noinline))
#endif
#define BLOCK_PIECE 2048u
#define BLOCK_PIECES 1024u
extern GcHeader **blockPiece[BLOCK_PIECES];
#define BLOCK(i) (blockPiece[(i) / BLOCK_PIECE][(i) % BLOCK_PIECE])
extern uint32_t blockCount;
#ifdef GC_POOL
extern Chunk **chunks;
extern uint32_t chunkCount;
extern Super *supers;
extern uint32_t superCount;
extern uint32_t classSize[64];
void finish_sweep(void);
#endif
void (*final_take(const void *p))(void *);

static inline GcBig *big_of(const GcHeader *h)
{
	return (GcBig *)((char *)h - BIGX);
}

static inline char *payload(const GcHeader *h)
{
	return (char *)h + HDR;
}

#endif
