/* PACKED_FINE blocks (flash.h; included by flash.c only): how a picture's rows of 16x16 squares are written, and
   BitmapData_packUrgent's packing of a whole picture. flash/bitmap_sheet.h changes single rows. */
#pragma once

enum { FINE_SIDE = 1 << FINE_SHIFT, FINE_PIXELS = FINE_SIDE * FINE_SIDE };

/* FINE_PIXELS pixels as one square (flash.h) into out, FINE_WORDS at most; the number of words */
static uint32_t fine_square(const uint32_t *px, uint32_t *out)
{
	int same = 1;
	while (same < FINE_PIXELS && px[same] == px[0]) {
		same++;
	}
	if (same == FINE_PIXELS) {
		out[0] = 0, out[1] = px[0];
		return 2;
	}
	uint8_t ix[FINE_PIXELS];
	uint8_t used[512] = {0}; /* 1 + the colour's number; an open table */
	uint32_t count = 0, last = ~px[0];
	uint8_t at = 0;
	for (int i = 0; i < FINE_PIXELS; i++) {
		if (px[i] != last) {
			last = px[i];
			uint32_t h = (last * 2654435761u) >> 23;
			while (used[h] != 0 && out[used[h]] != last) {
				h = (h + 1) & 511;
			}
			if (used[h] == 0) {
				if (++count + FINE_PIXELS / 4 >= FINE_PIXELS) { /* its colours and their index are no smaller than the pixels */
					out[0] = FINE_RAW;
					memcpy(out + 1, px, FINE_PIXELS * sizeof *px);
					return 1 + FINE_PIXELS;
				}
				out[count] = last;
				used[h] = (uint8_t)count;
			}
			at = (uint8_t)(used[h] - 1);
		}
		ix[i] = at;
	}
	out[0] = count;
	uint8_t *to = (uint8_t *)(out + 1 + count);
	if (count <= FINE_HALF) {
		for (int i = 0; i < FINE_PIXELS; i += 2) {
			to[i >> 1] = (uint8_t)(ix[i] | ix[i + 1] << 4);
		}
	} else {
		memcpy(to, ix, sizeof ix);
	}
	return Fine_words(out);
}

/* a square's pixels out of a picture held as pixels; past the picture's end: its first pixel again */
static void fine_gather(const uint32_t *px, int32_t W, int32_t H, int32_t x, int32_t y, uint32_t *out)
{
	const int32_t cols = W - x < FINE_SIDE ? W - x : FINE_SIDE, rows = H - y < FINE_SIDE ? H - y : FINE_SIDE;
	const uint32_t *from = px + (size_t)y * (size_t)W + (size_t)x;
	if (cols < FINE_SIDE || rows < FINE_SIDE) {
		for (int i = 0; i < FINE_PIXELS; i++) {
			out[i] = from[0];
		}
	}
	for (int32_t j = 0; j < rows; j++) {
		memcpy(out + j * FINE_SIDE, from + (size_t)j * (size_t)W, (size_t)cols * sizeof *out);
	}
}

/* the block that holds the rows; no rows yet. NULL: no room, asked with `trying` (else OUT OF MEMORY ends the program) */
static uint32_t *fine_table(int32_t width, int32_t height, bool trying)
{
	const size_t bytes = FINE_ROWS * sizeof(uint32_t) + (size_t)((height + FINE_SIDE - 1) >> FINE_SHIFT) * sizeof(uint32_t *);
	uint32_t *table = trying ? as3_gc_try(bytes, false) : as3_alloc(bytes);
	if (table != NULL) {
		memset(table, 0, bytes);
		table[0] = PACKED_SQUARES | PACKED_FINE, table[1] = (uint32_t)width, table[2] = (uint32_t)height;
	}
	return table;
}

static void fine_set_row(uint32_t *table, int32_t r, uint32_t *row)
{
	as3_store_ptr((void **)(void *)((uint32_t **)(void *)(table + FINE_ROWS) + r), row);
}

/* The squares of one row out of px, a picture (or a strip) of W x H, from its line y on: written into row, whose words are returned;
   row NULL: only counted */
uint32_t BitmapData_fineRows; /* tests: how often */
static uint32_t fine_row(const uint32_t *px, int32_t W, int32_t H, int32_t y, uint32_t *row)
{
	BitmapData_fineRows++;
	const int32_t across = (W + FINE_SIDE - 1) >> FINE_SHIFT;
	uint32_t square[FINE_WORDS], in[FINE_PIXELS];
	uint32_t at = 1 + (uint32_t)across, plain = 0, plainColour = 0; /* the last square of one colour, for the next ones of that colour */
	for (int32_t c = 0; c < across; c++) {
		fine_gather(px, W, H, c * FINE_SIDE, y, in);
		const uint32_t n = fine_square(in, square);
		uint32_t place = at;
		if (square[0] == 0) {
			if (plain != 0 && plainColour == square[1]) {
				place = plain;
			} else {
				plain = at, plainColour = square[1];
			}
		}
		if (row != NULL) {
			row[1 + c] = place;
		}
		if (place == at) {
			if (row != NULL) {
				memcpy(row + at, square, n * sizeof *square);
			}
			at += n;
		}
	}
	if (row != NULL) {
		row[0] = at;
	}
	return at;
}

uint32_t BitmapData_urgentLeft[URGENT_WHYS]; /* flash.h */
/* Room to pack into: once memory has run out, a sheet of 3.6 MB that would be 300 KB when packed stayed as it was, there was no
   room for these (Hack Slash Crawl, Azahar, 64 MB, 2026-12-23). Kept from the first packing on; the old pixels, given back at
   once, make room for the next spare */
enum { URGENT_SPARE = 512 * 1024 };
static uint32_t *urgentSpare;
void BitmapData_urgentSpareGive(void)
{
	uint32_t *spare = urgentSpare;
	urgentSpare = NULL;
	as3_gc_drop(spare);
}

static uint32_t *urgent_block(size_t bytes)
{
	uint32_t *block = as3_gc_try(bytes, true);
	if (block == NULL && urgentSpare != NULL) {
		BitmapData_urgentSpareGive();
		block = as3_gc_try(bytes, true);
	}
	return block;
}

/* bd's pixels as PACKED_FINE (flash.h), when that is at most 6/10 of them and there is room for it */
static bool pack_fine(BitmapData *bd)
{
	enum { MOST_ROWS = 512 };
	const int32_t W = bd->width, H = bd->height;
	const int32_t down = (H + FINE_SIDE - 1) >> FINE_SHIFT;
	uint32_t words[MOST_ROWS];
	if (down > MOST_ROWS) {
		BitmapData_urgentLeft[URGENT_NO_SMALLER]++;
		return false;
	}
	/* The words of each row are counted, then written. A picture measured before, when there was no room, counts each row just
	   before it is written: the first row without room ends it (@pack_in_vain) */
	const bool measured = bd->pack.urgentYes == bd->gen + 1;
	if (!measured) {
		size_t all = 0;
		for (int32_t r = 0; r < down; r++) {
			words[r] = fine_row(bd->pixels, W, H, r * FINE_SIDE, NULL);
			all += words[r];
		}
		if (all * sizeof(uint32_t) > (size_t)W * (size_t)H * sizeof(uint32_t) / 10 * 6) {
			BitmapData_urgentLeft[URGENT_NO_SMALLER]++;
			return false;
		}
		bd->pack.urgentYes = bd->gen + 1;
	}
	uint32_t *table = fine_table(W, H, true);
	if (table == NULL) {
		BitmapData_urgentLeft[URGENT_NO_ROOM]++;
		return false;
	}
	for (int32_t r = 0; r < down; r++) {
		if (measured) {
			words[r] = fine_row(bd->pixels, W, H, r * FINE_SIDE, NULL);
		}
		uint32_t *row = urgent_block(words[r] * sizeof(uint32_t));
		if (row == NULL) {
			for (int32_t i = 0; i < r; i++) {
				as3_gc_drop(Fine_row(table, i));
				fine_set_row(table, i, NULL);
			}
			BitmapData_urgentLeft[URGENT_NO_ROOM]++;
			return false;
		}
		fine_set_row(table, r, row);
		row[0] = words[r]; /* (the collector's size of it, before it is filled) */
		fine_row(bd->pixels, W, H, r * FINE_SIDE, row);
	}
	return pack_with(bd, table);
}
