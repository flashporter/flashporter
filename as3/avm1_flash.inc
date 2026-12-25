/* Flash 8's classes for AVM1 movies (included by avm1.c): flash.display.BitmapData, flash.geom.*, flash.filters.*, TextFormat, a clip's
   filters, blendMode, cacheAsBitmap, scrollRect and transform, attachBitmap, setMask, startDrag, gradients, Selection,
   ContextMenu. Pictures, filters and formats are ActionScript 3 objects; flash/display/Avm1Flash.as does what a dynamic call cannot. A program without that
   class (a hand-made test) has none of them. Not here: BitmapData.loadBitmap, watch (tools/gamescan reports them) */

static Any flash_bridge(void)
{
	const As3Class *k = as3_class_named("Avm1Flash");
	return k != NULL ? any_class((void *)k) : ANY_UNDEF;
}

static Any flash_call(const char *name, int argc, const Any *args)
{
	Any bridge = flash_bridge();
	return bridge.tag == ANY_T_CLASS ? dyn_callv(bridge, name, argc, args) : ANY_UNDEF;
}

static bool is_as3(Any v)
{
	return v.tag == ANY_T_OBJ && !is_dict(v);
}

static bool is_bitmap(Any v)
{
	return is_as3(v) && ((const As3Object *)v.u.p)->klass != NULL && strcmp(((const As3Object *)v.u.p)->klass->name, "BitmapData") == 0;
}

/* ---- flash.geom: plain objects of the movie with their numbers as members; an ActionScript 3 call gets the numbers in an Array ---- */

static Avm1 *flashVm; /* (the last player made: a program has one) */

typedef struct GeomKind {
	const char *name;
	int count;
	const char *keys[8];
	Number first[8];
} GeomKind;
enum { GEOM_POINT, GEOM_RECT, GEOM_MATRIX, GEOM_TINT, GEOM_KINDS };
static const GeomKind GEOM[GEOM_KINDS] = {
	{"Point", 2, {"x", "y"}, {0, 0}},
	{"Rectangle", 4, {"x", "y", "width", "height"}, {0, 0, 0, 0}},
	{"Matrix", 6, {"a", "b", "c", "d", "tx", "ty"}, {1, 0, 0, 1, 0, 0}},
	{"ColorTransform", 8, {"redMultiplier", "greenMultiplier", "blueMultiplier", "alphaMultiplier", "redOffset", "greenOffset", "blueOffset", "alphaOffset"}, {1, 1, 1, 1, 0, 0, 0, 0}},
};

static int geom_kind(Any v)
{
	Any c = is_dict(v) ? obj_get(v, "@class") : ANY_UNDEF;
	for (int k = 0; c.tag == ANY_T_STR && k < GEOM_KINDS; k++) {
		if (strcmp(c.u.s, GEOM[k].name) == 0) {
			return k;
		}
	}
	return -1;
}

/* the numbers of an object, a missing one as the class starts */
static void geom_read(Any v, int kind, Number *n)
{
	for (int i = 0; i < GEOM[kind].count; i++) {
		Any one = is_dict(v) ? obj_get(v, GEOM[kind].keys[i]) : ANY_UNDEF;
		n[i] = one.tag == ANY_T_UNDEF ? GEOM[kind].first[i] : any_to_num(one);
	}
}

static Any geom_write(Any v, int kind, const Number *n)
{
	avm1_everProperty = true; /* (left, length, rgb: from the first such object on) */
	for (int i = 0; is_dict(v) && i < GEOM[kind].count; i++) {
		Dict_set(v.u.p, any_str(GEOM[kind].keys[i]), any_num(n[i]));
	}
	return v;
}

static Any flash_prototype(const char *package, const char *name)
{
	Any v = flashVm != NULL ? Dict_gets(flashVm->global, "flash") : ANY_UNDEF;
	v = v.tag == ANY_T_OBJ ? obj_get(v, package) : v;
	v = v.tag == ANY_T_OBJ ? obj_get(v, name) : v;
	return v.tag == ANY_T_OBJ ? obj_get(v, "prototype") : v;
}

static Any geom_new(int kind, const Number *n)
{
	Any v = any_obj(Dict_new()), proto = flash_prototype("geom", GEOM[kind].name);
	if (proto.tag == ANY_T_OBJ) {
		Dict_set(v.u.p, any_str(PROTO), proto);
	}
	return geom_write(v, kind, n);
}

/* the numbers in an Array (what Avm1Flash.as gives) as an object */
static Any geom_from(int kind, Any list)
{
	Number n[8] = {0};
	if (!is_as3(list) || !as3_is_list_class(((const As3Object *)list.u.p)->klass)) {
		return ANY_NULL;
	}
	for (int i = 0; i < GEOM[kind].count; i++) {
		n[i] = any_to_num(List_get(list.u.p, i));
	}
	return geom_new(kind, n);
}

static Any geom_list(Any v, int kind)
{
	Number n[8];
	geom_read(v, kind, n);
	return any_obj(List_ofNums(n, (uint32_t)GEOM[kind].count));
}

static Any geom_construct(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	int kind = geom_kind(thisArg);
	Number n[8];
	if (kind >= 0) {
		for (int i = 0; i < GEOM[kind].count; i++) {
			n[i] = i < argc && args[i].tag != ANY_T_UNDEF ? any_to_num(args[i]) : GEOM[kind].first[i];
		}
		geom_write(thisArg, kind, n);
	}
	return ANY_UNDEF;
}

static Any geom_clone(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	int kind = geom_kind(thisArg);
	Number n[8];
	if (kind < 0) {
		return ANY_UNDEF;
	}
	geom_read(thisArg, kind, n);
	return geom_new(kind, n);
}

static Any geom_equals(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	int kind = geom_kind(thisArg);
	Number a[8], b[8];
	if (kind < 0 || argc < 1 || geom_kind(args[0]) != kind) {
		return any_bool(false);
	}
	geom_read(thisArg, kind, a);
	geom_read(args[0], kind, b);
	for (int i = 0; i < GEOM[kind].count; i++) {
		if (a[i] != b[i]) {
			return any_bool(false);
		}
	}
	return any_bool(true);
}

/* x and y of a call's point, or of its two numbers */
static void geom_xy(int argc, const Any *args, Number *x, Number *y)
{
	Number n[2] = {argc > 0 && !is_dict(args[0]) ? any_to_num(args[0]) : 0, argc > 1 ? any_to_num(args[1]) : 0};
	if (argc > 0 && is_dict(args[0])) {
		geom_read(args[0], GEOM_POINT, n);
	}
	*x = n[0], *y = n[1];
}

#define GEOM_METHOD(name) static Any name(Avm1 *vm, Any thisArg, int argc, const Any *args)

GEOM_METHOD(geom_offset) /* Point.offset, Rectangle.offset and offsetPoint, Matrix.translate */
{
	(void)vm;
	int kind = geom_kind(thisArg);
	Number n[8], x, y;
	if (kind >= 0 && kind != GEOM_TINT) {
		int at = kind == GEOM_MATRIX ? 4 : 0;
		geom_read(thisArg, kind, n);
		geom_xy(argc, args, &x, &y);
		n[at] += x, n[at + 1] += y;
		geom_write(thisArg, kind, n);
	}
	return ANY_UNDEF;
}

static Any point_sum(Any thisArg, int argc, const Any *args, int sign)
{
	Number n[2], x, y;
	geom_read(thisArg, GEOM_POINT, n);
	geom_xy(argc, args, &x, &y);
	n[0] += sign * x, n[1] += sign * y;
	return geom_new(GEOM_POINT, n);
}

GEOM_METHOD(point_add) { (void)vm; return point_sum(thisArg, argc, args, 1); }
GEOM_METHOD(point_subtract) { (void)vm; return point_sum(thisArg, argc, args, -1); }

GEOM_METHOD(point_length)
{
	(void)vm, (void)argc, (void)args;
	Number n[2];
	geom_read(thisArg, GEOM_POINT, n);
	return any_num(hypot(n[0], n[1]));
}

GEOM_METHOD(point_normalize)
{
	(void)vm;
	Number n[2];
	geom_read(thisArg, GEOM_POINT, n);
	Number l = hypot(n[0], n[1]);
	if (l > 0 && argc > 0) {
		n[0] *= any_to_num(args[0]) / l, n[1] *= any_to_num(args[0]) / l;
		geom_write(thisArg, GEOM_POINT, n);
	}
	return ANY_UNDEF;
}

GEOM_METHOD(point_distance)
{
	(void)vm, (void)thisArg;
	Number a[2], b[2];
	geom_read(argc > 0 ? args[0] : ANY_UNDEF, GEOM_POINT, a);
	geom_read(argc > 1 ? args[1] : ANY_UNDEF, GEOM_POINT, b);
	return any_num(hypot(a[0] - b[0], a[1] - b[1]));
}

GEOM_METHOD(point_interpolate) /* (a, b, f): f = 1 is a */
{
	(void)vm, (void)thisArg;
	Number a[2], b[2], f = argc > 2 ? any_to_num(args[2]) : 0;
	geom_read(argc > 0 ? args[0] : ANY_UNDEF, GEOM_POINT, a);
	geom_read(argc > 1 ? args[1] : ANY_UNDEF, GEOM_POINT, b);
	return geom_new(GEOM_POINT, (Number[]){b[0] + f * (a[0] - b[0]), b[1] + f * (a[1] - b[1])});
}

GEOM_METHOD(point_polar)
{
	(void)vm, (void)thisArg;
	Number l = argc > 0 ? any_to_num(args[0]) : 0, a = argc > 1 ? any_to_num(args[1]) : 0;
	return geom_new(GEOM_POINT, (Number[]){l * cos(a), l * sin(a)});
}

GEOM_METHOD(rect_contains) /* contains(x, y), containsPoint(p) */
{
	(void)vm;
	Number r[4], x, y;
	geom_read(thisArg, GEOM_RECT, r);
	geom_xy(argc, args, &x, &y);
	return any_bool(x >= r[0] && y >= r[1] && x < r[0] + r[2] && y < r[1] + r[3]);
}

GEOM_METHOD(rect_containsRectangle)
{
	(void)vm;
	Number r[4], s[4];
	geom_read(thisArg, GEOM_RECT, r);
	geom_read(argc > 0 ? args[0] : ANY_UNDEF, GEOM_RECT, s);
	return any_bool(s[0] >= r[0] && s[1] >= r[1] && s[0] + s[2] <= r[0] + r[2] && s[1] + s[3] <= r[1] + r[3]);
}

GEOM_METHOD(rect_isEmpty)
{
	(void)vm, (void)argc, (void)args;
	Number r[4];
	geom_read(thisArg, GEOM_RECT, r);
	return any_bool(!(r[2] > 0 && r[3] > 0));
}

GEOM_METHOD(rect_setEmpty)
{
	(void)vm, (void)argc, (void)args;
	geom_write(thisArg, GEOM_RECT, GEOM[GEOM_RECT].first);
	return ANY_UNDEF;
}

GEOM_METHOD(rect_inflate)
{
	(void)vm;
	Number r[4], x, y;
	geom_read(thisArg, GEOM_RECT, r);
	geom_xy(argc, args, &x, &y);
	r[0] -= x, r[1] -= y, r[2] += 2 * x, r[3] += 2 * y;
	geom_write(thisArg, GEOM_RECT, r);
	return ANY_UNDEF;
}

/* what two rectangles share; false: nothing */
static bool rect_shared(Any thisArg, int argc, const Any *args, Number *out)
{
	Number r[4], s[4];
	geom_read(thisArg, GEOM_RECT, r);
	geom_read(argc > 0 ? args[0] : ANY_UNDEF, GEOM_RECT, s);
	out[0] = r[0] > s[0] ? r[0] : s[0];
	out[1] = r[1] > s[1] ? r[1] : s[1];
	out[2] = (r[0] + r[2] < s[0] + s[2] ? r[0] + r[2] : s[0] + s[2]) - out[0];
	out[3] = (r[1] + r[3] < s[1] + s[3] ? r[1] + r[3] : s[1] + s[3]) - out[1];
	return out[2] > 0 && out[3] > 0;
}

GEOM_METHOD(rect_intersects)
{
	(void)vm;
	Number n[4];
	return any_bool(rect_shared(thisArg, argc, args, n));
}

GEOM_METHOD(rect_intersection)
{
	(void)vm;
	Number n[4];
	return geom_new(GEOM_RECT, rect_shared(thisArg, argc, args, n) ? n : GEOM[GEOM_RECT].first);
}

GEOM_METHOD(rect_union)
{
	(void)vm;
	Number r[4], s[4], n[4];
	geom_read(thisArg, GEOM_RECT, r);
	geom_read(argc > 0 ? args[0] : ANY_UNDEF, GEOM_RECT, s);
	if (!(r[2] > 0 && r[3] > 0) || !(s[2] > 0 && s[3] > 0)) { /* an empty one adds nothing */
		return geom_new(GEOM_RECT, r[2] > 0 && r[3] > 0 ? r : s);
	}
	n[0] = r[0] < s[0] ? r[0] : s[0];
	n[1] = r[1] < s[1] ? r[1] : s[1];
	n[2] = (r[0] + r[2] > s[0] + s[2] ? r[0] + r[2] : s[0] + s[2]) - n[0];
	n[3] = (r[1] + r[3] > s[1] + s[3] ? r[1] + r[3] : s[1] + s[3]) - n[1];
	return geom_new(GEOM_RECT, n);
}

/* left, top, right, bottom: read, and written with the other side kept (left, top) or as the size (right, bottom) */
#define RECT_SIDE(name, i, far) \
	GEOM_METHOD(rect_get_##name) \
	{ \
		(void)vm, (void)argc, (void)args; \
		Number r[4]; \
		geom_read(thisArg, GEOM_RECT, r); \
		return any_num(far ? r[i] + r[i + 2] : r[i]); \
	} \
	GEOM_METHOD(rect_set_##name) \
	{ \
		(void)vm; \
		Number r[4], v = argc > 0 ? any_to_num(args[0]) : 0; \
		geom_read(thisArg, GEOM_RECT, r); \
		r[i + 2] = far ? v - r[i] : r[i + 2] + r[i] - v; \
		r[i] = far ? r[i] : v; \
		geom_write(thisArg, GEOM_RECT, r); \
		return ANY_UNDEF; \
	}
RECT_SIDE(left, 0, false)
RECT_SIDE(top, 1, false)
RECT_SIDE(right, 0, true)
RECT_SIDE(bottom, 1, true)

/* m = m, then n */
static void matrix_then(Number *m, const Number *n)
{
	Number r[6] = {m[0] * n[0] + m[1] * n[2], m[0] * n[1] + m[1] * n[3], m[2] * n[0] + m[3] * n[2], m[2] * n[1] + m[3] * n[3],
		m[4] * n[0] + m[5] * n[2] + n[4], m[4] * n[1] + m[5] * n[3] + n[5]};
	memcpy(m, r, sizeof r);
}

static Any matrix_change(Any thisArg, const Number *by)
{
	Number m[6];
	geom_read(thisArg, GEOM_MATRIX, m);
	matrix_then(m, by);
	geom_write(thisArg, GEOM_MATRIX, m);
	return ANY_UNDEF;
}

GEOM_METHOD(matrix_identity)
{
	(void)vm, (void)argc, (void)args;
	geom_write(thisArg, GEOM_MATRIX, GEOM[GEOM_MATRIX].first);
	return ANY_UNDEF;
}

GEOM_METHOD(matrix_scale)
{
	(void)vm;
	return argc < 2 ? ANY_UNDEF : matrix_change(thisArg, (Number[]){any_to_num(args[0]), 0, 0, any_to_num(args[1]), 0, 0});
}

GEOM_METHOD(matrix_rotate)
{
	(void)vm;
	Number a = argc > 0 ? any_to_num(args[0]) : 0;
	return matrix_change(thisArg, (Number[]){cos(a), sin(a), -sin(a), cos(a), 0, 0});
}

GEOM_METHOD(matrix_concat)
{
	(void)vm;
	Number n[6];
	geom_read(argc > 0 ? args[0] : ANY_UNDEF, GEOM_MATRIX, n);
	return matrix_change(thisArg, n);
}

GEOM_METHOD(matrix_invert)
{
	(void)vm, (void)argc, (void)args;
	Number m[6];
	geom_read(thisArg, GEOM_MATRIX, m);
	Number det = m[0] * m[3] - m[1] * m[2];
	Number r[6] = {0, 0, 0, 0, -m[4], -m[5]};
	if (det != 0) {
		r[0] = m[3] / det, r[1] = -m[1] / det, r[2] = -m[2] / det, r[3] = m[0] / det;
		r[4] = (m[2] * m[5] - m[3] * m[4]) / det, r[5] = (m[1] * m[4] - m[0] * m[5]) / det;
	}
	geom_write(thisArg, GEOM_MATRIX, r);
	return ANY_UNDEF;
}

GEOM_METHOD(matrix_createBox) /* (sx, sy, rotation, tx, ty) */
{
	(void)vm;
	Number n[5] = {1, 1, 0, 0, 0};
	for (int i = 0; i < 5 && i < argc; i++) {
		n[i] = any_to_num(args[i]);
	}
	Number c = cos(n[2]), s = sin(n[2]);
	geom_write(thisArg, GEOM_MATRIX, (Number[]){c * n[0], s * n[1], -s * n[0], c * n[1], n[3], n[4]});
	return ANY_UNDEF;
}

GEOM_METHOD(matrix_createGradientBox) /* (w, h, rotation, tx, ty): the gradient's square of 1638.4 over that box */
{
	Number n[5] = {0};
	for (int i = 0; i < 5 && i < argc; i++) {
		n[i] = any_to_num(args[i]);
	}
	Any box[] = {any_num(n[0] / 1638.4), any_num(n[1] / 1638.4), any_num(n[2]), any_num(n[3] + n[0] / 2), any_num(n[4] + n[1] / 2)};
	return matrix_createBox(vm, thisArg, 5, box);
}

static Any matrix_point(Any thisArg, int argc, const Any *args, bool moved)
{
	Number m[6], x, y;
	geom_read(thisArg, GEOM_MATRIX, m);
	geom_xy(argc, args, &x, &y);
	return geom_new(GEOM_POINT, (Number[]){m[0] * x + m[2] * y + (moved ? m[4] : 0), m[1] * x + m[3] * y + (moved ? m[5] : 0)});
}

GEOM_METHOD(matrix_transformPoint) { (void)vm; return matrix_point(thisArg, argc, args, true); }
GEOM_METHOD(matrix_deltaTransformPoint) { (void)vm; return matrix_point(thisArg, argc, args, false); }

GEOM_METHOD(tint_getRgb)
{
	(void)vm, (void)argc, (void)args;
	Number n[8];
	geom_read(thisArg, GEOM_TINT, n);
	return any_num(((AS3_INT(n[4]) & 255) << 16) | ((AS3_INT(n[5]) & 255) << 8) | (AS3_INT(n[6]) & 255));
}

GEOM_METHOD(tint_setRgb)
{
	(void)vm;
	Number n[8];
	int rgb = argc > 0 ? AS3_INT(any_to_num(args[0])) : 0;
	geom_read(thisArg, GEOM_TINT, n);
	n[0] = n[1] = n[2] = 0;
	n[4] = rgb >> 16 & 255, n[5] = rgb >> 8 & 255, n[6] = rgb & 255;
	geom_write(thisArg, GEOM_TINT, n);
	return ANY_UNDEF;
}

GEOM_METHOD(tint_concat)
{
	(void)vm;
	Number a[8], b[8];
	geom_read(thisArg, GEOM_TINT, a);
	geom_read(argc > 0 ? args[0] : ANY_UNDEF, GEOM_TINT, b);
	for (int i = 0; i < 4; i++) {
		a[i + 4] += a[i] * b[i + 4];
		a[i] *= b[i];
	}
	geom_write(thisArg, GEOM_TINT, a);
	return ANY_UNDEF;
}

/* clip.transform, new flash.geom.Transform(clip): its two members are the clip's own */
static Any transform_part(Any thisArg, const char *name, int kind)
{
	Any a[] = {is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@of") : ANY_UNDEF, any_str(name)};
	return a[0].tag == ANY_T_OBJ ? geom_from(kind, flash_call("getOf", 2, a)) : ANY_UNDEF;
}

static Any transform_put(Any thisArg, const char *name, int kind, int argc, const Any *args)
{
	Any a[] = {is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@of") : ANY_UNDEF, any_str(name), ANY_NULL};
	if (a[0].tag == ANY_T_OBJ && argc > 0 && is_dict(args[0])) {
		a[2] = geom_list(args[0], kind);
		flash_call("setOf", 3, a);
		taken_by_script(Dict_gets(thisArg.u.p, "@clip"));
	}
	return ANY_UNDEF;
}

GEOM_METHOD(transform_matrix) { (void)vm, (void)argc, (void)args; return transform_part(thisArg, "matrix", GEOM_MATRIX); }
GEOM_METHOD(transform_setMatrix) { (void)vm; return transform_put(thisArg, "matrix", GEOM_MATRIX, argc, args); }
GEOM_METHOD(transform_whole) { (void)vm, (void)argc, (void)args; return transform_part(thisArg, "concatenatedMatrix", GEOM_MATRIX); }
GEOM_METHOD(transform_tint) { (void)vm, (void)argc, (void)args; return transform_part(thisArg, "colorTransform", GEOM_TINT); }
GEOM_METHOD(transform_setTint) { (void)vm; return transform_put(thisArg, "colorTransform", GEOM_TINT, argc, args); }

GEOM_METHOD(transform_construct)
{
	(void)vm;
	if (argc > 0 && is_dict(args[0]) && is_dict(thisArg)) {
		Dict_set(thisArg.u.p, any_str("@of"), display_of(args[0]));
		Dict_set(thisArg.u.p, any_str("@clip"), args[0]);
		avm1_everProperty = true;
	}
	return ANY_UNDEF;
}

/* ---- calls of ActionScript 3 ---- */

/* a call's arguments, clips as their display objects, geometry as its numbers */
static Any flash_args(int argc, const Any *args)
{
	As3List *l = List_new();
	for (int i = 0; i < argc; i++) {
		Any d = is_dict(args[i]) ? display_of(args[i]) : ANY_UNDEF;
		int kind = geom_kind(args[i]);
		List_push(l, d.tag == ANY_T_OBJ ? d : kind >= 0 ? geom_list(args[i], kind) : args[i]);
	}
	return any_obj(l);
}

static Any bitmap_get(Any bitmap, const char *name)
{
	Any a[] = {bitmap, any_str(name)}, v = flash_call("bitmapGet", 2, a);
	return name[0] == 'r' && v.tag == ANY_T_OBJ ? geom_from(GEOM_RECT, v) : v;
}

/* new flash.x.Name(...): the object made takes the place of the empty one (Avm1_newObjectArgs) */
static Any flash_construct(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any a[] = {is_dict(thisArg) ? obj_get(thisArg, "@class") : ANY_UNDEF, flash_args(argc, args)};
	return a[0].tag == ANY_T_STR ? flash_call("make", 2, a) : ANY_UNDEF;
}

/* a method or a member of an ActionScript 3 object that its own dynamic call does not know by that name; false: the plain call */
static bool flash_method(Any object, const char *name, int argc, const Any *args, Any *out)
{
	if (is_xml_node(object)) {
		return xml_method(object, name, argc, args, out);
	}
	if (is_bitmap(object)) {
		Any a[] = {object, any_str(name), flash_args(argc, args)};
		*out = flash_call("bitmapCall", 3, a);
		return out->tag != ANY_T_UNDEF;
	}
	if (is_as3(object) && name[0] == 'g' && strcmp(name, "getTextExtent") == 0) { /* TextFormat.getTextExtent(text, width) */
		static const char *const names[] = {"width", "height", "ascent", "descent", "textFieldWidth", "textFieldHeight"};
		Any a[] = {object, argc > 0 ? any_str(any_String(args[0])) : any_str(""), argc > 1 ? args[1] : ANY_NULL}, got = flash_call("extent", 3, a);
		if (got.tag == ANY_T_OBJ) {
			As3Dict *d = Dict_new();
			for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
				Dict_set(d, any_str(names[i]), List_get(got.u.p, (int32_t)i));
			}
			*out = any_obj(d);
			return true;
		}
	}
	if (is_as3(object) && name[0] == 'g' && strcmp(name, "getYear") == 0) {
		*out = any_num(any_to_num(dyn_callv(object, "getFullYear", 0, NULL)) - 1900);
		return true;
	}
	return false;
}

/* a TextField's methods whose arguments are other ones in ActionScript 2 */
static bool text_method(Any tf, const char *name, int argc, const Any *args, Any *out)
{
	bool fresh = strcmp(name, "setNewTextFormat") == 0;
	*out = ANY_UNDEF;
	if (strcmp(name, "getNewTextFormat") == 0) {
		*out = dyn_get(tf, "defaultTextFormat");
	} else if ((fresh || strcmp(name, "setTextFormat") == 0) && argc > 0) {
		Any a[] = {tf, fresh ? args[0] : flash_args(argc, args)};
		flash_call(fresh ? "newFormat" : "format", 2, a);
	} else if (dyn_has(tf, any_str(name))) {
		*out = dyn_callv(tf, name, argc, args);
	} else {
		return false;
	}
	return true;
}

/* clip.filters, blendMode, cacheAsBitmap, scrollRect, transform (Flash 8): the display object's own. A value that is not one stays a
   plain variable of the clip */
static bool shown_property(const char *name)
{
	static const char *const names[] = {"filters", "blendMode", "cacheAsBitmap", "scrollRect", "transform"};
	if (Avm1_swfVersion != 0 && Avm1_swfVersion < 8) {
		return false;
	}
	for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
		if (name[0] == names[i][0] && strcmp(name, names[i]) == 0) {
			return true;
		}
	}
	return false;
}

static bool shown_get(Any clip, const char *name, Any *out)
{
	Any d = shown_property(name) && is_dict(clip) ? display_of(clip) : ANY_UNDEF;
	if (d.tag != ANY_T_OBJ) {
		return false;
	}
	if (name[0] == 's') {
		Any a[] = {d, any_str(name)};
		*out = geom_from(GEOM_RECT, flash_call("getOf", 2, a));
	} else if (name[0] == 't') {
		Any proto = flash_prototype("geom", "Transform");
		*out = any_obj(Dict_new());
		if (proto.tag == ANY_T_OBJ) {
			Dict_set(out->u.p, any_str(PROTO), proto);
		}
		Dict_set(out->u.p, any_str("@of"), d);
		Dict_set(out->u.p, any_str("@clip"), clip);
		avm1_everProperty = true;
	} else {
		*out = dyn_get(d, name);
	}
	return true;
}

static bool shown_set(Any clip, const char *name, Any value)
{
	static const char *const modes[] = {"normal", "normal", "layer", "multiply", "screen", "lighten", "darken", "difference", "add", "subtract",
		"invert", "alpha", "erase", "overlay", "hardlight"};
	Any d = shown_property(name) && is_dict(clip) ? display_of(clip) : ANY_UNDEF;
	bool none = value.tag == ANY_T_UNDEF || value.tag == ANY_T_NULL;
	if (d.tag != ANY_T_OBJ) {
		return false;
	}
	if (name[0] == 'f') {
		/* no list (null, 0): none */
		bool list = value.tag == ANY_T_OBJ && as3_is_list_class(((const As3Object *)value.u.p)->klass);
		value = list ? value : any_obj(List_new());
	} else if (name[0] == 'b') {
		if (value.tag == ANY_T_NUM) {
			int m = (int)value.u.n;
			value = any_str(modes[m >= 0 && m < (int)(sizeof modes / sizeof *modes) ? m : 0]);
		}
		value = value.tag == ANY_T_STR ? value : any_str("normal");
	} else if (name[0] == 'c') {
		value = any_bool(any_to_bool(value));
	} else if (name[0] == 's') {
		if (!none && geom_kind(value) != GEOM_RECT) {
			return false;
		}
		Any a[] = {d, any_str(name), none ? ANY_NULL : geom_list(value, GEOM_RECT)};
		flash_call("setOf", 3, a);
		return true;
	} else { /* transform = another clip's: its matrix and colour */
		Any of = is_dict(value) ? Dict_gets(value.u.p, "@of") : ANY_UNDEF;
		static const char *const parts[] = {"matrix", "colorTransform"};
		for (int i = 0; of.tag == ANY_T_OBJ && i < 2; i++) {
			Any ask[] = {of, any_str(parts[i])}, a[] = {d, any_str(parts[i]), flash_call("getOf", 2, ask)};
			flash_call("setOf", 3, a);
			taken_by_script(clip);
		}
		return of.tag == ANY_T_OBJ;
	}
	dyn_set(d, name, value);
	return true;
}

/* setMask(clip): that clip's drawing cuts this one, wherever it is; setMask(null) ends it */
static Any clip_setMask(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any shown = display_of(thisArg), by = argc > 0 && is_dict(args[0]) ? display_of(args[0]) : ANY_NULL;
	if (shown.tag == ANY_T_OBJ) {
		dyn_set(shown, "mask", by.tag == ANY_T_OBJ ? by : ANY_NULL);
	}
	return ANY_UNDEF;
}

static Any clip_swfVersion(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg, (void)argc, (void)args;
	return any_num(Avm1_swfVersion);
}

/* attachBitmap(bitmap, depth, snapping, smoothing): a picture at its own depth */
static Any clip_attachBitmap(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (argc < 2 || !is_bitmap(args[0])) {
		return ANY_UNDEF;
	}
	Any kid = make_child(vm, thisArg, "", (int)any_to_num(args[1]), NULL, NULL, ANY_UNDEF, ANY_UNDEF);
	Any d = is_dict(kid) ? display_of(kid) : ANY_UNDEF;
	if (d.tag == ANY_T_OBJ) {
		Any a[] = {d, args[0], argc > 2 && args[2].tag == ANY_T_STR ? args[2] : ANY_NULL, any_bool(argc > 3 && any_to_bool(args[3]))};
		flash_call("attach", 4, a);
	}
	return ANY_UNDEF;
}

static Any clip_at_depth(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any kids = is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@children") : ANY_UNDEF;
	if (argc < 1 || !is_dict(kids)) {
		return ANY_UNDEF;
	}
	char buf[16];
	bool isStatic = false;
	Any kid = Dict_gets(kids.u.p, depth_key_str((int)any_to_num(args[0]), buf, &isStatic));
	return is_dict(kid) && Dict_gets(kid.u.p, "@alive").tag != ANY_T_UNDEF ? kid : ANY_UNDEF;
}

/* box: left, top, right, bottom, or NULL */
static void drag_start(Any clip, bool lock, const Any *box)
{
	Any d = is_dict(clip) ? display_of(clip) : ANY_UNDEF;
	if (d.tag == ANY_T_OBJ) {
		Any a[] = {d, any_bool(lock), ANY_NULL};
		if (box != NULL) {
			As3List *l = List_new();
			for (int i = 0; i < 4; i++) {
				List_push(l, any_num(any_to_num(box[i])));
			}
			a[2] = any_obj(l);
		}
		flash_call("drag", 3, a);
	}
}

static void drag_stop(Any clip)
{
	Any d = is_dict(clip) ? display_of(clip) : ANY_UNDEF;
	if (d.tag == ANY_T_OBJ) {
		dyn_callv(d, "stopDrag", 0, NULL); /* (whichever is dragged) */
	}
}

static Any clip_startDrag(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	drag_start(thisArg, argc > 0 && any_to_bool(args[0]), argc >= 5 ? args + 1 : NULL);
	return ANY_UNDEF;
}

static Any clip_stopDrag(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	drag_stop(thisArg);
	return ANY_UNDEF;
}

static Any clip_gradient(Any clip, bool line, int argc, const Any *args)
{
	Any d = is_dict(clip) ? display_of(clip) : ANY_UNDEF, graphics = d.tag == ANY_T_OBJ ? dyn_get(d, "graphics") : ANY_UNDEF;
	if (graphics.tag != ANY_T_OBJ || argc < 5) {
		return ANY_UNDEF;
	}
	Any m = args[4];
	if (geom_kind(m) == GEOM_MATRIX || (is_dict(m) && obj_get(m, "matrixType").tag == ANY_T_UNDEF && obj_get(m, "a").tag != ANY_T_UNDEF)) {
		m = geom_list(m, GEOM_MATRIX);
	} else if (is_dict(m)) {
		static const char *const keys[] = {"x", "y", "w", "h", "r"};
		As3List *box = List_new();
		for (int i = 0; i < 5; i++) {
			Any v = obj_get(m, keys[i]);
			List_push(box, any_num(v.tag == ANY_T_UNDEF ? 0 : any_to_num(v)));
		}
		m = any_obj(box);
	}
	Any a[] = {graphics, any_bool(line), args[0], args[1], args[2], args[3], m, argc > 5 && args[5].tag == ANY_T_STR ? args[5] : ANY_NULL};
	flash_call("gradient", 8, a);
	return ANY_UNDEF;
}

static Any clip_beginGradientFill(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	return clip_gradient(thisArg, false, argc, args);
}

static Any clip_lineGradientStyle(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	return clip_gradient(thisArg, true, argc, args);
}

static Any menu_construct(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	if (is_dict(thisArg)) {
		Dict_set(thisArg.u.p, any_str("customItems"), any_obj(List_new()));
		Dict_set(thisArg.u.p, any_str("builtInItems"), any_obj(Dict_new()));
	}
	return ANY_UNDEF;
}

static Any flash_class(Avm1 *vm, const char *name, Avm1Native construct)
{
	As3Dict *proto = Dict_new();
	Any ctor = make_native(name, construct);
	Dict_set(proto, any_str("@class"), any_str(name));
	Dict_set(proto, any_str("constructor"), ctor);
	Dict_set(proto, any_str(PROTO), any_obj(vm->objectProto));
	dyn_set(ctor, "prototype", any_obj(proto));
	return ctor;
}

static void flash_globals(Avm1 *vm)
{
	/* no text is typed, so nothing has the focus */
	As3Dict *selection = Dict_new();
	static const char *const nothing[] = {"setFocus", "setSelection", "getFocus", "getBeginIndex", "getEndIndex", "getCaretIndex"};
	for (unsigned i = 0; i < sizeof nothing / sizeof *nothing; i++) {
		Dict_set(selection, any_str(nothing[i]), make_native(nothing[i], host_nothing));
	}
	Dict_set(selection, any_str("addListener"), make_native("addListener", host_addListener));
	Dict_set(selection, any_str("removeListener"), make_native("removeListener", host_removeListener));
	Dict_set(vm->global, any_str("Selection"), any_obj(selection));
	Any menu = flash_class(vm, "ContextMenu", menu_construct);
	Dict_set(obj_get(menu, "prototype").u.p, any_str("hideBuiltInItems"), make_native("hideBuiltInItems", host_nothing));
	Dict_set(vm->global, any_str("ContextMenu"), menu);
	Dict_set(vm->global, any_str("ContextMenuItem"), flash_class(vm, "ContextMenuItem", host_nothing));
	if (flash_bridge().tag != ANY_T_CLASS) {
		return;
	}
	static const struct { const char *package, *name; } classes[] = {{"display", "BitmapData"}, {"geom", "Point"}, {"geom", "Rectangle"}, {"geom", "Matrix"},
		{"geom", "ColorTransform"}, {"geom", "Transform"}, {"filters", "BlurFilter"}, {"filters", "GlowFilter"}, {"filters", "DropShadowFilter"}, {"filters", "BevelFilter"},
		{"filters", "GradientGlowFilter"}, {"filters", "GradientBevelFilter"}, {"filters", "ConvolutionFilter"},
		{"filters", "ColorMatrixFilter"}};
	Any flash = any_obj(Dict_new());
	for (unsigned i = 0; i < sizeof classes / sizeof *classes; i++) {
		Any package = Dict_gets(flash.u.p, classes[i].package);
		if (!is_dict(package)) {
			package = any_obj(Dict_new());
			Dict_set(flash.u.p, any_str(classes[i].package), package);
		}
		bool geom = classes[i].package[0] == 'g';
		Dict_set(package.u.p, any_str(classes[i].name), flash_class(vm, classes[i].name, !geom ? flash_construct : classes[i].name[0] == 'T' ? transform_construct : geom_construct));
	}
	Any kinds = Dict_gets(flash.u.p, "geom");
	bool ever = avm1_everProperty;
	static const struct { const char *of, *name; Avm1Native fn, set; bool property; } members[] = {
		{"Point", "offset", geom_offset}, {"Point", "add", point_add}, {"Point", "subtract", point_subtract}, {"Point", "normalize", point_normalize},
		{"Point", "clone", geom_clone}, {"Point", "equals", geom_equals}, {"Point", "length", point_length, NULL, true},
		{"Rectangle", "clone", geom_clone}, {"Rectangle", "equals", geom_equals}, {"Rectangle", "offset", geom_offset}, {"Rectangle", "offsetPoint", geom_offset},
		{"Rectangle", "contains", rect_contains}, {"Rectangle", "containsPoint", rect_contains}, {"Rectangle", "containsRectangle", rect_containsRectangle},
		{"Rectangle", "isEmpty", rect_isEmpty}, {"Rectangle", "setEmpty", rect_setEmpty}, {"Rectangle", "inflate", rect_inflate}, {"Rectangle", "inflatePoint", rect_inflate},
		{"Rectangle", "intersects", rect_intersects}, {"Rectangle", "intersection", rect_intersection}, {"Rectangle", "union", rect_union},
		{"Rectangle", "left", rect_get_left, rect_set_left, true}, {"Rectangle", "top", rect_get_top, rect_set_top, true},
		{"Rectangle", "right", rect_get_right, rect_set_right, true}, {"Rectangle", "bottom", rect_get_bottom, rect_set_bottom, true},
		{"Matrix", "clone", geom_clone}, {"Matrix", "translate", geom_offset}, {"Matrix", "identity", matrix_identity}, {"Matrix", "scale", matrix_scale},
		{"Matrix", "rotate", matrix_rotate}, {"Matrix", "concat", matrix_concat}, {"Matrix", "invert", matrix_invert}, {"Matrix", "createBox", matrix_createBox},
		{"Matrix", "createGradientBox", matrix_createGradientBox}, {"Matrix", "transformPoint", matrix_transformPoint},
		{"Matrix", "deltaTransformPoint", matrix_deltaTransformPoint},
		{"ColorTransform", "concat", tint_concat}, {"ColorTransform", "rgb", tint_getRgb, tint_setRgb, true},
		{"Transform", "matrix", transform_matrix, transform_setMatrix, true}, {"Transform", "colorTransform", transform_tint, transform_setTint, true},
		{"Transform", "concatenatedMatrix", transform_whole, NULL, true}};
	for (unsigned i = 0; i < sizeof members / sizeof *members; i++) {
		Any proto = obj_get(obj_get(kinds, members[i].of), "prototype"), fn = make_native(members[i].name, members[i].fn);
		if (members[i].property) {
			Any a[] = {any_str(members[i].name), fn, members[i].set != NULL ? make_native(members[i].name, members[i].set) : ANY_NULL};
			object_addProperty(vm, proto, 3, a);
		} else {
			Dict_set(proto.u.p, any_str(members[i].name), fn);
		}
	}
	avm1_everProperty = ever; /* a movie that makes none of them pays nothing for their properties */
	Any point = Dict_gets(kinds.u.p, "Point");
	obj_set(point, "distance", make_native("distance", point_distance));
	obj_set(point, "interpolate", make_native("interpolate", point_interpolate));
	obj_set(point, "polar", make_native("polar", point_polar));
	flashVm = vm;
	Dict_set(vm->global, any_str("flash"), flash);
	Dict_set(vm->global, any_str("TextFormat"), flash_class(vm, "TextFormat", flash_construct));
}

static void flash_clip_methods(As3Dict *proto)
{
	static const struct { const char *name; Avm1Native fn; } methods[] = {{"setMask", clip_setMask}, {"getSWFVersion", clip_swfVersion}, {"attachBitmap", clip_attachBitmap},
		{"getInstanceAtDepth", clip_at_depth}, {"startDrag", clip_startDrag}, {"stopDrag", clip_stopDrag}, {"beginGradientFill", clip_beginGradientFill},
		{"lineGradientStyle", clip_lineGradientStyle}, {"loadMovie", clip_loadMovie}, {"unloadMovie", clip_unloadMovie}, {"@load", clip_loadNow},
		/* ADAPTATION: no network: what they ask for never comes, and the clip keeps what it has */
		{"loadVariables", host_nothing}, {"getURL", host_nothing}};
	for (unsigned i = 0; i < sizeof methods / sizeof *methods; i++) {
		Dict_set(proto, any_str(methods[i].name), make_native(methods[i].name, methods[i].fn));
	}
}
