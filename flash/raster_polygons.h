/* ANY POLYGON ON THE GPU (part of flash/raster.c, included there once; test @gfx_polygons).

   A Graphics whose shape is no rectangle was painted by the CPU into a layer, uploaded and shown: a hill of 550x400 filled with a
   repeating picture was 74 ms of every frame (Shopping Cart Hero 3, Azahar, 2026-12-23), again and again as the view moved. Here
   the polygon is cut into trapezoids with level upper and lower edges, and each is two triangles for the GPU (flash/gpu.h
   GpuTriangle), as a 3D scene's faces are. The trapezoids are made in the target's own pixels: two that meet along a level line
   meet at the same y exactly, so no pixel is missing between them.

   - one colour, also a translucent one: a small white picture, tinted
   - a bitmap that repeats: the trapezoid is cut at the picture's edges, a piece for each time it is there
   - a linear gradient: a strip of 256 colours (the CPU's ramp); beyond its ends one colour
   - a radial one: a quarter of its circle as a picture, for the four quarters; around it one colour
   - an opaque line: a rectangle for each segment, an octagon at the corners of a thick one
   - a translucent line, or one painted with a gradient or a picture: its outline, filled once (poly_outline)
   Not taken (the answer is false and nothing is drawn; runtime.log and the PC say why, Gpu_shapesLeft): colour offsets over a
   bitmap, more triangles than `most`. */

#define POLY_POINTS 4096 /* numbers of one path (2048 corners) */
#define POLY_EDGES 800   /* those that the target's rows see, without the ones to its right */
#define POLY_OPEN 200
#define POLY_CORNERS 16

typedef struct PolyPiece {
	GpuTriangle t;
	Number mul[4];
} PolyPiece;

typedef struct PolyEdge {
	Number x0, y0, y1, slope; /* y0 < y1; x at y: x0 + (y - y0) * slope */
} PolyEdge;

typedef struct PolyFill {
	int kind;
	const BitmapData *src;
	Number to[6];  /* target pixel -> src pixel */
	Number m[6];   /* src pixel -> target pixel */
	Number mul[4]; /* the tint */
	bool repeat;
	uint32_t first, last; /* a gradient: the colours beyond its ends */
} PolyFill;

static PolyPiece *polyScene; /* kept: grown to the largest drawing */
static uint32_t polyRoom, polyMade, polyMost;
static BitmapData *polyTarget;
static BitmapData *polyWhite;                     /* roots: drawn from for as long as the program runs */
static BitmapData *polyRamps[2][RAMPS_KEPT];      /* the pictures of rampsKept[i], a strip and a quarter circle ... */
static uint32_t polyRampOf[2][RAMPS_KEPT];        /* ... as it was then (RampKept.made) */
#define POLY_DISC 128 /* pixels of the quarter's side */
uint32_t Gpu_shapesLeft[POLY_WHYS]; /* gpu.h */
static int polyWhy;

static inline Number edge_x(const PolyEdge *e, Number y)
{
	return e->x0 + (y - e->y0) * e->slope;
}

/* the part of p[0..n) where A x + B y + C >= 0. Corners that stay keep their numbers bit by bit */
static int poly_half(float (*p)[2], int n, float (*out)[2], double A, double B, double C)
{
	int m = 0;
	for (int i = 0; i < n && m < POLY_CORNERS - 1; i++) {
		const float *a = p[i], *b = p[(i + 1) % n];
		double da = A * a[0] + B * a[1] + C, db = A * b[0] + B * b[1] + C;
		if (da >= 0) {
			out[m][0] = a[0], out[m][1] = a[1], m++;
		}
		if ((da >= 0) != (db >= 0)) {
			double t = da / (da - db);
			out[m][0] = (float)(a[0] + (b[0] - a[0]) * t);
			out[m][1] = a[1] == b[1] ? a[1] : (float)(a[1] + (b[1] - a[1]) * t);
			m++;
		}
	}
	return m;
}

/* a convex polygon of the target, all of it inside the picture: a fan of triangles */
static bool poly_fan(float (*p)[2], int n, const BitmapData *src, const Number m[6], const Number mul[4])
{
	for (int k = 1; k + 1 < n; k++) {
		const float *a = p[0], *b = p[k], *c = p[k + 1];
		if (fabsf((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])) < 1e-3f) {
			continue; /* no area */
		}
		if (polyMade >= polyMost) {
			polyWhy = POLY_MANY;
			return false;
		}
		if (polyMade == polyRoom) {
			uint32_t more = polyRoom == 0 ? 128 : polyRoom * 2;
			PolyPiece *grown = realloc(polyScene, more * sizeof *grown);
			if (grown == NULL) {
				return false;
			}
			polyScene = grown, polyRoom = more;
		}
		PolyPiece *piece = &polyScene[polyMade];
		const Number v[6] = {a[0], a[1], b[0], b[1], c[0], c[1]};
		if (!Gpu_triangleAsk(polyTarget, src, v, m, true, &piece->t)) {
			polyWhy = POLY_PICTURE;
			return false;
		}
		piece->t.inside = true; /* cut here: cut again it would leave its neighbour's edge by a hair */
		memcpy(piece->mul, mul, sizeof piece->mul);
		polyMade++;
	}
	return true;
}

/* the tint of one colour, and the picture it is given to. The left column is another white: a picture of one colour in every row
   is kept as a strip, which a triangle cannot be drawn from (platform/3ds/gpu.c narrow). The target lies in its middle */
static bool poly_white(uint32_t color, Number m[6], Number mul[4])
{
	if (polyWhite == NULL) {
		polyWhite = BitmapData_new(8, 8, false, 0xFFFFFF);
		for (int y = 0; polyWhite != NULL && y < 8; y++) {
			BitmapData_setPixel32(polyWhite, 0, y, 0xFFFEFEFEu);
		}
		if (polyWhite == NULL) {
			return false;
		}
	}
	m[0] = polyTarget->width / 4.0, m[1] = m[2] = 0, m[3] = polyTarget->height / 4.0, m[4] = -2 * m[0], m[5] = -2 * m[3];
	mul[0] = ((color >> 16) & 255) / 255.0, mul[1] = ((color >> 8) & 255) / 255.0, mul[2] = (color & 255) / 255.0, mul[3] = (color >> 24) / 255.0;
	return true;
}

static bool poly_colour(float (*p)[2], int n, uint32_t color)
{
	Number m[6], mul[4];
	return (color >> 24) == 0 || n < 3 || (poly_white(color, m, mul) && poly_fan(p, n, polyWhite, m, mul));
}

/* a convex polygon inside the target (or a little beyond it) with the path's fill */
static bool poly_paint(float (*p)[2], int n, const PolyFill *f)
{
	if (n < 3) {
		return true;
	}
	if (f->kind == FILL_SOLID) {
		return poly_fan(p, n, f->src, f->m, f->mul);
	}
	const Number *to = f->to;
	float cut[2][POLY_CORNERS][2], row[2][POLY_CORNERS][2];
	double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
	for (int i = 0; i < n; i++) {
		for (int a = 0; a < 2; a++) {
			double u = to[a] * p[i][0] + to[a + 2] * p[i][1] + to[a + 4];
			lo[a] = u < lo[a] ? u : lo[a], hi[a] = u > hi[a] ? u : hi[a];
		}
	}
	if (f->kind == FILL_RADIAL) {
		/* a quarter of the circle at a time: across and down from the middle, and what lies beyond the picture */
		for (int q = 0; q < 4; q++) {
			const double sx = q & 1 ? -1 : 1, sy = q & 2 ? -1 : 1, R = POLY_DISC;
			const double U[3] = {sx * to[0], sx * to[2], sx * to[4]}, V[3] = {sy * to[1], sy * to[3], sy * to[5]};
			int k = poly_half(p, n, cut[0], U[0], U[1], U[2]);
			k = poly_half(cut[0], k, cut[1], V[0], V[1], V[2]);
			if (k < 3) {
				continue;
			}
			int far = poly_half(cut[1], k, row[0], U[0], U[1], U[2] - R);
			if (!poly_colour(row[0], far, f->last)) {
				return false;
			}
			k = poly_half(cut[1], k, cut[0], -U[0], -U[1], R - U[2]);
			far = poly_half(cut[0], k, row[0], V[0], V[1], V[2] - R);
			if (!poly_colour(row[0], far, f->last)) {
				return false;
			}
			k = poly_half(cut[0], k, cut[1], -V[0], -V[1], R - V[2]);
			const Number quarter[6] = {U[0], V[0], U[1], V[1], U[2], V[2]};
			Number m[6];
			invert(quarter, m);
			if (!poly_fan(cut[1], k, f->src, m, f->mul)) {
				return false;
			}
		}
		return true;
	}
	if (f->kind == FILL_LINEAR) {
		/* before the first colour, between, after the last one */
		if (lo[0] < 0.5) {
			int k = poly_half(p, n, cut[0], -to[0], -to[2], 0.5 - to[4]);
			if (!poly_colour(cut[0], k, f->first)) {
				return false;
			}
		}
		if (hi[0] > 255.5) {
			int k = poly_half(p, n, cut[0], to[0], to[2], to[4] - 255.5);
			if (!poly_colour(cut[0], k, f->last)) {
				return false;
			}
		}
		if (hi[0] <= 0.5 || lo[0] >= 255.5) {
			return true;
		}
		int k = poly_half(p, n, cut[0], to[0], to[2], to[4] - 0.5);
		k = poly_half(cut[0], k, cut[1], -to[0], -to[2], 255.5 - to[4]);
		return poly_fan(cut[1], k, f->src, f->m, f->mul);
	}
	const double w = f->src->width, h = f->src->height, near = 0.01; /* of a pixel: a corner that far beyond an edge is on it */
	double u0 = floor((lo[0] + near) / w), u1 = ceil((hi[0] - near) / w), v0 = floor((lo[1] + near) / h), v1 = ceil((hi[1] - near) / h);
	if (!f->repeat) {
		u0 = u0 < 0 ? 0 : u0, v0 = v0 < 0 ? 0 : v0, u1 = u1 > 1 ? 1 : u1, v1 = v1 > 1 ? 1 : v1;
	}
	if (u1 <= u0 || v1 <= v0) {
		return true;
	}
	if (!((u1 - u0) * (v1 - v0) <= (double)polyMost)) {
		return false; /* a tiny pattern: a layer is cheaper */
	}
	for (double u = u0; u < u1; u++) {
		int k = poly_half(p, n, cut[0], to[0], to[2], to[4] - u * w);
		k = poly_half(cut[0], k, cut[1], -to[0], -to[2], (u + 1) * w - to[4]);
		for (double v = v0; k >= 3 && v < v1; v++) {
			int r = poly_half(cut[1], k, row[0], to[1], to[3], to[5] - v * h);
			r = poly_half(row[0], r, row[1], -to[1], -to[3], (v + 1) * h - to[5]);
			Number m[6] = {f->m[0], f->m[1], f->m[2], f->m[3], f->m[4] + f->m[0] * u * w + f->m[2] * v * h, f->m[5] + f->m[1] * u * w + f->m[3] * v * h};
			if (r >= 3 && !poly_fan(row[1], r, f->src, m, f->mul)) {
				return false;
			}
		}
	}
	return true;
}

/* between two edges from y0 down to y1 */
static bool poly_trapezoid(const PolyEdge *l, const PolyEdge *r, Number y0, Number y1, const PolyFill *f)
{
	const float a = (float)y0, b = (float)y1, W = (float)polyTarget->width;
	if (!(b > a)) {
		return true;
	}
	float p[POLY_CORNERS][2] = {{(float)edge_x(l, y0), a}, {(float)edge_x(r, y0), a}, {(float)edge_x(r, y1), b}, {(float)edge_x(l, y1), b}};
	float cut[2][POLY_CORNERS][2];
	if ((p[0][0] >= W && p[3][0] >= W) || (p[1][0] <= 0 && p[2][0] <= 0)) {
		return true;
	}
	if (p[0][0] >= 0 && p[3][0] >= 0 && p[1][0] <= W && p[2][0] <= W) {
		return poly_paint(p, 4, f);
	}
	int n = poly_half(p, 4, cut[0], 1, 0, 0);
	n = poly_half(cut[0], n, cut[1], -1, 0, W);
	return poly_paint(cut[1], n, f);
}

/* pts: the path in target pixels (NaN between two parts of it), filled where a line crosses it an odd number of times, or
   nonZero: where it goes round more often one way than the other */
static bool poly_sweep(const Number *pts, uint32_t count, const PolyFill *f, bool nonZero)
{
	static AS3_PLAIN int8_t way[POLY_EDGES]; /* 1: the path goes down along it, -1: up */
	static AS3_PLAIN PolyEdge edge[POLY_EDGES];
	static AS3_PLAIN Number ys[POLY_EDGES * 2 + 2];
	static int16_t by[POLY_EDGES], active[POLY_EDGES]; /* edges by their upper end; those the slab has, left to right */
	static AS3_PLAIN struct { int16_t l, r; Number y; bool on; } open[POLY_OPEN];
	const Number W = polyTarget->width, H = polyTarget->height, flat = 1e-6;
	int edges = 0, levels = 0;
	for (uint32_t s = 0; s < count;) {
		uint32_t e = s;
		while (e < count && !isnan(pts[e])) {
			e += 2;
		}
		for (uint32_t k = s; k < e; k += 2) {
			uint32_t j = k + 2 < e ? k + 2 : s;
			Number ax = pts[k], ay = pts[k + 1], bx = pts[j], by1 = pts[j + 1];
			if (!isfinite(ax) || !isfinite(ay) || !isfinite(bx) || !isfinite(by1) || fabs(ax) > 1e6 || fabs(ay) > 1e6) {
				return false;
			}
			if (fabs(ay - by1) <= flat || (ay <= 0 && by1 <= 0) || (ay >= H && by1 >= H)) {
				continue;
			}
			if (ax >= W && bx >= W) {
				continue; /* to the right: a span that is still open there ends at the target's edge */
			}
			if (edges == POLY_EDGES - 1) {
				polyWhy = POLY_MANY;
				return false;
			}
			bool down = ay < by1;
			Number x0 = down ? ax : bx, y0 = down ? ay : by1, x1 = down ? bx : ax, y1 = down ? by1 : ay;
			way[edges] = down ? 1 : -1;
			edge[edges++] = (PolyEdge){x0, y0, y1, (x1 - x0) / (y1 - y0)};
			ys[levels++] = y0 < 0 ? 0 : y0, ys[levels++] = y1 > H ? H : y1;
		}
		s = e + 2;
	}
	if (edges == 0) {
		return true;
	}
	qsort(ys, (size_t)levels, sizeof *ys, by_number);
	for (int i = 0; i < edges; i++) { /* (few: an insertion sort) */
		int k = i;
		while (k > 0 && edge[by[k - 1]].y0 > edge[i].y0) {
			by[k] = by[k - 1], k--;
		}
		by[k] = (int16_t)i;
	}
	const int16_t wall = POLY_EDGES - 1; /* right of everything: cut at the target's edge with the rest */
	edge[wall] = (PolyEdge){4e6, 0, H, 0};
	int next = 0, n = 0, opened = 0, splits = 0;
	Number y = ys[0];
	for (int level = 0; level < levels;) {
		if (ys[level] <= y + flat) {
			level++;
			continue;
		}
		Number yb = ys[level];
		/* the edges of the slab y .. yb */
		int kept = 0;
		for (int i = 0; i < n; i++) {
			if (edge[active[i]].y1 > y + flat) {
				active[kept++] = active[i];
			}
		}
		n = kept;
		while (next < edges && edge[by[next]].y0 <= y + flat) {
			if (edge[by[next]].y1 > y + flat) {
				active[n++] = by[next];
			}
			next++;
		}
		/* from left to right in the slab's middle. Two that cross inside the slab: it ends there first, and what lies beside each
		   other in the shorter one is another question again (asked once, a line that crosses itself had holes) */
		for (bool again = true; again;) {
			const Number mid = (y + yb) / 2;
			for (int i = 1; i < n; i++) {
				int16_t e = active[i];
				Number x = edge_x(&edge[e], mid);
				int k = i;
				while (k > 0 && edge_x(&edge[active[k - 1]], mid) > x) {
					active[k] = active[k - 1], k--;
				}
				active[k] = e;
			}
			again = false;
			for (int i = 0; i + 1 < n; i++) {
				const PolyEdge *a = &edge[active[i]], *b = &edge[active[i + 1]];
				Number top = edge_x(b, y) - edge_x(a, y), low = edge_x(b, yb) - edge_x(a, yb);
				if (top < -0.02 || low < -0.02) {
					Number at = y + (yb - y) * (top / (top - low));
					if (at > y + 0.001 && at < yb - 0.001) {
						yb = at, again = true;
					}
				}
			}
			if (again && ++splits > 400) {
				polyWhy = POLY_MANY;
				return false;
			}
		}
		/* the spans that go on between the same two edges grow; the others end here */
		for (int i = 0; i < opened; i++) {
			open[i].on = false;
		}
		int was = opened, round = 0;
		int16_t from = wall;
		for (int i = 0; i < n; i++) {
			const bool out = round == 0;
			round = nonZero ? round + way[active[i]] : !round;
			if (out) {
				from = active[i];
			}
			if (round != 0 && i + 1 < n) {
				continue; /* (still inside) */
			}
			const int16_t to = round == 0 ? active[i] : wall;
			int k = 0;
			while (k < was && (open[k].l != from || open[k].r != to)) {
				k++;
			}
			if (k < was) {
				open[k].on = true;
				continue;
			}
			if (opened == POLY_OPEN) {
				return false;
			}
			open[opened].l = from, open[opened].r = to, open[opened].y = y, open[opened].on = true, opened++;
		}
		int left = 0;
		for (int i = 0; i < opened; i++) {
			if (open[i].on) {
				open[left++] = open[i];
			} else if (!poly_trapezoid(&edge[open[i].l], &edge[open[i].r], open[i].y, y, f)) {
				return false;
			}
		}
		opened = left;
		y = yb;
	}
	for (int i = 0; i < opened; i++) {
		if (!poly_trapezoid(&edge[open[i].l], &edge[open[i].r], open[i].y, y, f)) {
			return false;
		}
	}
	return true;
}

/* a convex polygon anywhere: cut to the target first */
static bool poly_line_part(float (*p)[2], int n, const PolyFill *f)
{
	const float W = (float)polyTarget->width, H = (float)polyTarget->height;
	bool in = true, out[4] = {true, true, true, true};
	for (int i = 0; i < n; i++) {
		in = in && p[i][0] >= 0 && p[i][0] <= W && p[i][1] >= 0 && p[i][1] <= H;
		out[0] = out[0] && p[i][0] <= 0, out[1] = out[1] && p[i][0] >= W, out[2] = out[2] && p[i][1] <= 0, out[3] = out[3] && p[i][1] >= H;
	}
	if (out[0] || out[1] || out[2] || out[3]) {
		return true;
	}
	if (in) {
		return poly_fan(p, n, f->src, f->m, f->mul);
	}
	float cut[2][POLY_CORNERS][2];
	n = poly_half(p, n, cut[0], 1, 0, 0);
	n = poly_half(cut[0], n, cut[1], -1, 0, W);
	n = poly_half(cut[1], n, cut[0], 0, 1, 0);
	n = poly_half(cut[0], n, cut[1], 0, -1, H);
	return poly_fan(cut[1], n, f->src, f->m, f->mul);
}

/* an opaque line along pts, w pixels wide. ADAPTATION: Flash joins and ends its lines round; here an octagon does, and only at
   the corners of a line of 3 pixels or more that turns */
static bool poly_stroke(const Number *pts, uint32_t count, Number w, const PolyFill *f)
{
	const float half = (float)(w / 2);
	bool before = false;
	float bx = 0, by = 0; /* the way of the segment before */
	for (uint32_t i = 0; i + 3 < count; i += 2) {
		if (isnan(pts[i]) || isnan(pts[i + 2])) {
			before = false;
			continue;
		}
		for (int k = 0; k < 4; k++) {
			if (!isfinite(pts[i + k]) || fabs(pts[i + k]) > 1e6) {
				return false;
			}
		}
		float x0 = (float)pts[i], y0 = (float)pts[i + 1], x1 = (float)pts[i + 2], y1 = (float)pts[i + 3];
		float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
		if (len < 1e-3f) {
			continue;
		}
		dx /= len, dy /= len;
		bool last = i + 5 >= count || isnan(pts[i + 4]);
		float back = before ? 0 : half, on = last ? half : 0; /* the ends reach on by half the width */
		float sx = x0 - dx * back, sy = y0 - dy * back, ex = x1 + dx * on, ey = y1 + dy * on, nx = -dy * half, ny = dx * half;
		float quad[POLY_CORNERS][2] = {{sx + nx, sy + ny}, {ex + nx, ey + ny}, {ex - nx, ey - ny}, {sx - nx, sy - ny}};
		if (!poly_line_part(quad, 4, f)) {
			return false;
		}
		if (before && w >= 3 && bx * dx + by * dy < 0.97f) {
			static const float ring[8][2] = {{1, 0.4142f}, {0.4142f, 1}, {-0.4142f, 1}, {-1, 0.4142f}, {-1, -0.4142f}, {-0.4142f, -1}, {0.4142f, -1}, {1, -0.4142f}};
			float joint[POLY_CORNERS][2];
			for (int k = 0; k < 8; k++) {
				joint[k][0] = x0 + ring[k][0] * half * 0.96f, joint[k][1] = y0 + ring[k][1] * half * 0.96f;
			}
			if (!poly_line_part(joint, 8, f)) {
				return false;
			}
		}
		before = true, bx = dx, by = dy;
	}
	return true;
}

/* THE OUTLINE OF A LINE: a line whose pixels may be painted once only (translucent, or a picture with clear parts) cannot be a
   rectangle for each segment, they lie on each other at every corner. Its two sides and its ends are one path, filled by the
   non-zero rule: along one side, round the end, back along the other. The sides' corners are those of NanoVG's stroke
   (nvg__calculateJoins, nvg__roundJoin: Mikko Mononen, zlib licence; read in lieff/lvg), written anew: at the outer side of a bend
   the point where the two sides meet, or an arc for a sharp one; at the inner side their meeting point when both segments are
   long enough to reach it. DIFFERENT from NanoVG: where they are not, the outline goes through the line's own middle point, so
   that no piece of it turns the other way round and would be taken away from the line.
   out: the outline, a NaN pair behind each part. Returns its numbers, -1: more than there is room for */
static int poly_outline(const Number *pts, uint32_t count, Number w, Number *out, int room)
{
	const Number half = w / 2, cut = half * 0.41421356; /* a cap is half an octagon, as the CPU's (Graphics.paintStroke) */
	const Number arc = 2 * acos(half / (half + 0.25));  /* the step of a round corner: a quarter of a pixel off the circle */
	int made = 0;
	for (uint32_t s = 0, e; s < count; s = e + 2) {
		for (e = s; e < count && !isnan(pts[e]); e += 2) {
			if (!isfinite(pts[e]) || !isfinite(pts[e + 1])) {
				return -1;
			}
		}
		for (int side = 0; side < 2; side++) { /* to the last point on the left; then back, again on the left */
			const int32_t step = side ? -2 : 2;
			int32_t i = side ? (int32_t)e - 2 : (int32_t)s;
			const int32_t end = side ? (int32_t)s : (int32_t)e - 2;
			Number px = 0, py = 0, bx = 0, by = 0, before = 0; /* the point of now; the way to it and how far it was */
			for (bool first = true; first ? e >= s + 4 : i != end;) {
				if (first) {
					px = pts[i], py = pts[i + 1];
				}
				/* the next point that is somewhere else */
				Number dx = 0, dy = 0, len = 0;
				while (i != end && len < 1e-3) {
					i += step;
					dx = pts[i] - px, dy = pts[i + 1] - py;
					len = sqrt(dx * dx + dy * dy);
				}
				if (len < 1e-3) {
					break;
				}
				dx /= len, dy /= len;
				const Number nx = -dy * half, ny = dx * half; /* to the side */
				if (made + 80 > room) {
					return -1;
				}
				if (!first) {
					const Number mx = -by * half, my = bx * half; /* the same for the segment before */
					const Number cross = bx * dy - by * dx, dot = bx * dx + by * dy, meet = 1 / (1 + dot);
					if (cross > 0 ? 2 * half * cross * meet <= fmin(before, len) : dot > 0.97) {
						out[made++] = px + (mx + nx) * meet, out[made++] = py + (my + ny) * meet;
					} else if (cross > 0) { /* the inner side, and too sharp for its segments */
						out[made++] = px + mx, out[made++] = py + my, out[made++] = px, out[made++] = py;
						out[made++] = px + nx, out[made++] = py + ny;
					} else {
						const Number turn = fabs(atan2(cross, dot)); /* (straight back: half a turn, not minus half) */
						int n = (int)ceil(turn / arc);
						n = n < 1 ? 1 : n > 32 ? 32 : n;
						for (int k = 0; k <= n; k++) {
							const Number at = turn * k / n, c = cos(at), q = -sin(at);
							out[made++] = px + mx * c - my * q, out[made++] = py + mx * q + my * c;
						}
					}
				} else { /* the second half of the cap behind the first point (the first half: the other side's end, below) */
					out[made++] = px + nx * 0.41421356 - dx * half, out[made++] = py + ny * 0.41421356 - dy * half;
					out[made++] = px + nx - dx * cut, out[made++] = py + ny - dy * cut;
				}
				first = false;
				px = pts[i], py = pts[i + 1], bx = dx, by = dy, before = len;
			}
			if (before > 0) { /* the first half of the cap at this side's end */
				const Number nx = -by * half, ny = bx * half;
				out[made++] = px + nx + bx * cut, out[made++] = py + ny + by * cut;
				out[made++] = px + nx * 0.41421356 + bx * half, out[made++] = py + ny * 0.41421356 + by * half;
			}
		}
		if (made > 0 && !isnan(out[made - 1])) {
			out[made++] = NAN, out[made++] = NAN;
		}
	}
	return made;
}

/* the strip of 256 colours of a linear gradient, or a quarter of a radial one's circle (a new picture for other colours: the GPU's list may still read the old one) */
static const BitmapData *poly_ramp(const Fill *f, const Number ct[8], PolyFill *out)
{
	if (f->stops < 1 || f->stops > RAMP_STOPS) {
		return NULL;
	}
	Ramp own, *ramp = ramp_of(&own, f, ct);
	int place = -1;
	for (int i = 0; i < RAMPS_KEPT; i++) {
		place = ramp == &rampsKept[i].ramp ? i : place;
	}
	if (place < 0) {
		return NULL;
	}
	const int disc = f->kind == FILL_RADIAL;
	if (polyRamps[disc][place] == NULL || polyRampOf[disc][place] != rampsKept[place].made) {
		BitmapData *bd = disc ? BitmapData_new(POLY_DISC, POLY_DISC, true, 0) : BitmapData_new(256, 4, true, 0);
		if (bd == NULL) {
			return NULL;
		}
		for (int i = 0; disc && i < POLY_DISC * POLY_DISC; i++) {
			const int x = i % POLY_DISC, y = i / POLY_DISC;
			const Number t = sqrt((x + 0.5) * (x + 0.5) + (y + 0.5) * (y + 0.5)) / (POLY_DISC - 1);
			BitmapData_setPixel32(bd, x, y, ramp_at(ramp, (int32_t)(unit01(t) * 255 + 0.5)));
		}
		for (int x = 0; !disc && x < 256; x++) {
			uint32_t c = ramp_at(ramp, x);
			for (int y = 0; y < 4; y++) {
				BitmapData_setPixel32(bd, x, y, c);
			}
		}
		polyRamps[disc][place] = bd;
		polyRampOf[disc][place] = rampsKept[place].made;
	}
	out->first = ramp_at(ramp, 0), out->last = ramp_at(ramp, 255);
	return polyRamps[disc][place];
}

static bool poly_fill(PolyFill *out, const As3List *fill, const Number m[6], const Number inv[6], const Number ct[8])
{
	const char *kind = any_to_str(List_get(fill, 0));
	out->mul[0] = out->mul[1] = out->mul[2] = out->mul[3] = 1;
	if (kind == NULL || strcmp(kind, "solid") == 0) {
		out->kind = FILL_SOLID;
		uint32_t color = argb((uint32_t)any_to_num(List_get(fill, 1)), num_at(fill, 2), ct);
		out->src = poly_white(color, out->m, out->mul) ? polyWhite : NULL;
		return out->src != NULL;
	}
	Number fm[6], fi[6];
	if (strcmp(kind, "bitmap") == 0) {
		Any b = List_get(fill, 1), rep = List_get(fill, 3);
		out->kind = FILL_BITMAP;
		out->src = (b.tag == ANY_T_RAW || b.tag == ANY_T_OBJ) ? (const BitmapData *)b.u.p : NULL;
		out->repeat = rep.tag == ANY_T_UNDEF ? true : any_to_bool(rep);
		const As3List *fmList = any_to_obj(List_get(fill, 2));
		Number plane[3];
		if (out->src == NULL || fmList == NULL || out->src->width < 1 || out->src->height < 1 || ct[4] != 0 || ct[5] != 0 || ct[6] != 0 || ct[7] != 0 ||
			fill_plane(fill, plane)) {
			return false;
		}
		matrix_of(fmList, fm);
		invert(fm, fi);
		memcpy(out->mul, ct, sizeof out->mul);
		if (!triangle_map(fi, inv, out->m)) {
			return false;
		}
		invert(out->m, out->to);
		return true;
	}
	out->kind = strcmp(kind, "radial") == 0 ? FILL_RADIAL : FILL_LINEAR;
	const As3List *colors = any_to_obj(List_get(fill, 1)), *alphas = any_to_obj(List_get(fill, 2)), *ratios = any_to_obj(List_get(fill, 3)),
		*box = any_to_obj(List_get(fill, 4));
	uint32_t color[RAMP_STOPS];
	Number alpha[RAMP_STOPS], ratio[RAMP_STOPS];
	if (colors == NULL || alphas == NULL || ratios == NULL || box == NULL || ratios->length < 1 || ratios->length > RAMP_STOPS) {
		return false;
	}
	Fill f = {.kind = out->kind, .stops = (int32_t)ratios->length, .colors = color, .alphas = alpha, .ratios = ratio};
	if (fill->length >= 8) {
		if (num_at(fill, 5) != 0 || num_at(fill, 6) != 0) {
			return false; /* a spread that repeats or a focal point: neither the strip nor the quarter circle has it */
		}
		f.linearRGB = any_to_bool(List_get(fill, 7));
	}
	for (int32_t i = 0; i < f.stops; i++) {
		color[i] = (uint32_t)any_to_num(List_get(colors, i)), alpha[i] = num_at(alphas, i), ratio[i] = num_at(ratios, i);
	}
	out->src = poly_ramp(&f, ct, out);
	if (out->src == NULL) {
		return false;
	}
	matrix_of(box, fm);
	invert(fm, fi);
	/* target -> gradient box, then: across it the strip's 256 pixels, along it the strip's middle whatever the place */
	Number g[6] = {fi[0] * inv[0] + fi[2] * inv[1], fi[1] * inv[0] + fi[3] * inv[1], fi[0] * inv[2] + fi[2] * inv[3], fi[1] * inv[2] + fi[3] * inv[3],
		fi[0] * inv[4] + fi[2] * inv[5] + fi[4], fi[1] * inv[4] + fi[3] * inv[5] + fi[5]};
	if (out->kind == FILL_RADIAL) {
		/* target -> the quarter's pixels, from its middle: the last pixel is the last colour */
		const Number size = (POLY_DISC - 1) / 819.2;
		for (int i = 0; i < 6; i++) {
			out->to[i] = g[i] * size;
			if (!isfinite(out->to[i])) {
				return false;
			}
		}
		return fabs(out->to[0] * out->to[3] - out->to[1] * out->to[2]) > 1e-12;
	}
	Number far = 1;
	for (int i = 0; i < 4; i++) {
		far = fmax(far, fabs(g[1] * ((i & 1) * polyTarget->width) + g[3] * ((i >> 1) * polyTarget->height) + g[5]));
	}
	const Number across = 255 / 1638.4, along = 1 / far;
	const Number to[6] = {g[0] * across, g[1] * along, g[2] * across, g[3] * along, (g[4] + 819.2) * across + 0.5, g[5] * along + 2};
	for (int i = 0; i < 6; i++) {
		if (!isfinite(to[i])) {
			return false;
		}
	}
	if (!(fabs(to[0] * to[3] - to[1] * to[2]) > 1e-12)) {
		return false; /* a flat gradient box */
	}
	memcpy(out->to, to, sizeof out->to);
	invert(to, out->m);
	(void)m;
	return true;
}

static bool polygons(BitmapData *target, As3List *paths, As3List *mList, As3List *ctList, int32_t most)
{
	static AS3_PLAIN Number pts[POLY_POINTS], outline[POLY_POINTS];
	if (target == NULL || paths == NULL || mList == NULL || ctList == NULL || paths->length == 0 || !Gpu_records(target) || target->width < 1 ||
		target->height < 1) {
		return false;
	}
	/* (the cheap questions first) */
	for (uint32_t p = 0; p < paths->length; p++) {
		const As3List *path = any_to_obj(List_get(paths, (int32_t)p));
		const As3List *at = path != NULL ? any_to_obj(List_get(path, 2)) : NULL;
		if (path == NULL || at == NULL || at->length > POLY_POINTS) {
			polyWhy = POLY_MANY;
			return false;
		}
	}
	Number m[6], inv[6], ct[8];
	matrix_of(mList, m);
	invert(m, inv);
	for (int i = 0; i < 8; i++) {
		ct[i] = List_getNum(ctList, i);
		if (!isfinite(ct[i])) {
			return false;
		}
	}
	Number scale = sqrt(fabs(m[0] * m[3] - m[1] * m[2]));
	polyTarget = target, polyMade = 0, polyMost = most > 0 ? (uint32_t)most : 0;
	for (uint32_t p = 0; p < paths->length; p++) {
		const As3List *path = any_to_obj(List_get(paths, (int32_t)p));
		const As3List *fill = any_to_obj(List_get(path, 0)), *line = any_to_obj(List_get(path, 1)), *at = any_to_obj(List_get(path, 2));
		uint32_t count = at->length & ~1u;
		for (uint32_t i = 0; i < count; i += 2) {
			Number x = List_getNum(at, (int32_t)i), y = List_getNum(at, (int32_t)i + 1);
			pts[i] = m[0] * x + m[2] * y + m[4], pts[i + 1] = m[1] * x + m[3] * y + m[5];
			if (isnan(x) || isnan(y)) {
				pts[i] = pts[i + 1] = NAN;
			}
		}
		PolyFill f;
		memset(&f, 0, sizeof f);
		if (fill != NULL && (!poly_fill(&f, fill, m, inv, ct) || (f.mul[3] > 0 && !poly_sweep(pts, count, &f, count > 0 && isnan(pts[0]))))) {
			return false;
		}
		const As3List *paint = line != NULL && line->length > 3 ? any_to_obj(List_get(line, 3)) : NULL; /* a gradient or a picture */
		uint32_t color = line != NULL && paint == NULL ? argb((uint32_t)any_to_num(List_get(line, 1)), num_at(line, 2), ct) : 0;
		if (paint != NULL || ((color >> 24) != 0 && (color >> 24) != 255)) {
			memset(&f, 0, sizeof f);
			f.kind = FILL_SOLID;
			if (paint == NULL) {
				f.src = poly_white(color, f.m, f.mul) ? polyWhite : NULL;
			}
			const int n = poly_outline(pts, count, fmax(1, round_as3(num_at(line, 0) * scale)), outline, POLY_POINTS);
			polyWhy = POLY_LINE;
			if (n < 0 || (paint != NULL ? !poly_fill(&f, paint, m, inv, ct) : f.src == NULL) ||
				(f.mul[3] > 0 && !poly_sweep(outline, (uint32_t)n, &f, true))) {
				return false;
			}
			polyWhy = POLY_OTHER;
		} else if ((color >> 24) != 0) {
			memset(&f, 0, sizeof f);
			f.kind = FILL_SOLID;
			f.src = poly_white(color, f.m, f.mul) ? polyWhite : NULL;
			if (f.src == NULL || !poly_stroke(pts, count, fmax(1, round_as3(num_at(line, 0) * scale)), &f)) {
				return false;
			}
		}
	}
	for (uint32_t i = 0; i < polyMade; i++) {
		Gpu_triangleDraw(target, &polyScene[i].t, polyScene[i].mul);
	}
	return true;
}

/* GraphicsRaster.polygons (tools/as2c/lib_native): every path of a Graphics as triangles; false: nothing is drawn */
bool GraphicsRaster_polygons(BitmapData *target, As3List *paths, As3List *m, As3List *ct, int32_t most)
{
	polyWhy = POLY_OTHER;
	const bool drawn = polygons(target, paths, m, ct, most);
	if (!drawn && target != NULL && Gpu_records(target)) {
		Gpu_shapesLeft[polyWhy]++;
	}
	return drawn;
}
