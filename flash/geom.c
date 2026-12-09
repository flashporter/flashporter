/* flash.geom.Point / Rectangle / Matrix / ColorTransform methods (the Flash documentation's rules).
 * The objects are the engine's structs (flash.h); the AS3 methods are found by their C names
 * (tools/as2c/model.py derive_builtin_methods: Class_method(Class *self, ...)). */
#include "flash.h"

/* ---- Point ---------------------------------------------------------------------------------- */

Number Point_get_length(const Point *p) { return sqrt(p->x * p->x + p->y * p->y); }
Point *Point_add(const Point *p, const Point *v) { return Point_alloc(p->x + v->x, p->y + v->y); }
Point *Point_subtract(const Point *p, const Point *v) { return Point_alloc(p->x - v->x, p->y - v->y); }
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
	return Point_alloc(pt2->x + (pt1->x - pt2->x) * f, pt2->y + (pt1->y - pt2->y) * f);
}

Point *Point_polar(Number len, Number angle)
{
	return Point_alloc(len * cos(angle), len * sin(angle));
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
		return false;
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

Rectangle *Rectangle_intersection(const Rectangle *r, const Rectangle *s)
{
	if (!Rectangle_intersects(r, s)) {
		return Rectangle_alloc(0, 0, 0, 0);
	}
	Number x0 = fmax(r->x, s->x), y0 = fmax(r->y, s->y);
	Number x1 = fmin(r->x + r->width, s->x + s->width), y1 = fmin(r->y + r->height, s->y + s->height);
	return Rectangle_alloc(x0, y0, x1 - x0, y1 - y0);
}

Rectangle *Rectangle_union(const Rectangle *r, const Rectangle *s)
{
	if (Rectangle_isEmpty(r)) {
		return Rectangle_clone(s);
	}
	if (Rectangle_isEmpty(s)) {
		return Rectangle_clone(r);
	}
	Number x0 = fmin(r->x, s->x), y0 = fmin(r->y, s->y);
	Number x1 = fmax(r->x + r->width, s->x + s->width), y1 = fmax(r->y + r->height, s->y + s->height);
	return Rectangle_alloc(x0, y0, x1 - x0, y1 - y0);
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
	return Point_alloc(m->a * p->x + m->c * p->y + m->tx, m->b * p->x + m->d * p->y + m->ty);
}

Point *Matrix_deltaTransformPoint(const Matrix *m, const Point *p)
{
	return Point_alloc(m->a * p->x + m->c * p->y, m->b * p->x + m->d * p->y);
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
	return ((uint32_t)t->redOffset & 255) << 16 | ((uint32_t)t->greenOffset & 255) << 8 | ((uint32_t)t->blueOffset & 255);
}

/* color = c: the multipliers become 0, the offsets the colour (Flash) */
void ColorTransform_set_color(ColorTransform *t, uint32_t c)
{
	t->redMultiplier = t->greenMultiplier = t->blueMultiplier = 0;
	t->redOffset = (c >> 16) & 255;
	t->greenOffset = (c >> 8) & 255;
	t->blueOffset = c & 255;
}
