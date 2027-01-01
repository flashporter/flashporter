/* PICTURES THAT NOBODY HAS LOOKED AT YET (included by flash.c only).

   Many games draw every frame of every clip, turned each way, into a picture of its own before they play: a new picture, draws, getColorBoundsRect, a
   copy of that part into another new picture, the first thrown away. Battle Panic makes 8900 so, 200 MB, out of 28 MB of the SWF's own pictures; a whole
   level shows 580 of them (2027-01-01). Flash had the room. On the console they were painted, packed, written to the card: 85 s of loading.

   A new picture keeps what is DONE to it and not the pixels: a list of steps (STEP_*: draws, copies, fills, colours, filters). It is `away` (flash.h
   Embed_rest), and it is painted when somebody looks at it (Embed_back). From then on it is a picture like any other. Its copy into another new picture
   is a recipe as well, and waits in a file. Its bounds are known from the last time the game was started (BitmapData_boundsBegin). What has no step
   (setPixel, a text, a gradient filter) paints it first: always right, only not free. Check @recipe_ways has a line for each way there is, and
   "painted only to be measured" in stderr.txt tells when a game has found another.

   What a step takes from must stay as it was. A source (RecipeSource) is
   - the SWF's own untouched picture, by its name;
   - a picture that is a recipe itself, by the place of that recipe in the file: nothing can change it there (the layers and filter pictures that are
     made anew for each object: 412 of them and all they were drawn into, 290 MB in one frame of Battle Panic);
   - one that was drawn from before and has not changed since. All recipes of such a one share one RecipeSource: before it is written or disposed of,
     that one gets a copy of the picture as it is (BitmapData_recipeSource). */
#pragma once

enum { RECIPE_DRAWS = 64, RECIPE_LEAST = 256, RECIPE_MOST = 512 * 512 };
enum { RECIPE_DEPTH = 6 }; /* recipes of recipes: two pictures drawn into each other by turns, never looked at, would have no end */
/* a picture of the SWF's own is known by its name, one source for all that show it (file_source): the game lets it go and opens it again, and a BitmapData kept for
   each time was 2200 objects of 512 bytes in Battle Panic */
#define RECIPE_MARK 0x80000000u /* in each word of a sum that the collector sees: the heap's addresses are below 0x10000000 */
struct RecipeSource {
	BitmapData *bd; /* NULL: a file's */
	uint32_t gen;
	const char *name;
	int32_t width, height;
	uint32_t number; /* 0: none yet; a file's: its place in fileSource.list + 1 */
	bool transparent, oneColour; /* (oneColour, colour: of one in the file that has no steps) */
	uint32_t colour;
	uint32_t at;      /* 0, or a recipe's place in the file + 1: it has no number, and its size and sum are in the file (source_head) */
	uint32_t hash[2]; /* the sum of what it shows (RECIPE_MARK); 0: not worked out yet */
};
/* what a step is, its numbers (the Matrix of its place in RecipeDraws.m, as six numbers) and the others (`more`) */
enum {
	STEP_DRAW,   /* the matrix; more: a ColorTransform when there are 8 or 12, then the clip when there are 4 or 12 */
	STEP_COPY,   /* copyPixels: the rectangle, the point; smooth: mergeAlpha */
	STEP_FILL,   /* fillRect: the rectangle; more: the colour */
	STEP_COLOUR, /* colorTransform: the rectangle; more: the ColorTransform */
	STEP_BLUR, STEP_SHADOW, STEP_MATRIX, /* a filter: the rectangle, the point; more: what the function takes, in its order */
	STEP_SHAPE,  /* a vector shape; more: raster.c's path (shape_keep); from: the picture it is filled with */
	STEP_MASKED  /* copyPixels through `mask`'s alpha: the rectangle, the point; more: the mask's point; smooth: mergeAlpha */
};
typedef struct RecipeStep {
	struct RecipeSource *from; /* NULL: the picture itself */
	struct RecipeSource *mask; /* STEP_MASKED */
	Number *more; /* NULL: none */
	const char *blend;
	uint8_t op;
	uint16_t mores;
	bool smooth;
} RecipeStep;
/* The steps, for a picture and its copies together. THE MATRICES LIE IN A BLOCK THE COLLECTOR DOES NOT LOOK INTO: a word of a number looks like an
   address one time in a hundred here, and with 8000 recipes there was one for every large block of the heap. Nothing large was freed any
   more: 33 MB lived, 640 collections in two frames, then OUT OF MEMORY (Battle Panic, Azahar, 64 MB, 2027-01-01, @recipe_numbers) */
typedef struct RecipeDraws {
	uint32_t room;
	bool shared; /* by a copy: nothing is added any more */
	Matrix *m;
	RecipeStep at[];
} RecipeDraws;
struct BitmapRecipe {
	uint32_t count, background;
	int32_t width, height; /* of the picture that was drawn into */
	int32_t dx, dy;        /* this one is a copy of a part of it: its place here (moved draws round another way: a pixel in 80 pictures) */
	int32_t x0, y0, x1, y1; /* ... and the part, here; nothing is outside of it */
	RecipeDraws *draws;
	uint32_t depth;   /* of recipes that are its sources */
	uint32_t hash[2]; /* the sum of it all (RECIPE_MARK); 0: not worked out yet */
};
bool BitmapData_recipes = true; /* flash.h (tests) */
uint32_t BitmapData_recipesMade, BitmapData_recipesPainted, BitmapData_boundsKnown; /* flash.h (tests) */
static int recipeWork; /* a recipe is painted: its own draws are no recipe */

static uint64_t hash_words(uint64_t h, const void *p, size_t bytes);
static void source_hash(struct RecipeSource *s);
static struct RecipeSource *made_source(BitmapData *bd);
static RecipeDraws *recipe_draws(const RecipeDraws *was, uint32_t count, uint32_t room);

static inline bool recipe_valid(const BitmapData *bd)
{
	return (bd->recipe != NULL || bd->recipeAt != 0) && bd->recipeGen == bd->gen;
}

/* a picture in the ordinary memory, nothing of it on the GPU or pending */
static bool recipe_plain(const BitmapData *bd)
{
	return !bd->disposed && !bd->gpuSurface && !bd->gpuView && !bd->gpuAuto && bd->gpuAlias == NULL && !bd->ctPending && bd->small == NULL &&
		bd->etc == NULL && bd->stereoTwin == NULL && bd != Gpu_screen && bd != Stereo_left && bd != Stereo_right && bd->width > 0 && bd->height > 0;
}

/* new, or a recipe that nobody has looked at yet */
static struct BitmapRecipe *recipe_now(const BitmapData *bd);
static bool recipe_whole(const BitmapData *bd)
{
	const struct BitmapRecipe *r = recipe_now(bd);
	return r->dx == 0 && r->dy == 0 && r->width == bd->width && r->height == bd->height && r->x0 == 0 && r->y0 == 0 && r->x1 == bd->width &&
		r->y1 == bd->height;
}
static bool recipe_open(const BitmapData *bd)
{
	const int64_t area = (int64_t)bd->width * bd->height;
	return area >= RECIPE_LEAST && area <= RECIPE_MOST && recipe_plain(bd) && !bd->stageCanvas && bd->gpuReadFrame == 0 &&
		((bd->solid && BITMAP_ONE_COLOUR(bd)) || (bd->away && recipe_valid(bd)));
}

/* the sources of files, by the name's address (every picture of a file has the name of its entry, flash.c embed_entry): C memory, for the whole run */
static AS3_PLAIN struct {
	struct RecipeSource **at, **list;
	uint32_t room, count;
} fileSource;
static struct RecipeSource *file_source(const BitmapData *bd)
{
	if (fileSource.count * 4 >= fileSource.room * 3) {
		const uint32_t was = fileSource.room, room = was == 0 ? 256 : was * 2;
		struct RecipeSource **old = fileSource.at, **at = calloc(room, sizeof *at);
		if (at == NULL) {
			return NULL;
		}
		for (uint32_t k = 0; k < was; k++) {
			for (uint32_t i = old[k] != NULL ? (uint32_t)((uintptr_t)old[k]->name >> 3) * 2654435761u >> 7 & (room - 1) : room; i < room; i = (i + 1) & (room - 1)) {
				if (at[i] == NULL) {
					at[i] = old[k];
					break;
				}
			}
		}
		struct RecipeSource **list = realloc(fileSource.list, room * sizeof *list);
		free(old);
		fileSource.at = at, fileSource.room = room;
		if (list == NULL) {
			return NULL;
		}
		fileSource.list = list;
	}
	uint32_t i = (uint32_t)((uintptr_t)bd->embedName >> 3) * 2654435761u >> 7 & (fileSource.room - 1);
	while (fileSource.at[i] != NULL && fileSource.at[i]->name != bd->embedName) {
		i = (i + 1) & (fileSource.room - 1);
	}
	if (fileSource.at[i] == NULL) {
		struct RecipeSource *s = calloc(1, sizeof *s);
		if (s == NULL) {
			return NULL;
		}
		s->name = bd->embedName, s->width = bd->width, s->height = bd->height, s->transparent = bd->transparent;
		fileSource.at[i] = s;
		fileSource.list[fileSource.count++] = s;
		s->number = fileSource.count;
	}
	return fileSource.at[i];
}

/* the picture of a source, to draw it; of a file's the last few are kept: a clip's frames use the same ones */
enum { SOURCES_OPEN = 16, MADE_OPEN = 4 };
static struct { const struct RecipeSource *of; BitmapData *bd; } sourceOpen[SOURCES_OPEN];
static BitmapData *madeOpen[MADE_OPEN]; /* ... and of recipes: an object's layer is in several frames that follow each other */
static bool source_head(struct RecipeSource *s);
static BitmapData *source_picture(struct RecipeSource *s)
{
	static uint32_t next;
	if (s->bd != NULL) {
		return s->bd;
	}
	if (s->at != 0) {
		static uint32_t nextMade;
		for (int i = 0; i < MADE_OPEN; i++) {
			if (madeOpen[i] != NULL && madeOpen[i]->inFile == s->at) {
				return madeOpen[i];
			}
		}
		(void)source_head(s);
		BitmapData *bd = BitmapData_new(s->width, s->height, s->transparent, s->colour);
		bd->solid = s->oneColour; /* (drawn as one: a fill) */
		bd->away = !s->oneColour;
		bd->inFile = bd->recipeAt = s->at;
		bd->recipeGen = bd->gen;
		nextMade = (nextMade + 1) % MADE_OPEN;
		madeOpen[nextMade] = bd;
		return bd;
	}
	for (int i = 0; i < SOURCES_OPEN; i++) {
		if (sourceOpen[i].of == s && sourceOpen[i].bd->gen == sourceOpen[i].bd->embedGen) {
			return sourceOpen[i].bd;
		}
	}
	BitmapData *bd = BitmapData_new(s->width, s->height, s->transparent, 0);
	bd->embedName = s->name;
	bd->embedGen = bd->gen;
	bd->solid = false;
	bd->away = true;
	next = (next + 1) % SOURCES_OPEN;
	sourceOpen[next].of = s, sourceOpen[next].bd = bd;
	return bd;
}

static struct RecipeSource *recipe_source(BitmapData *source, const BitmapData *self)
{
	if (source->embedName != NULL && source->gen == source->embedGen) {
		struct RecipeSource *s = file_source(source);
		return s != NULL && s->width == source->width && s->height == source->height && s->transparent == source->transparent ? s : NULL;
	}
	if (BITMAP_ONE_COLOUR(source) && source->solid && !recipe_valid(source)) { /* a recipe without a step; it stays what it is */
		struct BitmapRecipe *r = as3_alloc(sizeof *r);
		r->background = source->lazyColor;
		r->width = r->x1 = source->width, r->height = r->y1 = source->height;
		as3_store_ptr((void **)&r->draws, recipe_draws(NULL, 0, 1));
		as3_store_ptr((void **)&source->recipe, r);
		source->recipeAt = 0;
		source->recipeGen = source->gen;
	}
	if (recipe_valid(source)) {
		struct RecipeSource *s = made_source(source);
		if (s != NULL || source->away) {
			return s;
		}
	}
	if (source->inRecipes != NULL && source->inRecipes->gen == source->gen) {
		return source->inRecipes;
	}
	if (source->drawnGen != source->gen + 1 || (int64_t)source->width * source->height > 4 * (int64_t)self->width * self->height) {
		source->drawnGen = source->gen + 1; /* (drawn from once: the next time it is known to stay) */
		return NULL;
	}
	struct RecipeSource *s = as3_alloc(sizeof *s);
	as3_store_ptr((void **)&s->bd, source);
	s->gen = source->gen;
	as3_store_ptr((void **)&source->inRecipes, s);
	return s;
}

/* THE RECIPES OF COPIES WAIT IN A FILE, one after the other: 8900 of them were 2.7 MB of blocks, more than a level has to spare, and 580 were ever
   read (Battle Panic). A picture has its place there; what is being made and read is as above */
enum { RECIPE_WORDS = 17, OWN_SOURCES = 1024, RECIPE_BLENDS = 24, RECIPE_KNOWN = 1024, RECIPE_BYTES = 16384, RECIPE_FILE_MOST = 64 << 20 };
static AS3_PLAIN struct {
	FILE *f;
	uint32_t at, used; /* the file's end, and the bytes of `buffer` that come after it */
	bool off, moved;   /* no file; it stands elsewhere than at its end: */
	uint32_t stands;   /* there */
	/* the last ones, by their sums: an object's layer is made again for each frame it is in, the same each time */
	struct { uint32_t hash[2], at; } known[RECIPE_KNOWN];
	uint8_t record[RECIPE_BYTES]; /* one that is read */
	char *blend[RECIPE_BLENDS];
	uint8_t buffer[32768];
} recipeFile;
static struct RecipeSource *ownSource[OWN_SOURCES]; /* those no file has, once a recipe in the file names them */
static uint32_t ownSources;

static bool recipe_flush(void)
{
	if (recipeFile.used > 0 && !recipeFile.off) {
		recipeFile.off = (recipeFile.moved && fseek(recipeFile.f, (long)recipeFile.at, SEEK_SET) != 0) || fwrite(recipeFile.buffer, 1, recipeFile.used, recipeFile.f) != recipeFile.used;
		recipeFile.at += recipeFile.used;
		recipeFile.used = 0;
		recipeFile.moved = false;
	}
	return !recipeFile.off;
}

static bool recipe_put(const void *p, size_t bytes)
{
	if (recipeFile.used + bytes > sizeof recipeFile.buffer && !recipe_flush()) {
		return false;
	}
	memcpy(recipeFile.buffer + recipeFile.used, p, bytes);
	recipeFile.used += (uint32_t)bytes;
	return true;
}

/* a part of a recipe at its place: from what waits to be written, or from the file (a recipe is whole in one of them, recipe_toFile) */
static bool recipe_get(uint32_t at, void *p, size_t bytes)
{
	if (at >= recipeFile.at) {
		if (at - recipeFile.at + bytes > recipeFile.used) {
			return false;
		}
		memcpy(p, recipeFile.buffer + (at - recipeFile.at), bytes);
		return true;
	}
	if (recipeFile.f == NULL || ((!recipeFile.moved || recipeFile.stands != at) && fseek(recipeFile.f, (long)at, SEEK_SET) != 0)) {
		return false;
	}
	recipeFile.moved = true;
	const bool ok = fread(p, bytes, 1, recipeFile.f) == 1;
	recipeFile.stands = ok ? at + (uint32_t)bytes : UINT32_MAX;
	return ok;
}

/* the sum of all that bd's recipe is */
static void recipe_hash(const BitmapData *bd, struct BitmapRecipe *r)
{
	if (r->hash[0] != 0) {
		return;
	}
	const uint32_t head[] = {r->count, r->background, (uint32_t)r->width, (uint32_t)r->height, (uint32_t)r->dx, (uint32_t)r->dy, (uint32_t)r->x0, (uint32_t)r->y0, (uint32_t)r->x1,
		(uint32_t)r->y1, (uint32_t)bd->width, (uint32_t)bd->height, bd->transparent};
	uint64_t h = hash_words(0xcbf29ce484222325ull, head, sizeof head);
	for (uint32_t i = 0; i < r->count; i++) {
		const RecipeStep *d = &r->draws->at[i];
		if (d->from != NULL) {
			source_hash(d->from);
			h = hash_words(h, d->from->hash, sizeof d->from->hash);
		}
		if (d->mask != NULL) {
			source_hash(d->mask);
			h = hash_words(h, d->mask->hash, sizeof d->mask->hash);
		}
		h = hash_words(h, &r->draws->m[i], sizeof(Matrix));
		if (d->mores != 0) {
			h = hash_words(h, d->more, d->mores * sizeof(Number));
		}
		if (d->blend != NULL) {
			h = hash_words(h, d->blend, strlen(d->blend));
		}
		const uint32_t how = d->op | (uint32_t)d->smooth << 8 | (uint32_t)(d->from != NULL) << 9 | (uint32_t)(d->blend != NULL) << 10 | (uint32_t)d->mores << 16;
		h = hash_words(h, &how, sizeof how);
	}
	r->hash[0] = (uint32_t)h | RECIPE_MARK, r->hash[1] = (uint32_t)(h >> 32) | RECIPE_MARK;
}

/* how the file names a source: its kind (1 to 3; 0: none) and its number; false: there is none for it */
static bool source_number(struct RecipeSource *s, uint32_t *kind, uint32_t *number)
{
	*kind = *number = 0;
	if (s == NULL) {
		return true;
	}
	if (s->at == 0 && s->number == 0) {
		if (ownSources == OWN_SOURCES) {
			return false;
		}
		as3_store_ptr((void **)&ownSource[ownSources++], s);
		s->number = ownSources;
	}
	*kind = s->at != 0 ? 3 : s->name != NULL ? 1 : 2;
	*number = s->at != 0 ? s->at : s->number;
	return true;
}

static struct RecipeSource *source_numbered(uint32_t kind, uint32_t number)
{
	if (kind != 3) {
		return kind == 0 ? NULL : kind == 1 ? fileSource.list[number - 1] : ownSource[number - 1];
	}
	struct RecipeSource *s = as3_alloc(sizeof *s);
	s->at = number;
	return s;
}

/* bd's recipe to the file; it stays in memory when there is none, or when something of it has no number */
static void recipe_toFile(BitmapData *bd)
{
	struct BitmapRecipe *r = bd->recipe;
	recipe_hash(bd, r);
	const uint32_t slot = (r->hash[0] ^ r->hash[1] >> 7) % RECIPE_KNOWN;
	if (recipeFile.known[slot].at != 0 && memcmp(recipeFile.known[slot].hash, r->hash, sizeof r->hash) == 0) {
		bd->recipeAt = recipeFile.known[slot].at;
		bd->recipe = NULL;
		return;
	}
	if (recipeFile.f == NULL && !recipeFile.off) {
		char path[256];
		snprintf(path, sizeof path, "%s/recipes.tmp", As3_dataRoot);
		recipeFile.f = fopen(path, "w+b");
		recipeFile.off = recipeFile.f == NULL;
	}
	uint32_t how[RECIPE_DRAWS][3];
	size_t bytes = (RECIPE_WORDS + r->count * 3) * sizeof(uint32_t) + r->count * sizeof(Matrix);
	for (uint32_t i = 0; i < r->count; i++) {
		const RecipeStep *d = &r->draws->at[i];
		uint32_t blend = 0, kind, maskKind;
		bytes += d->mores * sizeof(Number);
		if (d->blend != NULL) {
			while (blend < RECIPE_BLENDS && recipeFile.blend[blend] != NULL && strcmp(recipeFile.blend[blend], d->blend) != 0) {
				blend++;
			}
			if (blend == RECIPE_BLENDS) {
				return;
			}
			if (recipeFile.blend[blend] == NULL) {
				recipeFile.blend[blend] = malloc(strlen(d->blend) + 1);
				if (recipeFile.blend[blend] == NULL) {
					return;
				}
				strcpy(recipeFile.blend[blend], d->blend);
			}
			blend++;
		}
		if (!source_number(d->from, &kind, &how[i][1]) || !source_number(d->mask, &maskKind, &how[i][2])) {
			return;
		}
		how[i][0] = d->op | (uint32_t)d->smooth << 4 | kind << 5 | blend << 8 | maskKind << 13 | (uint32_t)d->mores << 16;
	}
	if (recipeFile.off || bytes > RECIPE_BYTES || recipeFile.at > RECIPE_FILE_MOST || (recipeFile.used + bytes > sizeof recipeFile.buffer && !recipe_flush())) {
		return;
	}
	const uint32_t at = recipeFile.at + recipeFile.used;
	const uint32_t head[RECIPE_WORDS] = {r->count, r->background, (uint32_t)r->width, (uint32_t)r->height, (uint32_t)r->dx, (uint32_t)r->dy, (uint32_t)r->x0, (uint32_t)r->y0, (uint32_t)r->x1, (uint32_t)r->y1,
		(uint32_t)bd->width, (uint32_t)bd->height, bd->transparent, r->depth, r->hash[0], r->hash[1], (uint32_t)bytes};
	(void)recipe_put(head, sizeof head);
	(void)recipe_put(how, r->count * sizeof *how);
	(void)recipe_put(r->draws->m, r->count * sizeof(Matrix));
	for (uint32_t i = 0; i < r->count; i++) {
		if (r->draws->at[i].mores != 0) {
			(void)recipe_put(r->draws->at[i].more, r->draws->at[i].mores * sizeof(Number));
		}
	}
	bd->recipeAt = at + 1;
	bd->recipe = NULL;
	recipeFile.known[slot].hash[0] = r->hash[0], recipeFile.known[slot].hash[1] = r->hash[1], recipeFile.known[slot].at = at + 1;
}

static RecipeDraws *recipe_draws(const RecipeDraws *was, uint32_t count, uint32_t room);
/* bd's recipe, read again when it is in the file: bd has it until it was painted */
static struct BitmapRecipe *recipe_now(const BitmapData *cbd)
{
	BitmapData *bd = (BitmapData *)cbd;
	if (bd->recipe != NULL || bd->recipeAt == 0) {
		return bd->recipe;
	}
	uint32_t head[RECIPE_WORDS] = {0};
	struct BitmapRecipe *r = as3_alloc(sizeof *r);
	as3_store_ptr((void **)&bd->recipe, r);
	uint8_t *in = recipeFile.record;
	if (!recipe_get(bd->recipeAt - 1, head, sizeof head) || head[0] > RECIPE_DRAWS || head[16] > RECIPE_BYTES ||
		(head[0] > 0 && !recipe_get(bd->recipeAt - 1 + sizeof head, in, head[16] - sizeof head))) {
		fprintf(stderr, "what a picture of %dx%d is made of could not be read again\n", (int)bd->width, (int)bd->height);
		head[0] = 0;
	}
	const uint32_t count = head[0];
	RecipeDraws *d = recipe_draws(NULL, 0, count > 0 ? count : 1);
	as3_store_ptr((void **)&r->draws, d);
	const uint8_t *how = in, *more = in + count * (3 * sizeof(uint32_t) + sizeof(Matrix));
	memcpy(d->m, in + count * 3 * sizeof(uint32_t), count * sizeof(Matrix));
	for (uint32_t i = 0; i < count; i++) {
		uint32_t h[3];
		memcpy(h, how + i * sizeof h, sizeof h);
		RecipeStep *s = &d->at[i];
		const uint32_t kind = h[0] >> 5 & 3u, blend = h[0] >> 8 & 31u;
		s->op = h[0] & 15u, s->smooth = (h[0] >> 4 & 1u) != 0, s->mores = (uint16_t)(h[0] >> 16);
		s->blend = blend != 0 ? recipeFile.blend[blend - 1] : NULL;
		as3_store_ptr((void **)&s->from, source_numbered(kind, h[1]));
		as3_store_ptr((void **)&s->mask, source_numbered(h[0] >> 13 & 3u, h[2]));
		if (s->mores != 0) {
			as3_store_ptr((void **)&s->more, as3_alloc_atomic(s->mores * sizeof(Number)));
			memcpy(s->more, more, s->mores * sizeof(Number));
			more += s->mores * sizeof(Number);
		}
	}
	r->count = count, r->background = head[1], r->width = (int32_t)head[2], r->height = (int32_t)head[3], r->dx = (int32_t)head[4], r->dy = (int32_t)head[5];
	r->x0 = (int32_t)head[6], r->y0 = (int32_t)head[7], r->x1 = (int32_t)head[8], r->y1 = (int32_t)head[9];
	r->depth = head[13], r->hash[0] = head[14], r->hash[1] = head[15];
	return r;
}

/* the size and the sum of a source that is a recipe */
static bool source_head(struct RecipeSource *s)
{
	uint32_t head[RECIPE_WORDS];
	if (s->width == 0 && recipe_get(s->at - 1, head, sizeof head)) {
		s->width = (int32_t)head[10], s->height = (int32_t)head[11], s->transparent = head[12] != 0;
		s->hash[0] = head[14], s->hash[1] = head[15];
		s->oneColour = head[0] == 0, s->colour = head[1];
	}
	return s->width != 0;
}

/* a picture that is a recipe, as a source: what it is now, whatever becomes of it */
static struct RecipeSource *made_source(BitmapData *bd)
{
	const struct BitmapRecipe *r = recipe_now(bd);
	if (r->depth >= RECIPE_DEPTH) {
		return NULL;
	}
	if (bd->recipeAt == 0) {
		recipe_toFile(bd);
	}
	if (bd->recipeAt == 0) {
		return NULL;
	}
	bd->recipe = NULL; /* (it is in the file) */
	struct RecipeSource *s = as3_alloc(sizeof *s);
	s->at = bd->recipeAt;
	s->width = bd->width, s->height = bd->height, s->transparent = bd->transparent;
	s->oneColour = r->count == 0, s->colour = r->background;
	s->hash[0] = r->hash[0], s->hash[1] = r->hash[1];
	s->gen = r->depth;
	return s;
}

/* room for `room` draws, the first `count` of `was` in it */
static RecipeDraws *recipe_draws(const RecipeDraws *was, uint32_t count, uint32_t room)
{
	RecipeDraws *d = as3_alloc(sizeof *d + room * sizeof(RecipeStep));
	d->room = room;
	as3_store_ptr((void **)&d->m, as3_alloc_atomic(room * sizeof(Matrix)));
	for (uint32_t i = 0; i < count; i++) {
		as3_store_ptr((void **)&d->at[i].from, was->at[i].from);
		as3_store_ptr((void **)&d->at[i].mask, was->at[i].mask);
		as3_store_ptr((void **)&d->at[i].more, was->at[i].more);
		as3_store_ptr((void **)&d->at[i].blend, (void *)was->at[i].blend);
		d->at[i].op = was->at[i].op, d->at[i].mores = was->at[i].mores, d->at[i].smooth = was->at[i].smooth, d->m[i] = was->m[i];
	}
	return d;
}

/* self has a recipe from here on, and no pixels */
static void recipe_set(BitmapData *self, struct BitmapRecipe *r)
{
	BITMAP_WRITTEN(self);
	self->recGen++;
	self->solid = false;
	self->copyFrom = 0;
	self->away = true;
	as3_store_ptr((void **)&self->recipe, r);
	self->recipeAt = 0;
	self->recipeGen = self->gen;
}

/* can self have another step? (the one who asks has looked at the source) */
static bool recipe_ready(const BitmapData *self)
{
	return BitmapData_recipes && recipeWork == 0 && as3_gc_enabled && BitmapData_lazyPixels && self != NULL && recipe_open(self) && !Gpu_canvasFirst(self);
}

static void recipe_add(struct BitmapRecipe *r, int op, struct RecipeSource *from, struct RecipeSource *mask, const Number m[6], const Number *more, uint32_t mores, const char *blend, bool smooth)
{
	RecipeStep *d = &r->draws->at[r->count];
	as3_store_ptr((void **)&d->from, from);
	as3_store_ptr((void **)&d->mask, mask);
	if (mores != 0) {
		as3_store_ptr((void **)&d->more, as3_alloc_atomic(mores * sizeof(Number)));
		memcpy(d->more, more, mores * sizeof(Number));
	}
	as3_store_ptr((void **)&d->blend, (void *)blend);
	d->op = (uint8_t)op, d->mores = (uint16_t)mores, d->smooth = smooth;
	r->draws->m[r->count] = (Matrix){m[0], m[1], m[2], m[3], m[4], m[5]};
	r->count++;
	r->hash[0] = r->hash[1] = 0;
	if (from != NULL && from->at != 0 && r->depth < from->gen + 1) {
		r->depth = from->gen + 1;
	}
	if (mask != NULL && mask->at != 0 && r->depth < mask->gen + 1) {
		r->depth = mask->gen + 1;
	}
}

/* self has one step more: true; false: it is to be done to its pixels */
static bool recipe_stepThrough(BitmapData *self, int op, struct RecipeSource *from, struct RecipeSource *mask, const Number m[6], const Number *more, uint32_t mores, const char *blend, bool smooth)
{
	if (mores * sizeof(Number) * 2 > (size_t)self->width * self->height * sizeof(uint32_t)) {
		return false; /* (more to keep than half its pixels) */
	}
	struct BitmapRecipe *r = self->away ? recipe_now(self) : NULL;
	if (r != NULL && (r->count >= RECIPE_DRAWS || (r->count + 1) * (sizeof(RecipeStep) + sizeof(Matrix)) * 2 > (size_t)self->width * self->height * sizeof(uint32_t))) {
		return false;
	}
	if (r == NULL || !recipe_whole(self)) {
		/* new; or a copy of a part: that part is the first step of a recipe of its own */
		struct RecipeSource *part = r != NULL ? made_source(self) : NULL;
		if (r != NULL && part == NULL) {
			return false;
		}
		r = as3_alloc(sizeof *r);
		r->background = part != NULL ? 0 : self->lazyColor;
		r->width = r->x1 = self->width, r->height = r->y1 = self->height;
		as3_store_ptr((void **)&r->draws, recipe_draws(NULL, 0, 2));
		if (part != NULL) {
			recipe_add(r, STEP_COPY, part, NULL, (const Number[6]){0, 0, self->width, self->height, 0, 0}, NULL, 0, NULL, false);
		}
	} else if (r->count == r->draws->room || r->draws->shared) {
		as3_store_ptr((void **)&r->draws, recipe_draws(r->draws, r->count, r->count * 2));
	}
	recipe_add(r, op, from, mask, m, more, mores, blend, smooth);
	recipe_set(self, r);
	return true;
}

static bool recipe_step(BitmapData *self, int op, struct RecipeSource *from, const Number m[6], const Number *more, uint32_t mores, const char *blend, bool smooth)
{
	return recipe_stepThrough(self, op, from, NULL, m, more, mores, blend, smooth);
}

/* flash.h */
bool BitmapData_recipeReady(const BitmapData *self)
{
	return recipe_ready(self);
}

/* flash.h */
bool BitmapData_recipeShape(BitmapData *self, BitmapData *picture, const Number *n, int count)
{
	if (!recipe_ready(self) || picture == self || (picture != NULL && !recipe_plain(picture))) {
		return false;
	}
	struct RecipeSource *from = picture != NULL ? recipe_source(picture, self) : NULL;
	return (picture == NULL || from != NULL) && recipe_step(self, STEP_SHAPE, from, (const Number[6]){0}, n, (uint32_t)count, NULL, false);
}

/* BitmapData.draw: true when it is a step of self's recipe now */
static bool recipe_take(BitmapData *self, BitmapData *source, const Matrix *matrix, const ColorTransform *ct, const char *blend, const Rectangle *clip,
	bool smooth)
{
	if (!recipe_ready(self) || source == NULL || source == self || !recipe_plain(source)) {
		return false;
	}
	struct RecipeSource *from = recipe_source(source, self);
	if (from == NULL) {
		return false;
	}
	const Number m[6] = {matrix != NULL ? matrix->a : 1, matrix != NULL ? matrix->b : 0, matrix != NULL ? matrix->c : 0, matrix != NULL ? matrix->d : 1,
		matrix != NULL ? matrix->tx : 0, matrix != NULL ? matrix->ty : 0};
	Number more[12];
	uint32_t mores = 0;
	if (ct != NULL) {
		memcpy(more, ct, sizeof *ct);
		mores = 8;
	}
	if (clip != NULL) {
		more[mores] = clip->x, more[mores + 1] = clip->y, more[mores + 2] = clip->width, more[mores + 3] = clip->height;
		mores += 4;
	}
	return recipe_step(self, STEP_DRAW, from, m, more, mores, blend, smooth);
}

/* what is done to a picture that is a recipe already (a new one of one colour has better ways): fillRect, colorTransform */
static bool recipe_rect(BitmapData *self, int op, Rectangle r, const Number *more, uint32_t mores)
{
	return self != NULL && self->away && recipe_ready(self) && recipe_step(self, op, NULL, (const Number[6]){r.x, r.y, r.width, r.height, 0, 0}, more, mores, NULL, false);
}

/* flash.h */
bool BitmapData_recipeFilter(BitmapData *self, const BitmapData *source, int filter, Rectangle r, Point at, const Number *more, int mores)
{
	if (self == NULL || source == NULL || !(source->away || self->away) || !recipe_ready(self) || (source == self ? !self->away : !recipe_plain(source))) {
		return false;
	}
	struct RecipeSource *from = source != self ? recipe_source((BitmapData *)source, self) : NULL;
	return (source == self || from != NULL) &&
		recipe_step(self, STEP_BLUR + filter, from, (const Number[6]){r.x, r.y, r.width, r.height, at.x, at.y}, more, (uint32_t)mores, NULL, false);
}

/* BitmapData.clone of a picture nobody has looked at: NULL when it is another one */
static BitmapData *recipe_clone(const BitmapData *of)
{
	if (!BitmapData_recipes || recipeWork > 0 || !as3_gc_enabled || !BitmapData_lazyPixels || !of->away || !recipe_valid(of) || !recipe_plain(of)) {
		return NULL;
	}
	struct BitmapRecipe *was = recipe_now(of), *r = as3_alloc(sizeof *r);
	*r = *was;
	was->draws->shared = true;
	as3_store_ptr((void **)&r->draws, was->draws);
	BitmapData *bd = BitmapData_new(of->width, of->height, of->transparent, 0);
	recipe_set(bd, r);
	return bd;
}

/* BitmapData.copyPixels of a picture that is a recipe into a new one: the same steps, moved */
static bool recipe_copy(BitmapData *self, const BitmapData *source, Rectangle rect, Point at, bool mergeAlpha)
{
	/* (mergeAlpha onto nothing is not the same: a colour moves by one where it is half clear, @recipe_same) */
	if (!BitmapData_recipes || recipeWork > 0 || self == NULL || source == NULL || self == source || mergeAlpha || !recipe_valid(source) ||
		!recipe_plain(source) || !recipe_open(self) || !self->solid || !self->transparent || !source->transparent || self->lazyColor != 0 ||
		recipe_now(source)->background != 0 || rect.x != as3_floor(rect.x) || rect.y != as3_floor(rect.y) || rect.width != as3_floor(rect.width) ||
		rect.height != as3_floor(rect.height) || at.x != as3_floor(at.x) || at.y != as3_floor(at.y) || Gpu_canvasFirst(self)) {
		return false;
	}
	const struct BitmapRecipe *was = recipe_now(source);
	const Number dx = at.x - rect.x, dy = at.y - rect.y;
	/* what is copied, on self: inside the part that has anything, the rectangle, and self itself */
	const Number x0 = fmax(fmax(was->x0, rect.x) + dx, 0), y0 = fmax(fmax(was->y0, rect.y) + dy, 0);
	const Number x1 = fmin(fmin(was->x1, rect.x + rect.width) + dx, self->width), y1 = fmin(fmin(was->y1, rect.y + rect.height) + dy, self->height);
	if (!(x1 > x0 && y1 > y0)) {
		return false;
	}
	struct BitmapRecipe *r = as3_alloc(sizeof *r);
	r->count = was->count;
	was->draws->shared = true;
	as3_store_ptr((void **)&r->draws, was->draws);
	r->x0 = (int32_t)x0, r->y0 = (int32_t)y0, r->x1 = (int32_t)x1, r->y1 = (int32_t)y1;
	r->background = was->background;
	r->width = was->width, r->height = was->height;
	r->dx = was->dx + (int32_t)dx, r->dy = was->dy + (int32_t)dy;
	r->depth = was->depth;
	recipe_set(self, r);
	recipe_toFile(self);
	BitmapData_recipesMade++;
	return true;
}

/* ... into one that has something already, or over it: a step like the others. A picture with pixels into a new one is none (the engine has views for that) */
static bool recipe_copyStep(BitmapData *self, const BitmapData *source, Rectangle r, Point at, bool mergeAlpha)
{
	if (self == NULL || source == NULL || self == source || !(self->away || recipe_valid(source)) || !recipe_ready(self) || !recipe_plain(source)) {
		return false;
	}
	struct RecipeSource *from = recipe_source((BitmapData *)source, self);
	return from != NULL && recipe_step(self, STEP_COPY, from, (const Number[6]){r.x, r.y, r.width, r.height, at.x, at.y}, NULL, 0, NULL, mergeAlpha);
}

/* BitmapData.copyPixels with an alphaBitmap: an object under a mask (DisplayObject.renderClipped) */
static bool recipe_masked(BitmapData *self, const BitmapData *source, Rectangle r, Point at, const BitmapData *alpha, Point alphaAt, bool mergeAlpha)
{
	if (self == NULL || source == NULL || self == source || self == alpha || !(self->away || recipe_valid(source) || recipe_valid(alpha)) ||
		!recipe_ready(self) || !recipe_plain(source) || !recipe_plain(alpha)) {
		return false;
	}
	struct RecipeSource *from = recipe_source((BitmapData *)source, self), *mask = from != NULL ? recipe_source((BitmapData *)alpha, self) : NULL;
	return mask != NULL &&
		recipe_stepThrough(self, STEP_MASKED, from, mask, (const Number[6]){r.x, r.y, r.width, r.height, at.x, at.y}, (const Number[2]){alphaAt.x, alphaAt.y}, 2, NULL, mergeAlpha);
}

static void step_paint(BitmapData *to, const RecipeStep *d, const Matrix *m, BitmapData *from)
{
	const Rectangle r = Rectangle_new(m->a, m->b, m->c, m->d);
	const Point at = Point_new(m->tx, m->ty);
	const Number *n = d->more;
	ColorTransform ct;
	if (d->mores >= sizeof ct / sizeof *n && d->op <= STEP_COLOUR) {
		memcpy(&ct, n, sizeof ct);
	}
	switch (d->op) {
	case STEP_DRAW: {
		const bool coloured = d->mores >= 8, clipped = (d->mores & 4) != 0;
		const Number *c = n + (coloured ? 8 : 0);
		const Rectangle clip = clipped ? Rectangle_new(c[0], c[1], c[2], c[3]) : r;
		BitmapData_draw(to, from, m, coloured ? &ct : NULL, d->blend, clipped ? &clip : NULL, d->smooth);
		break;
	}
	case STEP_COPY: BitmapData_copyPixels(to, from, r, at, d->smooth); break;
	case STEP_FILL: BitmapData_fillRect(to, r, (uint32_t)n[0]); break;
	case STEP_COLOUR: BitmapData_colorTransform(to, r, &ct); break;
	case STEP_BLUR: FilterNative_blur(to, from, r, at, n[0], n[1], (int32_t)n[2]); break;
	case STEP_SHADOW: FilterNative_shadow(to, from, r, at, (uint32_t)n[0], n[1], n[2], n[3], n[4], (int32_t)n[5], n[6], n[7], n[8] != 0, n[9] != 0, n[10] != 0); break;
	case STEP_MATRIX: BitmapData_applyColorMatrixFilter(to, from, r, at, n); break;
	case STEP_SHAPE: GraphicsRaster_paintShape(to, d->from != NULL ? from : NULL, n, d->mores); break;
	default: BitmapData_copyPixelsMasked(to, from, r, at, source_picture(d->mask), Point_new(n[0], n[1]), d->smooth); break;
	}
}

/* bd, whose pixels nobody has: painted again (flash.h Embed_back) */
static void recipe_back(BitmapData *bd)
{
	struct BitmapRecipe *r = recipe_now(bd);
	const uint32_t gen = bd->gen, rec = bd->recGen, all = bd->allGen, read = bd->gpuReadFrame, boxFrom = bd->boxFrom, boxTo = bd->boxTo;
	const bool whole = recipe_whole(bd);
	BitmapData_recipesPainted++;
	recipeWork++;
	bd->gpuReadFrame = 0; /* (the commands that draw it want these very pixels) */
	bd->lazyColor = r->background;
	BITMAP_PIXELS(bd);
	BitmapData *to = whole ? bd : BitmapData_new(r->width, r->height, bd->transparent, r->background);
	BITMAP_PIXELS(to);
	for (uint32_t i = 0; i < r->count; i++) {
		const RecipeStep *d = &r->draws->at[i];
		BitmapData *from = d->from != NULL ? source_picture(d->from) : to;
		if (d->from != NULL && d->from->bd != NULL && from->gen != d->from->gen) {
			fprintf(stderr, "a picture of %dx%d is painted from one that changed\n", (int)bd->width, (int)bd->height);
		}
		step_paint(to, d, &r->draws->m[i], from);
	}
	BITMAP_SETTLE(to); /* (a colour of its last step may still wait) */
	if (!whole) {
		BITMAP_PIXELS(to);
		for (int32_t y = r->y0; y < r->y1; y++) {
			memcpy(bd->pixels + (size_t)y * (size_t)bd->width + r->x0, to->pixels + (size_t)(y - r->dy) * (size_t)to->width + (r->x0 - r->dx),
				(size_t)(r->x1 - r->x0) * sizeof *bd->pixels);
		}
		BitmapData_dispose(to);
	}
	recipeWork--;
	bd->solid = false;
	bd->gen = gen, bd->recGen = rec, bd->allGen = all, bd->gpuReadFrame = read, bd->boxFrom = boxFrom, bd->boxTo = boxTo;
	if (!whole) { /* looked at: an ordinary picture from now on. Painted again each time its pixels were needed the 600 a level shows were 20000 paintings */
		bd->recipe = NULL;
		bd->recipeAt = 0;
	}
}

/* flash.h BITMAP_WRITTEN */
void BitmapData_recipeSource(BitmapData *bd)
{
	struct RecipeSource *s = bd->inRecipes;
	if (s == NULL || recipeWork > 0) {
		return;
	}
	bd->inRecipes = NULL;
	if (s->gen != bd->gen) {
		return; /* (let go of already) */
	}
	BitmapData *kept = BitmapData_clone(bd);
	as3_store_ptr((void **)&s->bd, kept);
	s->gen = kept->gen;
	as3_store_ptr((void **)&kept->inRecipes, s);
}


/* THE BOUNDS OF A RECIPE, KNOWN FROM BEFORE. Every recipe was painted once all the same, only to be measured. The same draws of the same sources have the
   same bounds each time, so they are written down (bounds.bin) and read as the game starts: then nothing is painted that nobody looks at. They are the bounds of
   what THIS program paints: another program begins anew (its sum is in the file's head) */
typedef struct {
	uint32_t key[2];
	int16_t x, y, w, h;
} KnownBounds;
enum { BOUNDS_FRESH = 256, BOUNDS_MOST = 1 << 16 };
static AS3_PLAIN struct {
	KnownBounds *at, fresh[BOUNDS_FRESH]; /* fresh: not in the file yet */
	uint32_t room, count, waiting;
	uint32_t program[2];
	char path[256]; /* "": nothing is read or written */
} bounds;

/* flash.h: pictures that were no recipe when their bounds were asked for */
uint32_t BitmapData_measured;
static uint64_t measuredBytes;

static uint64_t hash_words(uint64_t h, const void *p, size_t bytes)
{
	const uint8_t *b = p;
	for (; bytes >= 4; b += 4, bytes -= 4) {
		uint32_t w;
		memcpy(&w, b, 4);
		h = (h ^ w) * 0x100000001b3ull;
		h ^= h >> 29;
	}
	for (; bytes > 0; b++, bytes--) {
		h = (h ^ *b) * 0x100000001b3ull;
	}
	return h;
}

static void source_hash(struct RecipeSource *s)
{
	if (s->hash[0] != 0 || (s->at != 0 && source_head(s))) {
		return;
	}
	BitmapData *bd = s->bd;
	const int32_t size[3] = {bd != NULL ? bd->width : s->width, bd != NULL ? bd->height : s->height, bd != NULL ? bd->transparent : s->transparent};
	uint64_t h = hash_words(0xcbf29ce484222325ull, size, sizeof size);
	if (bd == NULL) {
		h = hash_words(h, s->name, strlen(s->name));
	} else {
		recipeWork++;
		BITMAP_SETTLE(bd);
		BITMAP_PIXELS(bd);
		BITMAP_READ(bd);
		h = hash_words(h, bd->pixels, (size_t)bd->width * bd->height * sizeof(uint32_t));
		recipeWork--;
	}
	s->hash[0] = (uint32_t)h | RECIPE_MARK, s->hash[1] = (uint32_t)(h >> 32) | RECIPE_MARK;
}

static void recipe_key(const BitmapData *bd, uint32_t mask, uint32_t color, bool findColor, uint32_t key[2])
{
	struct BitmapRecipe *r = recipe_now(bd);
	recipe_hash(bd, r);
	const uint32_t how[] = {r->hash[0], r->hash[1], mask, color, findColor};
	const uint64_t h = hash_words(0xcbf29ce484222325ull, how, sizeof how);
	key[0] = (uint32_t)h | 1u, key[1] = (uint32_t)(h >> 32);
}

/* its place in the table: key[0] is 0 when it is not there */
static KnownBounds *bounds_find(const uint32_t key[2])
{
	for (uint32_t i = key[1] & (bounds.room - 1);; i = (i + 1) & (bounds.room - 1)) {
		KnownBounds *b = &bounds.at[i];
		if (b->key[0] == 0 || (b->key[0] == key[0] && b->key[1] == key[1])) {
			return b;
		}
	}
}

static bool bounds_room(uint32_t room)
{
	KnownBounds *old = bounds.at, *at = room <= BOUNDS_MOST ? calloc(room, sizeof *at) : NULL;
	const uint32_t was = bounds.room;
	if (at == NULL) {
		return false;
	}
	bounds.at = at, bounds.room = room;
	for (uint32_t i = 0; i < was; i++) {
		if (old[i].key[0] != 0) {
			*bounds_find(old[i].key) = old[i];
		}
	}
	free(old);
	return true;
}

static bool bounds_put(const KnownBounds *b)
{
	if (bounds.count * 4 >= bounds.room * 3 && !bounds_room(bounds.room == 0 ? 1024 : bounds.room * 2)) {
		return false;
	}
	KnownBounds *to = bounds_find(b->key);
	bounds.count += to->key[0] == 0;
	*to = *b;
	return true;
}

/* flash.h */
void BitmapData_boundsKeep(void)
{
	static uint32_t told;
	memset(madeOpen, 0, sizeof madeOpen);
	if (BitmapData_measured >= told + 200) { /* a way to make pictures that has no step, or sources that change: what @recipe_ways is for */
		told = BitmapData_measured;
		fprintf(stderr, "%u pictures so far (%lu MB) were painted only to be measured, %u others were not\n", (unsigned)told, (unsigned long)(measuredBytes >> 20),
			(unsigned)BitmapData_boundsKnown);
	}
	if (bounds.waiting > 0 && bounds.path[0] != 0) {
		FILE *f = fopen(bounds.path, "ab");
		if (f == NULL || fwrite(bounds.fresh, sizeof *bounds.fresh, bounds.waiting, f) != bounds.waiting) {
			bounds.path[0] = 0; /* (a full card: what is there can still be read) */
		}
		if (f != NULL) {
			fclose(f);
		}
	}
	bounds.waiting = 0;
}

/* flash.h */
void BitmapData_boundsBegin(const void *program, size_t bytes)
{
	const uint64_t sum = hash_words(0xcbf29ce484222325ull, program, bytes);
	uint32_t head[2] = {0, 0};
	free(bounds.at);
	memset(&bounds, 0, sizeof bounds);
	bounds.program[0] = (uint32_t)sum, bounds.program[1] = (uint32_t)(sum >> 32);
	snprintf(bounds.path, sizeof bounds.path, "%s/bounds.bin", As3_dataRoot);
	FILE *f = fopen(bounds.path, "rb");
	if (f != NULL && fread(head, sizeof head, 1, f) == 1 && memcmp(head, bounds.program, sizeof head) == 0) {
		/* the whole table now, while there is room: in the middle of the loading it could not grow any more */
		uint32_t room = 1024;
		const long end = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
		while (room < BOUNDS_MOST && room / 2 < (uint32_t)end / sizeof(KnownBounds)) {
			room *= 2;
		}
		KnownBounds b;
		bool ok = bounds_room(room) && fseek(f, sizeof head, SEEK_SET) == 0;
		while (ok && fread(&b, sizeof b, 1, f) == 1) {
			ok = b.key[0] == 0 || bounds_put(&b);
		}
		fclose(f);
		const size_t cut = end > 0 ? ((size_t)end - sizeof head) % sizeof b : 0;
		if (cut != 0 && (f = fopen(bounds.path, "ab")) != NULL) { /* (switched off while it was written: the next ones begin at a whole entry again) */
			static const char nothing[sizeof b];
			(void)fwrite(nothing, sizeof b - cut, 1, f);
			fclose(f);
		}
		return;
	}
	if (f != NULL) {
		fclose(f);
	}
	f = fopen(bounds.path, "wb");
	if (f == NULL || fwrite(bounds.program, sizeof bounds.program, 1, f) != 1) {
		bounds.path[0] = 0;
	}
	if (f != NULL) {
		fclose(f);
	}
	(void)bounds_room(16384); /* (while there is room) */
}

static Rectangle bounds_look(const BitmapData *self, uint32_t mask, uint32_t color, bool findColor);
Rectangle BitmapData_getColorBoundsRect(const BitmapData *self, uint32_t mask, uint32_t color, bool findColor)
{
	if (self == NULL || !self->away || !recipe_valid(self) || recipeWork > 0) {
		if (self != NULL && BitmapData_recipes && recipeWork == 0 && self->pixels != NULL && self->embedName == NULL && (int64_t)self->width * self->height >= RECIPE_LEAST) {
			BitmapData_measured++;
			measuredBytes += (uint64_t)self->width * self->height * sizeof(uint32_t);
		}
		return bounds_look(self, mask, color, findColor);
	}
	KnownBounds b = {{0, 0}, 0, 0, 0, 0};
	recipe_key(self, mask, color, findColor, b.key);
	const KnownBounds *k = bounds.room != 0 ? bounds_find(b.key) : NULL;
	if (k != NULL && k->key[0] != 0) {
		BitmapData_boundsKnown++;
		return Rectangle_new(k->x, k->y, k->w, k->h);
	}
	const Rectangle r = bounds_look(self, mask, color, findColor);
	b.x = (int16_t)r.x, b.y = (int16_t)r.y, b.w = (int16_t)r.width, b.h = (int16_t)r.height; /* (RECIPE_MOST: they fit) */
	if (bounds_put(&b)) {
		bounds.fresh[bounds.waiting++] = b;
		if (bounds.waiting == BOUNDS_FRESH) {
			BitmapData_boundsKeep();
		}
	}
	return r;
}
