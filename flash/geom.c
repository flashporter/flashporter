/* flash.geom.Point / Rectangle / Matrix / ColorTransform methods (the Flash documentation's rules).
 * The objects are the engine's structs (flash.h); the AS3 methods are found by their C names
 * (tools/as2c/model.py derive_builtin_methods: Class_method(Class *self, ...)). */
#include <string.h>
#include "flash.h"
#include "filters.h"

/* ---- Point ---------------------------------------------------------------------------------- */

static Point *kept_point(Point p) { return Point_alloc(p.x, p.y); }

Number Point_get_length(const Point *p) { return sqrt(p->x * p->x + p->y * p->y); }
Point *Point_add(const Point *p, const Point *v) { return kept_point(value_Point_add(p, v)); }
Point *Point_subtract(const Point *p, const Point *v) { return kept_point(value_Point_subtract(p, v)); }
Point *Point_clone(const Point *p) { return Point_alloc(p->x, p->y); }
bool Point_equals(const Point *p, const Point *v) { return v != NULL && p->x == v->x && p->y == v->y; }
void Point_offset(Point *p, Number dx, Number dy) { p->x += dx, p->y += dy; }
void Point_setTo(Point *p, Number x, Number y) { p->x = x, p->y = y; }
void Point_copyFrom(Point *p, const Point *v) { p->x = v->x, p->y = v->y; }

void Point_normalize(Point *p, Number thickness)
{
	Number len = Point_get_length(p);
	if (len == 0) {
		return;
	}
	p->x = p->x * thickness / len;
	p->y = p->y * thickness / len;
}

Number Point_distance(const Point *a, const Point *b)
{
	Number dx = a->x - b->x, dy = a->y - b->y;
	return sqrt(dx * dx + dy * dy);
}

/* f = 1: pt1, f = 0: pt2 (Flash) */
Point *Point_interpolate(const Point *pt1, const Point *pt2, Number f)
{
	return kept_point(value_Point_interpolate(pt1, pt2, f));
}

Point *Point_polar(Number len, Number angle)
{
	return kept_point(value_Point_polar(len, angle));
}

/* ---- Rectangle ------------------------------------------------------------------------------ */

bool Rectangle_isEmpty(const Rectangle *r) { return r->width <= 0 || r->height <= 0; }
void Rectangle_setEmpty(Rectangle *r) { r->x = r->y = r->width = r->height = 0; }
Rectangle *Rectangle_clone(const Rectangle *r) { return Rectangle_alloc(r->x, r->y, r->width, r->height); }
void Rectangle_copyFrom(Rectangle *r, const Rectangle *s) { *r = *s; }
void Rectangle_setTo(Rectangle *r, Number x, Number y, Number w, Number h) { r->x = x, r->y = y, r->width = w, r->height = h; }
void Rectangle_offset(Rectangle *r, Number dx, Number dy) { r->x += dx, r->y += dy; }
void Rectangle_offsetPoint(Rectangle *r, const Point *p) { r->x += p->x, r->y += p->y; }

bool Rectangle_equals(const Rectangle *r, const Rectangle *s)
{
	return s != NULL && r->x == s->x && r->y == s->y && r->width == s->width && r->height == s->height;
}

void Rectangle_inflate(Rectangle *r, Number dx, Number dy)
{
	r->x -= dx, r->width += 2 * dx;
	r->y -= dy, r->height += 2 * dy;
}

void Rectangle_inflatePoint(Rectangle *r, const Point *p) { Rectangle_inflate(r, p->x, p->y); }

bool Rectangle_containsPoint(const Rectangle *r, const Point *p)
{
	return p->x >= r->x && p->x < r->x + r->width && p->y >= r->y && p->y < r->y + r->height;
}

bool Rectangle_containsRect(const Rectangle *r, const Rectangle *s)
{
	if (Rectangle_isEmpty(s)) {
		/* an empty rectangle is a place: inside, and not on the edge (it was never contained; OpenFL's test_containsRect,
		   which Adobe AIR runs as well) */
		return s->x > r->x && s->y > r->y && s->x + s->width < r->x + r->width && s->y + s->height < r->y + r->height;
	}
	return s->x >= r->x && s->y >= r->y && s->x + s->width <= r->x + r->width && s->y + s->height <= r->y + r->height;
}

bool Rectangle_intersects(const Rectangle *r, const Rectangle *s)
{
	if (Rectangle_isEmpty(r) || Rectangle_isEmpty(s)) {
		return false;
	}
	return s->x < r->x + r->width && r->x < s->x + s->width && s->y < r->y + r->height && r->y < s->y + s->height;
}

Rectangle value_Rectangle_intersection(const Rectangle *r, const Rectangle *s)
{
	if (!Rectangle_intersects(r, s)) {
		return Rectangle_new(0, 0, 0, 0);
	}
	Number x0 = fmax(r->x, s->x), y0 = fmax(r->y, s->y);
	Number x1 = fmin(r->x + r->width, s->x + s->width), y1 = fmin(r->y + r->height, s->y + s->height);
	return Rectangle_new(x0, y0, x1 - x0, y1 - y0);
}

Rectangle value_Rectangle_union(const Rectangle *r, const Rectangle *s)
{
	if (Rectangle_isEmpty(r)) {
		return *s;
	}
	if (Rectangle_isEmpty(s)) {
		return *r;
	}
	Number x0 = fmin(r->x, s->x), y0 = fmin(r->y, s->y);
	Number x1 = fmax(r->x + r->width, s->x + s->width), y1 = fmax(r->y + r->height, s->y + s->height);
	return Rectangle_new(x0, y0, x1 - x0, y1 - y0);
}

Rectangle *Rectangle_intersection(const Rectangle *r, const Rectangle *s)
{
	Rectangle v = value_Rectangle_intersection(r, s);
	return Rectangle_clone(&v);
}

Rectangle *Rectangle_union(const Rectangle *r, const Rectangle *s)
{
	Rectangle v = value_Rectangle_union(r, s);
	return Rectangle_clone(&v);
}

/* ---- Matrix --------------------------------------------------------------------------------- */

Matrix *Matrix_clone(const Matrix *m) { Matrix *c = as3_alloc(sizeof *c); *c = *m; return c; }
void Matrix_copyFrom(Matrix *m, const Matrix *s) { *m = *s; }
void Matrix_setTo(Matrix *m, Number a, Number b, Number c, Number d, Number tx, Number ty) { *m = (Matrix){a, b, c, d, tx, ty}; }

void Matrix_invert(Matrix *m)
{
	Number det = m->a * m->d - m->b * m->c;
	if (det == 0) {
		*m = (Matrix){0, 0, 0, 0, -m->tx, -m->ty};
		return;
	}
	Matrix r = {m->d / det, -m->b / det, -m->c / det, m->a / det, 0, 0};
	r.tx = -(r.a * m->tx + r.c * m->ty);
	r.ty = -(r.b * m->tx + r.d * m->ty);
	*m = r;
}

Point *Matrix_transformPoint(const Matrix *m, const Point *p)
{
	return kept_point(value_Matrix_transformPoint(m, p));
}

Point *Matrix_deltaTransformPoint(const Matrix *m, const Point *p)
{
	return kept_point(value_Matrix_deltaTransformPoint(m, p));
}

/* The rows (a c tx), (b d ty), (0 0 1) and columns (a b 0), (c d 0), (tx ty 1) of a Matrix from and to a Vector3D's x, y, z:
   Flash Player 11, after OpenFL's Matrix.hx (MIT, docs/OPENFL_LICENSE.txt). w stays, the last row cannot be written, a line above 2
   does nothing (Flash Player 32) */
static bool matrix_line_ok(uint32_t line, Any v)
{
	if (any_is_null(v)) {
		as3_throw(as3_make_error("TypeError", "Error #2007: Parameter vector3D must be non-null.", 2007));
		return false;
	}
	return line <= 2;
}

static void matrix_line_out(Any v, Number x, Number y, Number z)
{
	dyn_set(v, "x", any_num(x));
	dyn_set(v, "y", any_num(y));
	dyn_set(v, "z", any_num(z));
}

void Matrix_copyRowTo(const Matrix *m, uint32_t row, Any vector3D)
{
	if (!matrix_line_ok(row, vector3D)) {
		return;
	}
	if (row == 0) {
		matrix_line_out(vector3D, m->a, m->c, m->tx);
	} else if (row == 1) {
		matrix_line_out(vector3D, m->b, m->d, m->ty);
	} else {
		matrix_line_out(vector3D, 0, 0, 1);
	}
}

void Matrix_copyRowFrom(Matrix *m, uint32_t row, Any vector3D)
{
	if (!matrix_line_ok(row, vector3D) || row == 2) {
		return;
	}
	Number x = any_to_num(dyn_get(vector3D, "x")), y = any_to_num(dyn_get(vector3D, "y")), z = any_to_num(dyn_get(vector3D, "z"));
	if (row == 0) {
		m->a = x, m->c = y, m->tx = z;
	} else {
		m->b = x, m->d = y, m->ty = z;
	}
}

void Matrix_copyColumnTo(const Matrix *m, uint32_t column, Any vector3D)
{
	if (!matrix_line_ok(column, vector3D)) {
		return;
	}
	if (column == 0) {
		matrix_line_out(vector3D, m->a, m->b, 0);
	} else if (column == 1) {
		matrix_line_out(vector3D, m->c, m->d, 0);
	} else {
		matrix_line_out(vector3D, m->tx, m->ty, 1);
	}
}

/* (Flash's own mistake: it writes the ROW of that number, played in Flash Player 32: 70 80 90 into column 0 are a, c and tx) */
void Matrix_copyColumnFrom(Matrix *m, uint32_t column, Any vector3D)
{
	Matrix_copyRowFrom(m, column, vector3D);
}

/* scale, then rotate, then move (Flash) */
void Matrix_createBox(Matrix *m, Number scaleX, Number scaleY, Number rotation, Number tx, Number ty)
{
	Number c = cos(rotation), s = sin(rotation);
	*m = (Matrix){scaleX * c, scaleY * s, -scaleX * s, scaleY * c, tx, ty};
}

/* ---- ColorTransform ------------------------------------------------------------------------- */

/* the second transform applied after this one, as one */
void ColorTransform_concat(ColorTransform *t, const ColorTransform *s)
{
	t->redOffset += s->redOffset * t->redMultiplier;
	t->greenOffset += s->greenOffset * t->greenMultiplier;
	t->blueOffset += s->blueOffset * t->blueMultiplier;
	t->alphaOffset += s->alphaOffset * t->alphaMultiplier;
	t->redMultiplier *= s->redMultiplier;
	t->greenMultiplier *= s->greenMultiplier;
	t->blueMultiplier *= s->blueMultiplier;
	t->alphaMultiplier *= s->alphaMultiplier;
}

uint32_t ColorTransform_get_color(const ColorTransform *t)
{
	/* the offsets as whole numbers, not cut to 8 bits: one below 0 reaches into the bits above it, as in Flash (OpenFL's
	   test_color, which Adobe AIR runs as well: offsets -255, 5, 255 are 0xFF0105FF) */
	return AS3_UINT(t->redOffset) << 16 | AS3_UINT(t->greenOffset) << 8 |
		AS3_UINT(t->blueOffset);
}

/* color = c: the multipliers become 0, the offsets the colour (Flash) */
void ColorTransform_set_color(ColorTransform *t, uint32_t c)
{
	t->redMultiplier = t->greenMultiplier = t->blueMultiplier = 0;
	t->redOffset = (c >> 16) & 255;
	t->greenOffset = (c >> 8) & 255;
	t->blueOffset = c & 255;
}

/* ---- the methods of a Point / Rectangle held as an untyped value (as3rt.c dyn_callv) */

static Number geom_num(int argc, const Any *argv, int i)
{
	return i < argc ? any_to_num(argv[i]) : 0;
}

/* a Point or a Rectangle argument; null, or another kind of value: TypeError #1009, as reading its x is in Flash */
static const void *geom_arg(int argc, const Any *argv, int i, int tag)
{
	const void *p = i < argc && argv[i].tag == tag ? argv[i].u.p : NULL;
	return AS3_NN(const void *, p);
}

static bool point_call(Point *p, const char *name, int argc, const Any *argv, Any *out)
{
	*out = ANY_UNDEF;
	if (strcmp(name, "clone") == 0) {
		*out = any_point(Point_clone(p));
	} else if (strcmp(name, "add") == 0) {
		*out = any_point(Point_add(p, geom_arg(argc, argv, 0, ANY_T_POINT)));
	} else if (strcmp(name, "subtract") == 0) {
		*out = any_point(Point_subtract(p, geom_arg(argc, argv, 0, ANY_T_POINT)));
	} else if (strcmp(name, "equals") == 0) {
		*out = any_bool(Point_equals(p, geom_arg(argc, argv, 0, ANY_T_POINT)));
	} else if (strcmp(name, "offset") == 0) {
		Point_offset(p, geom_num(argc, argv, 0), geom_num(argc, argv, 1));
	} else if (strcmp(name, "setTo") == 0) {
		Point_setTo(p, geom_num(argc, argv, 0), geom_num(argc, argv, 1));
	} else if (strcmp(name, "copyFrom") == 0) {
		Point_copyFrom(p, geom_arg(argc, argv, 0, ANY_T_POINT));
	} else if (strcmp(name, "normalize") == 0) {
		Point_normalize(p, geom_num(argc, argv, 0));
	} else {
		return false;
	}
	return true;
}

static bool rectangle_call(Rectangle *r, const char *name, int argc, const Any *argv, Any *out)
{
	*out = ANY_UNDEF;
	if (strcmp(name, "clone") == 0) {
		*out = any_rect(Rectangle_clone(r));
	} else if (strcmp(name, "isEmpty") == 0) {
		*out = any_bool(Rectangle_isEmpty(r));
	} else if (strcmp(name, "contains") == 0) {
		*out = any_bool(Rectangle_contains(r, geom_num(argc, argv, 0), geom_num(argc, argv, 1)));
	} else if (strcmp(name, "containsPoint") == 0) {
		*out = any_bool(Rectangle_containsPoint(r, geom_arg(argc, argv, 0, ANY_T_POINT)));
	} else if (strcmp(name, "containsRect") == 0) {
		*out = any_bool(Rectangle_containsRect(r, geom_arg(argc, argv, 0, ANY_T_RECT)));
	} else if (strcmp(name, "intersects") == 0) {
		*out = any_bool(Rectangle_intersects(r, geom_arg(argc, argv, 0, ANY_T_RECT)));
	} else if (strcmp(name, "intersection") == 0) {
		*out = any_rect(Rectangle_intersection(r, geom_arg(argc, argv, 0, ANY_T_RECT)));
	} else if (strcmp(name, "union") == 0) {
		*out = any_rect(Rectangle_union(r, geom_arg(argc, argv, 0, ANY_T_RECT)));
	} else if (strcmp(name, "equals") == 0) {
		*out = any_bool(Rectangle_equals(r, geom_arg(argc, argv, 0, ANY_T_RECT)));
	} else if (strcmp(name, "offset") == 0) {
		Rectangle_offset(r, geom_num(argc, argv, 0), geom_num(argc, argv, 1));
	} else if (strcmp(name, "offsetPoint") == 0) {
		Rectangle_offsetPoint(r, geom_arg(argc, argv, 0, ANY_T_POINT));
	} else if (strcmp(name, "inflate") == 0) {
		Rectangle_inflate(r, geom_num(argc, argv, 0), geom_num(argc, argv, 1));
	} else if (strcmp(name, "inflatePoint") == 0) {
		Rectangle_inflatePoint(r, geom_arg(argc, argv, 0, ANY_T_POINT));
	} else if (strcmp(name, "copyFrom") == 0) {
		Rectangle_copyFrom(r, geom_arg(argc, argv, 0, ANY_T_RECT));
	} else if (strcmp(name, "setTo") == 0) {
		Rectangle_setTo(r, geom_num(argc, argv, 0), geom_num(argc, argv, 1), geom_num(argc, argv, 2), geom_num(argc, argv, 3));
	} else if (strcmp(name, "setEmpty") == 0) {
		Rectangle_setEmpty(r);
	} else {
		return false;
	}
	return true;
}

static bool matrix_call(Matrix *m, const char *name, int argc, const Any *argv, Any *out)
{
	Number n[6];
	for (int i = 0; i < 6; i++) {
		n[i] = geom_num(argc, argv, i);
	}
	*out = ANY_UNDEF;
	if (strcmp(name, "clone") == 0) {
		*out = any_matrix(Matrix_clone(m));
	} else if (strcmp(name, "toString") == 0) {
		*out = any_str(Matrix_toString(m));
	} else if (strcmp(name, "identity") == 0) {
		Matrix_identity(m);
	} else if (strcmp(name, "translate") == 0) {
		Matrix_translate(m, n[0], n[1]);
	} else if (strcmp(name, "scale") == 0) {
		Matrix_scale(m, n[0], n[1]);
	} else if (strcmp(name, "rotate") == 0) {
		Matrix_rotate(m, n[0]);
	} else if (strcmp(name, "concat") == 0) {
		Matrix_concat(m, geom_arg(argc, argv, 0, ANY_T_MATRIX));
	} else if (strcmp(name, "copyFrom") == 0) {
		Matrix_copyFrom(m, geom_arg(argc, argv, 0, ANY_T_MATRIX));
	} else if (strcmp(name, "setTo") == 0) {
		Matrix_setTo(m, n[0], n[1], n[2], n[3], n[4], n[5]);
	} else if (strcmp(name, "invert") == 0) {
		Matrix_invert(m);
	} else if (strcmp(name, "transformPoint") == 0) {
		*out = any_point(Matrix_transformPoint(m, geom_arg(argc, argv, 0, ANY_T_POINT)));
	} else if (strcmp(name, "deltaTransformPoint") == 0) {
		*out = any_point(Matrix_deltaTransformPoint(m, geom_arg(argc, argv, 0, ANY_T_POINT)));
	} else if (strcmp(name, "createBox") == 0) {
		Matrix_createBox(m, n[0], n[1], n[2], n[3], n[4]);
	} else if (strcmp(name, "createGradientBox") == 0) {
		Matrix_createGradientBox(m, n[0], n[1], n[2], n[3], n[4]);
	} else {
		return false;
	}
	return true;
}

static bool color_call(ColorTransform *t, const char *name, int argc, const Any *argv, Any *out)
{
	*out = ANY_UNDEF;
	if (strcmp(name, "get color") == 0) {
		*out = any_num(ColorTransform_get_color(t));
	} else if (strcmp(name, "set color") == 0) {
		ColorTransform_set_color(t, AS3_UINT(geom_num(argc, argv, 0)));
	} else if (strcmp(name, "concat") == 0) {
		ColorTransform_concat(t, geom_arg(argc, argv, 0, ANY_T_COLOR));
	} else if (strcmp(name, "toString") == 0) {
		*out = any_str(ColorTransform_toString(t));
	} else {
		return false;
	}
	return true;
}

bool As3_geomCall(Any object, const char *name, int argc, const Any *argv, Any *out)
{
	if (object.u.p == NULL) {
		return false;
	}
	switch (object.tag) {
	case ANY_T_POINT: return point_call(object.u.p, name, argc, argv, out);
	case ANY_T_RECT: return rectangle_call(object.u.p, name, argc, argv, out);
	case ANY_T_MATRIX: return matrix_call(object.u.p, name, argc, argv, out);
	case ANY_T_COLOR: return color_call(object.u.p, name, argc, argv, out);
	default: return false;
	}
}

/* ---- objects of the classes that extend these ---------------------------------------------- */

static void *struct_inside(Any value, const As3Class *klass)
{
	void *p = any_to_obj(value);
	if (value.tag == ANY_T_OBJ && p != NULL && as3_is(p, klass)) {
		return (char *)p + offsetof(PointObject, x); /* after the class, in all of them alike */
	}
	return p;
}

void *any_to_Point(Any value)
{
	return struct_inside(value, &Point_class);
}

void *any_to_Rectangle(Any value)
{
	return struct_inside(value, &Rectangle_class);
}

void *any_to_ColorTransform(Any value)
{
	return struct_inside(value, &ColorTransform_class);
}

/* `value as Point`: known by the value's tag, or an object of a class that extends it */
static void *struct_as(Any value, int tag, const As3Class *klass)
{
	if (value.tag == tag) {
		return value.u.p;
	}
	return value.tag == ANY_T_OBJ && value.u.p != NULL && as3_is(value.u.p, klass) ? struct_inside(value, klass) : NULL;
}

void *any_as_Point(Any value)
{
	return struct_as(value, ANY_T_POINT, &Point_class);
}

void *any_as_Rectangle(Any value)
{
	return struct_as(value, ANY_T_RECT, &Rectangle_class);
}

void *any_as_Matrix(Any value)
{
	return struct_as(value, ANY_T_MATRIX, &Matrix_class);
}

void *any_as_ColorTransform(Any value)
{
	return struct_as(value, ANY_T_COLOR, &ColorTransform_class);
}
