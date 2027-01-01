/* SHEETS WITHOUT PIXELS (included by flash.c only).

   A program often makes a large, mostly empty picture and draws its figures into it one by one: Hack Slash Crawl makes about
   45 sheets of 960x960 when a dungeon starts, 62 drawings into each. As pixels that is 3.6 MB a sheet, 160 MB in all; packed by
   fine squares (flash.h PACKED_FINE) 400 KB each. Packing them when memory has run out (BitmapData_packUrgent) was not enough:
   the last three or four, still named by some old word of the stack, stayed as pixels (Azahar, 64 MB, 2026-12-23).

   So, once memory has run out in this run (BitmapData_sheets), a large picture that has no pixels yet (one colour, or packed by
   fine squares) never gets them for a small drawing: the squares under the drawing are unpacked into a small picture (the part),
   the drawing goes there, and the squares that it changed go back into their rows. A row without room for them is written again: no block here is larger than a row, so small holes are enough (one block a sheet, half as much again to
   grow: out of memory with 4 MB free). A table that a view looks at is never changed (PACKED_HELD): the picture gets a copy of the
   table, and of a row when that changes (FINE_HELD).

   A picture that was shown already is drawn so only then: a part costs more than a drawing into pixels (sheet_busy). But one that was not
   shown yet (flash.h BITMAP_SHEET), and a picture of more than 4 MB
   (SHEET_ALWAYS) is drawn so from the start, and a drawing over most of it goes strip by strip (DisplayObject.drawOntoStrips):
   Happy Wheels makes backdrops of 16 to 27 MB, and the first ended the program with 64 MB (Azahar, 2026-12-23). */
#pragma once

bool BitmapData_sheets; /* flash.h */
const BitmapData *BitmapData_sheetWork;
Number BitmapData_screenFit = 1;

/* can it be drawn into in parts? */
static bool sheet_could(const BitmapData *bd) /* but for how it is packed */
{
	return bd != NULL && BitmapData_packing && (int64_t)bd->width * bd->height >= SHEET_CAN && bd->pixels == NULL &&
		bd->viewPixels == NULL && !bd->away && bd->etc == NULL && !bd->disposed && !bd->ctPending && !bd->gpuSurface && !bd->gpuView &&
		!bd->gpuAuto && bd->gpuAlias == NULL && !bd->pack.keep && bd->stereoTwin == NULL && bd != Gpu_screen &&
		bd != Stereo_left && bd != Stereo_right && (bd->gpuReadFrame == 0 || bd->gpuReadFrame != Gpu_frameNo);
}

static bool sheet_can(const BitmapData *bd)
{
	return sheet_could(bd) && (bd->packed == NULL || (bd->packed[0] & (PACKED_SQUARES | PACKED_FINE)) == (PACKED_SQUARES | PACKED_FINE));
}

static bool sheet_ready(const BitmapData *bd)
{
	return sheet_can(bd) && (bd->stageCanvas ? bd->partsOnly : BITMAP_SHEET(bd)); /* (a canvas is the GPU's to take) */
}

/* a sheet that the program draws into frame after frame is no sheet but a canvas: it gets its pixels when there is room for them and
   more (@sheet_busy: Hack Slash Crawl draws the chosen character into one, 25 % of its 57 ms went into the squares). Or one whose
   whole picture went through the squares SHEET_WORK times: two canvases of 720x576, copied as a whole in some frames and still for
   fifteen, had no thirty frames in a row (Waterlollies, half of 85 ms) */
#define SHEET_BUSY 30
#define SHEET_WORK 12
#define SHEET_WORK_REST 240 /* frames without a drawing: counted anew */
static bool sheet_busy(BitmapData *bd)
{
	if (bd->sheetFrame != Gpu_frameNo) {
		bd->sheetDays = Gpu_frameNo - bd->sheetFrame > 4 ? 0 : (uint8_t)(bd->sheetDays + 1);
		bd->sheetWork = Gpu_frameNo - bd->sheetFrame > SHEET_WORK_REST ? 0 : bd->sheetWork;
		bd->sheetFrame = Gpu_frameNo;
	}
	const bool worked = bd->sheetWork / SHEET_WORK >= (uint32_t)bd->width * (uint32_t)bd->height;
	if ((bd->sheetDays < SHEET_BUSY && !worked) || bd->isSmall || (int64_t)bd->width * bd->height > SHEET_ALWAYS || !as3_gc_enabled) {
		return false;
	}
	bd->sheetDays = 0; /* (no room: asked again after as many frames, or half the work) */
	bd->sheetWork /= 2;
	void *room = as3_gc_try((size_t)bd->width * (size_t)bd->height * sizeof(uint32_t), true), *more = room != NULL ? as3_gc_try(2u << 20, true) : NULL;
	const bool open = more != NULL;
	if (more != NULL) {
		as3_gc_drop(more);
	}
	if (room != NULL) {
		as3_gc_drop(room);
	}
	if (open) {
		bd->partsOnly = false;
		(void)BitmapData_pixelsNow(bd);
	}
	return open;
}

static void sheet_refine(BitmapData *bd);

/* a clone of a packed picture (BitmapData_clone) looks at the whole of that one's block. No room for its pixels: the block is its own from
   here on, as if it had been packed itself; a block that two hold is never written (@sheet_clone: Big Pixel Racing, 26 MB for a start line
   on its city) */
static void sheet_of_view(BitmapData *bd)
{
	const BitmapData *of = bd != NULL ? (const BitmapData *)bd->viewOf : NULL;
	if (of == NULL || bd->viewPixels == NULL || !bd->viewPacked || !as3_gc_enabled || bd->packed != NULL || bd->viewX != 0 || bd->viewY != 0 ||
		bd->viewStride != bd->width || of->width != bd->width || of->height != bd->height) {
		return;
	}
	uint32_t *block = bd->viewPixels;
	bd->viewPixels = NULL;
	const bool could = sheet_could(bd);
	bd->viewPixels = block;
	if (!could) {
		return;
	}
	const size_t bytes = (size_t)bd->width * (size_t)bd->height * sizeof(uint32_t);
	void *room = as3_gc_try(bytes, true);
	if (room == NULL && as3_gc_sinceLast >= (1u << 20)) {
		as3_gc_collect();
		room = as3_gc_try(bytes, true);
	}
	if (room != NULL) {
		as3_gc_drop(room);
		return;
	}
	as3_store_ptr((void **)&bd->packed, block);
	bd->viewPixels = NULL;
	bd->viewOf = NULL;
	bd->viewPacked = false;
	pack_note(bd);
}

/* packed some other way (few colours: a byte a pixel) and no room for its pixels: it gets fine squares, to be written in parts (@sheet_format) */
static void sheet_format(BitmapData *bd)
{
	sheet_of_view(bd);
	if (bd == NULL || bd->packed == NULL || !as3_gc_enabled || sheet_can(bd) || !sheet_could(bd)) {
		return;
	}
	const size_t bytes = (size_t)bd->width * (size_t)bd->height * sizeof(uint32_t);
	void *room = as3_gc_try(bytes, true);
	if (room == NULL && as3_gc_sinceLast >= (1u << 20)) {
		as3_gc_collect();
		room = as3_gc_try(bytes, true);
	}
	if (room != NULL) {
		as3_gc_drop(room);
		return;
	}
	sheet_refine(bd);
}

/* flash.h */
bool BitmapData_inParts(const BitmapData *bd)
{
	if (bd != NULL && bd->away && bd->store != 0 && bd->small == NULL) {
		Embed_back((BitmapData *)bd); /* (on the card it was asked for in one piece: @store_rows) */
	}
	sheet_format((BitmapData *)bd);
	/* the next picture of a row of new ones is the GPU's (gpu.c series_next): asked first, for such a one was never seen and may be large */
	if (!sheet_can(bd) || Gpu_canvasFirst((BitmapData *)bd)) {
		return false;
	}
	if (sheet_ready(bd) || !as3_gc_enabled) {
		return sheet_ready(bd) && !sheet_busy((BitmapData *)bd);
	}
	const size_t bytes = (size_t)bd->width * (size_t)bd->height * sizeof(uint32_t);
	void *room = as3_gc_try(bytes, true);
	if (room == NULL && as3_gc_sinceLast >= (1u << 20)) { /* (a collection just now found no room either) */
		as3_gc_collect(); /* (as its pixels would do) */
		room = as3_gc_try(bytes, true);
	}
	if (room == NULL) {
		if (bd->stageCanvas || (int64_t)bd->width * bd->height < SHEET_LEAST) {
			((BitmapData *)bd)->partsOnly = true;
		} else {
			BitmapData_sheets = true;
		}
		return true;
	}
	as3_gc_drop(room);
	return false;
}

static void sheet_read(const BitmapData *self, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t *out, int32_t stride)
{
	if (self->packed != NULL) {
		PackedPixels from = Packed_open(self->packed, self->width);
		Packed_read(&from, x, y, w, h, out, stride);
		return;
	}
	for (int32_t j = 0; j < h; j++) {
		for (int32_t i = 0; i < w; i++) {
			out[(size_t)j * (size_t)stride + (size_t)i] = self->lazyColor;
		}
	}
}

/* flash.h */
BitmapData *BitmapData_sheetPart(BitmapData *self, Number l, Number t, Number r, Number b, int32_t *x, int32_t *y)
{
	if (!sheet_ready(self) || !(l <= r && t <= b)) {
		return NULL;
	}
	const int32_t W = self->width, H = self->height, mask = FINE_SIDE - 1;
	/* outside the picture: a square at its edge, where the drawing leaves nothing */
	int32_t x0 = (int32_t)fmax(0, fmin(l, W - 1)) & ~mask, y0 = (int32_t)fmax(0, fmin(t, H - 1)) & ~mask;
	int32_t x1 = ((int32_t)ceil(fmax(x0 + 1, fmin(r, W))) + mask) & ~mask, y1 = ((int32_t)ceil(fmax(y0 + 1, fmin(b, H))) + mask) & ~mask;
	x1 = x1 < W ? x1 : W, y1 = y1 < H ? y1 : H;
	if ((int64_t)(x1 - x0) * (y1 - y0) * 4 > (int64_t)W * H) {
		return NULL;
	}
	BitmapData *part = BitmapData_new(x1 - x0, y1 - y0, self->transparent, 0);
	uint32_t *px = pixels_to_replace(part);
	sheet_read(self, x0, y0, part->width, part->height, px, part->width);
	*x = x0, *y = y0;
	BitmapData_sheetWork = part;
	return part;
}

/* self's table, ready to take new rows: made for a picture of one colour, a copy when a view looks at it */
static void sheet_table(BitmapData *self)
{
	const int32_t across = (self->width + FINE_SIDE - 1) >> FINE_SHIFT, down = (self->height + FINE_SIDE - 1) >> FINE_SHIFT;
	const uint32_t *old = self->packed;
	if (old != NULL && (old[0] & PACKED_HELD) == 0) {
		return;
	}
	uint32_t *table = fine_table(self->width, self->height, false);
	uint32_t *one = NULL;
	if (old == NULL) { /* one row for all of them */
		const uint32_t words = 1 + (uint32_t)across + 2;
		one = as3_alloc_atomic(words * sizeof(uint32_t));
		one[0] = words;
		for (int32_t c = 0; c < across; c++) {
			one[1 + c] = 1 + (uint32_t)across;
		}
		one[1 + across] = 0, one[2 + across] = self->lazyColor;
	}
	for (int32_t r = 0; r < down; r++) {
		uint32_t *row = one != NULL ? one : Fine_row(old, r);
		row[0] |= FINE_HELD;
		fine_set_row(table, r, row);
	}
	as3_store_ptr(&self->packed, table);
}

/* row r with the squares made[c] (NULL: as it was), c from col on, cols of them, whose words together are `more` */
static void sheet_row(BitmapData *self, int32_t r, const uint32_t *const *made, int32_t col, int32_t cols, uint32_t more)
{
	const int32_t across = (self->width + FINE_SIDE - 1) >> FINE_SHIFT;
	uint32_t *row = Fine_row(self->packed, r);
	if ((row[0] & FINE_HELD) == 0 && (size_t)(row[0] + more) * sizeof(uint32_t) <= as3_gc_size(row)) {
		for (int32_t c = 0; c < cols; c++) {
			if (made[c] == NULL) {
				continue;
			}
			const uint32_t n = Fine_words(made[c]);
			uint32_t at = row[1 + col + c];
			if (row[at] == 0 || Fine_words(row + at) < n) { /* (a square of one colour may be another's too) */
				at = row[0];
				row[0] += n;
				row[1 + col + c] = at;
			}
			memcpy(row + at, made[c], n * sizeof(uint32_t));
		}
		return;
	}
	uint32_t *again = NULL;
	uint32_t at = 0;
	for (int pass = 0; pass < 2; pass++) { /* the words counted, then written */
		uint32_t plain = 0, plainColour = 0;
		at = 1 + (uint32_t)across;
		for (int32_t c = 0; c < across; c++) {
			const uint32_t *q = c >= col && c < col + cols && made[c - col] != NULL ? made[c - col] : row + row[1 + c];
			uint32_t place = at;
			if (q[0] == 0) {
				if (plain != 0 && plainColour == q[1]) {
					place = plain;
				} else {
					plain = at, plainColour = q[1];
				}
			}
			if (again != NULL) {
				again[1 + c] = place;
			}
			if (place == at) {
				const uint32_t n = Fine_words(q);
				if (again != NULL) {
					memcpy(again + at, q, n * sizeof(uint32_t));
				}
				at += n;
			}
		}
		if (pass == 0) {
			again = as3_alloc_atomic((size_t)at * sizeof(uint32_t)); /* (nothing to spare: 3 MB in 2700 rows) */
		}
	}
	again[0] = at;
	const bool held = (row[0] & FINE_HELD) != 0;
	fine_set_row(self->packed, r, again);
	if (!held) {
		as3_gc_drop(row);
	}
}

/* flash.h */
bool BitmapData_sheetBack(BitmapData *self, BitmapData *part, int32_t x, int32_t y, bool whole)
{
	BitmapData_sheetWork = NULL;
	BITMAP_READ(part);
	BITMAP_PIXELS(part);
	BITMAP_SETTLE(part);
	if (!sheet_ready(self)) {
		return false;
	}
	const uint32_t *px = part->pixels;
	const int32_t w = part->width, h = part->height, W = self->width;
	self->sheetWork += self->sheetWork < 1u << 30 ? (uint32_t)w * (uint32_t)h : 0;
	/* a drawing that reached the part's edge may go on beyond it */
	for (int32_t j = 0; whole && j < h; j++) {
		const bool rim = (j == 0 && y > 0) || (j == h - 1 && y + h < self->height);
		for (int32_t i = 0; i < w; i += rim || i == w - 1 ? 1 : w - 1) {
			if (!rim && (i == 0 ? x == 0 : x + w == W)) {
				continue;
			}
			uint32_t before;
			sheet_read(self, x + i, y + j, 1, 1, &before, 1);
			if (before != px[(size_t)j * (size_t)w + (size_t)i]) {
				return false;
			}
		}
	}
	/* the squares of one row at a time */
	const int32_t cols = (w + FINE_SIDE - 1) >> FINE_SHIFT;
	uint32_t *made = as3_alloc_atomic((size_t)cols * FINE_WORDS * sizeof(uint32_t));
	const uint32_t **which = as3_alloc((size_t)cols * sizeof *which);
	bool written = false;
	for (int32_t v = 0; v < h; v += FINE_SIDE) {
		uint32_t more = 0;
		for (int32_t c = 0; c < cols; c++) {
			const int32_t u = c * FINE_SIDE, wide = w - u < FINE_SIDE ? w - u : FINE_SIDE, high = h - v < FINE_SIDE ? h - v : FINE_SIDE;
			uint32_t was[FINE_PIXELS], now[FINE_PIXELS];
			bool same = true;
			fine_gather(px, w, h, u, v, now);
			sheet_read(self, x + u, y + v, wide, high, was, FINE_SIDE);
			for (int32_t j = 0; j < high && same; j++) {
				same = memcmp(was + j * FINE_SIDE, now + j * FINE_SIDE, (size_t)wide * sizeof *now) == 0;
			}
			which[c] = NULL;
			if (!same) {
				uint32_t *to = made + (size_t)c * FINE_WORDS;
				more += fine_square(now, to);
				which[c] = to;
			}
		}
		if (more == 0) {
			continue;
		}
		if (!written) {
			written = true;
			sheet_table(self);
			const uint32_t before = self->gen;
			BITMAP_WRITTEN(self);
			self->recGen += self->gen - before; /* (a drawing call: flash/gpu.c shown) */
			BitmapData_changedIn(self, before, x, y, x + w, y + h);
			self->packedOf = NULL;
			self->pack.old = NULL;
			self->solid = false;
			self->copyFrom = 0;
			pack_note(self);
		}
		sheet_row(self, (y + v) >> FINE_SHIFT, which, x >> FINE_SHIFT, cols, more);
	}
	as3_gc_drop(made); /* (up to 280 KB for each of some hundred strips: the memory was collected every third one) */
	as3_gc_drop(which);
	return true;
}

/* flash.h */
BitmapData *BitmapData_smallOf(BitmapData *bd)
{
	if (bd == NULL || bd->small != NULL) {
		return bd != NULL ? bd->small : NULL;
	}
	if (!(BitmapData_screenFit <= 0.5) || bd->isSmall || (int64_t)bd->width * bd->height <= SHEET_ALWAYS || !sheet_ready(bd) || bd->packed != NULL) {
		return NULL;
	}
	BitmapData *small = BitmapData_new((bd->width + 1) / 2, (bd->height + 1) / 2, bd->transparent, bd->lazyColor);
	small->isSmall = true;
	as3_store_ptr((void **)&bd->small, small);
	bd->away = true;
	bd->solid = false;
	bd->copyFrom = 0;
	return small;
}

const BitmapData *BitmapData_smallFill(const BitmapData *bd, Number m[6])
{
	if (bd == NULL || bd->small == NULL) {
		return bd;
	}
	const Number across = (Number)bd->width / bd->small->width, down = (Number)bd->height / bd->small->height;
	m[0] *= across, m[1] *= across, m[2] *= down, m[3] *= down;
	return bd->small;
}

/* the squares of one row of a table: from its pixels, W wide and `high` rows; made: room for all of them */
static void sheet_new_row(uint32_t *table, int32_t r, const uint32_t *px, int32_t W, int32_t high, uint32_t *made)
{
	const int32_t across = (W + FINE_SIDE - 1) >> FINE_SHIFT;
	uint32_t at = 1 + (uint32_t)across;
	for (int32_t c = 0; c < across; c++) {
		uint32_t square[FINE_PIXELS];
		fine_gather(px, W, high, c * FINE_SIDE, 0, square);
		made[1 + c] = at;
		at += fine_square(square, made + at);
	}
	made[0] = at;
	uint32_t *row = as3_alloc_atomic((size_t)at * sizeof *row);
	memcpy(row, made, (size_t)at * sizeof *row);
	fine_set_row(table, r, row);
}

/* the same picture packed by fine squares, a row of them at a time */
static void sheet_refine(BitmapData *bd)
{
	const int32_t W = bd->width, H = bd->height, across = (W + FINE_SIDE - 1) >> FINE_SHIFT, down = (H + FINE_SIDE - 1) >> FINE_SHIFT;
	uint32_t *table = fine_table(W, H, false);
	uint32_t *px = as3_alloc_atomic((size_t)W * FINE_SIDE * sizeof *px), *made = as3_alloc_atomic((1 + (size_t)across * (1 + FINE_WORDS)) * sizeof *made);
	for (int32_t r = 0; r < down; r++) {
		const int32_t y0 = r << FINE_SHIFT, high = H - y0 < FINE_SIDE ? H - y0 : FINE_SIDE;
		sheet_read(bd, 0, y0, W, high, px, W);
		sheet_new_row(table, r, px, W, high, made);
	}
	as3_store_ptr((void **)&bd->packed, table);
	pack_note(bd);
}

void BitmapData_smallBack(BitmapData *bd)
{
	BitmapData *small = bd->small;
	if (small == NULL) {
		return;
	}
	BITMAP_READ(small);
	const int32_t W = bd->width, H = bd->height, across = (W + FINE_SIDE - 1) >> FINE_SHIFT, down = (H + FINE_SIDE - 1) >> FINE_SHIFT;
	uint32_t *table = fine_table(W, H, false);
	/* a row of squares at a time: its pixels, then their squares */
	uint32_t *line = as3_alloc_atomic((size_t)small->width * sizeof *line), *px = as3_alloc_atomic((size_t)W * FINE_SIDE * sizeof *px);
	uint32_t *made = as3_alloc_atomic((1 + (size_t)across * (1 + FINE_WORDS)) * sizeof *made);
	for (int32_t r = 0; r < down; r++) {
		const int32_t y0 = r << FINE_SHIFT, high = H - y0 < FINE_SIDE ? H - y0 : FINE_SIDE;
		for (int32_t j = 0; j < high; j++) {
			uint32_t *to = px + (size_t)j * (size_t)W;
			if (j > 0 && (y0 + j) / 2 == (y0 + j - 1) / 2) {
				memcpy(to, to - W, (size_t)W * sizeof *to);
				continue;
			}
			if (small->pixels != NULL) {
				memcpy(line, small->pixels + (size_t)((y0 + j) / 2) * (size_t)small->width, (size_t)small->width * sizeof *line);
			} else {
				sheet_read(small, 0, (y0 + j) / 2, small->width, 1, line, small->width);
			}
			for (int32_t i = 0; i < W; i++) {
				to[i] = line[i / 2];
			}
		}
		sheet_new_row(table, r, px, W, high, made);
	}
	bd->small = NULL;
	as3_store_ptr((void **)&bd->packed, table);
	pack_note(bd);
}

/* is every square under r of this colour already? */
static bool sheet_plain(const BitmapData *self, IRect r, uint32_t color)
{
	if (self->packed == NULL) {
		return self->lazyColor == color;
	}
	for (int32_t v = r.y0 >> FINE_SHIFT; v <= (r.y1 - 1) >> FINE_SHIFT; v++) {
		const uint32_t *row = Fine_row(self->packed, v);
		for (int32_t c = r.x0 >> FINE_SHIFT; c <= (r.x1 - 1) >> FINE_SHIFT; c++) {
			const uint32_t *q = row + row[1 + c];
			if (q[0] != 0 || q[1] != color) {
				return false;
			}
		}
	}
	return true;
}

/* rows of a sheet that sheetPart takes at once over its whole width: a fill or a copy over most of it goes in such strips */
static int32_t sheet_strip(const BitmapData *self)
{
	const int64_t most = (int64_t)self->width * self->height / 4 < 131072 ? (int64_t)self->width * self->height / 4 : 131072;
	int32_t rows = (int32_t)(most / self->width) & ~(FINE_SIDE - 1);
	/* (no higher than there is room for: half a MB is a lot once a whole picture has found none, @store_rows) */
	while (rows > FINE_SIDE) {
		void *room = as3_gc_try((size_t)self->width * (size_t)rows * sizeof(uint32_t), true);
		if (room != NULL) {
			as3_gc_drop(room);
			return rows;
		}
		rows = (rows / 2) & ~(FINE_SIDE - 1);
	}
	return FINE_SIDE;
}

/* one colour into a part of a sheet; false: not taken */
static bool sheet_fill(BitmapData *self, Rectangle r, uint32_t color)
{
	int32_t x, y;
	const IRect to = clip(r, self->width, self->height);
	if (sheet_ready(self) && (to.x0 >= to.x1 || to.y0 >= to.y1 || sheet_plain(self, to, self->transparent ? color : color | 0xFF000000u))) {
		return true;
	}
	BitmapData *part = BitmapData_sheetPart(self, r.x - 1, r.y - 1, r.x + r.width + 1, r.y + r.height + 1, &x, &y);
	if (part == NULL) {
		bool done = false;
		const int32_t high = sheet_ready(self) ? sheet_strip(self) : 0;
		for (int32_t row = to.y0 & ~(FINE_SIDE - 1); high > 0 && row < to.y1; row += high) {
			part = BitmapData_sheetPart(self, to.x0, row, to.x1, row + high < to.y1 ? row + high : to.y1, &x, &y);
			if (part == NULL) {
				return false; /* (all of it is filled again) */
			}
			BitmapData_fillRect(part, Rectangle_new(r.x - x, r.y - y, r.width, r.height), color);
			done = BitmapData_sheetBack(self, part, x, y, false);
			BitmapData_dispose(part);
		}
		return done;
	}
	BitmapData_fillRect(part, Rectangle_new(r.x - x, r.y - y, r.width, r.height), color);
	return BitmapData_sheetBack(self, part, x, y, false);
}

/* a copy into a part of a sheet; false: not taken */
static bool sheet_copy(BitmapData *self, const BitmapData *source, Rectangle r, Point at, bool mergeAlpha)
{
	int32_t x, y;
	if (source == self) {
		return false;
	}
	/* (what lies outside the source is cut: the part may be larger than what is copied) */
	Number w = fmin(r.width, source->width), h = fmin(r.height, source->height);
	Number left = at.x + (r.x < 0 ? -r.x : 0), top = at.y + (r.y < 0 ? -r.y : 0);
	BitmapData *part = BitmapData_sheetPart(self, left - 1, top - 1, left + w + 1, top + h + 1, &x, &y);
	if (part == NULL) {
		bool done = false;
		const IRect to = clip(Rectangle_new(left - 1, top - 1, w + 2, h + 2), self->width, self->height);
		const int32_t high = sheet_ready(self) ? sheet_strip(self) : 0;
		for (int32_t row = to.y0 & ~(FINE_SIDE - 1); high > 0 && row < to.y1; row += high) {
			part = BitmapData_sheetPart(self, to.x0, row, to.x1, row + high < to.y1 ? row + high : to.y1, &x, &y);
			if (part == NULL) {
				return done; /* (the first one: a picture that has no such parts; no later one is refused) */
			}
			BitmapData_copyPixels(part, source, r, Point_new(at.x - x, at.y - y), mergeAlpha);
			done = BitmapData_sheetBack(self, part, x, y, false);
			BitmapData_dispose(part);
		}
		return done;
	}
	BitmapData_copyPixels(part, source, r, Point_new(at.x - x, at.y - y), mergeAlpha);
	return BitmapData_sheetBack(self, part, x, y, false);
}
