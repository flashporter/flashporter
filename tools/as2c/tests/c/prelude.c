/* tools/as2c/tests/c: the C-level tests of run_tests.py (`run_tests.py @name`), joined into one program by
   run_tests.py write_main (build/test_main.c): this file, the checks_*.c files, then main.c. One translation
   unit, so the helpers here are static and seen by every check. TEST_RELIEF_MAP, TEST_FILES and TEST_DATA
   come from write_main. */
#include "game/game.h"
#include "flash/gpu.h"
#include "platform/3ds/pica.h"
#include "flash/filters.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include "platform/common/script.h"
#include "platform/common/playlog.h"
#include "platform/common/pen.h"
#include "platform/common/overtarget.h"
#include "platform/common/tiletexels.h"
#include "platform/common/handles.h"
#include "platform/common/mapview.h"
#include "platform/common/relief.h"
#include "flash/readahead.h"
#include "flash/etc1_pica.h"
#include "platform/common/memprobe.h"
enum { RELIEF_MAP = TEST_RELIEF_MAP }; static int relief_map[RELIEF_MAP * RELIEF_MAP]; static int relief_tile(const void *map, int col, int row) { return ((const int *)map)[row * RELIEF_MAP + col]; }
static const uint8_t *depth_mid(uint32_t key) { static uint8_t v[16 * 16]; memset(v, key == 1000 ? 0 : 85, sizeof v); return key == 1001 ? NULL : v; }
/* The sum covers the elements, their attributes and their whole text; the text nodes among the
   children (mixed content) are left out, so the sum is the one from before they were kept as
   nodes. xml_texts_join checks them instead. */
static uint32_t xml_sum(const As3Xml *x, uint32_t h)
{
	for (const char *c = x->name; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
	for (const char *c = x->text; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
	for (uint32_t i = 0; i < x->attrCount; i++) {
		for (const char *c = x->attrNames[i]; *c; c++) h = (h ^ (uint8_t)*c) * 16777619u;
		for (const char *c = x->attrValues[i]; *c; c++) h = (h ^ (uint8_t)*c ^ 0x100u) * 16777619u;
	}
	for (uint32_t i = 0; i < x->childList->length; i++) {
		const As3Xml *c = LIST_AT(x->childList, i).u.p;
		if (c->kind == XML_TEXT) { continue; }
		h = (xml_sum(c, h) ^ (c->parentNode == x)) * 16777619u;
	}
	return h;
}
/* Every element with child nodes: its text nodes, joined, are its text, each one its child, and no
   two of them side by side. Gives the number of text nodes, or -1. */
static int xml_texts_join(const As3Xml *x)
{
	int n = 0;
	if (x->childList->length == 0) { return 0; }
	char joined[4096]; size_t at = 0;
	bool lastText = false;
	for (uint32_t i = 0; i < x->childList->length; i++) {
		const As3Xml *c = LIST_AT(x->childList, i).u.p;
		if (c->parentNode != x) { return -1; }
		if (c->kind == XML_TEXT) {
			if (lastText || c->childList->length != 0) { return -1; }
			size_t len = strlen(c->text);
			if (at + len >= sizeof joined) { return -1; }
			memcpy(joined + at, c->text, len); at += len;
			n++; lastText = true;
		} else {
			int k = xml_texts_join(c);
			if (k < 0) { return -1; }
			n += k; lastText = false;
		}
	}
	joined[at] = 0;
	return strcmp(joined, x->text) == 0 ? n : -1;
}
static uint32_t playLogState;
static uint32_t play_log_state(void) { return playLogState; }
void As3_gameTablesInit(void);
void host_gc_roots(void); /* platform/host/gcroots.c */

static int saveWakes; /* @save_queue */
static void save_wake(void) { saveWakes++; }

/* @pack_dead: bitmaps with pixels (in flash.c's pack list), then dropped. After a collection they are
   dead, but the pool is swept lazily: their finalizers have not run, their pixels (large blocks) are
   dead already. packIdle must skip them (as3_gc_doomed); it read the freed pixels (2026-11-23). */
static void pack_dead_make(int n)
{
	for (int i = 0; i < n; i++) {
		BitmapData *b = BitmapData_new(128, 128, true, 0xFF00FF00u);
		BitmapData_pixelsNow(b);
		b->pixels[i] = 0xFFFF0000u;
	}
}

#if defined(_MSC_VER)
#define TEST_NOINLINE __declspec(noinline)
#else
#define TEST_NOINLINE __attribute__((noinline))
#endif
/* @gc_young_marking (as3gc.c deadIndexed, 2026-11-27): a minor collection frees a big young block while a
   major marking goes on. The marking's address index still lists it, and find() reads its header: its memory
   must stay until the marking ends. Given back at once, a stale word (a number that looks like its address,
   here in staleRoot) made find() read freed memory: canabalt and anodyne crashed there under collector
   stress. The block's address is kept hidden (xor) so that nothing keeps it alive. */
#define STALE_MASK ((uintptr_t)0x5A5A5A5Au)
static uintptr_t staleRoot[4];
static void **markingChain;
/* @heap_region (as3gc.c the two-ended heap): a fake heap, its malloc limit and the end of malloc's memory */
static char *regionLimit, *regionMallocEnd;
static bool regionLocked; static int regionUnlocked;
static void region_lock(bool take) { regionLocked = take; }
static char *region_malloc_end(void) { if (as3_gc_malloc_lock != NULL && !regionLocked) { regionUnlocked++; } return regionMallocEnd; }
/* small blocks on a chain from markingChain, n of them (in a function: no pointer to them stays on the caller's stack) */
static void chain_blocks(int n) { for (int i = 0; i < n; i++) { void **b = as3_gc_alloc(64, 0); b[0] = markingChain; markingChain = b; } }
/* @final_reenter: a finalizer that asks for a collection (it must not run one inside the sweep) */
static int finalAgain;
static void final_reenter(void *p) { finalAgain++; as3_gc_collect(); }
static TEST_NOINLINE void make_final_block(void) { void *p = as3_alloc(64); as3_gc_set_finalizer(p, final_reenter); }
static bool test_key_down(uint32_t code) { return code == 38; } /* @avm1: Key.isDown */
static char fsCommandName[64], fsCommandArg[64]; /* @avm1: FSCommand */
static void test_fs(const char *c, const char *a) { snprintf(fsCommandName, sizeof fsCommandName, "%s", c); snprintf(fsCommandArg, sizeof fsCommandArg, "%s", a); }
static int soundPlays, soundLastVolume, soundLastLoops, soundStops; /* @avm1: Sound */
static Number soundLastStartMs, soundPosValue = 432.5;
static bool soundFinishedFlag;
static int test_sound_load(const char *name) { return strcmp(name, "hit") == 0 ? 3 : -1; }
static int test_sound_play(int sound, Number start, int loops, Number volume, Number pan) { (void)sound, (void)pan; soundPlays++; soundLastStartMs = start; soundLastLoops = loops; soundLastVolume = (int)volume; return 7 + soundPlays; }
static void test_sound_stop(int voice) { (void)voice; soundStops++; }
static void test_sound_setVolume(int voice, Number v) { (void)voice; soundLastVolume = (int)v; }
static void test_sound_setPan(int voice, Number p) { (void)voice, (void)p; }
static bool test_sound_finished(int voice) { (void)voice; return soundFinishedFlag; }
static Number test_sound_position(int voice) { (void)voice; return soundPosValue; }
static Number test_sound_length(int sound) { return sound == 3 ? 2000 : 0; }
static unsigned char *regionBig; /* @heap_region: a large block in the region; the pointers to it stay in this call's frame */
static TEST_NOINLINE int region_big(size_t freeBytes, char *regionTop)
{
	enum { MB = 1 << 20 };
	as3_gc_failBig = true;
	as3_gc_add_root(&regionBig, sizeof regionBig);
	regionBig = as3_alloc(MB);
	if ((char *)regionBig < regionLimit || (char *)regionBig >= regionTop) { printf("the large block is not in the region\n"); return 1; }
	for (int i = 0; i < MB; i++) if (regionBig[i] != 0) { printf("the large block is not zeroed\n"); return 1; }
	memset(regionBig, 0xA5, MB);
	if (as3_gc_region_free_bytes() >= freeBytes) { printf("the region's free superblocks did not go down\n"); return 1; }
	for (int i = 0; i < 3; i++) as3_gc_collect();
	as3_gc_failBig = false;
	chain_blocks(20000); /* the pool takes others, not the block's */
	if (!as3_gc_is_live(regionBig)) { printf("the large block was freed\n"); return 1; }
	for (int i = 0; i < MB; i++) if (regionBig[i] != 0xA5) { printf("the large block was written over at %d\n", i); return 1; }
	regionBig = as3_gc_grow(regionBig, 2 * MB);
	for (int i = 0; i < 2 * MB; i++) if (regionBig[i] != (i < MB ? 0xA5 : 0)) { printf("the grown block is wrong at %d\n", i); return 1; }
	return 0;
}
/* @gc_huge: the platform's other memory: pieces of malloc's, counted; hugeLeft: how many bytes it has */
static size_t hugeLeft; static int hugeHeld; static struct { char *p; size_t n; } hugeAt[64];
static void *huge_take(size_t n, size_t back, bool last)
{
	if (n > hugeLeft || n + (last ? 0 : 8u << 20) > hugeLeft + back) { return NULL; }
	for (int i = 0; i < 64; i++) if (hugeAt[i].p == NULL) { hugeAt[i].p = malloc(n); memset(hugeAt[i].p, 0x5A, n); hugeAt[i].n = n; hugeLeft -= n; hugeHeld++; return hugeAt[i].p; }
	return NULL;
}
static void huge_free(void *p)
{
	for (int i = 0; i < 64; i++) if (hugeAt[i].p == p) { hugeLeft += hugeAt[i].n; hugeAt[i].p = NULL; hugeHeld--; free(p); return; }
	printf("a wrong address given back\n"); exit(1);
}
static bool huge_has(const void *p)
{
	for (int i = 0; i < 64; i++) if (hugeAt[i].p != NULL && (const char *)p >= hugeAt[i].p && (const char *)p < hugeAt[i].p + hugeAt[i].n) { return true; }
	return false;
}
static int lastAsked;
static bool last_room(int step)
{
	if (step == 2 || step == 3) { return false; } /* no picture of the program to pack, none packed already */
	lastAsked += step == 0 ? 1 : 10;
	as3_gc_failBig = step == 0; /* room only after the second */
	return true;
}
static unsigned char *hugeBlock, *hugeSmall; static As3Bytes *hugeSong; static const char *hugeText;
/* smaller ones as well: 58 KB asked, holes of 47 KB at most, 5 MB free there: the program ended (Super Mario 63, a play
   of 6572 frames, Azahar, 2026-12-22) */
static TEST_NOINLINE int small_there(void)
{
	for (int kb = 57; kb >= 9; kb -= 16) {
		as3_gc_failBig = true;
		hugeSmall = as3_alloc_atomic((size_t)kb * 1024);
		as3_gc_failBig = false;
		if (!huge_has(hugeSmall) || hugeSmall[kb * 1024 - 1] != 0) { printf("no block of %d KB with the heap full\n", kb); return 1; }
	}
	return 0;
}
static TEST_NOINLINE int huge_part(void)
{
	enum { MB = 1 << 20 };
	hugeBlock = as3_alloc_atomic(MB / 2); memset(hugeBlock, 0xA5, MB / 2);
	if (hugeHeld != 0) { printf("a block of 512 KB is in the huge ones' place\n"); return 1; }
	for (int mb = 1; mb <= 6; mb++) {
		hugeBlock = as3_gc_grow(hugeBlock, (size_t)mb * MB);
		if (!huge_has(hugeBlock) || hugeHeld != 1) { printf("%d MB: %d blocks in the huge ones' place\n", mb, hugeHeld); return 1; }
		for (int i = 0; i < mb * MB; i++) if (hugeBlock[i] != (i < (mb == 1 ? MB / 2 : (mb - 1) * MB) ? 0xA5 : 0)) { printf("%d MB: wrong at %d\n", mb, i); return 1; }
		memset(hugeBlock, 0xA5, (size_t)mb * MB);
	}
	for (int i = 0; i < 3; i++) as3_gc_collect();
	if (!as3_gc_is_live(hugeBlock) || hugeBlock[6 * MB - 1] != 0xA5) { printf("the huge block was freed\n"); return 1; }
	hugeLeft = 9u << 20; /* 9 MB free: 7 MB fit because the 6 MB of now go back */
	hugeBlock = as3_gc_grow(hugeBlock, 7 * MB - 4096);
	if (!huge_has(hugeBlock) || hugeHeld != 1 || hugeBlock[6 * MB - 1] != 0xA5 || hugeBlock[6 * MB] != 0) { printf("the block did not grow on in its place\n"); return 1; }
	/* given back by its owner: at once; and a dead one that waits, when the platform asks */
	as3_gc_drop(hugeBlock); hugeBlock = NULL;
	if (hugeHeld != 0) { printf("a dropped block was not given back\n"); return 1; }
	hugeLeft = 32u << 20;
	As3Bytes *song = As3Bytes_new(); hugeSong = song;
	As3Bytes_set_length(song, 3 * MB); /* in pages, made when they are written */
	if (hugeHeld != 0 || song->data != NULL || As3Bytes_get(song, 2 * MB) != 0) { printf("a ByteArray of 3 MB is not in pages\n"); return 1; }
	as3_gc_failBig = true; /* the heap is full: its pages are in the other memory */
	for (int i = 0; i < 3 * MB; i++) As3Bytes_set(song, i, i * 7 + (i >> 12));
	as3_gc_failBig = false;
	if (hugeHeld != 49) /* pages of 64 KB - 64 bytes (as3/bytes.c) */ { printf("%d pages in the other memory\n", hugeHeld); return 1; }
	as3_gc_collect();
	for (int i = 0; i < 3 * MB; i++) if (As3Bytes_get(song, i) != ((i * 7 + (i >> 12)) & 255)) { printf("the pages are wrong at %d\n", i); return 1; }
	As3Bytes_set_length(song, MB);
	if (hugeHeld != 17) { printf("%d pages for 1 MB\n", hugeHeld); return 1; }
	As3Bytes_set_length(song, 0);
	if (hugeHeld != 0) { printf("length = 0 kept the memory\n"); return 1; }
	As3Bytes_set_length(song, 100000); memset(song->data, 'x', 100000); /* one block: under 128 KB */
	const char *text = as3_obj_str(song); /* the same memory: it must outlive the array's */
	hugeText = text;
	As3Bytes_clear(song);
	if (!as3_gc_is_live(text) || text[0] != 'x' || text[99999] != 'x') { printf("the text of a cleared ByteArray is gone\n"); return 1; }
	hugeText = NULL; hugeSong = NULL;
	hugeBlock = as3_alloc_atomic(6 * MB); memset(hugeBlock, 0xA5, 6 * MB);
	hugeLeft = 9u << 20; /* too little stays free: the heap again */
	hugeSmall = as3_alloc_atomic(2 * MB);
	if (huge_has(hugeSmall)) { printf("a block took the last of the other memory\n"); return 1; }
	as3_gc_failBig = true; /* the heap is full: 200 KB from there all the same */
	hugeSmall = as3_alloc_atomic(200 * 1024);
	as3_gc_failBig = false;
	if (!huge_has(hugeSmall) || hugeSmall[200 * 1024 - 1] != 0) { printf("no block with the heap full\n"); return 1; }
	if (small_there()) { return 1; }
	/* no room in either: the pictures that are not on the screen go first, then once more (Lume at 64 MB ended with 27 MB of the
	   last two rooms' pictures, Azahar, 2026-12-22) */
	as3_gc_failBig = true;
	hugeLeft = 0;
	as3_gc_last_hook = last_room;
	hugeSmall = as3_alloc_atomic(300 * 1024);
	as3_gc_last_hook = NULL;
	if (lastAsked != 11 || hugeSmall[300 * 1024 - 1] != 0) { printf("the last hook: %d\n", lastAsked); return 1; }
	return 0;
}
/* a check that writes embedded files: into its run's own folder. In the common one two checks wrote and removed the same name at once
   (@embed_again, @embed_in_work and @let_go_pieces failed now and then "beside the others") */
static void own_files(void)
{
	const char *dir = getenv("AS3_TEST_DATA");
	if (dir != NULL && dir[0] != 0) {
		Embed_root = dir;
	}
}
static TEST_NOINLINE void scrub_stack(void);
static int huge_blocks(void)
{
	as3_gc_add_root(&hugeBlock, sizeof hugeBlock); as3_gc_add_root(&hugeSmall, sizeof hugeSmall);
	as3_gc_add_root(&hugeSong, sizeof hugeSong); as3_gc_add_root(&hugeText, sizeof hugeText);
	hugeLeft = 32u << 20; as3_gc_spare_alloc = huge_take; as3_gc_spare_free = huge_free; as3_gc_spare_has = huge_has;
	if (huge_part()) { return 1; }
	hugeBlock = hugeSmall = NULL;
	scrub_stack();
	for (int i = 0; i < 3; i++) as3_gc_collect();
	as3_gc_spare_give(); if (hugeHeld > 1) { /* (an old word on the stack may keep one of the small ones: INSIDE_BIG) */ printf("%d dead huge blocks not given back\n", hugeHeld); return 1; }
	printf("ok\n");
	return 0;
}
/* @final_full (code scan KS-49): finalizers that ran */
static int finalsRun;
static void count_final(void *p) { (void)p; finalsRun++; }
/* the stack below the caller zeroed: pointers a returned function left there (the scan is conservative) */
static TEST_NOINLINE void scrub_stack(void) { volatile char pad[32768]; for (int i = 0; i < (int)sizeof pad; i++) pad[i] = 0; }
/* @bake_idle (code scan KS-59): a frame that bakes one layer (a draw with colour offsets); the layer's address, hidden */
static TEST_NOINLINE uintptr_t bake_one_hidden(void)
{
	BitmapData *screen = BitmapData_new(8, 8, true, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	BitmapData *src = BitmapData_new(4, 4, true, 0xFF808080u);
	BitmapData_pixelsNow(src);
	BitmapData_setPixel32(src, 0, 0, 0xFF123456u);
	Gpu_beginFrame(screen);
	Gpu_recording = true;
	Rectangle clip = Rectangle_new(0, 0, 3.5, 3.5); /* half a pixel cannot be a part of the source (a colour offset needs no layer now) */
	BitmapData_draw(screen, src, NULL, NULL, NULL, &clip, false);
	uintptr_t layer = Gpu_list.count > 0 && Gpu_list.cmds[Gpu_list.count - 1].src != src ? (uintptr_t)Gpu_list.cmds[Gpu_list.count - 1].src ^ STALE_MASK : 0;
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, screen, false);
	Gpu_beginFrame(screen); /* the list lets go of it */
	return layer;
}

/* @bitmap_matrix: one operation sequence on the CPU and through the recorded GPU list; the pictures
   must be the same. Every BITMAP_* use is checked too in this build (-DFLASH_BITMAP_CHECK). */
static void matrix_run(int k, bool record, uint32_t *out)
{
	BitmapData *screen = BitmapData_new(16, 16, true, 0xFF000000u);
	BitmapData_pixelsNow(screen);
	BitmapData *a = BitmapData_new(8, 8, true, 0xFFFF0000u);
	BitmapData *b = BitmapData_new(8, 8, true, 0xFF0000FFu);
	BitmapData_setPixel32(b, 3, 3, 0xFF00FF00u);
	if (record) {
		Gpu_beginFrame(screen);
		Gpu_recording = true;
	}
	switch (k) {
	case 0: /* plain writes: a direct write beside a recorded fill, on pixels it does not touch (a recorded command is played after the frame: it would overwrite one on the same pixel) */
		BitmapData_fillRect(screen, Rectangle_new(2, 2, 8, 8), 0xFF112233u);
		BitmapData_setPixel32(screen, 1, 1, 0xFF445566u);
		break;
	case 1: /* a whole copy */
		BitmapData_copyPixels(screen, a, Rectangle_new(0, 0, 8, 8), Point_new(4, 4), false);
		break;
	case 2: /* a partial copy makes a view, then the source is written: copy on write */
		BitmapData_copyPixels(screen, a, Rectangle_new(2, 2, 4, 4), Point_new(0, 0), false);
		BitmapData_setPixel32(a, 0, 0, 0xFF00FF00u);
		break;
	case 3: { /* a scaled draw */
		Matrix m = Matrix_new();
		Matrix_scale(&m, 2, 2);
		BitmapData_draw(screen, b, &m, NULL, NULL, NULL, false);
		break;
	}
	case 4: { /* a draw with a pending colour transform */
		ColorTransform ct = ColorTransform_new(1, 1, 1, 0.5, 0, 0, 0, 0);
		BitmapData_draw(screen, b, NULL, &ct, NULL, NULL, false);
		break;
	}
	case 5: /* a blended draw */
		BitmapData_fillRect(screen, Rectangle_new(0, 0, 16, 16), 0xFF808080u);
		BitmapData_draw(screen, b, NULL, NULL, "multiply", NULL, false);
		break;
	case 6: /* a packed source */
		for (int i = 0; i < 5000 && b->packed == NULL; i++) {
			BitmapData_packIdle();
		}
		BitmapData_copyPixels(screen, b, Rectangle_new(0, 0, 8, 8), Point_new(2, 2), false);
		break;
	case 7: /* mergeAlpha */
	case 8: /* a source disposed while a recorded command holds it: the dispose waits for the frame's end */
		BitmapData_copyPixels(screen, a, Rectangle_new(0, 0, 8, 8), Point_new(0, 0), false);
		BitmapData_dispose(a);
		break;
		BitmapData_copyPixels(screen, b, Rectangle_new(0, 0, 8, 8), Point_new(1, 1), true);
		break;
	}
	if (record) {
		Gpu_recording = false;
		Gpu_playSoftware(&Gpu_list, screen, false);
		Gpu_beginFrame(screen); /* the list lets go of it */
	}
	for (int32_t y = 0; y < screen->height; y++)
		for (int32_t x = 0; x < screen->width; x++)
			out[y * 16 + x] = BitmapData_getPixel32(screen, x, y);
}
static TEST_NOINLINE void make_finals(int from, int to)
{
	for (int i = from; i < to; i++) { void *b = as3_gc_alloc(32, 0); as3_gc_set_finalizer(b, count_final); }
}
static TEST_NOINLINE uintptr_t big_young_hidden(void)
{
	uint32_t *b = as3_gc_alloc(8192, AS3_GC_ATOMIC | AS3_GC_NEW);
	b[0] = 7;
	return (uintptr_t)b ^ STALE_MASK;
}
static void *deadIdxParentRoot;
static As3List *deadIdxListRoot;
static void *dynPropsOwner;
static TEST_NOINLINE uintptr_t make_dead_indexed_pair(void)
{
	void **p = as3_gc_alloc(8192, AS3_GC_NEW);
	void *c = as3_gc_alloc(8192, AS3_GC_ATOMIC | AS3_GC_NEW);
	AS3_STORE_WB(void *, p[0], c);
	deadIdxParentRoot = p;
	return (uintptr_t)p ^ STALE_MASK;
}
static TEST_NOINLINE uintptr_t make_dead_indexed_list(void)
{
	As3List *l = List_new();
	List_push(l, any_num(7));
	deadIdxListRoot = l;
	return (uintptr_t)l ^ STALE_MASK;
}

/* @gc_young_final (as3gc.c youngFinal, 2026-11-27): a young pool block with a finalizer (a BitmapData) that
   points to a big young block (its pixels) dies in a minor collection. Its finalizer must run in that minor,
   before the big block is freed: run later by the lazy sweep of the nursery chunks, it found the pixels freed
   (mode crashed in pack_now). The finalizer checks that the pixels are still alive. A block that an old address on the stack keeps
   through the minor dies in the major one: its pixels are off the list by then, but given back only after every finalizer. */
static int youngFinalBad, youngFinalRan;
static bool youngFinalMajor;
static void young_final(void *p)
{
	uint32_t *pix = ((void **)p)[0];
	youngFinalRan++;
	if ((!youngFinalMajor && !as3_gc_is_live(pix)) || pix[0] != 0xC0FFEEu) { youngFinalBad++; }
}
static TEST_NOINLINE void young_final_make(int n)
{
	for (int i = 0; i < n; i++) {
		void **o = as3_gc_alloc(2 * sizeof(void *), AS3_GC_NEW);
		uint32_t *pix = as3_gc_alloc(8192, AS3_GC_ATOMIC | AS3_GC_NEW);
		pix[0] = 0xC0FFEEu;
		o[0] = pix; /* a young block: no barrier needed */
		as3_gc_set_finalizer(o, young_final);
	}
}

/* @gfx_gradient (flash/raster.c gradient_rect, flash/gpu.c Gpu_gradientStrip, 2026-11-27): a linear gradient over
   a rectangle, turned 90 degrees as Utils.gradientOverlay's createGradientBox turns it (cos(pi/2) is not 0 in
   doubles), recorded as ONE strip command must show the pixels the CPU fills (within 3 a channel: the GPU
   blend rounds otherwise). Translucent stops over a green background test the blend too. */
static As3List *num_list(const double *v, int n)
{
	As3List *l = List_new();
	for (int i = 0; i < n; i++) List_push(l, any_num(v[i]));
	return l;
}
static void gradient_into(BitmapData *bd, int w, int h)
{
	const double pts[10] = {0, 0, w, 0, w, h, 0, h, 0, 0}, mm[6] = {1, 0, 0, 1, 0, 0}, ct[8] = {1, 1, 1, 1, 0, 0, 0, 0};
	const double colors[3] = {0xFF0000, 0x00FF00, 0x0000FF}, alphas[3] = {0.4, 1, 0.7}, ratios[3] = {0, 100, 255};
	double r = 3.14159265358979323846 / 2; /* createGradientBox(w, h, 90 degrees) */
	const double gm[6] = {cos(r) * w / 1638.4, sin(r) * h / 1638.4, -sin(r) * w / 1638.4, cos(r) * h / 1638.4, w / 2.0, h / 2.0};
	As3List *fill = List_new();
	List_push(fill, any_str("linear"));
	List_push(fill, any_obj(num_list(colors, 3)));
	List_push(fill, any_obj(num_list(alphas, 3)));
	List_push(fill, any_obj(num_list(ratios, 3)));
	List_push(fill, any_obj(num_list(gm, 6)));
	GraphicsRaster_fillPolygon(bd, num_list(pts, 10), fill, num_list(mm, 6), num_list(ct, 8));
}

/* @inflate <dir>: <dir>/<k>.z (raw deflate, tools/as2c/tests/run_tests.py inflate_cases) must give
   <dir>/<k>.raw exactly; a cut stream and a wrong length must fail */
static unsigned char *read_all(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) { return NULL; }
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	unsigned char *b = malloc((size_t)len + 1);
	*n = fread(b, 1, (size_t)len, f);
	fclose(f);
	return b;
}
typedef struct Pieces { const unsigned char *at; size_t left, most; } Pieces;
static size_t next_piece(void *arg, uint8_t *to, size_t n)
{
	Pieces *p = arg;
	n = n < p->left ? n : p->left;
	n = n < p->most ? n : p->most;
	memcpy(to, p->at, n);
	p->at += n;
	p->left -= n;
	return n;
}
static int inflate_check(const char *dir)
{
	int bad = 0, k;
	for (k = 0;; k++) {
		char p[600];
		size_t zn, rn;
		snprintf(p, sizeof p, "%s/%d.z", dir, k);
		unsigned char *z = read_all(p, &zn);
		if (!z) { break; }
		snprintf(p, sizeof p, "%s/%d.raw", dir, k);
		unsigned char *r = read_all(p, &rn);
		unsigned char *out = malloc(rn + 16);
		if (!as3_inflate_into(z, zn, out, rn) || memcmp(out, r, rn) != 0) { printf("case %d: wrong\n", k); bad++; }
		if (zn > 8 && as3_inflate_into(z, zn / 2, out, rn)) { printf("case %d: a cut stream passed\n", k); bad++; }
		if (as3_inflate_into(z, zn, out, rn + 1)) { printf("case %d: a wrong length passed\n", k); bad++; }
		for (size_t most = 1; most < 100000; most = most * 7 + 2) { /* the same in pieces */
			Pieces all = {z, zn, most}, cut = {z, zn / 2, most};
			memset(out, 0, rn);
			if (!as3_inflate_read(next_piece, &all, out, rn) || memcmp(out, r, rn) != 0) { printf("case %d: wrong in pieces of %u\n", k, (unsigned)most); bad++; }
			if (zn > 8 && as3_inflate_read(next_piece, &cut, out, rn)) { printf("case %d: a cut stream passed in pieces\n", k); bad++; }
		}
		free(z); free(r); free(out);
	}
	printf("%d cases, %d bad\n", k, bad);
	if (bad == 0 && k > 0) { printf("ok\n"); }
	return bad != 0 || k == 0;
}

/* @gc_paced: a chain kept alive, and lots of free memory (as in Kingdom on the 3DS: ~75 MB) */
static void *pacedChain;
static uint32_t paced_free_kb(void) { return 80u * 1024u; }

static int test_reads; /* @gfx_canvas_back */
static bool test_no_play(void) { return false; }
static bool test_read_surface(BitmapData *bd)
{
	uint32_t *p = BitmapData_pixelsNow(bd);
	for (int i = 0; i < bd->width * bd->height; i++) p[i] = 0xFF123456u;
	test_reads++;
	return true;
}

/* main's first local: the collector's stack base for the checks (as3_gc_set_stack_base) */
static volatile char *testStackBase;

/* @gc_exact / @gc_nursery_lazy_mark / @gc_verify_nonclass helpers */
static void *lazyYoungRoot;
static void *lazyReuseRoots[512];
static void *verifyParent;
typedef struct TestExactObj {
	AS3_OBJECT_FIELDS
	double num0;
	void *ptr;
	double num1;
	Any anyVal;
} TestExactObj;
typedef struct TestZeroObj {
	AS3_OBJECT_FIELDS
	double a;
	double b;
} TestZeroObj;
typedef struct TestLazyObj {
	AS3_OBJECT_FIELDS
	double num;
	void *next;
	Any extra;
} TestLazyObj;
static TEST_NOINLINE uintptr_t exact_probe_hidden(TestExactObj *obj)
{
	void *probe = as3_alloc_atomic(32);
	memset(probe, 0x7E, 32);
	memcpy(&obj->num0, &probe, sizeof probe);
	return (uintptr_t)probe ^ STALE_MASK;
}
static TEST_NOINLINE void lazy_drop_batch(const As3Class *cls, int count)
{
	for (int i = 0; i < count; i++) {
		TestLazyObj *o = as3_alloc_class_obj(sizeof *o);
		o->klass = cls;
		o->num = (double)i;
	}
}
static TEST_NOINLINE void lazy_attach_young_chain(const As3Class *cls, void **box, int count)
{
	void *head = NULL;
	for (int i = 0; i < count; i++) {
		TestLazyObj *o = as3_alloc_class_obj(sizeof *o);
		o->klass = cls;
		o->num = (double)i;
		AS3_STORE_FIELD(void *, o, o->next, head);
		head = o;
	}
	AS3_STORE_WB(void *, box[0], head);
}
static TEST_NOINLINE void lazy_alloc_atomic_poison(size_t sz, int count)
{
	for (int i = 0; i < count; i++) {
		uintptr_t *p = as3_alloc_atomic_young(sz);
		p[0] = (uintptr_t)0xDEADBEEFu;
	}
}
static TEST_NOINLINE uintptr_t verify_hidden_child(void)
{
	void *c = as3_alloc_atomic(32);
	memset(c, 0x3C, 32);
	return (uintptr_t)c ^ STALE_MASK;
}
