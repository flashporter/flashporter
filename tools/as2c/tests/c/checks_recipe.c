/* @ checks: pictures that nobody has looked at yet (flash/bitmap_recipe.h). Each is `run_tests.py @name`; its return value is the
   program's exit code. */

#define RECIPES 24
static BitmapData *recipeOf[RECIPES], *recipeFrom[6];
static uint32_t recipeRandom;
static int recipe_rand(int n)
{
	recipeRandom = recipeRandom * 1103515245u + 12345u;
	return (int)((recipeRandom >> 16) % (uint32_t)n);
}

static void recipe_paint(BitmapData *bd, uint32_t seed)
{
	for (int32_t y = 0; y < bd->height; y++) {
		for (int32_t x = 0; x < bd->width; x++) {
			const uint32_t v = (uint32_t)(x * 7 + y * 13) * seed;
			BitmapData_setPixel32(bd, x, y, (x + y) % 9 == 0 ? 0 : ((x * 5 + y) % 4 == 0 ? 0x80000000u : 0xFF000000u) | (v & 0xFFFFFFu));
		}
	}
}

/* an object with filters, as the library draws it (DisplayObject.renderFiltered): a picture of its own, that one into a larger one, the filters there,
   and the result into another; each of them in some other way now and then */
static BitmapData *recipe_layer(BitmapData *of)
{
	const Rectangle all = Rectangle_new(0, 0, of->width, of->height);
	BitmapData *wide = BitmapData_new(of->width + 12, of->height + 10, recipe_rand(9) != 0, 0), *to;
	if (recipe_rand(4) == 0) {
		BitmapData_draw(wide, recipeFrom[0], NULL, NULL, NULL, NULL, false);
	}
	BitmapData_copyPixels(wide, of, recipe_rand(4) == 0 ? Rectangle_new(3, 4, 20, 15) : all, Point_new(6, 5), recipe_rand(2) == 0);
	const Rectangle area = Rectangle_new(0, 0, wide->width, wide->height);
	for (int n = 1 + recipe_rand(3); n > 0; n--) {
		const ColorTransform ct = ColorTransform_new(0.5, 1, 1, 0.75, 20, 0, 0, 0);
		const Number grey[20] = {0.3, 0.6, 0.1, 0, 0, 0.3, 0.6, 0.1, 0, 0, 0.3, 0.6, 0.1, 0, 9, 0, 0, 0, 1, 0};
		switch (recipe_rand(8)) {
		case 6: {
			const double at[8] = {recipe_rand(30), 2, 40, recipe_rand(30), 15, 50, 3, recipe_rand(40)}, id[6] = {1, recipe_rand(3) / 4.0, 0, 1, 2, 1}, plain[8] = {1, 1, 1, 0.8, 9, 0, 0, 0}, box[6] = {0.03, 0, 0, 0.03, 20, 20};
			const double one[3] = {0, 0x40A0F0, recipe_rand(2) == 0 ? 1 : 0.6};
			As3List *fill = num_list(one, 3);
			List_set(fill, 0, any_str("solid"));
			if (recipe_rand(3) == 0) { fill = poly_gradient("linear", box); }
			if (recipe_rand(3) == 0) {
				fill = List_new();
				List_push(fill, any_str("bitmap")), List_push(fill, any_obj(recipeFrom[recipe_rand(6)])), List_push(fill, any_obj(num_list(id, 6))), List_push(fill, any_bool(recipe_rand(2) == 0)), List_push(fill, any_bool(recipe_rand(2) == 0));
			}
			GraphicsRaster_fillPolygon(wide, num_list(at, 8), fill, num_list(id, 6), num_list(plain, 8));
			break;
		}
		case 7: {
			BitmapData *m = BitmapData_new(of->width, of->height, true, recipe_rand(4) == 0 ? 0x90123456u : 0);
			if (recipe_rand(4) != 0) { BitmapData_draw(m, recipeFrom[recipe_rand(6)], NULL, NULL, NULL, NULL, false); }
			BitmapData_copyPixelsMasked(wide, recipe_rand(4) == 0 ? recipeFrom[1] : of, all, Point_new(recipe_rand(6), 2), m, Point_new(0, recipe_rand(3)), recipe_rand(2) == 0);
			BitmapData_dispose(m);
			break;
		}
		case 0: FilterNative_blur(wide, wide, area, Point_new(0, 0), 2 + recipe_rand(6), 4, 1 + recipe_rand(2)); break;
		case 1: FilterNative_shadow(wide, wide, area, Point_new(0, 0), 0x203040u, 0.8, 4, 4, 1 + recipe_rand(3), 1, 3, 2, recipe_rand(4) == 0, recipe_rand(4) == 0, false); break;
		case 2: BitmapData_applyColorMatrixFilter(wide, wide, area, Point_new(0, 0), grey); break;
		case 3: BitmapData_colorTransform(wide, recipe_rand(2) == 0 ? area : Rectangle_new(4, 4, 20, 9), &ct); break;
		case 4: BitmapData_fillRect(wide, Rectangle_new(recipe_rand(20), 3, 9, 7), recipe_rand(2) == 0 ? 0 : 0x80FF00FFu); break;
		default: FilterNative_blur(wide, of, all, Point_new(2, 3), 3, 3, 1); break;
		}
	}
	to = BitmapData_new(of->width + 9, of->height + 8, true, 0);
	if (recipe_rand(3) == 0) {
		BitmapData_copyPixels(to, wide, area, Point_new(-2, -3), true);
	} else {
		const Matrix m = {1, 0, 0, 1, -2 + recipe_rand(3) / 2.0, -3};
		const Rectangle clip = Rectangle_new(1, 1, of->width, of->height);
		BitmapData_draw(to, wide, &m, NULL, NULL, &clip, false);
		if (recipe_rand(2) == 0) {
			BitmapData_draw(to, wide, NULL, NULL, "add", NULL, false); /* (one picture in two places) */
		}
	}
	if (recipe_rand(2) == 0) {
		BitmapData *copy = BitmapData_clone(to);
		BitmapData_dispose(to);
		to = copy;
	}
	BitmapData_dispose(wide);
	return to;
}

/* the life of a few pictures, one way (recipes) or the other; a number for everything that was read of them */
static uint64_t recipe_life(uint32_t seed, bool on, uint32_t *shared)
{
	static const char *const blends[] = {NULL, "normal", "add", "multiply", "screen"};
	BitmapData_recipes = on;
	recipeRandom = seed;
	uint64_t sum = 14695981039346656037ull;
#define RECIPE_SEEN(v) (sum = (sum ^ (uint64_t)(v)) * 1099511628211ull)
	for (int i = 0; i < 6; i++) {
		recipeFrom[i] = BitmapData_new(8 + recipe_rand(40), 8 + recipe_rand(40), i != 5, 0);
		recipe_paint(recipeFrom[i], 3u + (uint32_t)i * 2u);
	}
	for (int i = 0; i < RECIPES; i++) {
		recipeOf[i] = NULL;
	}
	for (int step = 0; step < 220; step++) {
		const int at = recipe_rand(RECIPES);
		BitmapData *bd = recipeOf[at];
		const int what = recipe_rand(20);
		if (bd == NULL || what < 7) { /* as a game makes its frames: drawn, measured, cut out, the first thrown away */
			BitmapData *first = BitmapData_new(30 + recipe_rand(50), 30 + recipe_rand(50), recipe_rand(8) != 0, recipe_rand(6) == 0 ? 0x40203040u : 0);
			for (int n = 1 + recipe_rand(6); n > 0; n--) {
				BitmapData *from = recipe_rand(5) == 0 && recipeOf[recipe_rand(RECIPES)] != NULL ? recipeOf[recipe_rand(RECIPES)] : recipeFrom[recipe_rand(6)];
				const double angle = recipe_rand(3) == 0 ? 0 : recipe_rand(16) * 0.39269908169872414, big = recipe_rand(3) == 0 ? 1 : 0.5 + recipe_rand(20) / 10.0;
				Matrix m = {cos(angle) * big, sin(angle) * big, -sin(angle) * big, cos(angle) * big, recipe_rand(60) - 5 + recipe_rand(4) / 4.0, recipe_rand(60) - 5};
				ColorTransform ct = ColorTransform_new(recipe_rand(11) / 10.0, 1, 0.5, 1, recipe_rand(40), 0, -9, 0);
				if (from != NULL) {
					const Rectangle clip = Rectangle_new(recipe_rand(30), recipe_rand(30), 5 + recipe_rand(50), 5 + recipe_rand(50));
					BitmapData_draw(first, from, recipe_rand(9) == 0 ? NULL : &m, recipe_rand(3) == 0 ? &ct : NULL, blends[recipe_rand(8) < 6 ? 0 : recipe_rand(5)],
						recipe_rand(3) == 0 ? &clip : NULL, recipe_rand(2) == 0);
				}
				if (recipe_rand(3) == 0) {
					BitmapData *layer = recipe_layer(first);
					BitmapData_dispose(first);
					first = layer;
				}
			}
			if (recipe_rand(6) == 0) {
				recipeOf[at] = first;
				continue;
			}
			const Rectangle ink = BitmapData_getColorBoundsRect(first, 0xFFFFFFFFu, 0, false);
			RECIPE_SEEN(ink.x * 1000 + ink.y), RECIPE_SEEN(ink.width * 1000 + ink.height);
			recipeOf[at] = BitmapData_new((int32_t)ink.width + 1, (int32_t)ink.height + 1, true, 0);
			BitmapData_copyPixels(recipeOf[at], first, recipe_rand(5) == 0 ? Rectangle_new(ink.x + 2, ink.y - 3, 17, 15) : ink, Point_new(0, recipe_rand(6) == 0 ? 3 : 0), false);
			BitmapData_dispose(first);
		} else if (what < 10) {
			for (int32_t y = 0; y < bd->height; y++) {
				for (int32_t x = 0; x < bd->width; x++) {
					RECIPE_SEEN(BitmapData_getPixel32(bd, x, y));
				}
			}
		} else if (what == 10) {
			BitmapData_setPixel32(bd, bd->width / 2, bd->height / 2, 0xFF00FF00u);
		} else if (what == 11) {
			BitmapData_fillRect(bd, Rectangle_new(0, 0, bd->width, bd->height / 2), 0xFF123456u);
		} else if (what == 12) { /* a source changes: what was drawn from it does not */
			BitmapData *from = recipeFrom[recipe_rand(6)];
			if (recipe_rand(2) == 0) {
				BitmapData_fillRect(from, Rectangle_new(0, 0, from->width, from->height), 0xFF000000u | (uint32_t)recipe_rand(0xFFFFFF));
			} else {
				BitmapData_setPixel32(from, 3, 3, 0xFFFFFFFFu);
			}
		} else if (what == 13) { /* ... or is thrown away */
			const int k = recipe_rand(6);
			BitmapData_dispose(recipeFrom[k]);
			recipeFrom[k] = BitmapData_new(8 + recipe_rand(40), 8 + recipe_rand(40), k != 5, 0);
			recipe_paint(recipeFrom[k], 77u + (uint32_t)step);
		} else if (what == 14) {
			ColorTransform ct = ColorTransform_new(0.5, 1, 1, 0.75, 0, 0, 0, 0);
			BitmapData_colorTransform(recipe_rand(2) == 0 ? bd : recipeFrom[recipe_rand(6)], Rectangle_new(0, 0, 99, 99), &ct);
		} else if (what == 15) {
			BitmapData_dispose(bd);
			recipeOf[at] = NULL;
		} else if (what == 16) {
			recipeOf[at] = BitmapData_clone(bd);
		} else if (what == 17) {
			BitmapData_scroll(bd, 3, -2);
		} else if (on) { /* memory is short */
			(void)BitmapData_packUrgent();
			as3_gc_collect();
		}
	}
	for (int i = 0; i < RECIPES; i++) {
		for (int32_t k = 0; recipeOf[i] != NULL && k < recipeOf[i]->width * recipeOf[i]->height; k++) {
			RECIPE_SEEN(BitmapData_getPixel32(recipeOf[i], k % recipeOf[i]->width, k / recipeOf[i]->width));
		}
	}
	*shared = BitmapData_recipesMade;
	BitmapData_recipes = true;
	return sum;
}

/* @recipe_same: pictures that are drawn, measured, cut out, written, read and thrown away are the same with recipes as without, also when
   what was drawn into them changes or goes, and when memory is short in between */
static int check_recipe_same(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(recipeOf, sizeof recipeOf);
	as3_gc_add_root(recipeFrom, sizeof recipeFrom);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	int bad = 0;
	BitmapData_recipesMade = BitmapData_recipesPainted = BitmapData_boundsKnown = 0;
	for (uint32_t seed = 1; seed <= 300; seed++) {
		uint32_t made = 0;
		const uint64_t want = recipe_life(seed, false, &made), have = recipe_life(seed, true, &made);
		if (want != have && bad++ < 4) {
			printf("life %u: not the same pictures\n", (unsigned)seed);
		}
	}
	printf("%d of 300 lives differ; %u copies kept as recipes, painted %u times, %u bounds known\n", bad, (unsigned)BitmapData_recipesMade, (unsigned)BitmapData_recipesPainted,
		(unsigned)BitmapData_boundsKnown);
	if (bad || BitmapData_recipesMade < 1000 || BitmapData_recipesPainted < 1000) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* as a game makes its frames before it plays: 60 pictures, each drawn, measured, cut out. What they are is in `sum` */
static uint32_t recipe_frames(BitmapData **made, int n, int turned)
{
	uint32_t sum = 0;
	for (int i = 0; i < n; i++) {
		BitmapData *first = BitmapData_new(70, 70, true, 0);
		const double angle = (i % 30 + turned) * 0.2;
		const Matrix m = {cos(angle), sin(angle), -sin(angle), cos(angle), 30, 30}, k = {1, 0, 0, 1, 5 + i / 30, 7};
		BitmapData_draw(first, recipeFrom[i % 3], &m, NULL, NULL, NULL, true);
		BitmapData_draw(first, recipeFrom[3], &k, NULL, NULL, NULL, false);
		const Rectangle ink = BitmapData_getColorBoundsRect(first, 0xFF000000u, 0, false);
		sum = sum * 31 + (uint32_t)(ink.x + ink.y * 3 + ink.width * 7 + ink.height * 11);
		made[i] = BitmapData_new((int32_t)ink.width, (int32_t)ink.height, true, 0);
		BitmapData_copyPixels(made[i], first, ink, Point_new(0, 0), false);
		BitmapData_dispose(first);
	}
	return sum;
}

/* @recipe_ways: NOTHING IS PAINTED BEFORE SOMEBODY LOOKS, whichever way a picture is made: one line for each way there is, and the chain of an object with
   filters as Battle Panic's second level makes 412 of them (290 MB painted, 20 s in one frame, Azahar, 64 MB, 2027-01-01). A new way to write into a picture
   belongs here */
static BitmapData *recipe_way(int way, BitmapData **other)
{
	BitmapData *a = BitmapData_new(60, 50, true, 0), *b = BitmapData_new(80, 70, true, 0);
	const Rectangle all = Rectangle_new(0, 0, 60, 50), wide = Rectangle_new(0, 0, 80, 70), clip = Rectangle_new(8, 9, 30, 20);
	const Matrix turned = {0.9, 0.3, -0.3, 0.9, 20, 5};
	const ColorTransform ct = ColorTransform_new(0.5, 1, 1, 0.75, 20, 0, 0, 0);
	const Number grey[20] = {0.3, 0.6, 0.1, 0, 0, 0.3, 0.6, 0.1, 0, 0, 0.3, 0.6, 0.1, 0, 9, 0, 0, 0, 1, 0};
	*other = b;
	BitmapData_draw(a, recipeFrom[0], &turned, NULL, NULL, NULL, true);
	if (way >= 11 && way <= 14) { /* a vector shape: of one colour, of a gradient, of a picture; and into a new picture */
		const double star[10] = {5, 4, 50, 12, 22, 45, 9, 40, 5, 4}, id[6] = {1, 0, 0, 1, 2, 1}, plain[8] = {1, 1, 1, 0.8, 9, 0, 0, 0}, box[6] = {0.03, 0, 0, 0.03, 20, 20}, one[3] = {0, 0x40A0F0, 0.7};
		As3List *fill = num_list(one, 3);
		List_set(fill, 0, any_str("solid"));
		if (way == 12) { fill = poly_gradient("radial", box); }
		if (way == 13) {
			fill = List_new();
			List_push(fill, any_str("bitmap")), List_push(fill, any_obj(recipeFrom[1])), List_push(fill, any_obj(num_list(id, 6))), List_push(fill, any_bool(true)), List_push(fill, any_bool(false));
		}
		GraphicsRaster_fillPolygon(way == 14 ? b : a, num_list(star, 10), fill, num_list(id, 6), num_list(plain, 8));
		return way == 14 ? b : a;
	}
	switch (way) {
	case 15: case 16: { /* copyPixels through the alpha of another picture; and that one nothing but a colour */
		BitmapData *m = BitmapData_new(60, 50, true, way == 16 ? 0x80000000u : 0);
		if (way == 15) { BitmapData_draw(m, recipeFrom[1], &turned, NULL, NULL, NULL, false); }
		BitmapData_copyPixelsMasked(b, a, all, Point_new(3, 4), m, Point_new(1, 0), true);
		BitmapData_dispose(a), BitmapData_dispose(m);
		return b;
	}
	case 0: BitmapData_draw(a, recipeFrom[1], &turned, &ct, NULL, &clip, false); return a;
	case 1: BitmapData_copyPixels(a, recipeFrom[1], Rectangle_new(2, 2, 15, 15), Point_new(9, 9), true); return a;
	case 2: BitmapData_fillRect(a, clip, 0x80102030u); return a;
	case 3: BitmapData_colorTransform(a, clip, &ct); return a;
	case 4: FilterNative_blur(a, a, all, Point_new(0, 0), 5, 4, 2); return a;
	case 5: FilterNative_shadow(a, a, all, Point_new(0, 0), 0x203040u, 0.8, 4, 4, 2, 1, 3, 2, false, false, false); return a;
	case 6: BitmapData_applyColorMatrixFilter(a, a, all, Point_new(0, 0), grey); return a;
	case 7: FilterNative_blur(b, a, all, Point_new(4, 5), 3, 3, 1); return b;
	case 8: BitmapData_draw(b, a, &turned, NULL, NULL, NULL, false); BitmapData_dispose(a); return b;
	case 9: BitmapData_copyPixels(b, a, all, Point_new(10, 10), true); BitmapData_draw(b, recipeFrom[1], NULL, NULL, NULL, NULL, false); return b;
	case 10: b = BitmapData_clone(a); BitmapData_dispose(a); return b;
	default: {
		BitmapData *to = BitmapData_new(70, 66, true, 0);
		BitmapData_copyPixels(b, a, all, Point_new(10, 10), true);
		FilterNative_blur(b, b, wide, Point_new(0, 0), 4, 4, 1);
		BitmapData_draw(to, recipeFrom[1], NULL, NULL, NULL, NULL, false);
		BitmapData_draw(to, b, &(Matrix){1, 0, 0, 1, -5, -4}, NULL, NULL, &clip, false);
		BitmapData_draw(to, recipeFrom[0], &turned, NULL, NULL, NULL, true);
		BitmapData_dispose(a);
		BitmapData_dispose(b);
		*other = to;
		return to;
	}
	}
}

static int check_recipe_ways(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { WAYS = 18 };
	static const char *const names[WAYS] = {"draw with a clip and a colour", "copyPixels over what is there", "fillRect", "colorTransform", "blur", "shadow", "colour matrix", "blur of another picture",
		"draw of a picture nobody has looked at", "copyPixels of one, then draw", "clone", "a shape", "a shape of a gradient", "a shape of a picture", "a shape into a new picture", "copyPixels through a mask", "copyPixels through a colour", "an object with a filter in a frame"};
	static BitmapData *keep[2];
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(recipeFrom, sizeof recipeFrom);
	as3_gc_add_root(keep, sizeof keep);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	char path[300];
	snprintf(path, sizeof path, "%s/bounds.bin", As3_dataRoot);
	remove(path);
	BitmapData_boundsBegin("ways", 4);
	for (int i = 0; i < 2; i++) {
		recipeFrom[i] = BitmapData_new(20 + i * 3, 24, true, 0);
		recipe_paint(recipeFrom[i], 5u + (uint32_t)i * 2u);
		BitmapData *to = BitmapData_new(40, 40, true, 0);
		BitmapData_draw(to, recipeFrom[i], NULL, NULL, NULL, NULL, false); /* (drawn from once: from now on it is a source) */
	}
	int bad = 0;
	for (int way = 0; way < WAYS; way++) {
		BitmapData *other;
		BitmapData_recipes = false;
		keep[0] = recipe_way(way, &other);
		const Rectangle want = BitmapData_getColorBoundsRect(keep[0], 0xFF000000u, 0, false);
		BitmapData_recipes = true;
		for (int time = 0; time < 2; time++) {
			BitmapData_recipesPainted = BitmapData_boundsKnown = 0;
			keep[1] = recipe_way(way, &other);
			if (!keep[1]->away || BitmapData_recipesPainted != 0) {
				printf("%s: painted at once\n", names[way]), bad++;
				break;
			}
			const Rectangle have = BitmapData_getColorBoundsRect(keep[1], 0xFF000000u, 0, false);
			if (have.x != want.x || have.y != want.y || have.width != want.width || have.height != want.height) { printf("%s: other bounds\n", names[way]), bad++; }
			if (time == 1 && (BitmapData_recipesPainted != 0 || BitmapData_boundsKnown != 1)) { printf("%s: painted again to be measured\n", names[way]), bad++; }
		}
		int differ = 0;
		for (int32_t i = 0; i < keep[0]->width * keep[0]->height; i++) {
			differ += BitmapData_getPixel32(keep[0], i % keep[0]->width, i / keep[0]->width) != BitmapData_getPixel32(keep[1], i % keep[0]->width, i / keep[0]->width);
		}
		if (differ != 0) { printf("%s: %d pixels differ\n", names[way], differ), bad++; }
	}
	remove(path);
	/* the bounds of a picture nobody has drawn into need no pixels (408 of them, 127 MB, in that frame) */
	BitmapData *empty = BitmapData_new(300, 200, true, 0), *full = BitmapData_new(300, 200, true, 0xFF00FF00u);
	const Rectangle none = BitmapData_getColorBoundsRect(empty, 0xFF000000u, 0, false), ink = BitmapData_getColorBoundsRect(full, 0xFF000000u, 0, false), green = BitmapData_getColorBoundsRect(full, 0xFFFFFFFFu, 0xFF00FF00u, true);
	if (none.width != 0 || ink.width != 300 || ink.height != 200 || green.height != 200 || empty->pixels != NULL || full->pixels != NULL) { printf("the bounds of one colour: %g, %g, %g; pixels %d %d\n", none.width, ink.width, green.width, empty->pixels != NULL, full->pixels != NULL), bad++; }
	if (bad != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @recipe_bounds: the second time a program starts nothing is painted for the bounds of its pictures, they are the same, and what is looked at is painted once;
   another program does not believe them. Battle Panic painted 8900 pictures at each start, 35 s, of which a level shows 580 (Azahar, 64 MB, 2027-01-01) */
static int check_recipe_bounds(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { MANY = 60 };
	static BitmapData *made[MANY];
	static const char one[] = "the program", other[] = "another one";
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_add_root(made, sizeof made);
	as3_gc_add_root(recipeFrom, sizeof recipeFrom);
	as3_gc_enabled = true;
	BitmapData_packing = BitmapData_lazyPixels = true;
	char path[300];
	snprintf(path, sizeof path, "%s/bounds.bin", As3_dataRoot);
	remove(path);
	uint32_t sums[4], painted[4], known[4];
	for (int start = 0; start < 4; start++) { /* new; again; another program; that one again */
		BitmapData_boundsBegin(start < 2 ? one : other, sizeof one);
		for (int i = 0; i < 4; i++) {
			recipeFrom[i] = BitmapData_new(20 + i * 3, 24, true, 0);
			recipe_paint(recipeFrom[i], 5u + (uint32_t)i * 2u);
		}
		(void)recipe_frames(made, 4, 400); /* (drawn from once: from now on they are sources) */
		BitmapData_recipesPainted = BitmapData_boundsKnown = 0;
		sums[start] = recipe_frames(made, MANY, 0);
		painted[start] = BitmapData_recipesPainted, known[start] = BitmapData_boundsKnown;
		BitmapData_boundsKeep();
	}
	if (sums[1] != sums[0] || sums[2] != sums[0] || sums[3] != sums[0]) { printf("the bounds are not the same: %u %u %u %u\n", (unsigned)sums[0], (unsigned)sums[1], (unsigned)sums[2], (unsigned)sums[3]); return 1; }
	if (painted[0] < MANY || painted[1] != 0 || known[1] != MANY || painted[2] < MANY || painted[3] != 0) {
		printf("painted to be measured: %u, then %u, by another program %u, then %u\n", (unsigned)painted[0], (unsigned)painted[1], (unsigned)painted[2], (unsigned)painted[3]);
		return 1;
	}
	for (int turn = 0; turn < 3; turn++) {
		for (int i = 0; i < 10; i++) { (void)BitmapData_getPixel32(made[i], 3, 3); }
		(void)BitmapData_packUrgent();
		as3_gc_collect();
	}
	if (BitmapData_recipesPainted != 10) { printf("10 pictures looked at were painted %u times\n", (unsigned)BitmapData_recipesPainted); return 1; }
	/* a file cut off in the middle of an entry, as by a console switched off: the whole ones are good */
	FILE *f = fopen(path, "ab");
	if (f == NULL || fwrite("cut", 3, 1, f) != 1) { printf("no file\n"); return 1; }
	fclose(f);
	BitmapData_boundsBegin(other, sizeof one);
	BitmapData_boundsKnown = 0;
	if (recipe_frames(made, MANY, 0) != sums[0] || BitmapData_boundsKnown != MANY) { printf("after a cut entry %u are known\n", (unsigned)BitmapData_boundsKnown); return 1; }
	(void)recipe_frames(made, MANY, 50); /* others, written after it */
	BitmapData_boundsKeep();
	BitmapData_boundsBegin(other, sizeof one);
	BitmapData_boundsKnown = 0;
	(void)recipe_frames(made, MANY, 50);
	if (BitmapData_boundsKnown != MANY) { printf("what was written after a cut entry is lost: %u are known\n", (unsigned)BitmapData_boundsKnown); return 1; }
	remove(path);
	printf("ok\n");
	return 0;
}
