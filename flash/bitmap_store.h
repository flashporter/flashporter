/* PICTURES THAT WAIT ON THE CARD (included by flash.c only).

   Battle Panic draws every frame of 200 clips into a picture of its own as it starts: 2000 pictures, 78 MB as pixels, about 25 MB
   packed; a 64 MB console has some 36 MB for everything. Flash had the room, here nothing else is left to let go: the pictures of
   the SWF can be read again (Embed_letGo), these are nowhere else.

   So, as the last step of all when a block finds no room (as3.h as3_gc_last_hook, step 4), pictures the program made that were not
   drawn just now are written to a file in the game's folder and are `away` like the others (flash.h Embed_rest): drawn from their
   texture if they have one, read again when somebody asks for their pixels (Embed_back). As they are held: packed, or the pixels.
   A picture that comes back keeps its place in the file: it goes again without writing while it is not changed.

   The file is begun anew by its first use in a run and removed as a game starts. */
#pragma once

typedef struct {
	uint32_t at, room; /* in the file, bytes; room 0: a slot nobody has */
	bool taken;
} StoreSlot;
#define SLOT_PIECE 256u
#define SLOT_PIECES 256u /* (STORE_MOST / STORE_ROUND slots) */
static AS3_PLAIN void *slotPiece[SLOT_PIECES];
#define SLOT(i) (((StoreSlot *)slotPiece[(i) / SLOT_PIECE])[(i) % SLOT_PIECE])
static uint32_t storeCount, storeEnd, storeAt; /* storeEnd: the file's bytes; storeAt: where the next look begins */
static FILE *storeFile;
static long storePlace = -1; /* store_at */
static bool storeOff; /* no file could be made, or the card is full */
enum { STORE_PIXELS = 1, STORE_BLOCK, STORE_FINE };
enum { STORE_ROUND = 4096, STORE_MOST = 256 << 20, STORE_LEAST = 2048 };
uint32_t BitmapData_storeWrites, BitmapData_storeSeeks; /* flash.h (tests) */
uint32_t BitmapData_storeLeft[STORE_WHYS]; /* flash.h */

static void store_path(char *path, size_t size)
{
	snprintf(path, size, "%s/pictures.tmp", As3_dataRoot);
}

/* flash.h */
void BitmapData_storeBegin(void)
{
	char path[256];
	store_path(path, sizeof path);
	if (storeFile != NULL) {
		fclose(storeFile);
		storeFile = NULL;
	}
	remove(path);
	storePlace = -1;
	storeOff = false;
}

static bool store_open(void)
{
	static AS3_PLAIN char buffer[16384]; /* (memory has run out when the file is made) */
	if (storeFile == NULL && !storeOff) {
		char path[256];
		store_path(path, sizeof path);
		storeFile = fopen(path, "w+b");
		if (storeFile == NULL) {
			storeOff = true;
		} else {
			setvbuf(storeFile, buffer, _IOFBF, sizeof buffer);
		}
	}
	return storeFile != NULL && !storeOff;
}

static void store_release(BitmapData *bd)
{
	if (bd->store != 0 && bd->store <= storeCount) {
		SLOT(bd->store - 1).taken = false;
	}
	bd->store = 0;
}

/* a place for `bytes`: the one bd has, a free one that is not much too large, or the file's end; 0: none */
static uint32_t store_slot(const BitmapData *bd, size_t bytes)
{
	const uint32_t need = (uint32_t)((bytes + STORE_ROUND - 1) & ~(size_t)(STORE_ROUND - 1));
	if (bd->store != 0 && SLOT(bd->store - 1).room >= need) {
		return bd->store;
	}
	for (uint32_t i = 0; i < storeCount; i++) {
		if (!SLOT(i).taken && SLOT(i).room >= need && SLOT(i).room / 2 <= need) {
			return i + 1;
		}
	}
	if (storeEnd > (uint32_t)STORE_MOST - need) {
		return 0;
	}
	if (!pieces_room(slotPiece, SLOT_PIECES, storeCount, SLOT_PIECE, sizeof(StoreSlot))) {
		return 0;
	}
	SLOT(storeCount) = (StoreSlot){storeEnd, need, false};
	storeEnd += need;
	return ++storeCount;
}

/* The pictures whose block a view looks at now get this look's number. pixelsShared and PACKED_HELD only say that one did once:
   934 of Battle Panic's frames, 7.6 MB, stayed for views long gone (Azahar, 64 MB, 2026-12-24) */
static uint32_t storeLook;
static void store_views(void)
{
	storeLook++;
	for (uint32_t k = 0; k < viewCount; k++) {
		const BitmapData *v = VIEW_LIST(k);
		BitmapData *of = as3_gc_doomed(v) || v->viewPixels == NULL ? NULL : (BitmapData *)v->viewOf;
		if (of != NULL && (v->viewPixels == of->pixels || v->viewPixels == of->packed)) {
			of->viewSeen = storeLook;
		}
	}
}

static int store_kind(const BitmapData *bd)
{
	if (bd->pixels != NULL) {
		return STORE_PIXELS;
	}
	if (bd->packed == NULL || (bd->packed[0] & (PACKED_SQUARES | PACKED_PATCHED)) == (PACKED_SQUARES | PACKED_PATCHED)) {
		return 0;
	}
	if ((bd->packed[0] & (PACKED_SQUARES | PACKED_FINE)) == (PACKED_SQUARES | PACKED_FINE)) {
		return STORE_FINE;
	}
	return STORE_BLOCK;
}

static bool store_write(BitmapData *bd, int kind, size_t bytes)
{
	const uint32_t rows = (uint32_t)(bd->height + FINE_SIDE - 1) >> FINE_SHIFT;
	const size_t all = bytes + (2 + (kind == STORE_FINE ? rows : 0)) * sizeof(uint32_t);
	const uint32_t slot = store_slot(bd, all);
	if (slot == 0 || fseek(storeFile, (long)SLOT(slot - 1).at, SEEK_SET) != 0) {
		return false;
	}
	storePlace = -1;
	const uint32_t head[2] = {(uint32_t)kind, (uint32_t)bytes};
	bool ok = fwrite(head, sizeof head, 1, storeFile) == 1;
	if (bd->pixels == NULL && bd->viewPixels != NULL) { /* a view: its own part, a few pixels at a time */
		uint32_t part[128];
		for (int32_t y = 0; ok && y < bd->height; y++) {
			for (int32_t x = 0; ok && x < bd->width; x += 128) {
				const int32_t n = bd->width - x < 128 ? bd->width - x : 128;
				const uint32_t *from = part;
				if (bd->viewPacked) {
					PackedPixels p = Packed_open(bd->viewPixels, bd->viewStride);
					Packed_read(&p, bd->viewX + x, bd->viewY + y, n, 1, part, n);
				} else {
					from = bd->viewPixels + (size_t)(bd->viewY + y) * (size_t)bd->viewStride + (size_t)(bd->viewX + x);
				}
				ok = fwrite(from, sizeof *from, (size_t)n, storeFile) == (size_t)n;
			}
		}
	} else if (kind != STORE_FINE) {
		ok = ok && fwrite(kind == STORE_PIXELS ? bd->pixels : bd->packed, 1, bytes, storeFile) == bytes;
	}
	for (uint32_t r = 0; kind == STORE_FINE && ok && r < rows; r++) {
		const uint32_t *row = Fine_row(bd->packed, (int32_t)r);
		const uint32_t words = row[0] & ~FINE_HELD;
		ok = fwrite(&words, sizeof words, 1, storeFile) == 1 && fwrite(row + 1, sizeof *row, words - 1, storeFile) == words - 1;
	}
	ok = ok && fflush(storeFile) == 0;
	if (!ok) {
		storeOff = true; /* (a full card; what is there can still be read) */
		clearerr(storeFile);
		return false;
	}
	if (slot != bd->store) {
		store_release(bd);
		bd->store = slot;
		SLOT(slot - 1).taken = true;
	}
	bd->storeGen = bd->gen;
	BitmapData_storeWrites++;
	return true;
}

/* drawn just now, or worked on: it stays */
static bool store_in_work(const BitmapData *bd)
{
	return (Gpu_recording && (bd->gpuReadFrame == Gpu_frameNo || bd->seriesFrame + 1 >= Gpu_frameNo) && bd->gpuReadFrame + bd->seriesFrame != 0) ||
		as3_gc_on_stack(bd, bd + 1);
}

/* one that has to stay, whatever it holds */
static bool store_never(const BitmapData *bd)
{
	return as3_gc_doomed(bd) || bd->away || bd->small != NULL || bd->gpuSurface || bd->gpuView || bd->gpuAuto || bd->gpuAlias != NULL ||
		bd == Gpu_screen || bd->ctPending || bd->disposed || bd->pack.keep || bd->etc != NULL || bd->stereoTwin != NULL ||
		bd == Stereo_left || bd == Stereo_right || (bd->embedName != NULL && bd->gen == bd->embedGen);
}

/* A VIEW WHOSE PICTURE IS GONE (disposed, or written since) alone holds that picture's whole block: its own part goes to the card, and the
   block with the last of them. Battle Panic cuts every frame out of a larger picture that it disposes: 936 views, 7 MB (@view_store) */
static const BitmapData *view_root(const BitmapData *v);
static uint32_t store_views_away(size_t want, size_t *made, bool all)
{
	uint32_t gone = 0;
	for (uint32_t k = viewCount; k-- > 0 && *made < want;) {
		BitmapData *bd = VIEW_LIST(k);
		if (store_never(bd) || bd->viewPixels == NULL || bd->pixels != NULL) {
			continue;
		}
		const bool alone = view_root(bd) == NULL;
		if (!alone && !all) {
			continue;
		}
		const size_t bytes = (size_t)bd->width * bd->height * sizeof(uint32_t);
		if (store_in_work(bd) || as3_gc_on_stack(bd->viewPixels, (const char *)bd->viewPixels + as3_gc_size(bd->viewPixels))) {
			BitmapData_storeLeft[STORE_IN_WORK]++;
			continue;
		}
		if (bytes < STORE_LEAST) {
			BitmapData_storeLeft[STORE_SMALL]++;
			continue;
		}
		if (!(bd->store != 0 && bd->storeGen == bd->gen) && !store_write(bd, STORE_PIXELS, bytes)) {
			BitmapData_storeLeft[STORE_NO_FILE]++;
			break;
		}
		bd->viewPixels = NULL;
		bd->viewOf = NULL;
		bd->viewPacked = false;
		bd->away = true;
		view_forget(bd);
		*made += alone ? bytes : 0;
		gone++;
	}
	return gone;
}

/* ONE THAT CAME BACK STAYS so many frames: somebody works with it, and the next frame would read it again (@store_stays). What the GPU drew is not
   all that is in use: a game that puts its pictures together with BitmapData draws on sheets nobody shows yet */
enum { STORE_STAYS = 300 };
static bool store_used(const BitmapData *bd)
{
	return bd->storeBack != 0 && Gpu_frameNo + 1 - bd->storeBack < STORE_STAYS;
}

static uint32_t store_pictures_away(size_t want, size_t *made, bool all)
{
	uint32_t gone = 0;
	store_views();
	for (uint32_t n = 0; n < packCount && *made < want; n++) {
		storeAt = storeAt + 1 < packCount ? storeAt + 1 : 0;
		BitmapData *bd = PACK_LIST(storeAt);
		if (store_never(bd) || bd->viewPixels != NULL) {
			continue;
		}
		if (store_in_work(bd) || (!all && store_used(bd))) {
			BitmapData_storeLeft[STORE_IN_WORK]++;
			continue; /* (not one that was drawn just now, nor one that is worked on) */
		}
		const int kind = store_kind(bd);
		const size_t bytes = kind == STORE_PIXELS ? (size_t)bd->width * bd->height * sizeof(uint32_t) : kind != 0 ? Packed_bytes(bd->packed, bd->width, bd->height) : 0;
		if (bytes < STORE_LEAST || bd->viewSeen == storeLook || (kind == STORE_PIXELS && as3_gc_on_stack(bd->pixels, bd->pixels + (size_t)bd->width * bd->height)) ||
			(kind != STORE_PIXELS && as3_gc_on_stack(bd->packed, (const char *)bd->packed + as3_gc_size(bd->packed)))) {
			BitmapData_storeLeft[STORE_SMALL]++; /* (or a view, or somebody at work, holds its block) */
			continue;
		}
		if (!(bd->store != 0 && bd->storeGen == bd->gen) && !store_write(bd, kind, bytes)) {
			BitmapData_storeLeft[STORE_NO_FILE]++;
			break;
		}
		uint32_t *px = bd->pixels, *packed = (uint32_t *)bd->packed;
		const bool shared = bd->pixelsShared || (kind == STORE_FINE && (packed[0] & PACKED_HELD) != 0); /* (perhaps by a view in no list: the collector tells) */
		bd->pixelsShared = false;
		bd->pixels = NULL;
		bd->packed = NULL;
		bd->packedOf = NULL;
		bd->pack.old = NULL;
		bd->away = true;
		*made += bytes;
		gone++;
		if (kind == STORE_PIXELS && bd->gpuReadFrame == 0 && !shared) {
			as3_gc_drop(px); /* (what is not dropped here goes with the collection that follows) */
		}
		for (int32_t r = 0; kind == STORE_FINE && !shared && r < (bd->height + FINE_SIDE - 1) >> FINE_SHIFT; r++) {
			uint32_t *row = Fine_row(packed, r);
			if ((row[0] & FINE_HELD) == 0) {
				fine_set_row(packed, r, NULL);
				as3_gc_drop(row);
			}
		}
	}
	return gone;
}

/* flash.h */
uint32_t BitmapData_storeUrgent(size_t want)
{
	uint32_t gone = 0;
	size_t made = 0;
	memset(BitmapData_storeLeft, 0, sizeof BitmapData_storeLeft);
	if (packCount + viewCount == 0 || !as3_gc_enabled) {
		return 0;
	}
	if (!store_open()) {
		BitmapData_storeLeft[STORE_NO_FILE]++;
		return 0;
	}
	/* (a picture and a view of it hold one another: Battle Panic had 832 such pairs, 6 MB. Only when the others are not enough, for a view
	   gives nothing by itself) */
	for (int round = 0; round < 2 && made < want; round++) {
		gone += store_views_away(want, &made, round > 0);
		gone += store_pictures_away(want, &made, false);
		if (made < (want + 7) / 8) { /* hardly anything but what is in use: a little of that, not all at once */
			gone += store_pictures_away((want + 7) / 8, &made, true);
		}
	}
	return gone;
}

/* READING ON costs nothing, each move in the file throws the buffer away: 60 rows of a sheet were 120 moves, 70 ms. Where the file stands after a
   read; -1: somewhere else (making a block may send other pictures to the file, or read them) */
static bool store_at(long at)
{
	if (storePlace != at) {
		BitmapData_storeSeeks++;
		storePlace = fseek(storeFile, at, SEEK_SET) == 0 ? at : -1;
	}
	return storePlace == at;
}

static bool store_read(long at, void *to, size_t bytes)
{
	const bool ok = store_at(at) && fread(to, 1, bytes, storeFile) == bytes;
	storePlace = ok ? at + (long)bytes : -1;
	return ok;
}

/* A LARGE PICTURE IN PIXELS THAT FINDS NO ROOM IN ONE PIECE comes back as rows of squares (flash.h PACKED_FINE), none larger than a strip
   of 16 lines: Battle Panic's canvas of 800x600, 1.9 MB, went to the card and ended the program coming back (Azahar, 64 MB, 2026-12-24,
   @store_rows). NULL: it could not be read */
enum { STORE_WHOLE = 512 << 10 }; /* bytes: up to here always in one piece */
static uint32_t *store_back_rows(const BitmapData *bd, long at)
{
	const int32_t W = bd->width, H = bd->height;
	uint32_t *table = fine_table(W, H, false);
	uint32_t *px = as3_alloc_atomic((size_t)W * FINE_SIDE * sizeof *px);
	for (int32_t y = 0; y < H; y += FINE_SIDE) {
		const int32_t high = H - y < FINE_SIDE ? H - y : FINE_SIDE;
		const size_t n = (size_t)W * (size_t)high;
		/* (a block asked for in between can send others to the file: its place is set each time) */
		if (!store_read(at + (long)((size_t)y * (size_t)W * sizeof *px), px, n * sizeof *px)) {
			return NULL;
		}
		uint32_t *row = as3_alloc_atomic((size_t)fine_row(px, W, high, 0, NULL) * sizeof *row);
		(void)fine_row(px, W, high, 0, row);
		fine_set_row(table, y >> FINE_SHIFT, row);
	}
	as3_gc_drop(px);
	return table;
}

/* bd, which is on the card, as it was (flash.h Embed_back) */
static void store_back(BitmapData *bd)
{
	uint32_t head[2] = {0, 0};
	const StoreSlot s = SLOT(bd->store - 1); /* (a copy: making the blocks may send others to the file, and the table may move) */
	uint32_t *made = NULL;
	bool ok = storeFile != NULL && store_read((long)s.at, head, sizeof head);
	if (ok && head[0] == STORE_FINE) {
		const int32_t rows = (bd->height + FINE_SIDE - 1) >> FINE_SHIFT;
		long at = (long)s.at + (long)sizeof head;
		made = fine_table(bd->width, bd->height, false);
		for (int32_t r = 0; ok && r < rows; r++) {
			uint32_t words = 0;
			ok = store_read(at, &words, sizeof words) && words > 1 && words * sizeof words <= s.room;
			if (ok) {
				uint32_t *row = as3_alloc_atomic(words * sizeof(uint32_t));
				row[0] = words;
				ok = store_read(at + (long)sizeof words, row + 1, (words - 1) * sizeof *row);
				fine_set_row(made, r, row);
				at += (long)(words * sizeof words);
			}
		}
	} else if (ok && head[1] <= s.room) {
		const long at = (long)s.at + (long)sizeof head;
		const bool large = head[0] == STORE_PIXELS && head[1] > (uint32_t)STORE_WHOLE && as3_gc_enabled;
		made = large ? as3_gc_try(head[1], true) : as3_alloc_atomic(head[1]);
		if (made == NULL) {
			head[0] = STORE_FINE;
			made = store_back_rows(bd, at);
		} else {
			ok = store_read(at, made, head[1]);
		}
	}
	if (!ok || made == NULL) {
		fprintf(stderr, "a picture of %dx%d could not be read back from the card\n", (int)bd->width, (int)bd->height);
		store_release(bd);
		return; /* (one colour) */
	}
	bd->storeBack = Gpu_frameNo + 1;
	as3_store_ptr((void **)(head[0] == STORE_PIXELS ? &bd->pixels : &bd->packed), made);
	pack_note(bd); /* (one that was a view is in that list for the first time) */
}
