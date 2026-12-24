/* THE FAR ITEMS OF AN ARRAY (included by as3rt.c after LIST_LENGTH_MAX's users' declarations).
 *
 * Flash's Array is sparse: a[2100000] = v costs one item. Ours was the whole row up to it. Battle Panic finds its soldiers' neighbours in
 * an Array with the key (x << 11) | y and makes two such Arrays anew again and again: 17 MB of empty places each time, and OUT OF MEMORY
 * (Azahar, 64 MB, 2026-12-24, T_ArrayFar).
 *
 * So an item LIST_FAR_STEP or more places past the end is kept in a table (ListFar: open addressing, keys and boxes), as every other one
 * past the lowest of them. `items`/`length` of the list stay the places in a row from 0. Reading, writing, `in`, delete, the loops and the
 * length know the table; every other function works on places in a row and calls List_whole first. When the table is as full as the row
 * would be, or the row has grown up to it, it is put into the row too.
 *
 * AS3_LIST_FAR=<places> (PC) sets the step: run_tests runs the Array tests with 1, so that nearly every gap goes through here.
 */
#pragma once

#define LIST_FAR_STEP 32768u

static uint32_t list_far_step(void)
{
#ifdef __3DS__
	return LIST_FAR_STEP;
#else
	static uint32_t step;
	if (step == 0) {
		const char *e = getenv("AS3_LIST_FAR");
		step = e != NULL && atoi(e) > 0 ? (uint32_t)atoi(e) : LIST_FAR_STEP;
	}
	return step;
#endif
}

static inline uint32_t far_slot(const ListFar *f, uint32_t i)
{
	return ((i * 2654435761u) >> 8) & (f->cap - 1);
}

/* the box of place i, NULL: not in the table (a deleted one is there, as a hole) */
static AnyBox *list_far_box(const As3List *l, uint32_t i)
{
	const ListFar *f = l->far;
	if (f == NULL || f->count == 0 || i < f->low || i >= f->top) {
		return NULL;
	}
	for (uint32_t k = far_slot(f, i); f->keys[k] != 0; k = (k + 1) & (f->cap - 1)) {
		if (f->keys[k] == i + 1) {
			return &f->items[k];
		}
	}
	return NULL;
}

static bool list_far_has(const As3List *l, uint32_t i)
{
	const AnyBox *at = list_far_box(l, i);
	return at != NULL && at->v != 0;
}

static void far_box_put(AnyBox *at, Any v)
{
	if (v.tag == ANY_T_UNDEF) {
		at->v = (uint64_t)ANYBOX_T_UNDEF_SET << 47;
	} else {
		*at = any_box(as3_wb_any_at(at, v));
	}
}

static ListFar *list_far_of(As3List *l)
{
	if (l->far == NULL) {
		AS3_STORE_WB(ListFar *, l->far, as3_alloc(sizeof(ListFar)));
	}
	return l->far;
}

static void far_grow(ListFar *f)
{
	const uint32_t cap = f->cap, more = cap != 0 ? cap * 2 : 16;
	uint32_t *keys = as3_alloc_atomic(more * sizeof *keys);
	AnyBox *items = ITEMS_ALLOC(more * sizeof *items);
	const uint32_t *oldKeys = f->keys;
	const AnyBox *old = f->items;
	f->cap = more;
	for (uint32_t k = 0; k < cap; k++) {
		if (oldKeys[k] != 0) {
			uint32_t to = far_slot(f, oldKeys[k] - 1);
			while (keys[to] != 0) {
				to = (to + 1) & (more - 1);
			}
			keys[to] = oldKeys[k];
			items[to] = old[k];
		}
	}
	as3_gc_remember_block(items); /* values moved without the barrier (as3gc.c CARDS) */
	AS3_STORE_WB(uint32_t *, f->keys, keys);
	AS3_STORE_WB(AnyBox *, f->items, items);
}

/* does place i, past the row's end, belong in the table? */
static bool list_far_place(const As3List *l, uint32_t i)
{
	return !l->vector && l->source == NULL && i < LIST_LENGTH_MAX && i >= l->length &&
		(i - l->length >= list_far_step() || (l->far != NULL && l->far->count > 0 && i >= l->far->low));
}

static void list_far_put(As3List *l, uint32_t i, Any v)
{
	AnyBox *at = list_far_box(l, i);
	if (at != NULL) {
		far_box_put(at, v);
		return;
	}
	ListFar *f = list_far_of(l);
	if ((f->count + 1) * 2 > f->cap) {
		far_grow(f);
	}
	uint32_t k = far_slot(f, i);
	while (f->keys[k] != 0) {
		k = (k + 1) & (f->cap - 1);
	}
	f->keys[k] = i + 1;
	far_box_put(&f->items[k], v);
	f->low = f->count == 0 || i < f->low ? i : f->low;
	f->top = f->count == 0 || i + 1 > f->top ? i + 1 : f->top;
	f->length = f->top > f->length ? f->top : f->length;
	f->count++;
	if (list_far_step() > 1 && f->count >= (f->top - l->length) / 4) { /* the table takes three times a row's place for an item */
		List_whole(l);
	}
}

/* the table is not needed any more: its items are in the row, or gone */
static void list_far_end(As3List *l)
{
	ListFar *f = l->far;
	f->count = f->cap = f->low = f->top = 0;
	f->keys = NULL;
	f->items = NULL;
	if (f->length <= LIST_LENGTH_MAX) { /* (longer: items kept by name, As3List.far) */
		l->far = NULL;
	}
}

/* as3rt.h: every item in the row */
void list_whole(As3List *l)
{
	const ListFar *f = l->far;
	const uint32_t top = f->top, cap = f->cap;
	const uint32_t *keys = f->keys;
	const AnyBox *items = f->items;
	list_widen(l);
	list_reserve_to(l, top, l->capacity == 0);
	memset(l->items + l->length, 0, (size_t)(top - l->length) * sizeof *l->items);
	l->length = top;
	for (uint32_t k = 0; k < cap; k++) {
		if (keys[k] != 0) {
			l->items[keys[k] - 1] = items[k];
		}
	}
	as3_gc_remember_block(l->items); /* values moved without the barrier (as3gc.c CARDS) */
	list_far_end(l);
}

static int far_key_cmp(const void *a, const void *b)
{
	const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
	return x < y ? -1 : x > y;
}

/* the places in the table that have an item, from the lowest up. ADAPTATION: Flash visits those in its hash table's order.
   *n: how many; NULL when none */
static uint32_t *list_far_places(const As3List *l, uint32_t *n)
{
	const ListFar *f = l->far;
	*n = 0;
	if (f == NULL || f->count == 0) {
		return NULL;
	}
	uint32_t *at = as3_alloc_atomic(f->count * sizeof *at);
	for (uint32_t k = 0; k < f->cap; k++) {
		if (f->keys[k] != 0 && f->items[k].v != 0) {
			at[(*n)++] = f->keys[k] - 1;
		}
	}
	qsort(at, *n, sizeof *at, far_key_cmp);
	return at;
}
