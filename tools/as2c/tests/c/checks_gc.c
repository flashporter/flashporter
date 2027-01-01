/* @ checks: the collector (as3/as3gc.c) and the runtime's own tables. Each is `run_tests.py @name`; its return value is the program's exit code. */

/* @gc_paced: as3gc.c as3_gc_safe_point: ended before in_frame_limit() */
static int check_gc_paced(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&pacedChain, sizeof pacedChain);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	as3_gc_free_kb = paced_free_kb;
	for (int i = 0; i < 120000; i++) { void **b = as3_gc_alloc(64, 0); b[0] = pacedChain; pacedChain = b; }
	uint32_t runs0 = as3_gc_runs, seen = as3_gc_runs; int atOnce = 0;
	for (int frame = 0; frame < 800 && as3_gc_runs - runs0 < 4; frame++) {
		for (int k = 0; k < 800; k++) as3_gc_alloc(256, 0);
		as3_gc_safe_point();
		if (as3_gc_runs != seen) {
			seen = as3_gc_runs;
			printf("collection %u at frame %d: live %u KB, cause '%s'\n", (unsigned)(seen - runs0), frame, (unsigned)as3_gc_lastLiveKB, as3_gc_cause);
			if (as3_gc_cause[0] != 0) { atOnce++; }
		}
	}
	if (as3_gc_runs - runs0 < 4) { printf("only %u collections\n", (unsigned)(as3_gc_runs - runs0)); return 1; }
	if (atOnce) { printf("%d collections ended at once, not paced\n", atOnce); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gc_young_marking: as3gc.c minor_collect: deadIndexed */
static int check_gc_young_marking(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(staleRoot, sizeof staleRoot);
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	as3_gc_nursery = as3_gc_remembering = true;
	for (int i = 0; i < 100000; i++) { void **b = as3_gc_alloc(64, 0); b[0] = markingChain; markingChain = b; }
	as3_gc_minor_at_safe_point(); /* the chain is old now */
	uintptr_t hidden[32];
	for (int i = 0; i < 32; i++) hidden[i] = big_young_hidden(); /* young: made before the marking (nursery_note) */
	as3_gc_request(); /* an incremental marking begins: its index lists them */
	if (!as3_gc_marking) { printf("no marking began\n"); return 1; }
	as3_gc_minor_at_safe_point(); /* frees them: nothing points to them */
	int freed = 0, rounds = 0;
	for (int i = 0; i < 32; i++) if (!as3_gc_is_live((void *)(hidden[i] ^ STALE_MASK))) { freed++; }
	for (int i = 0; i < 3 && as3_gc_marking; i++) as3_gc_safe_point(); /* the dead back to malloc, steps of the marking */
	for (int i = 0; i < 4; i++) staleRoot[i] = hidden[i * 8] ^ STALE_MASK; /* stale words: the next scans look them up (find) */
	if (!as3_gc_marking) { printf("the marking ended too soon\n"); return 1; }
	while (as3_gc_marking && rounds < 400) {
		as3_gc_minor_at_safe_point();
		as3_gc_safe_point();
		rounds++;
	}
	as3_gc_collect();
	as3_gc_minor_at_safe_point();
	as3_gc_safe_point();
	printf("%d big young blocks freed while marking, in %d rounds\n", freed, rounds);
	if (freed < 16) { return 1; } /* the scene was not made: the test proves nothing */
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @find_nopage: as3gc.c find() without the page index (code scan KS-01) */
static int check_find_nopage(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	as3_gc_noPageIndex = true;
	for (int i = 0; i < 64; i++) { void **b = as3_gc_alloc(16384, 0); b[0] = markingChain; markingChain = b; }
	as3_gc_request(); /* a marking begins: its index lists 64 blocks */
	if (!as3_gc_marking) { printf("no marking began\n"); return 1; }
	/* made while it marks: blockCount grows past the index (find searched up to blockCount) */
	for (int i = 0; i < 64; i++) { void **b = as3_gc_alloc(16384, 0); b[0] = markingChain; markingChain = b; }
	int rounds = 0;
	while (as3_gc_marking && rounds < 4000) { as3_gc_safe_point(); rounds++; }
	as3_gc_collect();
	int kept = 0;
	for (void **b = markingChain; b != NULL; b = b[0]) {
		if (!as3_gc_is_live(b)) { printf("a reachable block was freed\n"); return 1; }
		kept++;
	}
	printf("%d blocks kept, %d rounds\n", kept, rounds);
	if (kept != 128) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @dstack: as3rt.c as3_dstack_push / pop: any depth (code scan KS-43) */
static int check_dstack(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	for (int round = 0; round < 3; round++) {
		for (int i = 0; i < 100; i++)
			as3_dstack_push(any_str(AS3_CAT("v", as3_num_str(i))));
		as3_gc_collect(); /* the values are kept by the stack */
		for (int i = 99; i >= 0; i--) {
			Any v = as3_dstack_pop();
			if (v.tag != ANY_T_STR || strcmp(v.u.s, AS3_CAT("v", as3_num_str(i))) != 0) { printf("item %d lost\n", i); return 1; }
		}
		if (as3_dstack_pop().tag != ANY_T_UNDEF) { printf("the empty stack gave a value\n"); return 1; }
	}
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @one_page: platform/common/onepage.h: malloc is played here, it gives every 8th address of two pages in turn. No block that is used
   starts in the last bytes of a page and goes on in the next (Battle Panic, Azahar, 64 MB, 2026-12-24) */
#include "platform/common/onepage.h"
static char *onePageAligned;
static int onePageGiven, onePageAsked;
static void *one_page_aligned(size_t align, size_t size)
{
	onePageAsked++;
	(void)size;
	return onePageAligned == NULL || ((uintptr_t)onePageAligned & (align - 1)) != 0 ? NULL : onePageAligned;
}
static void one_page_give(void *p)
{
	(void)p;
	onePageGiven++;
}
/* libctru's allocator as it is, its wrong "not set up yet" too (platform/common/never_full.h): a list of the free places in order of
   address, the first one that fits. Filled to the last byte, it gave out what others held (Waterlollies, 2026-12-25) */
#include "../../../../platform/common/never_full.h"
enum { FULL_BYTES = 64 * 1024, FULL_PLACES = 600 };
static struct { uint32_t at, size; } fullFree[FULL_PLACES];
static int fullCount;
static void *full_take(size_t size, size_t align)
{
	if (fullCount == 0) {
		fullFree[0].at = 0x1000, fullFree[0].size = FULL_BYTES;
		fullCount = 1;
	}
	size = (size + align - 1) & ~(align - 1);
	for (int i = 0; i < fullCount; i++) {
		uint32_t at = (uint32_t)((fullFree[i].at + align - 1) & ~(align - 1)), waste = at - fullFree[i].at;
		if (waste > fullFree[i].size || fullFree[i].size - waste < size) {
			continue;
		}
		uint32_t rest = fullFree[i].size - waste - (uint32_t)size;
		if (waste != 0) {
			fullFree[i].size = waste;
			if (rest != 0) {
				memmove(&fullFree[i + 2], &fullFree[i + 1], (size_t)(fullCount - i - 1) * sizeof fullFree[0]);
				fullFree[i + 1].at = at + (uint32_t)size, fullFree[i + 1].size = rest;
				fullCount++;
			}
		} else if (rest != 0) {
			fullFree[i].at += (uint32_t)size, fullFree[i].size = rest;
		} else {
			memmove(&fullFree[i], &fullFree[i + 1], (size_t)(fullCount - i - 1) * sizeof fullFree[0]);
			fullCount--;
		}
		return (void *)(uintptr_t)at;
	}
	return NULL;
}

static int check_never_full(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	static AS3_PLAIN bool held[FULL_BYTES / 128 + 1];
	NeverFull_hold(full_take);
	int blocks = 0;
	for (int i = 0; i < 4 * FULL_BYTES / 128; i++) { /* large ones first, then down to the smallest, as a full memory is filled */
		size_t size = i < 20 ? 1024 : i < 60 ? 256 : 128;
		uintptr_t at = (uintptr_t)full_take(size, 128);
		if (at == 0) {
			continue;
		}
		blocks++;
		for (size_t k = 0; k < size / 128; k++) {
			size_t cell = (at - 0x1000) / 128 + k;
			if (held[cell]) {
				printf("block %d lies over one that is held\n", blocks);
				return 1;
			}
			held[cell] = true;
		}
	}
	if (blocks < 200) { /* only the first 128 bytes are lost */
		printf("only %d blocks\n", blocks);
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int check_one_page(int argc, char **argv)
{
	(void)argc, (void)argv;
	static AS3_PLAIN char room[5 * ONE_PAGE];
	static const size_t sizes[] = {1, 8, 20, 28, 64, 65, 5000};
	char *page = room + (ONE_PAGE - ((uintptr_t)room & (ONE_PAGE - 1)));
	for (size_t s = 0; s < sizeof sizes / sizeof *sizes; s++) {
		const size_t size = sizes[s], start = size < ONE_PAGE_START ? size : ONE_PAGE_START;
		for (size_t at = 0; at < ONE_PAGE; at += 8) {
			onePageAligned = page + 2 * ONE_PAGE;
			onePageGiven = onePageAsked = 0;
			char *p = page + at, *q = OnePage_block(p, size, one_page_aligned, one_page_give);
			if (((uintptr_t)q & (ONE_PAGE - 1)) + start > ONE_PAGE) {
				printf("%u bytes at %u: the start goes over the end of the page\n", (unsigned)size, (unsigned)at);
				return 1;
			}
			if (onePageGiven != (q != p) || (q == p && onePageAsked != 0)) {
				printf("%u bytes at %u: given back %d times\n", (unsigned)size, (unsigned)at, onePageGiven);
				return 1;
			}
			onePageAligned = NULL;
			onePageGiven = 0;
			if (OnePage_block(p, size, one_page_aligned, one_page_give) != p || onePageGiven != 0) {
				printf("%u bytes at %u: no other room, and the block is lost\n", (unsigned)size, (unsigned)at);
				return 1;
			}
		}
	}
	if (OnePage_block(NULL, 8, one_page_aligned, one_page_give) != NULL) {
		printf("nothing became something\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @mark_lost: as3gc.c put_aside: no memory for what waits to be scanned. The marking drops it and finds it again; everything that is
   reached lives, the rest goes; in a collection at once, in one in steps and in a minor one */
enum { LOST_WIDE = 20000, LOST_DEEP = 4 };
static TEST_NOINLINE void lost_make(int round)
{
	void **wide = as3_gc_alloc(LOST_WIDE * sizeof(void *), 0);
	as3_store_ptr(&markingChain, (void *)wide);
	for (int i = 0; i < LOST_WIDE; i++) {
		uint32_t *last = as3_gc_alloc(16, AS3_GC_NEW);
		last[1] = (uint32_t)(i ^ round);
		void **node = NULL, *below = last;
		for (int k = 0; k < LOST_DEEP; k++) {
			node = as3_gc_alloc(2 * sizeof(void *), AS3_GC_NEW);
			as3_store_ptr(&node[0], below);
			below = node;
			(void)as3_gc_alloc(24, AS3_GC_NEW); /* nobody's */
		}
		as3_store_ptr(&wide[i], node);
	}
}
static TEST_NOINLINE int lost_look(int round, const char *what)
{
	void **wide = (void **)markingChain;
	for (int i = 0; i < LOST_WIDE; i++) {
		void **node = wide[i];
		for (int k = 0; k < LOST_DEEP; k++) {
			if (!as3_gc_is_live(node) || as3_gc_doomed(node)) {
				printf("%s: a block of row %d, %d deep, was freed\n", what, i, k);
				return 1;
			}
			node = node[0];
		}
		if (!as3_gc_is_live(node) || as3_gc_doomed(node) || ((uint32_t *)node)[1] != (uint32_t)(i ^ round)) {
			printf("%s: the end of row %d was freed\n", what, i);
			return 1;
		}
	}
	return 0;
}
static int check_mark_lost(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_threshold = SIZE_MAX / 4;
	as3_gc_failTables = true;
	lost_make(1);
	scrub_stack();
	as3_gc_collect();
	if (lost_look(1, "at once") != 0) { return 1; }
	const uint32_t freed = as3_gc_lastFreedKB;
	lost_make(2);
	scrub_stack();
	as3_gc_collect();
	if (lost_look(2, "the second") != 0) { return 1; }
	if (as3_gc_lastFreedKB <= freed) { printf("the first round's blocks stayed (%u, then %u KB freed)\n", (unsigned)freed, (unsigned)as3_gc_lastFreedKB); return 1; }
	as3_gc_nursery = true;
	as3_gc_collect(); /* what is made from now on is young */
	lost_make(3);
	scrub_stack();
	as3_gc_minor_at_safe_point();
	if (lost_look(3, "a minor one") != 0) { return 1; }
	as3_gc_incremental = true;
	as3_gc_request();
	lost_make(4); /* made while the marking goes on */
	scrub_stack();
	for (int i = 0; i < 200; i++) {
		as3_gc_safe_point();
	}
	as3_gc_collect();
	if (lost_look(4, "in steps") != 0) { return 1; }
	printf("ok\n");
	return 0;
}

/* @weak_full: as3gc.c weak_add when its list cannot grow (code scan KS-48) */
static int check_weak_full(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_failTables = true;
	enum { N = 1000 };
	void **cells = as3_gc_alloc(N * sizeof(void *), 0);
	markingChain = (void *)cells;
	for (int i = 0; i < N; i++) {
		void **cell = as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
		uint32_t *target = as3_gc_alloc(64, AS3_GC_ATOMIC); /* only the weak cell points to it */
		target[0] = 7;
		cell[0] = target;
		cells[i] = cell;
	}
	as3_gc_collect();
	as3_gc_collect();
	int cleared = 0, kept = 0;
	for (int i = 0; i < N; i++) {
		void **cell = cells[i];
		if (cell[0] == NULL) { cleared++; continue; }
		if (!as3_gc_is_live(cell[0])) { printf("cell %d points to a freed block\n", i); return 1; }
		kept++;
	}
	printf("%d cleared, %d kept\n", cleared, kept);
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @weak_full_young: the same list full, and what the cells point to is young: a minor collection freed it, for nobody told it of the
   cells, and they went on pointing there. Pictures that had let go of their pixels for want of memory (flash.c Embed_letGo) got freed ones
   back: Battle Panic drew from pages that were no memory any more, in one run of 60 (Azahar, 64 MB, 2026-12-24) */
static int check_weak_full_young(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_nursery = true;
	as3_gc_collect(); /* the blocks made from now on are young */
	enum { N = 1000 };
	void **cells = as3_gc_alloc(N * sizeof(void *), 0);
	markingChain = (void *)cells;
	as3_gc_minor_at_safe_point();
	as3_gc_failTables = true;
	for (int i = 0; i < N; i++) {
		uint32_t *target = as3_alloc_atomic_young(64);
		target[0] = 7;
		void **cell = as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
		cell[0] = target;
		as3_store_ptr(&cells[i], cell);
	}
	as3_gc_failTables = false;
	scrub_stack();
	as3_gc_minor_at_safe_point();
	for (int i = 0; i < N; i++) {
		void **cell = cells[i];
		if (cell[0] != NULL && as3_gc_doomed(cell[0])) {
			printf("cell %d points to a freed block\n", i);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @gc_inside: as3gc.c INSIDE_BIG: a word that only falls inside a large block of data does not keep it (a global, an
   object), the block's own address does; the stack and the small blocks go on as before (Fear Less, 2026-12-17) */
static TEST_NOINLINE uintptr_t inside_hidden(size_t size, int flags)
{
	uint32_t *b = as3_gc_alloc(size, flags);
	b[0] = 7;
	return (uintptr_t)b ^ STALE_MASK;
}
static int check_gc_inside(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(staleRoot, sizeof staleRoot);
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	enum { BIG = 1 << 20, FAR = 600000, N = 6 };
	static const struct { const char *what; size_t size; int flags; bool kept; } cases[N] = {
		{"a word inside, in a global", BIG, AS3_GC_ATOMIC, false},
		{"a word inside, in an object", BIG, AS3_GC_ATOMIC, false},
		{"the block's address, in a global", BIG, AS3_GC_ATOMIC, true},
		{"the block's address, in an object", BIG, AS3_GC_ATOMIC, true},
		{"a word inside a block with pointers", BIG, 0, true},
		{"a word inside a small block", 8192, AS3_GC_ATOMIC, true},
	};
	uintptr_t hidden[N];
	for (int i = 0; i < N; i++)
		hidden[i] = inside_hidden(cases[i].size, cases[i].flags);
	markingChain = as3_gc_alloc(4 * sizeof(void *), 0);
	staleRoot[0] = (hidden[0] ^ STALE_MASK) + FAR;
	markingChain[1] = (void *)((hidden[1] ^ STALE_MASK) + FAR);
	staleRoot[1] = hidden[2] ^ STALE_MASK;
	markingChain[2] = (void *)(hidden[3] ^ STALE_MASK);
	staleRoot[2] = (hidden[4] ^ STALE_MASK) + FAR;
	staleRoot[3] = (hidden[5] ^ STALE_MASK) + 6000;
	scrub_stack();
	as3_gc_collect();
	as3_gc_collect(); /* the dead ones back to malloc */
	int bad = 0;
	for (int i = 0; i < N; i++) {
		bool kept = as3_gc_is_live((void *)(hidden[i] ^ STALE_MASK));
		printf("%s: %s%s\n", cases[i].what, kept ? "kept" : "freed", kept == cases[i].kept ? "" : "  WRONG");
		bad += kept != cases[i].kept;
	}
	/* a loop over pixels may have only its running pointer left, on the stack */
	uintptr_t other = inside_hidden(BIG, AS3_GC_ATOMIC);
	volatile uintptr_t running = (other ^ STALE_MASK) + FAR;
	scrub_stack();
	as3_gc_collect();
	if (!as3_gc_is_live((void *)(other ^ STALE_MASK)) || running == 0) { printf("a word inside, on the stack: freed  WRONG\n"); bad++; }
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
}

/* @gc_huge: as3.h: the third place, for huge blocks (Level Up!'s song, 2026-12-04) */
static int check_gc_huge(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	return huge_blocks();
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* THE PLAYED SYSTEM for @pages: a page is given to it, taken from it, and written over when it is gone */
enum { JH_PAGES = 4096 };
static unsigned char *jhHeap; /* a heap of 8 MB, then 8 MB of addresses nobody uses */
static bool jhThere[2 * JH_PAGES];
static int jhLeft, jhCalls, jhNo; /* pages the system has to give; calls so far; the call it says no to (negative: and to all after it) */
static bool jh_no(void) { jhCalls++; return jhCalls == jhNo || (jhNo < 0 && jhCalls >= -jhNo); }
static bool jh_unmap(uintptr_t at, size_t n)
{
	size_t k = (at - (uintptr_t)jhHeap) / 4096;
	if (jh_no()) { return false; }
	for (size_t i = 0; i < n / 4096; i++) { if (!jhThere[k + i]) { printf("a page given back twice\n"); exit(1); } jhThere[k + i] = false; jhLeft++; }
	memset((void *)at, 0xEE, n);
	return true;
}
static bool jh_map(uintptr_t at, size_t n)
{
	size_t k = (at - (uintptr_t)jhHeap) / 4096;
	if (jh_no() || jhLeft < (int)(n / 4096)) { return false; }
	for (size_t i = 0; i < n / 4096; i++) { if (jhThere[k + i]) { printf("a page there already\n"); exit(1); } jhThere[k + i] = true; jhLeft--; }
	memset((void *)at, 0x5C, n); /* (what was in them before: Azahar does not clear them, 2026-12-23) */
	return true;
}
static void jh_begin(void)
{
	for (int i = 0; i < 2 * JH_PAGES; i++) jhThere[i] = i < JH_PAGES;
	jhLeft = jhCalls = jhNo = 0;
}

/* @pages (2027-01-01): platform/common/pages.h: large blocks of pages, any free page does for any of them. The pages lie in the
   second half of the heap at the start */
#include "platform/common/pages.h"
static char *pgLine, *pgEnd; /* malloc's memory may grow to the line, and ends there now */
static char *pg_end(void) { return pgEnd; }
static uint32_t pgOwn;
enum { PG_FROM = JH_PAGES / 2 }; /* the blocks' addresses begin in the middle of the heap */
/* n: pages for blocks: three quarters lie there already, the rest is above malloc's memory */
static void pg_begin(int n)
{
	jh_begin();
	const int own = n * 3 / 4;
	for (int i = PG_FROM + own; i < JH_PAGES; i++) { jhThere[i] = false; }
	pgLine = (char *)jhHeap + PG_FROM * 4096;
	pgEnd = pgLine - (size_t)(n - own) * 4096;
	Pages_begin(&(PagesSystem){jh_unmap, jh_map, (uintptr_t)pgLine, (uintptr_t)jhHeap + 2 * JH_PAGES * 4096u, (uintptr_t)pgLine + (size_t)own * 4096, &pgLine, pg_end});
	pgOwn = (uint32_t)own;
}
/* all of malloc's memory is there, up to the line */
static bool pg_malloc_whole(void)
{
	for (size_t i = 0; i < (size_t)(pgLine - (char *)jhHeap) / 4096; i++) if (!jhThere[i]) { printf("page %u of malloc's is not there\n", (unsigned)i); return false; }
	return true;
}
static void *Pages_alloc(size_t bytes, size_t align) { void *p = Pages_take(bytes, align, PAGES_LEAVE); if (p != NULL) { memset(p, 0, bytes); } return p; }
enum { PAGE_NONE, PAGE_FREE, PAGE_FIRST, PAGE_ON };
static int pg_kind(uint32_t i) { return bit_at(pages.open, i) ? (bit_at(pages.none, i) ? PAGE_NONE : PAGE_FREE) : bit_at(pages.first, i) ? PAGE_FIRST : PAGE_ON; }
/* the counts are the pages' */
static bool pg_right(void)
{
	uint32_t n[4] = {0};
	for (uint32_t i = 0; i < pages.count; i++) {
		n[pg_kind(i)]++;
		if ((pg_kind(i) != PAGE_NONE) != jhThere[PG_FROM + i]) { printf("page %u is not what it is said to be\n", (unsigned)i); return false; }
	}
	if (n[PAGE_FREE] != pages.free || n[PAGE_FIRST] + n[PAGE_ON] != pages.held || ((pages.held + pages.free + pages.spare != pages.taken + pgOwn || (int)pages.spare != jhLeft || !pg_malloc_whole())) || pgLine < pgEnd) {
		printf("free %u of %u, in blocks %u of %u, spare %u, taken %u\n", (unsigned)pages.free, (unsigned)n[PAGE_FREE], (unsigned)pages.held, (unsigned)(n[PAGE_FIRST] + n[PAGE_ON]),
			(unsigned)pages.spare, (unsigned)pages.taken);
		return false;
	}
	return true;
}
enum { PG_MANY = 150 };
static unsigned char *pgBlock[PG_MANY];
static size_t pgBytes[PG_MANY];
/* many blocks come, go and grow: each keeps what is in it */
static int pg_mixed(int from)
{
	uint32_t seed = 12345u + (uint32_t)(from < 0 ? -from : from);
	memset(pgBlock, 0, sizeof pgBlock);
	pg_begin(2300); /* (6144 addresses) */
	jhNo = from;
	for (int turn = 0; turn < 4000; turn++) {
		seed = seed * 1103515245u + 12345u;
		const int i = (int)(seed >> 16) % PG_MANY;
		seed = seed * 1103515245u + 12345u;
		const size_t bytes = 16384 + (seed >> 8) % (turn % 50 == 0 ? 900000 : 90000);
		const uint32_t no = pages.refused;
		const bool room = Pages_room(bytes, turn % 2 ? 16384 : 4096, PAGES_LEAVE); /* (what it is asked, and nothing is moved for the answer) */
		if (pgBlock[i] != NULL) {
			for (size_t k = 0; k < pgBytes[i]; k += 1000) if (pgBlock[i][k] != (unsigned char)(i + 1)) { printf("block %d has another one's bytes\n", i); return 1; }
			if (turn % 3 == 0 && Pages_grow(pgBlock[i], bytes)) {
				pgBytes[i] = bytes;
				memset(pgBlock[i], i + 1, pgBytes[i]);
			} else {
				Pages_free(pgBlock[i]);
				pgBlock[i] = NULL;
			}
		} else if ((pgBlock[i] = Pages_alloc(bytes, turn % 2 ? 16384 : 4096)) != NULL) {
			if (turn % 2 && ((uintptr_t)pgBlock[i] & 16383) != ((uintptr_t)0)) { printf("not at the address asked for\n"); return 1; }
			for (size_t k = 0; k < bytes; k++) if (pgBlock[i][k] != 0) { printf("a block is not clear\n"); return 1; }
			pgBytes[i] = bytes;
			memset(pgBlock[i], i + 1, bytes);
			if (!room) { printf("a block of %u bytes, and there was no room said (turn %d)\n", (unsigned)bytes, turn); return 1; }
		} else if (pages.refused == no && room) {
			printf("room for %u bytes, and no block (turn %d)\n", (unsigned)bytes, turn);
			return 1;
		} else if (pages.refused == no && pages.free + pages.spare > bytes / 4096 + 80) {
			printf("%u pages free, and no addresses side by side for %u (turn %d)\n", (unsigned)(pages.free + pages.spare), (unsigned)(bytes / 4096), turn);
			return 1;
		}
		if (turn % 7 == 0) { /* malloc wants some more, and gives some back */
			const size_t want = 100 + (seed >> 9) % 30000;
			if ((size_t)(pgLine - pgEnd) >= want || (Pages_give(want) && (size_t)(pgLine - pgEnd) >= want)) { pgEnd += want; }
			if (turn % 70 == 0) { pgEnd = pgLine - (pgLine - pgEnd > 1 << 20 ? pgLine - pgEnd : 1 << 20); }
		}
		if (turn % 100 == 0 && !pg_right()) { return 1; }
	}
	if (from != 0 && pages.refused == 0) { printf("the system was never refused\n"); return 1; }
	if (from == 0) { /* the program ends with blocks in use: all lies where it was */
		Pages_end();
		const int line = (int)((pgLine - (char *)jhHeap) / 4096) + (int)pages.taken;
		for (int i = 0; i < 2 * JH_PAGES; i++) if (jhThere[i] != (i < PG_FROM + (int)pgOwn)) { printf("at the end page %d is %d (line %d)\n", i, jhThere[i], line); return 1; }
		return jhLeft != 0;
	}
	for (int i = 0; i < PG_MANY; i++) if (pgBlock[i] != NULL) { Pages_free(pgBlock[i]); }
	while (Pages_give(0)) { }
	if (!pg_right() || pages.held != 0 || (from > 0 && pages.taken > 1)) { printf("not everything went back\n"); return 1; }
	return 0;
}
/* the small blocks from the bottom of the addresses, the large ones from the top, so that neither cuts up the other's places (Battle Panic: 10 MB
   free, no 64 pages side by side); and the other's half is used before a block is refused */
static int pg_addresses(void)
{
	pg_begin(2300);
	uintptr_t small = 0, large = UINTPTR_MAX;
	for (int i = 0; i < 30; i++) {
		uintptr_t a = (uintptr_t)Pages_alloc(50 * 4096, 4096), b = (uintptr_t)Pages_alloc(16384, 16384);
		if (a == 0 || b == 0) { printf("no room at %d\n", i); return 1; }
		large = a < large ? a : large;
		small = b > small ? b : small;
	}
	if (small >= large) { printf("a small block lies among the large ones\n"); return 1; }
	int n = 0;
	while (Pages_alloc(20 * 4096, 4096) != NULL) { n++; }
	if (pages.free + pages.spare > 30 || !pg_right()) { printf("%u pages free after %d blocks\n", (unsigned)(pages.free + pages.spare), n); return 1; }
	return 0;
}
static void *pg_alloc(size_t bytes) { return Pages_alloc(bytes, (bytes & 16383) == 0 ? 16384 : 4096); }
static bool pg_room(size_t bytes) { return Pages_room(bytes, (bytes & 16383) == 0 ? 16384 : 4096, PAGES_LEAVE); }
/* the collector's large blocks: there, and no collection for one while there is memory, in whatever pages */
static TEST_NOINLINE int pg_gc(void)
{
	static unsigned char *kept[PG_MANY];
	as3_gc_add_root(kept, sizeof kept);
	pg_begin(1024 + 64); /* 4 MB, and what stays with malloc */
	memset(pgBlock, 0, sizeof pgBlock); /* (old addresses in a global keep what is there now) */
	as3_gc_spare_free = Pages_free, as3_gc_spare_has = Pages_has;
	as3_gc_paged_alloc = pg_alloc, as3_gc_paged_grow = Pages_grow, as3_gc_paged_has = Pages_has;
	const uint32_t runs = as3_gc_runs;
	int n = 0;
	for (; n < 100; n++) { /* 3.2 MB */
		AS3_STORE_WB(unsigned char *, kept[n], as3_alloc_atomic(32000));
		if (!Pages_has(kept[n])) { printf("block %d is malloc's\n", n); return 1; }
	}
	for (int i = 0; i < n; i += 2) { as3_gc_drop(kept[i]); kept[i] = NULL; } /* every other one: no hole over 32 KB */
	unsigned char *large = as3_alloc_atomic(1500 * 1024);
	if (!Pages_has(large) || as3_gc_runs != runs) { printf("no room for a large block in the pages of many: there %d, %d collections\n", Pages_has(large), (int)(as3_gc_runs - runs)); return 1; }
	for (int i = 0; i < 1500 * 1024; i++) if (large[i] != 0) { printf("the large block is not clear\n"); return 1; }
	as3_gc_drop(large);
	/* the pool's small blocks are in chunks of pages: what a few that live leave is there for a large one */
	for (int i = 0; i < n; i++) { kept[i] = NULL; }
	scrub_stack();
	as3_gc_collect(); as3_gc_collect(); (void)as3_gc_spare_give();
	static uintptr_t *few[PG_MANY];
	as3_gc_add_root(few, sizeof few);
	for (int i = 0; i < 24000; i++) { /* ~1.5 MB, one of 400 is kept */
		uintptr_t *b = as3_gc_alloc(40, 0);
		if (i % 400 == 0) { AS3_STORE_WB(uintptr_t *, few[i / 400], b); b[0] = (uintptr_t)i; }
	}
	int there = 0; /* (the first ones may lie in chunks of before) */
	for (int i = 0; i < 60; i++) { there += Pages_has(few[i]); }
	if (there < 30) { printf("%d of 60 small blocks in pages\n", there); return 1; }
	as3_gc_collect(); as3_gc_collect(); (void)as3_gc_spare_give();
	const uint32_t before = as3_gc_runs;
	large = as3_alloc_atomic(2700 * 1024);
	if (!Pages_has(large) || as3_gc_runs - before > 2) { printf("no room beside a few small blocks: %u pages held\n", (unsigned)pages.held); return 1; }
	for (int i = 0; i < 24000; i += 400) { if (few[i / 400][0] != (uintptr_t)i) { printf("small block %d is another one's\n", i); return 1; } }
	as3_gc_drop(large);
	/* a list grows from malloc's small one into the pages, and on there */
	unsigned char *list = as3_gc_alloc(6000, 0);
	AS3_STORE_WB(unsigned char *, kept[0], list);
	for (size_t size = 6000, next; size < 800000; size = next) {
		memset(list, 7, size);
		next = size * 3 / 2;
		list = as3_gc_grow(list, next);
		AS3_STORE_WB(unsigned char *, kept[0], list);
		for (size_t k = 0; k < next; k++) if (list[k] != (k < size ? 7 : 0)) { printf("byte %lu of a grown block is %d\n", (unsigned long)k, list[k]); return 1; }
		if (next > 20000 && !Pages_has(list)) { printf("a grown block is malloc's\n"); return 1; }
	}
	/* every page in use: a small block that may be refused is, and does not go to malloc, which it would fill with holes */
	static void *chain;
	as3_gc_add_root(&chain, sizeof chain);
	int tries = 0;
	for (void **b; tries < 6000 && (b = as3_gc_try(2000, false)) != NULL; tries++) { /* (12 MB, of 4 that there are) */
		AS3_STORE_WB(void *, b[0], chain);
		chain = b;
	}
	if (tries >= 6000) { printf("small blocks went on in malloc's memory when no page was free\n"); return 1; }
	for (void **b = chain, **next; b != NULL; b = next) { next = b[0]; b[0] = NULL; } /* (an old word on the stack keeps one of them, not all) */
	chain = NULL;
	memset(kept, 0, sizeof kept), memset(few, 0, sizeof few);
	list = large = NULL;
	scrub_stack();
	for (int i = 0; i < 3; i++) as3_gc_collect();
	(void)as3_gc_spare_give();
	if (pages.held > 300 || !pg_right()) {
		for (uint32_t i = 0; i < pages.count; i++) if (pg_kind(i) == PAGE_FIRST) { printf("%u:%u ", (unsigned)i, (unsigned)pages_of(i)); }
		printf("%u pages kept by the dead\n", (unsigned)pages.held);
		return 1;
	}
	return 0;
}
static int check_pages(int argc, char **argv)
{
	(void)argc, (void)argv;
	unsigned char *raw = malloc((2 * JH_PAGES + 64) * 4096u);
	jhHeap = (unsigned char *)(((uintptr_t)raw + 65535) & ~(uintptr_t)65535);
	/* (0: never refused; n: call n alone; -n: that one and all after it) */
	for (int no = 0; no < 60; no = no == 0 ? 1 : no + 7) {
		if (pg_mixed(no) || (no > 0 && pg_mixed(-no))) { printf("(call %d refused)\n", no); return 1; }
	}
	if (pg_addresses()) { return 1; }
	/* 15 MB of addresses, 2 MB of memory: what every second block leaves is enough for one of half of it */
	pg_begin(512 + 64);
	int n = 0;
	while (n < PG_MANY && (pgBlock[n] = Pages_alloc(20000, 4096)) != NULL) { n++; }
	if (n != 512 / 5) { printf("%d blocks of 5 pages in 512\n", n); return 1; }
	for (int i = 0; i < n; i += 2) { Pages_free(pgBlock[i]); }
	const uint32_t room = pages.free + pages.spare;
	if (Pages_alloc((size_t)room * 4096, 4096) == NULL || !pg_right()) { printf("%u free pages, and no block of them\n", (unsigned)room); return 1; }
	if (Pages_alloc(4096, 4096) != NULL) { printf("a page more than there are\n"); return 1; }
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	if (pg_gc()) { return 1; }
	printf("ok\n");
	return 0;
}

/* @gc_room: ASKING FOR ROOM TAKES NONE. "Is there room for this picture's pixels?" was a block taken and dropped again; while a marking goes on a dropped block
   stays until its end, so each question took what it asked about, and the next one heard no: 288 MB of questions in one frame of Battle Panic (Azahar,
   64 MB, 2027-01-01) */
static int check_gc_room(int argc, char **argv)
{
	(void)argc, (void)argv;
	static void *many[3000];
	unsigned char *raw = malloc((2 * JH_PAGES + 64) * 4096u);
	jhHeap = (unsigned char *)(((uintptr_t)raw + 65535) & ~(uintptr_t)65535);
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(many, sizeof many);
	as3_gc_enabled = true;
	pg_begin(1024 + 64); /* 4 MB, and what stays with malloc */
	as3_gc_spare_free = Pages_free, as3_gc_spare_has = Pages_has;
	as3_gc_paged_alloc = pg_alloc, as3_gc_paged_grow = Pages_grow, as3_gc_paged_has = Pages_has;
	as3_gc_paged_room = pg_room;
	for (int marking = 0; marking < 2; marking++) {
		const size_t made = as3_allocated;
		const uint32_t held = pages.held, runs = as3_gc_runs, since = (uint32_t)as3_gc_sinceLast;
		as3_gc_marking = marking != 0; /* (as in the middle of one) */
		int yes = 0;
		for (int i = 0; i < 50; i++) { yes += as3_gc_room(2u << 20); }
		const bool most = as3_gc_room(6u << 20);
		as3_gc_marking = false;
		if (yes != 50 || most || pages.held != held || as3_allocated != made || as3_gc_runs != runs || (uint32_t)as3_gc_sinceLast != since) {
			printf("%s: room for 2 MB of 4 was there %d of 50 times, for 6 MB %d; %u pages more held, %u KB made, %u collections\n", marking ? "while marking" : "at rest", yes, most,
				(unsigned)(pages.held - held), (unsigned)((as3_allocated - made) / 1024), (unsigned)(as3_gc_runs - runs));
			return 1;
		}
	}
	/* and the answer is what a block gets */
	for (size_t size = 40000; size < (5u << 20); size = size * 5 / 4) {
		const bool said = as3_gc_room(size);
		void *p = as3_gc_try(size, true);
		if (said != (p != NULL)) { printf("room for %u bytes: said %d, a block %d\n", (unsigned)size, said, p != NULL); return 1; }
		as3_gc_drop(p);
	}
	printf("ok\n");
	return 0;
}

/* @pages_malloc (2027-01-01): platform/common/pages_malloc.h: the whole program's large blocks. malloc is the PC's, and counted */
#include "platform/common/pages_malloc.h"
static int pmReal, pmLocked;
static void *pm_take(size_t n) { void *p = malloc(n); pmReal += p != NULL; return p; }
static void pm_give(void *p) { pmReal -= p != NULL; free(p); }
static size_t pm_size(void *p) { return ((size_t *)p)[-1]; }
static void *pm_take_sized(size_t n) { size_t *p = pm_take(n + 16); if (p == NULL) { return NULL; } p[1] = n; return p + 2; }
static void pm_give_sized(void *p) { pm_give(p != NULL ? (size_t *)p - 2 : NULL); }
static void *pm_resize(void *p, size_t n) { size_t *q = realloc((size_t *)p - 2, n + 16); q[1] = n; return q + 2; }
static void *pm_aligned(size_t align, size_t n) { (void)align, (void)n; return NULL; }
static void pm_lock(bool take) { pmLocked += take ? 1 : -1; if (pmLocked < 0 || pmLocked > 3) { printf("the lock is held %d times\n", pmLocked); exit(1); } }
static bool pm_is(const unsigned char *p, size_t n, unsigned char v) { for (size_t i = 0; i < n; i++) if (p[i] != v) { return false; } return true; }
static int check_pages_malloc(int argc, char **argv)
{
	(void)argc, (void)argv;
	unsigned char *raw = malloc((2 * JH_PAGES + 64) * 4096u);
	jhHeap = (unsigned char *)(((uintptr_t)raw + 65535) & ~(uintptr_t)65535);
	pagesReal = (PagesReal){pm_take_sized, pm_give_sized, pm_resize, pm_aligned, pm_size, pm_lock};
	memset(&pages, 0, sizeof pages);
	unsigned char *early = PagesMalloc_malloc(40000); /* before there are pages */
	if (early == NULL || pmReal != 1) { printf("a block before the start\n"); return 1; }
	memset(early, 9, 40000);
	pg_begin(512 + 64); /* 2 MB */
	unsigned char *small = PagesMalloc_malloc(1000), *large = PagesMalloc_calloc(100, 1000);
	if (pmReal != 2 || Pages_has(small) || !Pages_has(large) || !pm_is(large, 100000, 0)) { printf("a small block is malloc's and a large one the pages': %d\n", pmReal); return 1; }
	memset(small, 3, 1000), memset(large, 4, 100000);
	/* from malloc to the pages, on there, smaller there, and back */
	small = PagesMalloc_realloc(small, 50000);
	if (!Pages_has(small) || pmReal != 1 || !pm_is(small, 1000, 3)) { printf("a block that grew large\n"); return 1; }
	memset(small, 3, 50000);
	small = PagesMalloc_realloc(small, 300000);
	if (!Pages_has(small) || !pm_is(small, 50000, 3) || !pm_is(large, 100000, 4)) { printf("a large block that grew\n"); return 1; }
	memset(small, 3, 300000);
	const uint32_t held = pages.held;
	small = PagesMalloc_realloc(small, 20000);
	if (!Pages_has(small) || pages.held >= held - 60 || !pm_is(small, 20000, 3)) { printf("a block made smaller holds %u pages\n", (unsigned)pages.held); return 1; }
	small = PagesMalloc_realloc(small, 500);
	if (Pages_has(small) || pmReal != 2 || !pm_is(small, 500, 3)) { printf("a block made small\n"); return 1; }
	early = PagesMalloc_realloc(early, 60000);
	if (!Pages_has(early) || pmReal != 1 || !pm_is(early, 40000, 9)) { printf("the block of before the start\n"); return 1; }
	/* all pages in use: who cannot make room (the C library's callers, the collector's lists) still gets what was kept for malloc, a while */
	unsigned char *all[100];
	int n = 0, few = 0;
	while (n < 99 && (all[n] = Pages_alloc(65536, 4096)) != NULL) { n++; }
	while (Pages_alloc(4096, 4096) != NULL) { }
	while (few < 20 && PagesMalloc_malloc(8200) != NULL) { few++; }
	if (few < 10 || pages_gap() < 8) { printf("%d blocks of 8 KB when all is full, %u pages left for malloc\n", few, (unsigned)pages_gap()); return 1; }
	for (uint32_t i = 0; i < pages.count; i++) { if (pg_kind(i) == PAGE_FIRST && pages_at(i) != (uintptr_t)large && pages_at(i) != (uintptr_t)early) { Pages_free((void *)pages_at(i)); } }
	(void)all;
	/* more than the pages have is not malloc's either, and a block that cannot grow stays; too large a number is none */
	if (PagesMalloc_malloc(3u << 20) != NULL || PagesMalloc_realloc(small, 3u << 20) != NULL || pmReal != 1 || !pm_is(small, 500, 3) ||
		PagesMalloc_realloc(large, 3u << 20) != NULL || !pm_is(large, 100000, 4) || PagesMalloc_calloc(SIZE_MAX / 2, 3) != NULL) { printf("a block there are no pages for\n"); return 1; }
	/* the system says no: no block, and the next one is there when it says yes again */
	jhNo = -1;
	unsigned char *more = PagesMalloc_malloc(pages.free * 4096u + 4096);
	if (more != NULL || !pg_right()) { printf("a block without the system\n"); return 1; }
	jhNo = 0;
	if ((more = PagesMalloc_malloc(1200u << 10)) == NULL) { printf("no block after the system said no once\n"); return 1; }
	PagesMalloc_free(NULL);
	PagesMalloc_free(more), PagesMalloc_free(early), PagesMalloc_free(small);
	if (PagesMalloc_realloc(large, 0) != NULL) { printf("a block of nothing\n"); return 1; }
	while (PagesMalloc_room(0)) { }
	if (pmReal != 0 || pmLocked != 0 || !pg_right() || pages.held != 0 || pages.taken > 1) { printf("not everything went back: %d of malloc, %u pages, lock %d\n", pmReal, (unsigned)pages.held, pmLocked); return 1; }
	printf("ok\n");
	return 0;
}

/* @num_str (2027-01-01): a number's text is the shortest that reads back as it, found with three tries at most. It was looked for from one
   digit on, with a snprintf and a strtod each, 17 of them for 0.1 + 0.2: a seventh of a level's loading (Battle Panic, Azahar) */
static int check_num_str(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const Number some[] = {0.1, 0.5, 1.25, 0.1 + 0.2, 1.0 / 3, 2.0 / 3, 123456.789, 1e21, 1.5e21, 1e-6, 1e-7, 1.3e-7, 5e-324, 2.5e-310, 2.2250738585072014e-308, 1.7976931348623157e308,
		9007199254740993.0, 0.30000000000000004, 4.35, 100.01, 299.99999999999994, 1e-5, 123456789012345680000.0};
	uint64_t seed = 88172645463325252ull;
	const uint32_t before = as3_num_tries;
	uint32_t made = 0;
	for (int i = 0; i < 60000; i++) {
		seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17;
		Number n;
		if (i < (int)(sizeof some / sizeof *some)) {
			n = some[i];
		} else if (i % 3 == 0) {
			memcpy(&n, &seed, sizeof n); /* any bits */
		} else if (i % 3 == 1) {
			n = (Number)(seed % 2000000u) / 1000.0 - 1000; /* as in games: a few digits behind the point */
		} else {
			n = (Number)(seed % 100000u) * 0.017453292519943295;
		}
		if (n != n || n - n != 0 || n == as3_floor(n)) { continue; }
		const char *s = as3_num_str(n);
		char e[40], want[24], got[400];
		int p = 0, k = 0, g = 0;
		for (; p <= 16; p++) { snprintf(e, sizeof e, "%.*e", p, fabs(n)); if (strtod(e, NULL) == fabs(n)) { break; } }
		for (const char *q = e; *q != 0 && *q != 'e'; q++) if (*q >= '0' && *q <= '9') { want[k++] = *q; }
		for (const char *q = s; *q != 0 && *q != 'e'; q++) if (*q >= '0' && *q <= '9' && (g > 0 || *q != '0')) { got[g++] = *q; }
		while (k > 1 && want[k - 1] == '0') { k--; }
		while (g > 1 && got[g - 1] == '0') { g--; }
		if (strtod(s, NULL) != n || g != k || memcmp(want, got, (size_t)k) != 0) { printf("%.17g is written %s, not with the digits of %s\n", n, s, e); return 1; }
		made++;
	}
	if (as3_num_tries - before > made * 3 + 400) { printf("%u tries for %u numbers\n", (unsigned)(as3_num_tries - before), (unsigned)made); return 1; }
	printf("ok\n");
	return 0;
}

/* @list_far (2026-12-24, as3/list_far.h): an item of an Array far past the others costs an item, not 17 MB of empty places */
static int check_list_far(int argc, char **argv)
{
	(void)argc, (void)argv;
	const size_t before = as3_gc_sinceLast;
	As3List *l = List_new();
	for (int i = 0; i < 40; i++) {
		List_set(l, (1000 + i) * 2048 + 1000, any_num(i));
	}
	const size_t made = as3_gc_sinceLast - before;
	if (made > 16384) { printf("40 far items took %u KB\n", (unsigned)(made / 1024)); return 1; }
	if (List_length(l) != 1039u * 2048 + 1001 || any_to_num(List_get(l, 1039 * 2048 + 1000)) != 39) { printf("not what was stored\n"); return 1; }
	printf("ok\n");
	return 0;
}

/* @gc_float (2026-12-23): what is made while an incremental collection marks counts as live in it. A program that makes much and
 * keeps little (Hack Slash Crawl: 1 MB a frame, 20 MB kept) was thought to keep more after every collection, the next one began
 * at twice that, and its memory doubled each time: 27, 63, 139, 331, 724 MB. */
static TEST_NOINLINE void float_frame(void)
{
	static void **held; /* the frame's blocks, let go by the next frame */
	static bool rooted;
	if (!rooted) {
		as3_gc_add_root(&held, sizeof held);
		rooted = true;
	}
	held = NULL;
	for (int i = 0; i < 8000; i++) {
		void **b = as3_gc_alloc(128, 0);
		as3_store_ptr(&b[0], held);
		held = b;
	}
}

static int check_gc_float(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	chain_blocks(160000); /* kept: ~10 MB */
	as3_gc_collect();
	uint32_t kept = as3_gc_lastLiveKB, most = 0, runs = as3_gc_runs;
	for (int f = 0; f < 700; f++) {
		float_frame();
		as3_gc_safe_point();
		most = as3_gc_lastLiveKB > most ? as3_gc_lastLiveKB : most;
	}
	printf("kept %u KB, thought live at most %u KB, %u collections\n", kept, most, as3_gc_runs - runs);
	if (most > kept + 20 * 1024) { /* (34 MB before, 23 after) */
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gc_table_reserve: as3gc.c gc_table_grow: a collector table that cannot grow while the reserve is held (Snailiad's new game, Azahar, 2026-12-02) */
static int check_gc_table_reserve(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	for (int i = 0; i < 64; i++)
		as3_gc_safe_point(); /* takes the reserve, a piece a frame */
	enum { N = 20000 };
	void **head = NULL;
	for (int i = 0; i < N; i++) { /* a chain: the marking's list (todo) and the minor's survivors grow past their first size */
		void **b = as3_gc_alloc(2 * sizeof(void *), 0);
		b[0] = head, b[1] = (void *)(uintptr_t)i;
		head = b;
		markingChain = (void *)head;
	}
	as3_gc_tablesNeedReserve = true;
	as3_gc_collect();
	as3_gc_collect();
	as3_gc_tablesNeedReserve = false;
	int n = 0;
	for (void **b = markingChain; b != NULL; b = b[0], n++)
		if (!as3_gc_is_live(b) || (int)(uintptr_t)b[1] != N - 1 - n) { printf("block %d of the chain is wrong\n", n); return 1; }
	if (n != N) { printf("the chain has %d blocks, not %d\n", n, (int)N); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gc_list_pieces: the collector's lists when the heap has no large piece: Happy Wheels' marking list could not grow to 512 KB
   (Azahar, 2026-12-23). A wide array makes 100 000 blocks wait at once; no list may ask for more than 128 KB for them */
static int check_gc_list_pieces(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	enum { WIDE = 100000 };
	for (int incremental = 0; incremental < 2; incremental++) {
		as3_gc_enabled = false;
		void **wide = as3_gc_alloc((WIDE + 1) * sizeof(void *), 0);
		markingChain = (void *)wide;
		for (int i = 0; i < WIDE; i++) {
			uint32_t *leaf = as3_gc_alloc(4 * sizeof(void *), 0);
			leaf[0] = (uint32_t)i;
			AS3_STORE_WB(void *, wide[i], leaf);
		}
		as3_gc_enabled = true;
		as3_gc_incremental = incremental != 0;
		as3_gc_tableMost = 16384u * sizeof(void *);
		as3_gc_collect();
		for (int i = 0; i < 40; i++)
			as3_gc_safe_point();
		as3_gc_collect();
		as3_gc_tableMost = 0;
		for (int i = 0; i < WIDE; i++)
			if (!as3_gc_is_live(wide[i]) || *(uint32_t *)wide[i] != (uint32_t)i) { printf("block %d is wrong\n", i); return 1; }
	}
	printf("ok\n");
	return 0;
}

/* @gc_minor_pieces (2026-12-24): the lists of a minor collection in a heap of small holes: many old blocks written to, many made by C code,
   many large young ones; none of them may ask for more than 8 KB in one piece. Battle Panic ended, "the collector's remembered list could
   not grow to 41 KB", with 3.4 MB free in holes (Azahar, 64 MB) */
static int check_gc_minor_pieces(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 30000, LARGE = 3000 };
	const size_t most = 2049u * sizeof(void *) + 64;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = true;
	void **all = as3_gc_alloc((MANY + LARGE) * sizeof(void *), 0);
	markingChain = (void *)all;
	for (int i = 0; i < MANY; i++) {
		void **old = as3_gc_alloc(4 * sizeof(void *), 0); /* (not AS3_GC_NEW: made by C code) */
		AS3_STORE_WB(void *, all[i], old);
	}
	for (int turn = 0; turn < 3; turn++) {
		as3_gc_tableMost = most;
		for (int i = 0; i < MANY; i++) {
			uint32_t *leaf = as3_gc_alloc(4 * sizeof(void *), AS3_GC_NEW);
			leaf[0] = (uint32_t)(i + turn);
			AS3_STORE_WB(void *, ((void **)all[i])[1], leaf);
		}
		as3_gc_tableMost = 0; /* (the index of the large blocks is one piece still) */
		for (int i = 0; i < LARGE; i++) {
			uint32_t *leaf = as3_gc_alloc(5000, AS3_GC_NEW);
			leaf[0] = (uint32_t)(i + turn);
			AS3_STORE_WB(void *, all[MANY + i], leaf);
		}
		as3_gc_tableMost = most;
		as3_gc_minor_at_safe_point();
		as3_gc_tableMost = 0;
		for (int i = 0; i < MANY + LARGE; i++) {
			uint32_t *leaf = i < MANY ? ((void **)all[i])[1] : all[i];
			if (!as3_gc_is_live(leaf) || leaf[0] != (uint32_t)((i < MANY ? i : i - MANY) + turn)) {
				printf("turn %d: block %d is wrong\n", turn, i);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @gc_block_pieces (2026-12-24): thousands of blocks outside the pool, and the collector's index of them asks for no more than 16 KB in one
   piece (Battle Panic, as3gc.c blockPiece); every second one goes, the others stay what they were */
static int check_gc_block_pieces(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 9000 };
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	uint32_t **all = as3_gc_alloc(MANY * sizeof *all, 0);
	markingChain = (void *)all;
	as3_gc_tableMost = 2048u * sizeof(void *) + 64;
	for (int turn = 0; turn < 3; turn++) {
		for (int i = turn; i < MANY; i += turn + 1) {
			uint32_t *p = as3_gc_alloc(5000, AS3_GC_ATOMIC);
			p[0] = (uint32_t)i;
			AS3_STORE_WB(uint32_t *, all[i], p);
		}
		as3_gc_collect();
		for (int i = 0; i < MANY; i++) {
			if (!as3_gc_is_live(all[i]) || all[i][0] != (uint32_t)i) {
				printf("turn %d: block %d is wrong\n", turn, i);
				return 1;
			}
		}
	}
	as3_gc_tableMost = 0;
	as3_gc_check_all("the end");
	printf("ok\n");
	return 0;
}

/* @gc_sorted_room (2026-12-24): a collection asks for no memory for its index of the blocks by address: it runs because there is none left.
   Battle Panic ended with 15.5 MB of dead pictures: 16 KB for that index were in no hole, so nothing was collected, silently (Azahar,
   64 MB) */
static int check_gc_sorted_room(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 6000 }; /* (three pieces of 2048) */
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	uint32_t **all = as3_gc_alloc(MANY * sizeof *all, 0);
	markingChain = (void *)all;
	for (int turn = 0; turn < 3; turn++) {
		for (int i = 0; i < MANY; i++) {
			uint32_t *p = as3_gc_alloc(5000, AS3_GC_ATOMIC);
			p[0] = (uint32_t)i;
			AS3_STORE_WB(uint32_t *, all[i], p);
		}
		const uint32_t runs = as3_gc_runs;
		as3_gc_failTables = true;
		as3_gc_incremental = turn == 2;
		as3_gc_collect();
		as3_gc_incremental = false;
		as3_gc_failTables = false;
		if (as3_gc_runs == runs || as3_gc_lastLiveKB > MANY * 5200u / 1024u) {
			printf("turn %d: %u collections, %u KB live\n", turn, (unsigned)(as3_gc_runs - runs), (unsigned)as3_gc_lastLiveKB);
			return 1;
		}
		for (int i = 0; i < MANY; i++) {
			if (!as3_gc_is_live(all[i]) || all[i][0] != (uint32_t)i) {
				printf("turn %d: block %d is wrong\n", turn, i);
				return 1;
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @final_full: as3gc.c final_put when its table cannot grow (code scan KS-49) */
static int check_final_full(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	/* 800 blocks with a finalizer, made while the collector is off (a collection on the way would empty
	   the table): the first table (1024) passes three quarters at 768 and would grow */
	make_finals(0, 700); /* (in a function: no pointer to them stays on this stack) */
	as3_gc_failTables = true;
	make_finals(700, 800);
	finalsRun = 0;
	scrub_stack(); /* the pointers make_finals left on the stack */
	as3_gc_enabled = true;
	as3_gc_collect();
	as3_gc_collect(); /* finishes the lazy sweep of the first one (mark_begin): the finalizers run there */
	printf("%d finalizers ran\n", finalsRun);
	if (finalsRun < 790) { return 1; } /* 800 made; one may still be on the stack (the scan is conservative). Dropped entries: about 33 */
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @final_many: 9000 blocks with a finalizer while no piece of memory over 16 KB can be had: each finalizer runs (as3gc.c FinalEntry) */
static int check_final_many(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_tableMost = 2048u * sizeof(void *) + 64;
	for (int turn = 0; turn < 2; turn++) { /* (the second time in the places of the first) */
		as3_gc_enabled = false;
		finalsRun = 0;
		make_finals(0, 9000);
		scrub_stack();
		as3_gc_enabled = true;
		as3_gc_collect();
		as3_gc_collect();
		if (finalsRun < 8998) {
			printf("turn %d: %d of 9000 finalizers ran\n", turn, finalsRun);
			return 1;
		}
	}
	as3_gc_tableMost = 0;
	printf("ok\n");
	return 0;
}

static char *spreadAt, *spreadFrom, *spreadTo;
static void *spread_take(size_t n) { char *p = spreadAt; if ((size_t)(spreadTo - p) < n + 16384) { return NULL; } spreadAt += (n + 16383) & ~(size_t)16383; memset(p, 0, n); return p; }
static bool spread_has(const void *p) { return (const char *)p >= spreadFrom && (const char *)p < spreadTo; }
static void spread_give(void *p) { (void)p; }
/* @final_spread: as3gc.c final_hash: blocks of one size lie at a fixed distance. With a power of two (BitmapData grown
   to a 256-byte slot) the hash used few places of its table and each look-up passed hundreds of others: the first
   frame of Naya's Quest took 34 s instead of 4 (Azahar, 2026-12-21) */
static int check_final_spread(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { N = 8000, HEAP = 40 << 20 };
	static void *made[N];
	/* the console's heap: the pool's chunks one after another (malloc's on the PC lie anywhere) */
	char *heap = malloc(HEAP);
	spreadAt = (char *)(((uintptr_t)heap + 16383) & ~(uintptr_t)16383), spreadFrom = heap, spreadTo = heap + HEAP;
	as3_gc_paged_alloc = spread_take, as3_gc_paged_has = spread_has, as3_gc_spare_has = spread_has, as3_gc_spare_free = spread_give;
	for (int size = 104; size <= 504; size += 8) {
		if (size > 128 && size < 232) {
			size = 232;
		} else if (size > 256 && size < 488) {
			size = 488;
		}
		for (int i = 0; i < N; i++) {
			made[i] = as3_gc_alloc((size_t)size, 0);
			as3_gc_set_finalizer(made[i], count_final);
		}
		as3_gc_finalSteps = 0;
		for (int i = 0; i < N; i++) {
			as3_gc_set_finalizer(made[i], NULL);
		}
		if (as3_gc_finalSteps > 8 * N) {
			printf("%d-byte blocks: %.1f places passed for each finalizer\n", size, as3_gc_finalSteps / (double)N);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @gc_grow_twice: as3gc.c nursery_moved: a block twice in freshOld (code scan KS-50) */
static int check_gc_grow_twice(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = true;
	void **b = as3_gc_alloc(16384, 0);
	markingChain = (void *)b;
	as3_gc_minor_at_safe_point(); /* b is old now */
	as3_gc_remember_block(b);
	as3_gc_remember_block(b); /* twice in the list */
	b = as3_gc_grow(b, 65536); /* moves it (realloc) */
	markingChain = (void *)b;
	void **y = as3_gc_alloc(64, AS3_GC_NEW);
	y[0] = NULL;
	b[1] = y; /* written without the barrier: the block is remembered */
	as3_gc_minor_at_safe_point(); /* read the freed old place through the second entry (ASan) */
	if (!as3_gc_is_live(b[1])) { printf("the young block was freed\n"); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gc_minor_pace */
static int check_gc_minor_pace(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = true;
	as3_gc_minor_at_safe_point();
	uint32_t before = as3_gc_minors;
	for (int i = 0; i < 500; i++) as3_alloc(24);
	as3_gc_safe_point();
	uint32_t few = as3_gc_minors - before;
	for (int i = 0; i < 9000; i++) as3_alloc(24);
	as3_gc_safe_point();
	printf("minor collections: after 500 old blocks %u, after 9000 more %u\n", (unsigned)few, (unsigned)(as3_gc_minors - before));
	if (few != 0 || as3_gc_minors - before != 1) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gc_young_final: as3gc.c minor_collect: youngFinal */
static int check_gc_young_final(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = true;
	young_final_make(64);
	as3_gc_minor_at_safe_point(); /* they die */
	const int inMinor = youngFinalRan; /* there, not by a later sweep */
	youngFinalMajor = true;
	as3_gc_collect(); /* finishes the lazy sweeps first (mark_begin), before any dead block is given back */
	for (int i = 0; i < 40; i++) as3_gc_safe_point();
	printf("%d finalizers ran, %d of them in the minor collection, %d found their pixels freed\n", youngFinalRan, inMinor, youngFinalBad);
	if (inMinor < 32 || youngFinalBad != 0) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @class_extra: as3rt.c class_extra: more than 128 classes, grown and kept by the collector */
static int check_class_extra(int argc, char **argv)
{
	(void)argc, (void)argv;
	static As3Class many[200];
	for (int i = 0; i < 200; i++) { many[i].name = "Extra"; }
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	for (int i = 0; i < 200; i++) {
		Any p = dyn_get(any_class(&many[i]), "prototype");
		if (p.tag != ANY_T_OBJ) { printf("no prototype for %d\n", i); return 1; }
		dyn_set(any_class(&many[i]), "mine", any_num(i));
	}
	as3_gc_collect();
	as3_gc_collect();
	for (int i = 0; i < 200; i++) {
		Any v = dyn_get(any_class(&many[i]), "mine");
		Any p = dyn_get(any_class(&many[i]), "prototype");
		if (v.tag != ANY_T_NUM || v.u.n != i || p.tag != ANY_T_OBJ) { printf("lost the extra of %d\n", i); return 1; }
	}
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @final_reenter: a finalizer that asks for a collection: none starts inside the sweep */
static int check_final_reenter(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	make_final_block();
	scrub_stack();
	as3_gc_collect();
	as3_gc_collect();
	if (finalAgain != 1) { printf("the finalizer ran %d times\n", finalAgain); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @gc_store_field: as3.h as3_store_field (AS3_STORE_FIELD: obj->field = p, obj known): whether obj is young is read
   from its header. A store into a young pool block is not noted, into an old one or a big young one it is, and what
   was stored lives through the next minor collection */
/* two new blocks that only `old` knows: in a function of its own, or the stack would keep them alive (it is scanned) */
static TEST_NOINLINE void store_two_young(void **old, int round)
{
	void **young = as3_gc_alloc(64, AS3_GC_NEW), **newest = as3_gc_alloc(64, AS3_GC_NEW);
	((uintptr_t *)young)[3] = 0xA5u + (unsigned)round, ((uintptr_t *)newest)[3] = 0xB5u + (unsigned)round;
	if (round == 1) {
		as3_gc_remember_block(old);
		as3_gc_remember_block(old);
		old[0] = young, old[1] = newest;
	} else {
		AS3_STORE_FIELD(void *, old, old[0], young);
		AS3_STORE_FIELD(void *, old, old[1], newest);
	}
	as3_gc_alloc(64, AS3_GC_NEW); /* newest is not the block made last */
}

static int check_gc_store_field(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = true;
	void **old = as3_gc_alloc(64, AS3_GC_NEW);
	markingChain = (void *)old;
	as3_gc_minor_at_safe_point(); /* old is old now */
	void **big = as3_gc_alloc(16384, AS3_GC_NEW);
	void **young = as3_gc_alloc(64, AS3_GC_NEW);
	void **newest = as3_gc_alloc(64, AS3_GC_NEW); /* young is not the block made last */
	/* the store list is made at its first note: one store into the old block first, so before is a place in it
	   (it was NULL in the pool build, and the count below was the list's address) */
	AS3_STORE_FIELD(void *, old, old[1], newest);
	void **before = as3_gc_storeTop;
	if (before == NULL) {
		printf("a store into an old block was not noted\n");
		return 1;
	}
	AS3_STORE_FIELD(void *, young, young[0], newest);
	if (as3_gc_storeTop != before) {
		printf("a store into a young block was noted\n");
		return 1;
	}
	AS3_STORE_FIELD(void *, old, old[0], young);
	AS3_STORE_FIELD(void *, big, big[0], young);
	if (as3_gc_storeTop != before + 1) { /* old was told before: it is scanned whole */
		printf("%d places noted for a second store into an old block and one into a big young one, expected 1\n", (int)(as3_gc_storeTop - before));
		return 1;
	}
	young = newest = big = NULL;
	as3_gc_minor_at_safe_point();
	void **kept = old[0];
	if (!as3_gc_is_live(kept) || !as3_gc_is_live(kept[0]) || !as3_gc_is_live(old[1])) {
		printf("a block stored into an old one was freed\n");
		return 1;
	}
	/* after each minor collection the block is noted again, also one that C code told of (as3_gc_remember_block), and after a
	   major one too */
	for (int round = 0; round < 4; round++) {
		store_two_young(old, round);
		scrub_stack();
		if (round == 2) {
			as3_gc_collect();
		} else {
			as3_gc_minor_at_safe_point();
		}
		for (int i = 0; i < 40; i++) {
			as3_gc_safe_point(); /* a dead block looks alive until its chunk is swept */
		}
		for (int i = 0; i < 2000; i++) {
			memset(as3_gc_alloc(64, AS3_GC_NEW), 0x55, 64); /* ... and its place is given to another one */
		}
		if (!as3_gc_is_live(old[0]) || !as3_gc_is_live(old[1]) || ((uintptr_t *)old[0])[3] != 0xA5u + (unsigned)round ||
			((uintptr_t *)old[1])[3] != 0xB5u + (unsigned)round) {
			printf("round %d: a block stored into an old one was freed\n", round);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @gc_exact: AS3_GC_OBJ scans only declared pointer/Any offsets via As3Class.gcRefs, skipping numeric words. */
static int check_gc_exact(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const As3GcRef refs[] = {
		{(uint16_t)offsetof(TestExactObj, ptr), 0},
		{(uint16_t)offsetof(TestExactObj, anyVal), 1}
	};
	static const As3Class exactClass = {"TestExactObj", NULL, NULL, NULL, refs, 2};
	static const As3Class zeroClass = {"TestZeroObj", NULL, NULL, NULL, as3_gc_no_refs, 0};

	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = true;

	TestExactObj *obj = as3_alloc_class_obj(sizeof *obj);
	obj->klass = &exactClass;
	TestZeroObj *zero = as3_alloc_class_obj(sizeof *zero);
	zero->klass = &zeroClass;
	void *keptPtr = as3_alloc_atomic(32);
	void *keptAny = as3_alloc_atomic(32);
	AS3_STORE_FIELD(void *, obj, obj->ptr, keptPtr);
	AS3_STORE_WB_ANY(obj->anyVal, any_raw(keptAny));
	markingChain = (void **)obj;
	obj = NULL;
	zero = NULL;
	keptPtr = NULL;
	keptAny = NULL;

	as3_gc_collect();
	TestExactObj *liveObj = (TestExactObj *)markingChain;
	if (!as3_gc_is_live(liveObj) || !as3_gc_is_live(liveObj->ptr) || !as3_gc_is_live(liveObj->anyVal.u.p)) {
		printf("exact object or its referenced fields were collected\n");
		return 1;
	}

	/* Sub-check 1: minor GC remember_card for old AS3_GC_OBJ storing young pointers */
	as3_gc_minor_at_safe_point();
	void *yPtr = as3_alloc_atomic_young(32);
	void *yAny = as3_alloc_atomic_young(32);
	AS3_STORE_FIELD(void *, liveObj, liveObj->ptr, yPtr);
	AS3_STORE_WB_ANY(liveObj->anyVal, any_raw(yAny));
	yPtr = NULL;
	yAny = NULL;
	scrub_stack();
	as3_gc_minor_at_safe_point();
	if (!as3_gc_is_live(liveObj->ptr) || !as3_gc_is_live(liveObj->anyVal.u.p)) {
		printf("minor GC remember_card dropped young field of AS3_GC_OBJ\n");
		return 1;
	}

	/* Sub-check 2: numeric field holding pointer bit-pattern must NOT retain the target block */
	uintptr_t hidden = exact_probe_hidden(liveObj);
	scrub_stack();
	as3_gc_collect();
	as3_gc_collect();
	if (as3_gc_is_live((void *)(hidden ^ STALE_MASK))) {
		printf("numeric field num0 retained probe block (exact scan did not skip it)\n");
		return 1;
	}

	/* Sub-check 3: AS3_GC_OBJ with NULL klass must be safe */
	TestExactObj *nullK = as3_alloc_class_obj(sizeof *nullK);
	nullK->klass = NULL;
	AS3_STORE_FIELD(void *, liveObj, liveObj->ptr, nullK);
	nullK = NULL;
	scrub_stack();
	as3_gc_collect();
	if (!as3_gc_is_live(liveObj->ptr)) {
		printf("NULL klass exact object was collected\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gc_nursery_lazy_mark: AS3_GC_OBJ pool slot reuse + nursery_sweep_cls mid-incremental marking (collisionsdemo, 2026-12-13) */
static int check_gc_nursery_lazy_mark(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const As3GcRef lazyRefs[] = {
		{(uint16_t)offsetof(TestLazyObj, next), 0},
		{(uint16_t)offsetof(TestLazyObj, extra), 1}
	};
	static const As3Class lazyClass = {"TestLazyObj", NULL, NULL, NULL, lazyRefs, 2};

	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_add_root(&lazyYoungRoot, sizeof lazyYoungRoot);
	as3_gc_add_root(lazyReuseRoots, sizeof lazyReuseRoots);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	as3_gc_verify = true;
	as3_gc_nursery = as3_gc_remembering = true;

	/* Part A: freed AS3_GC_OBJ pool slots reused for AS3_GC_ATOMIC and plain blocks with invalid word 0 */
	lazy_drop_batch(&lazyClass, 256);
	scrub_stack();
	as3_gc_minor_at_safe_point();
	as3_gc_collect();
	as3_gc_collect();

	for (int i = 0; i < 256; i++) {
		uintptr_t *a = as3_alloc_atomic_young(sizeof(TestLazyObj));
		a[0] = (uintptr_t)0xDEADBEEFu;
		lazyReuseRoots[i] = a;
	}
	for (int i = 256; i < 512; i++) {
		uintptr_t *p = as3_gc_alloc(sizeof(TestLazyObj), AS3_GC_NEW);
		p[0] = (uintptr_t)0xDEADBEEFu;
		lazyReuseRoots[i] = p;
	}
	as3_gc_minor_at_safe_point();
	for (int i = 256; i < 512; i++) {
		void **p = (void **)lazyReuseRoots[i];
		void *c = as3_alloc_atomic_young(16);
		AS3_STORE_WB(void *, p[1], c);
	}
	scrub_stack();
	as3_gc_minor_at_safe_point();
	as3_gc_collect();
	for (int i = 0; i < 512; i++) {
		if (!as3_gc_is_live(lazyReuseRoots[i])) {
			printf("reused slot %d died\n", i);
			return 1;
		}
		if (i >= 256 && !as3_gc_is_live(((void **)lazyReuseRoots[i])[1])) {
			printf("child of reused plain slot %d died\n", i);
			return 1;
		}
	}
	memset(lazyReuseRoots, 0, sizeof lazyReuseRoots);

	/* Part B: dead young AS3_GC_OBJ in todo/fresh + pool_alloc -> nursery_sweep_cls mid-incremental marking */
	chain_blocks(30000);
	void **oldBox = as3_gc_alloc(64, 0);
	lazyYoungRoot = oldBox;
	as3_gc_minor_at_safe_point();
	lazy_attach_young_chain(&lazyClass, oldBox, 512);

	as3_gc_request();
	if (!as3_gc_marking) {
		printf("incremental marking did not start\n");
		return 1;
	}
	as3_gc_safe_point();
	if (!as3_gc_marking) {
		printf("incremental marking finished before minor collection\n");
		return 1;
	}
	oldBox[0] = NULL;
	oldBox = NULL;
	lazyYoungRoot = NULL;
	scrub_stack();
	as3_gc_minor_at_safe_point();
	if (!as3_gc_marking) {
		printf("incremental marking finished during minor collection\n");
		return 1;
	}
	lazy_alloc_atomic_poison(sizeof(TestLazyObj), 1024);
	while (as3_gc_marking) {
		as3_gc_safe_point();
	}
	as3_gc_collect();
	int kept = 0;
	for (void **b = markingChain; b != NULL; b = b[0]) {
		if (!as3_gc_is_live(b)) {
			printf("markingChain node %d died\n", kept);
			return 1;
		}
		kept++;
	}
	if (kept != 30000) {
		printf("markingChain length %d, expected 30000\n", kept);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gc_nursery_untouched: a nursery chunk in which no block was made since its last sweep is not gone through again, and its
   slots are handed out once each, also after some of the chunk's blocks grew old and after a full collection */
static uintptr_t **untouchedRoots;
static TEST_NOINLINE void untouched_drop(int n)
{
	for (int i = 0; i < n; i++) {
		uintptr_t *p = as3_gc_alloc(48, AS3_GC_NEW);
		p[0] = (uintptr_t)i;
	}
}
static int check_gc_nursery_untouched(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 20000, KEPT = 3000 };
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&untouchedRoots, sizeof untouchedRoots);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	as3_gc_verify = true;
	as3_gc_nursery = as3_gc_remembering = true;
	untouched_drop(MANY); /* the nursery grows to this */
	untouchedRoots = as3_gc_alloc(KEPT * sizeof *untouchedRoots, 0);
	uint32_t most = 0;
	for (int round = 0; round < 12; round++) {
		scrub_stack();
		as3_gc_minor_at_safe_point();
		for (int i = 0; i < 40; i++) {
			as3_gc_safe_point(); /* the sweep of its chunks, a few at a time */
		}
		most = as3_gc_lastNurseryChunks[4] > most ? as3_gc_lastNurseryChunks[4] : most;
		if (round == 6) {
			as3_gc_collect();
		}
		for (int i = round * 250; i < (round + 1) * 250; i++) { /* a few live on, among others that do not */
			uintptr_t *p = as3_gc_alloc(48, AS3_GC_NEW);
			if (p[0] != 0 || p[5] != 0) {
				printf("block %d is not zeroed\n", i);
				return 1;
			}
			p[0] = (uintptr_t)i, p[5] = ~(uintptr_t)i;
			AS3_STORE_WB(uintptr_t *, untouchedRoots[i], p);
			untouched_drop(3);
		}
		for (int i = 0; i < (round + 1) * 250; i++) {
			if (!as3_gc_is_live(untouchedRoots[i]) || untouchedRoots[i][0] != (uintptr_t)i || untouchedRoots[i][5] != ~(uintptr_t)i) {
				printf("round %d: block %d died or was handed out again\n", round, i);
				return 1;
			}
		}
	}
	if (most < 10) {
		printf("%lu chunks were not swept again, expected more\n", (unsigned long)most);
		return 1;
	}
	printf("ok\n");
	return 0;
}

static uintptr_t **tightRoots;

/* @gc_pool_last (2026-12-23): a small block finds no room for a new chunk: the pictures are given away for it too (as3.h as3_gc_last_hook).
   Before, only for a large block: here the program ended, OUT OF MEMORY, though much could have been read again */
static int poolLastAsked;
static bool pool_last_room(int step)
{
	poolLastAsked++;
	as3_gc_failPool = as3_gc_failBig = step != 1;
	return step == 1;
}
static int check_gc_pool_last(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 40000 };
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&tightRoots, sizeof tightRoots);
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = false;
	tightRoots = as3_gc_alloc(MANY * sizeof *tightRoots, 0);
	as3_gc_last_hook = pool_last_room;
	for (int i = 0; i < MANY; i++) {
		as3_gc_failPool = as3_gc_failBig = i >= MANY / 2 && poolLastAsked == 0; /* (nor a hole for the block alone: @gc_pool_holes) */
		uintptr_t *p = as3_gc_alloc(48, 0);
		if (p[0] != 0 || p[5] != 0) {
			printf("not zeroed\n");
			return 1;
		}
		p[0] = (uintptr_t)i;
		AS3_STORE_WB(uintptr_t *, tightRoots[i], p);
	}
	as3_gc_last_hook = NULL;
	for (int i = 0; i < MANY; i++) {
		if (tightRoots[i][0] != (uintptr_t)i) {
			printf("block %d was handed out again\n", i);
			return 1;
		}
	}
	bool good = poolLastAsked == 6; /* steps 3, 0, 2, 2, 2, 1 */
	printf(good ? "ok\n" : "asked %d times\n", poolLastAsked);
	return !good;
}

/* @gc_last_again (2026-12-24): every other block finds no room, and the first steps give a little each time: soon the step that gives much
   (the pictures to the card) comes first, without a collection before it. Battle Panic stood still for 115 s in one frame, ten thousand
   times one picture packed (Azahar, 64 MB) */
static int againFirst, againAny;
static bool last_again_room(int step)
{
	if (step == 3) { /* (nothing was unpacked) */
		return false;
	}
	againAny++;
	againFirst += step == 4;
	as3_gc_failPool = as3_gc_failBig = false;
	return true;
}
static int check_gc_last_again(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 60 };
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = false;
	as3_gc_last_hook = last_again_room;
	for (int small = 0; small < 2; small++) {
		againFirst = againAny = 0;
		const uint32_t before = as3_gc_runs;
		uintptr_t *kept = NULL;
		as3_gc_add_root(&kept, sizeof kept);
		for (int i = 0; i < MANY * (small ? 40 : 1); i++) {
			if (i % (small ? 40 : 1) == 0) {
				as3_gc_failPool = as3_gc_failBig = true; /* until the hook is asked */
			}
			uintptr_t *p = as3_gc_alloc(small ? 2184 : 20000, 0);
			p[0] = (uintptr_t)kept; /* (all kept: no free slots) */
			kept = p;
		}
		if (againAny < 8 || againFirst < againAny - 6 || as3_gc_runs - before > 14) {
			printf("%s blocks: asked %d times, %d times for the step that gives much; %u collections\n", small ? "small" : "large", againAny, againFirst, (unsigned)(as3_gc_runs - before));
			return 1;
		}
		kept = NULL;
	}
	as3_gc_last_hook = NULL;
	printf("ok\n");
	return 0;
}

/* A forced collection that found little is useful evidence for the next failure.
   After a productive collection it must no longer trigger emergency packing first. */
static unsigned poorPacks;
static bool poor_room(int step)
{
	if (step != 2) {
		return false;
	}
	poorPacks++;
	as3_gc_failBig = false;
	return true;
}
static TEST_NOINLINE void poor_discard(void)
{
	for (int i = 0; i < 24; ++i) {
		(void)as3_alloc_atomic(256u << 10);
	}
}
static int check_gc_poor_reset(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = false;
	as3_gc_collect();
	as3_gc_last_hook = poor_room;
	for (int i = 0; i < 3; ++i) {
		if (i == 2) {
			poor_discard();
			scrub_stack();
			as3_gc_collect();
			if (as3_gc_lastFreedKB < 3072) {
				printf("only %u KB recovered\n", (unsigned)as3_gc_lastFreedKB);
				return 1;
			}
		}
		uint32_t before = as3_gc_runs;
		as3_gc_failBig = true;
		unsigned char *p = as3_alloc_atomic(256u << 10);
		as3_gc_failBig = false;
		if (poorPacks != (unsigned)i + 1 || (as3_gc_runs != before) != (i != 1) || p[0] || p[(256u << 10) - 1]) {
			printf("request %d, %u packs, %u collections\n", i, poorPacks, (unsigned)(as3_gc_runs - before));
			return 1;
		}
	}
	as3_gc_last_hook = NULL;
	printf("ok\n");
	return 0;
}

/* A recent poor result still applies, but a sheet cannot give back its
   pixels during marking. Finish marking before packing or discarding files. */
static unsigned premature;
static bool marking_room(int step)
{
	if (as3_gc_marking && (step == 2 || step == 1)) {
		premature++;
		return false;
	}
	return poor_room(step);
}
static int check_gc_pack_marking(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = false;
	as3_gc_collect();
	as3_gc_last_hook = marking_room;
	as3_gc_failBig = true;
	(void)as3_alloc_atomic(256u << 10);
	as3_gc_incremental = true;
	as3_gc_request();
	if (!as3_gc_marking || poorPacks != 1 || as3_gc_lastFreedKB >= 3072) {
		printf("expected marking after a poor collection\n");
		return 1;
	}
	uint32_t before = as3_gc_runs;
	as3_gc_failBig = true;
	unsigned char *p = as3_alloc_atomic(256u << 10);
	as3_gc_failBig = false;
	as3_gc_last_hook = NULL;
	if (premature || poorPacks != 2 || as3_gc_runs != before + 1 || p[0] || p[(256u << 10) - 1]) {
		printf("%u premature calls, %u completed packs, %u collections\n", premature, poorPacks, (unsigned)(as3_gc_runs - before));
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gc_dry (2026-12-25): the heap is full, nothing is left to give away, and block after block is asked for: the first goes round (a
   collection, every step) and ends in the other memory, the next ones go there at once. Battle Panic collected for each of its pictures of
   25 KB, "0 KB made, 1 KB freed", 140 ms every time: a frame of 21 s took 77 s in one run of three (Azahar, 64 MB) */
static int dryAsked;
static bool dry_room(int step)
{
	(void)step;
	dryAsked++;
	return false;
}
static int check_gc_dry(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 30, BYTES = 15000 };
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	as3_gc_nursery = as3_gc_remembering = false;
	as3_gc_spare_alloc = huge_take, as3_gc_spare_free = huge_free, as3_gc_spare_has = huge_has;
	hugeLeft = 9u << 20;
	as3_gc_last_hook = dry_room;
	uintptr_t *kept = NULL;
	as3_gc_add_root(&kept, sizeof kept);
	const uint32_t before = as3_gc_runs;
	as3_gc_failBig = true;
	for (int i = 0; i < MANY; i++) {
		uintptr_t *p = as3_gc_alloc(BYTES, 0);
		for (size_t w = 0; w < BYTES / sizeof *p; w++) {
			if (p[w] != 0) {
				printf("block %d is not clear\n", i);
				return 1;
			}
		}
		p[0] = (uintptr_t)kept;
		p[1] = (uintptr_t)i;
		kept = p;
	}
	const uint32_t few = as3_gc_runs - before;
	/* after a megabyte the round is worth its time again */
	for (int i = 0; i < 90; i++) {
		(void)as3_gc_alloc(BYTES, 0);
	}
	const uint32_t later = as3_gc_runs - before;
	as3_gc_failBig = false;
	as3_gc_last_hook = NULL;
	int n = MANY - 1;
	for (uintptr_t *p = kept; p != NULL; p = (uintptr_t *)p[0], n--) {
		if (p[1] != (uintptr_t)n) {
			printf("block %d is another one's\n", n);
			return 1;
		}
	}
	if (few > 2 || later <= few || dryAsked == 0) {
		printf("%u collections for %d blocks, then %u; %d steps asked\n", (unsigned)few, MANY, (unsigned)later, dryAsked);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gc_tight: with little memory free, young blocks take the pool's free slots before the pool grows */
static uint32_t tight_kb;
static uint32_t tight_free(void)
{
	return tight_kb;
}
static int check_gc_tight(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 200000 };
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&tightRoots, sizeof tightRoots);
	as3_gc_enabled = true;
	size_t grew[2];
	for (int tight = 0; tight < 2; tight++) {
		tight_kb = tight ? 6000 : 60000;
		as3_gc_free_kb = tight_free;
		as3_gc_nursery = as3_gc_remembering = false;
		tightRoots = as3_gc_alloc(MANY / 8 * sizeof *tightRoots, 0);
		for (int i = 0; i < MANY; i++) { /* every eighth stays: chunks that cannot go back, mostly free */
			uintptr_t *p = as3_gc_alloc(48, 0);
			p[0] = (uintptr_t)i;
			if (i % 8 == 0) {
				AS3_STORE_WB(uintptr_t *, tightRoots[i / 8], p);
			}
		}
		scrub_stack();
		as3_gc_collect();
		as3_gc_nursery = true;
		for (int i = 0; i < 40; i++) {
			as3_gc_safe_point();
		}
		as3_gc_sinceLast = 2u << 20; /* (the free memory is asked for from 1 MB on) */
		for (int i = 0; i < 20; i++) {
			as3_gc_safe_point();
		}
		size_t before = as3_gc_poolFreeBytes, made = 0;
		for (int i = 0; i < 20000; i++) {
			uintptr_t *p = as3_gc_alloc(48, AS3_GC_NEW);
			if (p[0] != 0) {
				printf("not zeroed\n");
				return 1;
			}
			made += 64;
		}
		grew[tight] = as3_gc_poolFreeBytes + made > before ? as3_gc_poolFreeBytes + made - before : 0; /* the slots that new chunks brought */
		for (int i = 0; i < MANY / 8; i++) {
			if (tightRoots[i][0] != (uintptr_t)i * 8) {
				printf("block %d was handed out again\n", i);
				return 1;
			}
		}
	}
	printf("new slots: %lu KB, with little free %lu KB\n", (unsigned long)(grew[0] / 1024), (unsigned long)(grew[1] / 1024));
	bool good = grew[0] > 500000 && grew[1] < grew[0] / 2;
	printf(good ? "ok\n" : "FAILED\n");
	return !good;
}

/* 2026-12-24, Waterlollies: something had written over the head of a large block, and the collector called the "finalizer" it found there (a
   jump to 0x38282838, the texel of a picture). Such a block is named in the log and left alone, the program goes on */
static int check_gc_broken_head(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	static uintptr_t hidden[6]; /* (complements: no references) */
	for (int i = 0; i < 6; i++) {
		hidden[i] = ~(uintptr_t)as3_gc_alloc(200000, AS3_GC_ATOMIC);
	}
	memset((char *)~hidden[2] - 24, 0x38, 16); /* (as3gc_internal.h GcBig, before the 8 bytes of GcHeader) */
	as3_gc_collect();
	as3_gc_collect();
	if (as3_gc_brokenHeads != 1) {
		printf("%u broken blocks found\n", (unsigned)as3_gc_brokenHeads);
		return 1;
	}
	char *p = as3_gc_alloc(200000, AS3_GC_ATOMIC);
	memset(p, 1, 200000);
	as3_gc_collect();
	printf("ok\n");
	return 0;
}

/* @gc_verify_nonclass: verify_marks must not dereference non-As3Class* word 0 (avm1/verify_marks fix, 2026-12-13) */
static int check_gc_verify_nonclass(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_add_root(&verifyParent, sizeof verifyParent);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	as3_gc_verify = true;

	chain_blocks(30000);
	void **parent = as3_gc_alloc(64, 0);
	parent[0] = (void *)(uintptr_t)0x12345678u;
	verifyParent = parent;
	uintptr_t hidden = verify_hidden_child();
	scrub_stack();

	as3_gc_request();
	if (!as3_gc_marking) {
		printf("incremental marking did not start\n");
		return 0;
	}
	as3_gc_safe_point();
	if (!as3_gc_marking) {
		printf("incremental marking finished too early\n");
		return 0;
	}
	parent[2] = (void *)(hidden ^ STALE_MASK); /* deliberate missing write barrier */
	while (as3_gc_marking) {
		as3_gc_safe_point();
	}
	printf("missed verify\n");
	return 0;
}

/* @gc_dead_indexed_verify: dead young big blocks (deadIndexed) must not trigger false GC VERIFY from stale pointers */
static int check_gc_dead_indexed_verify(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&markingChain, sizeof markingChain);
	as3_gc_add_root(staleRoot, sizeof staleRoot);
	as3_gc_add_root(&deadIdxParentRoot, sizeof deadIdxParentRoot);
	as3_gc_add_root(&deadIdxListRoot, sizeof deadIdxListRoot);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	as3_gc_verify = true;
	as3_gc_nursery = as3_gc_remembering = true;

	chain_blocks(30000);
	as3_gc_minor_at_safe_point();

	uintptr_t hp = make_dead_indexed_pair();
	uintptr_t hl = make_dead_indexed_list();

	as3_gc_request();
	if (!as3_gc_marking) {
		printf("incremental marking did not start\n");
		return 1;
	}
	as3_gc_safe_point();
	if (!as3_gc_marking) {
		printf("incremental marking finished too early\n");
		return 1;
	}

	deadIdxParentRoot = NULL;
	deadIdxListRoot = NULL;
	scrub_stack();
	as3_gc_minor_at_safe_point();
	if (as3_gc_is_live((void *)(hp ^ STALE_MASK))) {
		printf("deadIndexed pair stayed live after minor collection\n");
		return 1;
	}

	staleRoot[0] = hp ^ STALE_MASK;
	staleRoot[1] = hl ^ STALE_MASK;
	while (as3_gc_marking) {
		as3_gc_safe_point();
	}
	staleRoot[0] = 0;
	staleRoot[1] = 0;
	printf("ok\n");
	return 0;
}

/* @gc_dyn_props_young: storing young Dict_new() into an old dynamic object's _dyn or old classExtra must note the store */
/* whether a block lives is known without reading the block: its memory may be somebody else's by now, or no memory at all (the pages of a
   hole went to a joined block: Battle Panic asked for a picture of the frame before, Azahar, 64 MB, 2026-12-24) */
static int check_gc_live_gone(int argc, char **argv)
{
	(void)argc, (void)argv;
	char *large = as3_gc_alloc(300000, AS3_GC_ATOMIC), *small = as3_gc_alloc(40, AS3_GC_ATOMIC);
	if (!as3_gc_is_live(large) || !as3_gc_is_live(small) || as3_gc_is_live(NULL)) {
		printf("two blocks that live\n");
		return 1;
	}
	as3_gc_drop(large);
	if (as3_gc_is_live(large) || as3_gc_is_live((const void *)(uintptr_t)0x10010)) {
		printf("a block that is gone\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int check_gc_dyn_props_young(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(&dynPropsOwner, sizeof dynPropsOwner);
	as3_gc_enabled = true;
	as3_gc_incremental = true;
	as3_gc_verify = true;
	as3_gc_nursery = as3_gc_remembering = true;

	DynBag *bag = DynBag_new();
	dynPropsOwner = bag;
	bag = NULL;
	scrub_stack();
	as3_gc_minor_at_safe_point(); /* dynPropsOwner is now OLD */

	dyn_set(any_obj(dynPropsOwner), "k", any_num(42));
	dyn_set(any_class(&As3List_class), "__test_young_prop", any_num(99));
	scrub_stack();
	as3_gc_minor_at_safe_point();

	if (any_to_num(dyn_get(any_obj(dynPropsOwner), "k")) != 42 ||
		any_to_num(dyn_get(any_class(&As3List_class), "__test_young_prop")) != 99) {
		printf("young Dict in dyn_props or class_extra lost across minor GC\n");
		return 1;
	}
	dynPropsOwner = NULL;
	dyn_delete(any_class(&As3List_class), any_str("__test_young_prop"));
	printf("ok\n");
	return 0;
}
