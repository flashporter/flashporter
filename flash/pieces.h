/* A list that grows in small pieces of memory (included by flash.c only).

   A list that doubles asks for its new size in one piece. Late in a game no such piece is left, only holes: Battle Panic's pictures past
   the 2048th found no place in the card's file, or came into no list and were neither packed nor sent there, and its memory ended
   (Azahar, 64 MB, 2026-12-24). Used for lists of pictures; the collector has its own (as3gc.c BLOCK_PIECE). */
#pragma once

/* room for entry `at` of a list whose pieces hold `each` entries of `size` bytes. The piece after it is made ahead: when it is needed
   the memory may be at its end */
static bool pieces_room(void **piece, uint32_t pieces, uint32_t at, uint32_t each, size_t size)
{
	const uint32_t first = at / each;
	for (uint32_t k = first; k < pieces && k <= first + 1; k++) {
		if (piece[k] == NULL && (as3_gc_tableMost == 0 || each * size <= as3_gc_tableMost)) {
			piece[k] = malloc(each * size);
		}
	}
	return first < pieces && piece[first] != NULL;
}
