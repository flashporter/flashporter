/* WHERE A CANVAS HAS SOMETHING, WITHOUT READING IT BACK. A particle effect draws its particles into a canvas, asks
 * getColorBoundsRect for the part that is not empty and clears only that. For a canvas on the GPU the question played the frame so far,
 * brought the whole picture back and searched it: 23 of the 53 ms of each frame of Waterlollies' 60 frames of flies (720x480, Azahar,
 * 2026-12-31). What is drawn into the canvas is known: after one answer that was read, each recorded command makes the box larger,
 * or empty.
 *
 * ADAPTATION: the box can be a pixel larger on a side than Flash's: a picture at a broken place, a smoothed edge. It is never smaller, so
 * that clearing it leaves nothing. Whatever is not certain (a turned picture at the edge of the box, a blend that takes away, a part
 * cleared, pixels written) makes the next question a real one.
 *
 * Static functions for flash/gpu.c. */
#ifndef INK_BOUNDS_H
#define INK_BOUNDS_H

#define INK_CANVASES 4
#define INK_LARGEST 16384 /* pixels of a drawn picture that are looked through */

typedef struct InkBox {
	int32_t x0, y0, x1, y1; /* empty: x1 <= x0 */
} InkBox;

static struct InkCanvas {
	uint32_t serial; /* the canvas; 0: none */
	uint32_t gen, recGen; /* its writes when it was asked last: later ones that are no commands are not known here */
	int at; /* the first command of the list that is not in the box yet */
	bool cut; /* the list was shortened: the command before `at` is not the last one looked at */
	int32_t w, h;
	bool known;
	uint32_t asked; /* the frame */
	InkBox box;
} inkCanvas[INK_CANVASES];

uint32_t Gpu_inkAnswers; /* questions answered without reading (tests, diagnosis) */

static inline bool ink_none(const InkBox *b)
{
	return b->x1 <= b->x0 || b->y1 <= b->y0;
}
static inline bool ink_inside(const InkBox *b, const InkBox *of)
{
	return b->x0 >= of->x0 && b->y0 >= of->y0 && b->x1 <= of->x1 && b->y1 <= of->y1;
}
static void ink_join(InkBox *b, const InkBox *more)
{
	if (ink_none(more)) {
		return;
	}
	if (ink_none(b)) {
		*b = *more;
		return;
	}
	b->x0 = more->x0 < b->x0 ? more->x0 : b->x0, b->y0 = more->y0 < b->y0 ? more->y0 : b->y0;
	b->x1 = more->x1 > b->x1 ? more->x1 : b->x1, b->y1 = more->y1 > b->y1 ? more->y1 : b->y1;
}

/* the pixels of a picture that are not empty, in this part of it. False: they cannot be looked at here */
static bool ink_scan(const BitmapData *src, InkBox part, InkBox *ink)
{
	if (!src->transparent) {
		*ink = part;
		return true;
	}
	if (src->gpuSurface || src->gpuView || src->gpuAlias != NULL || src->ctPending || (src->pixels == NULL && src->packed == NULL) ||
		(int64_t)src->width * src->height > INK_LARGEST) {
		return false;
	}
	const bool packed = src->pixels == NULL;
	PackedPixels from = {0};
	if (packed) {
		from = Packed_open(src->packed, src->width);
	}
	InkBox found = {part.x1, part.y1, part.x0, part.y0};
	for (int32_t y = part.y0; y < part.y1; y++) {
		for (int32_t x = part.x0; x < part.x1; x++) {
			const uint32_t p = packed ? Packed_at(&from, x, y) : src->pixels[(size_t)y * (size_t)src->width + (size_t)x];
			if (p >> 24 != 0) {
				found.x0 = x < found.x0 ? x : found.x0, found.x1 = x + 1 > found.x1 ? x + 1 : found.x1;
				found.y0 = y < found.y0 ? y : found.y0, found.y1 = y + 1;
			}
		}
	}
	*ink = found;
	return true;
}

/* ... of the whole picture: the particles are the same few pictures again and again */
static bool ink_picture(const BitmapData *src, InkBox *ink)
{
	static struct { uint32_t serial, gen; InkBox box; } kept[16];
	const uint32_t k = src->serial % 16;
	if (kept[k].serial != src->serial || kept[k].gen != src->gen || src->serial == 0) {
		if (!ink_scan(src, (InkBox){0, 0, src->width, src->height}, &kept[k].box)) {
			return false;
		}
		kept[k].serial = src->serial, kept[k].gen = src->gen;
	}
	*ink = kept[k].box;
	return true;
}

/* where the pixels from..to of the source land: a pixel is touched when its middle is inside */
static void ink_place(float scale, float move, float from, float to, int32_t *low, int32_t *high)
{
	*low = (int32_t)ceilf(scale * from + move - 0.5f - 1.0f / 64);
	*high = (int32_t)ceilf(scale * to + move - 0.5f + 1.0f / 64);
}

static bool ink_image(struct InkCanvas *k, const GpuCmd *c)
{
	const BitmapData *src = c->src;
	const InkBox canvas = {0, 0, k->w, k->h};
	InkBox ink;
	if (src == NULL || c->right != NULL || c->segN > 0 || c->field != 0 || c->dx != 0 || c->deferred || c->off[3] != 0 || c->blend > GPUBLEND_DARKEN ||
		!ink_picture(src, &ink)) {
		return false;
	}
	if (c->tint[3] <= 0 || ink_none(&ink)) {
		return true; /* nothing of it is seen */
	}
	const float edge = c->smooth ? 0.5f : 0; /* (the pixels beside an edge take some of it) */
	InkBox part = {(int32_t)floorf(c->sx), (int32_t)floorf(c->sy), (int32_t)ceilf(c->sx + c->sw), (int32_t)ceilf(c->sy + c->sh)};
	part.x0 = part.x0 < 0 ? 0 : part.x0, part.y0 = part.y0 < 0 ? 0 : part.y0;
	part.x1 = part.x1 > src->width ? src->width : part.x1, part.y1 = part.y1 > src->height ? src->height : part.y1;
	if (ink_none(&part)) {
		return true;
	}
	if (!ink_inside(&ink, &part) && !ink_scan(src, part, &ink)) {
		return false;
	}
	if (ink_none(&ink)) {
		return true;
	}
	InkBox to;
	if (c->b != 0 || c->c != 0 || c->a <= 0 || c->d <= 0) { /* turned: only good when it changes nothing */
		float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
		for (int i = 0; i < 4; i++) {
			const float x = i & 1 ? (float)ink.x1 + edge : (float)ink.x0 - edge, y = i & 2 ? (float)ink.y1 + edge : (float)ink.y0 - edge;
			const float px = c->a * x + c->c * y + c->tx, py = c->b * x + c->d * y + c->ty;
			x0 = px < x0 ? px : x0, x1 = px > x1 ? px : x1, y0 = py < y0 ? py : y0, y1 = py > y1 ? py : y1;
		}
		if (!(x0 > -1e6f && y0 > -1e6f && x1 < 1e6f && y1 < 1e6f)) {
			return false;
		}
		to = (InkBox){(int32_t)floorf(x0), (int32_t)floorf(y0), (int32_t)ceilf(x1), (int32_t)ceilf(y1)};
		return !ink_none(&k->box) && ink_inside(&to, &k->box);
	}
	if (!(fabsf(c->tx) < 1e6f && fabsf(c->ty) < 1e6f && c->a < 1e3f && c->d < 1e3f)) {
		return false;
	}
	ink_place(c->a, c->tx, (float)ink.x0 - edge, (float)ink.x1 + edge, &to.x0, &to.x1);
	ink_place(c->d, c->ty, (float)ink.y0 - edge, (float)ink.y1 + edge, &to.y0, &to.y1);
	if (c->clipped) {
		const InkBox clip = {(int32_t)ceilf(c->clipX), (int32_t)ceilf(c->clipY), (int32_t)floorf(c->clipX + c->clipW), (int32_t)floorf(c->clipY + c->clipH)};
		if (!ink_inside(&to, &clip)) {
			return false;
		}
	}
	if (!ink_inside(&to, &canvas)) { /* the canvas ends in it: what is left of it may not reach as far as the whole did */
		const float near = 0.5f - 1.0f / 64 - edge * c->a, nearY = 0.5f - 1.0f / 64 - edge * c->d;
		InkBox seen = {(int32_t)floorf((near - c->tx) / c->a), (int32_t)floorf((nearY - c->ty) / c->d), (int32_t)floorf(((float)k->w - near - c->tx) / c->a) + 1,
			(int32_t)floorf(((float)k->h - nearY - c->ty) / c->d) + 1};
		seen.x0 = seen.x0 > ink.x0 ? seen.x0 : ink.x0, seen.y0 = seen.y0 > ink.y0 ? seen.y0 : ink.y0;
		seen.x1 = seen.x1 < ink.x1 ? seen.x1 : ink.x1, seen.y1 = seen.y1 < ink.y1 ? seen.y1 : ink.y1;
		if (ink_none(&seen)) {
			return true;
		}
		if (!ink_scan(src, seen, &ink)) {
			return false;
		}
		if (ink_none(&ink)) {
			return true;
		}
		ink_place(c->a, c->tx, (float)ink.x0 - edge, (float)ink.x1 + edge, &to.x0, &to.x1);
		ink_place(c->d, c->ty, (float)ink.y0 - edge, (float)ink.y1 + edge, &to.y0, &to.y1);
		to.x0 = to.x0 < 0 ? 0 : to.x0, to.y0 = to.y0 < 0 ? 0 : to.y0;
		to.x1 = to.x1 > k->w ? k->w : to.x1, to.y1 = to.y1 > k->h ? k->h : to.y1;
	}
	ink_join(&k->box, &to);
	return true;
}

static bool ink_fill(struct InkCanvas *k, const GpuCmd *c, bool again)
{
	InkBox to = {(int32_t)floorf(c->fx), (int32_t)floorf(c->fy), (int32_t)ceilf(c->fx + c->fw), (int32_t)ceilf(c->fy + c->fh)};
	to.x0 = to.x0 < 0 ? 0 : to.x0, to.y0 = to.y0 < 0 ? 0 : to.y0;
	to.x1 = to.x1 > k->w ? k->w : to.x1, to.y1 = to.y1 > k->h ? k->h : to.y1;
	if (c->clipped || c->dx != 0 || c->field != 0 || c->fx != floorf(c->fx) || c->fy != floorf(c->fy) || c->fw != floorf(c->fw) || c->fh != floorf(c->fh)) {
		return false;
	}
	if (c->color >> 24 != 0) {
		ink_join(&k->box, &to);
	} else if (!again && !ink_none(&to) && !ink_none(&k->box)) {
		if (!ink_inside(&k->box, &to)) {
			return to.x1 <= k->box.x0 || to.x0 >= k->box.x1 || to.y1 <= k->box.y0 || to.y0 >= k->box.y1; /* (a part of it is gone: how much?) */
		}
		k->box = (InkBox){0, 0, 0, 0};
	}
	return true;
}

/* the commands recorded since the last time go into the boxes: before they are played or forgotten, and before an answer */
static void ink_fold(void)
{
	for (int i = 0; i < INK_CANVASES; i++) {
		struct InkCanvas *k = &inkCanvas[i];
		if (!k->known) {
			k->at = Gpu_list.count;
			continue;
		}
		/* the last one that was in the box already is looked at again: a command can grow (a row of pixels), or be taken back for another */
		const int from = k->at > Gpu_list.count ? Gpu_list.count : k->at;
		for (int n = from > 0 && !k->cut ? from - 1 : from; n < Gpu_list.count && k->known; n++) {
			const GpuCmd *c = &Gpu_list.cmds[n];
			if (c->target == NULL || c->target->serial != k->serial) {
				continue;
			}
			k->known = c->op == GPUCMD_FILL ? ink_fill(k, c, n < from) : c->op == GPUCMD_IMAGE ? ink_image(k, c) : false;
		}
		k->at = Gpu_list.count, k->cut = false;
	}
}
static void ink_listCut(int count) /* the list was emptied down to so many (ink_fold came before) */
{
	for (int i = 0; i < INK_CANVASES; i++) {
		inkCanvas[i].at = count, inkCanvas[i].cut = true;
	}
}

/* a new frame: a canvas that is not asked for any more costs nothing */
static void ink_frame(void)
{
	for (int i = 0; i < INK_CANVASES; i++) {
		inkCanvas[i].known = inkCanvas[i].known && frameNo - inkCanvas[i].asked < 8;
	}
	ink_fold();
	ink_listCut(0);
}

static void ink_forget(const BitmapData *bd)
{
	for (int i = 0; i < INK_CANVASES; i++) {
		if (inkCanvas[i].known && inkCanvas[i].serial == bd->serial) {
			inkCanvas[i].known = false;
		}
	}
}

static bool ink_canvas(const BitmapData *bd)
{
	return Gpu_recording && bd->gpuSurface && bd->gpuAuto && !bd->gpuView && !bd->gpuLost && bd->gpuAlias == NULL && bd->transparent && !bd->ctPending;
}

bool Gpu_inkBounds(const BitmapData *bd, Rectangle *box)
{
	if (!ink_canvas(bd) || bd->cpuState != 0) {
		return false; /* (its pixels are on the CPU at this moment) */
	}
	for (int i = 0; i < INK_CANVASES; i++) {
		struct InkCanvas *k = &inkCanvas[i];
		if (k->serial != bd->serial || !k->known) {
			continue;
		}
		if (bd->gen - k->gen != bd->recGen - k->recGen) {
			k->known = false; /* something wrote that is no command */
			return false;
		}
		ink_fold();
		if (!k->known) {
			return false;
		}
		k->gen = bd->gen, k->recGen = bd->recGen, k->asked = frameNo;
		*box = ink_none(&k->box) || (k->box.x1 == 1 && k->box.y1 == 1) ? Rectangle_new(0, 0, 0, 0) :
			Rectangle_new(k->box.x0, k->box.y0, k->box.x1 - k->box.x0, k->box.y1 - k->box.y0);
		Gpu_inkAnswers++;
		return true;
	}
	return false;
}

/* the answer that was read: from here on it is kept */
void Gpu_inkRead(const BitmapData *bd, Rectangle box)
{
	if (!ink_canvas(bd) || (box.width == 0 && bd->pixels != NULL && bd->pixels[0] >> 24 != 0)) {
		return;
	}
	int at = 0;
	for (int i = 0; i < INK_CANVASES; i++) {
		if (inkCanvas[i].serial == bd->serial) {
			at = i;
			break;
		}
		at = inkCanvas[i].asked < inkCanvas[at].asked ? i : at;
	}
	inkCanvas[at] = (struct InkCanvas){.serial = bd->serial, .gen = bd->gen, .recGen = bd->recGen, .at = Gpu_list.count, .w = bd->width, .h = bd->height, .known = true,
		.asked = frameNo, .box = {(int32_t)box.x, (int32_t)box.y, (int32_t)(box.x + box.width), (int32_t)(box.y + box.height)}};
}
#endif
