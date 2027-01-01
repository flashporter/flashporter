#include <stdlib.h>
#include "gpu.h"
#include <stdio.h>
#include "filters.h" /* GPUCMD_MATRIX on the PC: BitmapData_applyColorMatrixFilter */
#include <math.h>
#include "../platform/common/frame_trace.h"

/* newlib's fminf and fmaxf ask fpclassify for both numbers (function calls, ~3% of a frame of many quads in Azahar);
   no number here is NaN */
static inline float min_f(float a, float b)
{
	return a < b ? a : b;
}
static inline float max_f(float a, float b)
{
	return a > b ? a : b;
}
#define fminf min_f
#define fmaxf max_f

bool Gpu_recording;
bool Gpu_wantCollect;
bool Gpu_autoSurfaces;
bool Gpu_surfaceFilters;
void (*Gpu_noteHook)(const char *line);
bool Gpu_cameraViews;
bool Gpu_noExtend;
BitmapData *Gpu_screen;
GpuList Gpu_list;

/* Water draws the camera buffer into its own bitmap; remember that, and emit
   the reflection when that bitmap is drawn onto the screen. */
static struct {
	const BitmapData *target;
	Matrix m; /* screen -> target */
	float tint[4];
	/* Water's DisplacementMapFilter, captured to ripple the reflection */
	const BitmapData *map;
	Point mapPoint;
	uint32_t cx, cy;
	Number scaleX, scaleY;
} pending;

static BitmapData *current_target; /* NULL = screen */
static BitmapData *current_view;   /* the camera buffer being drawn into (NULL = Gpu_screen) */

/* the last command, when a copy like it can be a piece of it (Gpu_copyJoins) */
static struct {
	const BitmapData *self, *source;
	uint32_t epoch, gen;
	int at;          /* its place in the list; -1: none */
	bool mergeAlpha;
} tail = {.at = -1};

/* layer bitmaps of this frame (bake_layer) */
#define BAKE_POOL 64
static BitmapData *bakePool[BAKE_POOL];
static int bakeUsed;
/* gradient strips of this frame (Gpu_gradientStrip) */
#define STRIP_POOL 64
static BitmapData *stripPool[STRIP_POOL];
static int stripUsed;
/* frames each pool bitmap has not been used: one unused for POOL_IDLE_FRAMES goes (the pools are globals, so
   roots of the collector: a single frame of 64 full-screen layers kept them all for good, 15 MB on the 3DS:
   code scan KS-59) */
#define POOL_IDLE_FRAMES 60
static uint8_t bakeIdle[BAKE_POOL], stripIdle[STRIP_POOL];

static void pool_age(BitmapData **pool, uint8_t *idle, int count, int used)
{
	for (int i = 0; i < count; i++) {
		if (i < used || pool[i] == NULL) {
			idle[i] = 0;
			continue;
		}
		if (++idle[i] >= POOL_IDLE_FRAMES) {
			pool[i] = NULL;
			idle[i] = 0;
		}
	}
}

/* where the next command goes: a camera buffer (view), the classic single screen, or a surface */
static void set_target(BitmapData *self)
{
	if (self->gpuView) {
		current_target = NULL;
		current_view = self;
	} else if (self == Gpu_screen) {
		current_target = NULL;
		current_view = NULL;
	} else {
		current_target = self;
		current_view = NULL;
		self->drawSeq++;
	}
}

/* the bitmap whose width limits the picture of the current command (stereo edge handling).
   Also the screen size for the water code: before a frame (Gpu_beginFrame(NULL)) Gpu_screen is NULL;
   the water code assumed one screen and crashed on the first water drawn (kingdom, 2026-11-18). */
static const BitmapData *screen_now(void)
{
	return current_view != NULL ? current_view : Gpu_screen;
}

/* The right eye's shift of a draw into this target (NULL: the picture itself). Into a helper surface, a bitmap that is not
   on the stage itself, nothing is shifted: the helper is drawn into the canvas with its shift. Flixel 2.0-2.5 paint a
   tile map into a buffer of its own, and only when the map has scrolled on by a tile. With a shift in there too, the 3DS
   filled the buffer again for the right eye (shifted twice) and left it so: the LEFT eye had that picture until the
   next tile. The layers jumped to and fro while the camera moved, and a gap opened between two maps that belong
   together (Snailiad, New 3DS, 2026-12-04; @stereo_helper) */
static int shift_of(const BitmapData *target)
{
	return target != NULL && !target->stageCanvas ? 0 : (int)Stereo_dx;
}

/* the pixels the game wrote into a surface are read by a command now: the next write is another picture (canvas_now) */
static void canvas_used(BitmapData *bd)
{
	if (bd->cpuState != 2) {
		return;
	}
	bd->cpuState = 1;
	if (bd->cpuPatch != NULL) {
		as3_store_ptr(&bd->cpuPatch->pixels, bd->pixels); /* (a write may have made them anew) */
	}
}

/* a command's source bitmap; marked as read in this recorded frame (Gpu_sourceWritten) */
/* the same embedded picture (flash.c embed_packed): one texture, and one small copy (quarter_of), for all its bitmaps */
static const BitmapData *one_of(const BitmapData *source)
{
	if (source != NULL && source->packedOf != NULL && source->packed != NULL && !source->ctPending) {
		const BitmapData *of = source->packedOf;
		if (!of->disposed && !of->ctPending && (of->packed == source->packed ||
			(of->pack.old == source->packed && of->pack.oldGen == of->gen && of->pixels != NULL))) {
			return of;
		}
	}
	return source;
}

static void use_src(GpuCmd *c, const BitmapData *source)
{
	source = one_of(source);
	c->src = (BitmapData *)source;
	if (source != NULL) {
		canvas_used((BitmapData *)source);
	}
	if (source != NULL) {
		((BitmapData *)source)->gpuReadFrame = Gpu_frameNo;
	}
}

/* command c is a picture in relief (Stereo_picture): the right eye's own one. W: the width of what it is drawn into */
static void use_right(GpuCmd *c, const BitmapData *source, int W)
{
	if (!Stereo_hasPicture() || c->blend == GPUBLEND_REPLACE || (c->target != NULL && !c->target->stageCanvas)) {
		return;
	}
	float x0 = c->a * c->sx + c->tx, x1 = x0 + c->a * c->sw;
	bool upright = c->b == 0 && c->c == 0 && c->a > 0;
	c->right = Stereo_rightPicture(source, upright && x0 <= 0, upright && x1 >= (float)W);
	if (c->right != NULL) {
		c->right->gpuReadFrame = Gpu_frameNo;
	} else {
		c->dx += Stereo_flatShift(); /* (not on the screen: the waves of a sea, more than RELIEF_KEPT, lay there) */
	}
}

/* GFX-02 (audit 2026-11-25): a recorded command holds its source bitmap, not its pixels of that moment, so a
   CPU write to the source later in the frame showed in the earlier draws as well (red copied, made green,
   copied again: two green pixels). Before such a write (BITMAP_WRITTEN), the commands of this frame that draw
   from it get a copy of its pixels as they are. Only CPU bitmaps: a GPU surface's draws are recorded in order
   with the commands that read it. Rare (a bitmap drawn, then changed, in one frame); one copy per bitmap
   and write. */
void Gpu_sourceWritten(BitmapData *bd)
{
	bool onGpu = bd->gpuSurface;
	if (onGpu && bd->gpuSeed && bd->gpuReadFrame == Gpu_frameNo && Gpu_recording) {
		/* a surface that nothing was drawn into yet: its picture is its CPU pixels, and a command that reads it reads those when it
		   is played. Scrolled after it was shown, the earlier show had the scrolled picture (@draw_orders) */
		onGpu = false;
		for (int i = 0; i < Gpu_list.count && !onGpu; i++) {
			onGpu = Gpu_list.cmds[i].target == bd;
		}
	}
	if (bd->gpuReadFrame != Gpu_frameNo || !Gpu_recording || onGpu) {
		if (bd->gpuReadFrame != Gpu_frameNo) {
			bd->gpuReadFrame = 0; /* a frame played already: nothing reads it any more */
		}
		return;
	}
	bd->gpuReadFrame = 0;
	BitmapData *snap = NULL;
	for (int i = 0; i < Gpu_list.count; i++) {
		GpuCmd *c = &Gpu_list.cmds[i];
		if (c->src != bd) {
			continue;
		}
		if (snap == NULL) {
			BITMAP_PIXELS(bd);
			snap = BitmapData_new(bd->width, bd->height, bd->transparent, 0);
			BITMAP_PIXELS(snap);
			if (bd->pixels != NULL && snap->pixels != NULL) {
				memcpy(snap->pixels, bd->pixels, (size_t)bd->width * (size_t)bd->height * sizeof(uint32_t));
			}
			snap->solid = bd->solid;
			snap->solidColor = bd->solidColor;
			/* a pending colour transform is in the commands' tints already (defer_tint), or applied to
			   the pixels with the tints taken back (Gpu_settleTint): the copy has none */
		}
		c->src = snap;
	}
}

/* Stereo_field: the shape that a command into this target has now, as GpuCmd.field */
static int32_t field_of(const BitmapData *target)
{
	const StereoField *f = Stereo_fieldNow();
	if (f == NULL || (target != NULL && !target->stageCanvas) || current_view != NULL) {
		return 0;
	}
	float scale = (float)Stereo_maxShift / 8.0f;
	if (Gpu_list.fieldCount > 0) {
		const GpuField *last = &Gpu_list.fields[Gpu_list.fieldCount - 1];
		if (last->scale == scale && memcmp(&last->f, f, sizeof *f) == 0) {
			return Gpu_list.fieldCount;
		}
	}
	if (Gpu_list.fieldCount == Gpu_list.fieldCap) {
		int cap = Gpu_list.fieldCap ? Gpu_list.fieldCap * 2 : 64;
		GpuField *grown = realloc(Gpu_list.fields, sizeof *grown * (size_t)cap);
		if (grown == NULL) {
			return 0;
		}
		Gpu_list.fields = grown, Gpu_list.fieldCap = cap;
	}
	GpuField *g = &Gpu_list.fields[Gpu_list.fieldCount++];
	memcpy(&g->f, f, sizeof g->f); /* (its padding too: compared above) */
	g->scale = scale;
	return Gpu_list.fieldCount;
}

float Gpu_fieldAt(const GpuField *g, float x, float y)
{
	const StereoField *f = &g->f;
	if (f->planes > 0) {
		float most = -INFINITY;
		for (int i = 0; i < f->planes; i++) {
			most = fmaxf(most, f->plane[i][0] + f->plane[i][1] * x + f->plane[i][2] * y);
		}
		return most * g->scale;
	}
	if (f->grid == NULL) {
		return (f->at + f->perX * x + f->perY * y) * g->scale;
	}
	float u = (x - f->x0) / f->stepX, v = (y - f->y0) / f->stepY;
	u = fminf(fmaxf(u, 0), (float)(f->cols - 1)), v = fminf(fmaxf(v, 0), (float)(f->rows - 1));
	int c = (int)u, r = (int)v;
	c = c > f->cols - 2 ? (f->cols > 1 ? f->cols - 2 : 0) : c, r = r > f->rows - 2 ? (f->rows > 1 ? f->rows - 2 : 0) : r;
	int right = f->cols > 1 ? 1 : 0, down = f->rows > 1 ? f->cols : 0;
	const float *p = f->grid + r * f->cols + c;
	u -= (float)c, v -= (float)r;
	float top = p[0] + (p[right] - p[0]) * u, low = p[down] + (p[down + right] - p[down]) * u;
	return (top + (low - top) * v) * g->scale;
}

int Gpu_fieldFaces(const GpuField *g, float x0, float y0, float x1, float y1, GpuFieldFace out[3])
{
	const StereoField *f = &g->f;
	int faces = 0;
	for (int i = 0; i < f->planes; i++) {
		const float *p = f->plane[i];
		float poly[8][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, next[8][2];
		int n = 4;
		for (int j = 0; j < f->planes && n > 0; j++) { /* cut off where another face has the larger shift */
			if (j == i) {
				continue;
			}
			const float *o = f->plane[j];
			float above[8];
			int under = 0, m = 0;
			for (int k = 0; k < n; k++) {
				above[k] = p[0] - o[0] + (p[1] - o[1]) * poly[k][0] + (p[2] - o[2]) * poly[k][1];
				under += above[k] < 0;
			}
			if (under == 0) {
				continue; /* (most pictures lie on one face) */
			}
			if (under == n) {
				n = 0;
				break;
			}
			for (int k = 0; k < n; k++) {
				int then = k + 1 < n ? k + 1 : 0;
				const float *a = poly[k], *b = poly[then];
				float da = above[k], db = above[then];
				if (da >= 0) {
					next[m][0] = a[0], next[m][1] = a[1], m++;
				}
				if ((da > 0 && db < 0) || (da < 0 && db > 0)) {
					float t = da / (da - db);
					next[m][0] = a[0] + (b[0] - a[0]) * t, next[m][1] = a[1] + (b[1] - a[1]) * t, m++;
				}
			}
			n = m;
			memcpy(poly, next, sizeof poly);
		}
		if (n < 3) {
			continue;
		}
		GpuFieldFace *q = &out[faces++];
		q->n = n > 6 ? 6 : n; /* (a rectangle cut twice has no more) */
		for (int k = 0; k < q->n; k++) {
			q->at[k][0] = poly[k][0], q->at[k][1] = poly[k][1];
			q->at[k][2] = (p[0] + p[1] * poly[k][0] + p[2] * poly[k][1]) * g->scale;
		}
	}
	return faces;
}

/* where the lines of the grid cut a..b: at[0] = a .. at[n] = b; returns n. in[], part[]: the column (or row) of the grid that each
   is in, and how far into it, held at the grid's edges */
static int field_cuts(float a, float b, float first, float step, int count, float *at, int *in, float *part, int max)
{
	int n = 0;
	at[0] = a;
	float from = (a - first) / step;
	for (int k = from < 0 ? 0 : (int)from + 1; k < count && n < max - 1; k++) {
		float x = first + step * (float)k;
		if (x >= b - 0.01f) {
			break;
		}
		if (x > at[n] + 0.01f) {
			at[++n] = x;
		}
	}
	at[++n] = b;
	for (int i = 0; i <= n; i++) {
		float u = fminf(fmaxf((at[i] - first) / step, 0), (float)(count - 1));
		int c = (int)u;
		c = c > count - 2 ? count - 2 : c;
		in[i] = c < 0 ? 0 : c, part[i] = u - (float)in[i];
	}
	return n;
}

static int field_cells(const GpuField *g, float x0, float y0, float x1, float y1, GpuFieldCell *out, int max)
{
	enum { CUTS = 256 };
	static float xs[CUTS + 1], ys[CUTS + 1], px[CUTS + 1], py[CUTS + 1], rows[2][CUTS + 1];
	static int cx[CUTS + 1], cy[CUTS + 1];
	const float tiny = 0.25f; /* pixels: less is not seen (and no gap opens: pieces beside each other have the same corners) */
	const StereoField *f = &g->f;
	GpuFieldCell whole = {x0, y0, x1, y1, {Gpu_fieldAt(g, x0, y0), Gpu_fieldAt(g, x1, y0), Gpu_fieldAt(g, x0, y1), Gpu_fieldAt(g, x1, y1)}};
	out[0] = whole;
	if (f->grid == NULL) {
		return 1;
	}
	int nx = field_cuts(x0, x1, f->x0, f->stepX, f->cols, xs, cx, px, CUTS), ny = field_cuts(y0, y1, f->y0, f->stepY, f->rows, ys, cy, py, CUTS);
	int right = f->cols > 1 ? 1 : 0, down = f->rows > 1 ? f->cols : 0, n = 0;
	static int lists[2][CUTS]; /* the pieces of the row above and of this one, from left to right */
	int *last = lists[0], *these = lists[1], lasts = 0;
	float *top = rows[0], *low = rows[1];
	for (int r = 0; r <= ny; r++) {
		float *line = top;
		top = low, low = line;
		const float *p = f->grid + cy[r] * f->cols;
		for (int i = 0; i <= nx; i++) {
			const float *q = p + cx[i];
			float above = q[0] + (q[right] - q[0]) * px[i], below = q[down] + (q[down + right] - q[down]) * px[i];
			low[i] = (above + (below - above) * py[r]) * g->scale;
		}
		if (r == 0) {
			continue;
		}
		int first = n;
		for (int s = 0; s < nx;) {
			/* as far as a straight line from here passes near every place between, at both edges */
			float lo0 = -INFINITY, hi0 = INFINITY, lo1 = -INFINITY, hi1 = INFINITY;
			int e = s + 1;
			for (; e < nx; e++) {
				float w = 1 / (xs[e] - xs[s]), to = 1 / (xs[e + 1] - xs[s]);
				lo0 = fmaxf(lo0, (top[e] - tiny - top[s]) * w), hi0 = fminf(hi0, (top[e] + tiny - top[s]) * w);
				lo1 = fmaxf(lo1, (low[e] - tiny - low[s]) * w), hi1 = fminf(hi1, (low[e] + tiny - low[s]) * w);
				float s0 = (top[e + 1] - top[s]) * to, s1 = (low[e + 1] - low[s]) * to;
				if (s0 < lo0 || s0 > hi0 || s1 < lo1 || s1 > hi1) {
					break;
				}
			}
			if (n == max) {
				out[0] = whole;
				return 1;
			}
			out[n++] = (GpuFieldCell){xs[s], ys[r - 1], xs[e], ys[r], {top[s], top[e], low[s], low[e]}};
			s = e;
		}
		/* A piece above that goes on straight takes in the one below. Neighbours keep the same edge, or single dots of what lies
		   behind would show between them: the whole row goes on, or the piece's edges are upright */
		int count = n - first;
		bool row = count == lasts;
		for (int i = 0; i < count && row; i++) {
			const GpuFieldCell *q = &out[first + i], *over = &out[last[i]];
			float t = (over->y1 - over->y0) / (q->y1 - over->y0);
			row = over->x0 == q->x0 && over->x1 == q->x1 && fabsf(over->shift[0] + (q->shift[2] - over->shift[0]) * t - over->shift[2]) < tiny / 4 &&
				fabsf(over->shift[1] + (q->shift[3] - over->shift[1]) * t - over->shift[3]) < tiny / 4;
		}
		if (row) {
			for (int i = 0; i < count; i++) {
				GpuFieldCell *over = &out[last[i]], *q = &out[first + i];
				over->y1 = q->y1, over->shift[2] = q->shift[2], over->shift[3] = q->shift[3];
			}
			n = first;
			continue;
		}
		int now = first, above = 0;
		for (int i = 0; i < count; i++) {
			GpuFieldCell q = out[first + i];
			while (above < lasts && out[last[above]].x0 < q.x0) {
				above++;
			}
			GpuFieldCell *over = above < lasts ? &out[last[above]] : NULL;
			if (over != NULL && over->x0 == q.x0 && over->x1 == q.x1 && over->shift[0] == q.shift[2] && over->shift[2] == q.shift[2] && q.shift[0] == q.shift[2] &&
				over->shift[1] == q.shift[3] && over->shift[3] == q.shift[3] && q.shift[1] == q.shift[3]) {
				over->y1 = q.y1;
				these[i] = last[above];
			} else {
				out[now] = q;
				these[i] = now++;
			}
		}
		n = now, lasts = count;
		int *swap = last;
		last = these, these = swap;
	}
	return n;
}

/* The pieces of the last pictures: what stands still has the same ones in every frame (Grow Cube in Azahar, 2026-12-17: found again
   each frame they took 100 ms). Only for a grid with a number (StereoField.version) */
int Gpu_fieldCells(const GpuField *g, float x0, float y0, float x1, float y1, GpuFieldCell *out, int max)
{
	enum { KEPT = 1024, ROOM = 8192 };
	static AS3_PLAIN struct FieldKept { /* numbers, and the address of the game's own grid: no block */
		StereoField f;
		float scale, box[4];
		int32_t at, count;
		uint32_t round;
	} kept[KEPT];
	static GpuFieldCell *room;
	static int32_t used;
	static uint32_t round = 1;
	if (g->f.grid == NULL || g->f.version == 0) {
		return field_cells(g, x0, y0, x1, y1, out, max);
	}
	if (room == NULL) {
		room = malloc(sizeof *room * ROOM);
		if (room == NULL) {
			return field_cells(g, x0, y0, x1, y1, out, max);
		}
	}
	float box[4] = {x0, y0, x1, y1};
	uint32_t key[4], h = g->f.version;
	memcpy(key, box, sizeof key);
	for (int i = 0; i < 4; i++) {
		h = (h ^ key[i]) * 16777619u;
		h ^= h >> 15;
	}
	struct FieldKept *k = &kept[h % KEPT];
	if (k->round != round || k->count > max || k->scale != g->scale || memcmp(k->box, box, sizeof box) != 0 || memcmp(&k->f, &g->f, sizeof k->f) != 0) {
		int n = field_cells(g, x0, y0, x1, y1, out, max);
		if (n > ROOM / 4) {
			return n;
		}
		if (used + n > ROOM) {
			used = 0, round++; /* all anew */
		}
		memcpy(&k->f, &g->f, sizeof k->f);
		memcpy(k->box, box, sizeof box);
		k->scale = g->scale, k->at = used, k->count = n, k->round = round;
		memcpy(room + used, out, sizeof *out * (size_t)n);
		used += n;
		return n;
	}
	memcpy(out, room + k->at, sizeof *out * (size_t)k->count);
	return k->count;
}

bool Gpu_upperOnly;
bool Gpu_lowerOnly;

static uint32_t frameNo;
#include "ink_bounds.h"

static GpuCmd *push(void)
{
	if (Gpu_list.count == Gpu_list.cap) {
		int cap = Gpu_list.cap ? Gpu_list.cap * 2 : 512;
		/* as3_realloc, not realloc: the collector must see the bitmaps of the commands. A bitmap the game
		   made for one draw and dropped (Kingdom's Utils.gradientOverlay: a new small bitmap per Water.draw,
		   drawn into the water surface) is still in this list until it is played; on malloc memory the
		   collector freed it in between and the player read freed memory (ASan, --gc-stress 3000,
		   2026-11-20: the PC's reference player allocates while playing; on the 3DS a collection later in
		   the same frame) */
		GpuCmd *grown = as3_realloc(Gpu_list.cmds, sizeof(GpuCmd) * (size_t)cap);
		if (grown == NULL) {
			/* keep the old list intact; overwrite the last command instead of
			   losing the pointer (one wrong draw instead of a crash) */
			static GpuCmd overflow;
			memset(&overflow, 0, sizeof overflow);
			return &overflow;
		}
		Gpu_list.cmds = grown;
		Gpu_list.cap = cap;
		/* written every frame without the barrier: scanned whole at the end of an incremental collection */
		as3_gc_rescan_at_end((void *const *)&Gpu_list.cmds);
	}
	if (current_target != NULL && current_target->cpuState != 0) { /* drawn into: its CPU pixels are old again */
		canvas_used(current_target);
		current_target->cpuState = 0;
	}
	GpuCmd *c = &Gpu_list.cmds[Gpu_list.count++];
	memset(c, 0, sizeof *c);
	c->dx = (int16_t)shift_of(current_target);
	c->field = field_of(current_target);
	c->target = current_target;
	c->view = current_view;
	c->upper = Gpu_upperOnly;
	c->lowerOnly = Gpu_lowerOnly;
	c->tint[0] = c->tint[1] = c->tint[2] = c->tint[3] = 1;
	return c;
}

/* displacement captured per GPU surface (Water) */
typedef struct {
	const BitmapData *surface;
	const BitmapData *map;
	Point mapPoint;
	uint32_t cx, cy;
	Number scaleX, scaleY;
	bool valid;
	int stripW, stripH; /* Gpu_rippleStrip: 0 = Gpu_waterSeg x 1 */
	uint32_t outside; /* Gpu_rippleOutside: ARGB, 0 = transparent */
} SurfaceRipple;
static SurfaceRipple ripples[4];

static SurfaceRipple *ripple_of(const BitmapData *surface, bool create)
{
	for (int i = 0; i < 4; i++)
		if (ripples[i].surface == surface) {
			return &ripples[i];
		}
	if (!create) {
		return NULL;
	}
	for (int i = 0; i < 4; i++)
		if (ripples[i].surface == NULL) {
			ripples[i].surface = surface;
			return &ripples[i];
		}
	return NULL;
}

void Gpu_rippleStrip(const BitmapData *surface, int w, int h)
{
	SurfaceRipple *r = surface != NULL && surface->gpuSurface ? ripple_of(surface, true) : NULL;
	if (r != NULL) {
		r->stripW = w, r->stripH = h;
	}
}

void Gpu_rippleOutside(const BitmapData *surface, uint32_t argb)
{
	SurfaceRipple *r = ripple_of(surface, false);
	if (r != NULL) {
		r->outside = argb;
	}
}

/* screen y of the water's top row this frame (-1e9 = no water drawn yet); see Gpu_stereoWaterDxAt */
static Number Gpu_stereoWaterTop = -1e9;

#ifndef OFF_TARGET_MARGIN /* -DOFF_TARGET_MARGIN=100000: no culling, to compare */
#define OFF_TARGET_MARGIN 64 /* px beside a target a copy is still recorded (copy_record: stereo shifts) */
#endif
uint32_t Gpu_frameNo; /* Gpu_beginFrame counts frames (ripple_strips' cache, platform/3ds reads_view) */
#define frameNo Gpu_frameNo

static void strip_cache_age(void);
static void copy_forget(void);
static void kept_age(void);
static void filter_age(void);

/* gpu.h Gpu_maskLayer. A surface is one thing's for the whole frame: the right eye shows it again without filling it */
/* one a mask that is seen and one for all the masks' shapes. 12, two a mask, were 6 masks: Lume's title has more, and the rest
   was put together on the CPU, 84 ms a frame in Azahar (2026-12-22) */
#define MASK_LAYERS 32
#define MASK_LARGEST_W 512
#define MASK_LARGEST_H 256
#define MASK_IDLE 300    /* frames without use: it gives its video memory back */
#define MASK_AGAIN 120   /* frames at most until it is tried again after there was no room. The first time in the next one: the console makes
                            room between two frames for what found none. Then twice as many each time */
#define MASK_UNUSED 3    /* frames without use: it gives its memory back when another one finds none */
static bool active(const BitmapData *self);
bool Gpu_maskLayers;
Number Gpu_shownScale = 1;
static BitmapData *maskLayer[MASK_LAYERS];
static uint32_t maskIdle[MASK_LAYERS], maskRefused, maskWait;
static bool maskTaken[MASK_LAYERS], maskMade[MASK_LAYERS]; /* in this frame */
static void mask_drop(int k)
{
	BitmapData_dispose(maskLayer[k]);
	maskLayer[k] = NULL;
}

static void mask_refused(void)
{
	maskWait = maskWait == 0 ? 1 : maskWait * 2 < MASK_AGAIN ? maskWait * 2 : MASK_AGAIN;
	maskRefused = maskWait;
}

static void mask_age(void)
{
	for (int k = 0; k < MASK_LAYERS; k++) {
		maskIdle[k] = maskTaken[k] ? 0 : maskIdle[k] + 1;
		maskTaken[k] = false;
		if (maskMade[k] && maskLayer[k] != NULL && !maskLayer[k]->gpuLost) {
			maskWait = 0;
		}
		maskMade[k] = false;
		if (maskLayer[k] != NULL && (maskIdle[k] > MASK_IDLE || maskLayer[k]->gpuLost)) {
			if (maskLayer[k]->gpuLost) {
				mask_refused();
			}
			mask_drop(k);
		}
	}
	maskRefused -= maskRefused > 0;
}

static int mask_side(int n)
{
	int side = 64;
	while (side < n) {
		side *= 2;
	}
	return side;
}

/* the free layer that fits with the least area; else a new one; else, with no place left, a free one made larger */
BitmapData *Gpu_maskLayer(const BitmapData *target, int w, int h)
{
	if (!Gpu_maskLayers || maskRefused > 0 || !active(target) || w <= 0 || h <= 0 || w > MASK_LARGEST_W || h > MASK_LARGEST_H) {
		return NULL;
	}
	int fits = -1, empty = -1, idle = -1;
	for (int k = 0; k < MASK_LAYERS; k++) {
		const BitmapData *l = maskLayer[k];
		if (l == NULL) {
			empty = empty < 0 ? k : empty;
		} else if (!maskTaken[k]) {
			if (l->width >= w && l->height >= h && (fits < 0 || l->width * l->height < maskLayer[fits]->width * maskLayer[fits]->height)) {
				fits = k;
			}
			if (idle < 0 || maskIdle[k] > maskIdle[idle]) {
				idle = k;
			}
		}
	}
	int k = fits >= 0 ? fits : empty >= 0 ? empty : idle;
	if (k < 0) {
		return NULL;
	}
	BitmapData *bd = maskLayer[k];
	if (fits < 0) {
		/* (its texture has sides of powers of two anyway; the rows past the height take no memory there) */
		int nw = mask_side(w), nh = (h + 31) & ~31;
		if (Gpu_surfaceRoom != NULL && !Gpu_surfaceRoom(nw, nh, false)) {
			for (int i = 0; i < MASK_LAYERS; i++) {
				if (maskLayer[i] != NULL && !maskTaken[i] && maskIdle[i] >= MASK_UNUSED) {
					mask_drop(i);
				}
			}
			mask_refused();
			return NULL;
		}
		if (bd != NULL) {
			mask_drop(k);
		}
		bd = BitmapData_new(nw, nh, true, 0);
		bd->gpuSurface = true;
		maskLayer[k] = bd;
		maskMade[k] = true;
	}
	maskTaken[k] = true;
	Gpu_fillRect(bd, Rectangle_new(0, 0, w, h), 0);
	return bd;
}

void Gpu_maskDone(const BitmapData *layer)
{
	for (int k = 0; k < MASK_LAYERS; k++) {
		if (maskLayer[k] != NULL && maskLayer[k] == layer) {
			maskTaken[k] = false;
			maskIdle[k] = 0;
		}
	}
}

/* (Gpu_setPixel, below) */
uint32_t Gpu_pixelsRecorded = 2048;
#define PIXEL_RUNS 4         /* rows that go on at once (a bar is written column by column) */
static struct {
	const BitmapData *self;
	uint32_t epoch;
	int end;          /* Gpu_list.count after the last one: another command came in between, no run goes on */
	int at[PIXEL_RUNS]; /* the last fills, oldest first */
	int n;
} pixelRuns;

static void quarter_age(void);
void Gpu_beginFrame(BitmapData *screen)
{
	frameNo++;
	ink_frame();
	Flash_workFrame();
	mask_age();
	filter_age();
	quarter_age();
	BitmapData_flushDisposed();
	copy_forget();
	/* a surface that was not rippled in the frame that ended gives its place back: the 4 places were taken
	   for good (a fifth water surface never rippled) and kept their surfaces and maps alive, as globals
	   (code scan KS-58) */
	for (int i = 0; i < 4; i++) {
		if (!ripples[i].valid) {
			ripples[i].surface = NULL, ripples[i].map = NULL, ripples[i].stripW = ripples[i].stripH = 0;
		}
		ripples[i].valid = false;
	}
	strip_cache_age();
	tail.self = tail.source = NULL, tail.at = -1; /* (globals: they kept the bitmaps alive) */
	pixelRuns.self = NULL, pixelRuns.n = 0;
	Gpu_screen = screen;
	pool_age(bakePool, bakeIdle, BAKE_POOL, bakeUsed); /* (the counts of the frame that ended) */
	pool_age(stripPool, stripIdle, STRIP_POOL, stripUsed);
	bakeUsed = 0;
	stripUsed = 0;
	kept_age();
	/* last frame's commands no longer keep their bitmaps alive (the list is collector memory): their
	   pointers are cleared (push() zeroes a command when it is used again). A memset of the whole list
	   was 7 % of Level Up!'s frame on the 3DS (tools/azahar/azahar_profile.py, 2026-11-21). */
	for (int i = 0; i < Gpu_list.count; i++) {
		Gpu_list.cmds[i].view = Gpu_list.cmds[i].target = Gpu_list.cmds[i].src = NULL;
		Gpu_list.cmds[i].right = NULL;
	}
	Gpu_stereoWaterTop = -1e9; /* set again when the water is recorded this frame */
	Gpu_epoch++;
	Gpu_list.count = 0;
	Gpu_list.filterAt = -1;
	Gpu_list.matrixCount = 0;
	Gpu_list.segCount = Gpu_list.fieldCount = 0;
	pending.target = NULL;
	pending.map = NULL;
	current_target = NULL;
	current_view = NULL;
}

static void lost(const BitmapData *bd); /* below: an automatic surface the platform could not make */
static void canvas_early(BitmapData *self); /* below */
static void alias_own(BitmapData *self, bool cpu); /* below: a whole copy that is drawn into */

static bool active(const BitmapData *self)
{
	return Gpu_recording && self != NULL && (self == Gpu_screen || self->gpuSurface || self->gpuView);
}


bool Gpu_drawsInto(const BitmapData *self)
{
	return active(self) || (Gpu_recording && self != NULL && self->stageCanvas);
}

static void fill_cmd(Rectangle r, uint32_t color)
{
	GpuCmd *c = push();
	c->op = GPUCMD_FILL;
	c->color = color;
	c->fx = (float)r.x;
	c->fy = (float)r.y;
	c->fw = (float)r.width;
	c->fh = (float)r.height;
}

/* the width of the picture the current command draws into, if it is one that fills the screen: a camera view, the stage
   picture, or the canvas of a translated game, which is a surface (a Bitmap of the display list shows it). 0: another
   surface, it has no screen edge. Only views counted before: the far layers of a translated game left a strip of the
   background at the left edge of the right eye, the near ones at the right (Fear Less!, 2026-12-03) */
static int edge_width(void)
{
	if (current_target != NULL) {
		return current_target->stageCanvas ? (int)current_target->width : 0;
	}
	return screen_now() != NULL ? (int)screen_now()->width : 0;
}

/* stereo: a fill that covers a screen edge is extended past it by the shift (see stereo_extend) */
static Rectangle stereo_fill(Rectangle rect)
{
	int dx = Stereo_dx, W = dx != 0 && !Gpu_noExtend ? edge_width() : 0;
	if (W == 0) {
		return rect;
	}
	if (dx > 0 && rect.x <= 0 && rect.x + rect.width > 0) {
		rect.x -= dx;
		rect.width += dx;
	} else if (dx < 0 && rect.x + rect.width >= W && rect.x < W) {
		rect.width += -dx;
	}
	return rect;
}

bool Gpu_fillRect(BitmapData *self, Rectangle rect, uint32_t color)
{
	lost(self);
	if (self != NULL && self->gpuAlias != NULL && rect.x <= 0 && rect.y <= 0 && rect.x + rect.width >= self->width && rect.y + rect.height >= self->height) {
		self->gpuAlias = NULL; /* nothing of the copy is left */
	}
	canvas_early(self);
	if (!active(self)) {
		return false;
	}
	set_target(self);
	fill_cmd(stereo_fill(rect), self->transparent ? color : (color | 0xFF000000u));
	return true;
}

/* A FEW PIXELS WRITTEN INTO A CANVAS ARE FILLS. Hack Slash Crawl draws the health bars over its monsters with setPixel32, some 120
   pixels each: the first of them made the canvas a CPU bitmap for the next 60 frames and more, and all tiles of the room were
   copied there by the CPU, 300 ms a frame in every fight (Azahar, 2026-12-23). Pixels beside each other in a row become one
   fill. A game that paints with pixels writes far more: then the canvas goes to the CPU as before. */
bool Gpu_pixelsFew(BitmapData *self)
{
	if (self->pixelFrame != frameNo) {
		self->pixelsMany = self->pixelCount > Gpu_pixelsRecorded;
		self->pixelFrame = frameNo;
		self->pixelCount = 0;
	}
	self->pixelCount += self->pixelCount < UINT16_MAX;
	return !self->pixelsMany && self->pixelCount <= Gpu_pixelsRecorded;
}

bool Gpu_setPixel(BitmapData *self, int32_t x, int32_t y, uint32_t color)
{
	lost(self);
	/* (cpuState: its picture is on the CPU at this moment, read or written there: written there too) */
	if (!Gpu_recording || !self->gpuAuto || !self->gpuSurface || self->cpuState != 0) {
		return false;
	}
	if (x < 0 || y < 0 || x >= self->width || y >= self->height) {
		return true;
	}
	set_target(self);
	if (pixelRuns.self != self || pixelRuns.epoch != Gpu_epoch || pixelRuns.end != Gpu_list.count) {
		pixelRuns.n = 0;
	}
	for (int k = pixelRuns.n - 1; k >= 0; k--) {
		GpuCmd *c = &Gpu_list.cmds[pixelRuns.at[k]];
		bool row = c->fy == (float)y && c->dx == (int16_t)shift_of(self) && c->field == field_of(self);
		if (row && c->color == color && c->fx + c->fw == (float)x) {
			c->fw++;
			return true;
		}
		if (row && (float)x >= c->fx && (float)x < c->fx + c->fw) {
			break; /* this one lies over the older ones here */
		}
	}
	fill_cmd(Rectangle_new(x, y, 1, 1), color);
	if (pixelRuns.n == PIXEL_RUNS) {
		memmove(pixelRuns.at, pixelRuns.at + 1, sizeof pixelRuns.at - sizeof pixelRuns.at[0]);
		pixelRuns.n--;
	}
	pixelRuns.at[pixelRuns.n++] = Gpu_list.count - 1;
	pixelRuns.self = self, pixelRuns.epoch = Gpu_epoch, pixelRuns.end = Gpu_list.count;
	return true;
}

static const char *const blendNames[] = {"normal", "multiply", "screen", "add", "overlay", "hardlight", "lighten", "darken",
	"difference", "subtract", "invert", "alpha", "erase", "normal", "plus"};

int Gpu_blendOf(const char *blend)
{
	if (blend == NULL || blend[0] == 'n') { /* "normal", nearly always: no other mode begins so */
		return GPUBLEND_NORMAL;
	}
	for (int i = 1; i < GPUBLEND_REPLACE; i++)
		if (as3_streq(blend, blendNames[i])) {
			return i;
		}
	return GPUBLEND_NORMAL; /* "normal", "layer", "shader" */
}

const char *Gpu_blendName(int mode)
{
	return mode >= 0 && mode <= GPUBLEND_PLUS ? blendNames[mode] : "normal";
}

/* layer bitmaps of this frame: a draw the GPU cannot record as it is (a clip rectangle, colour
   offsets) is drawn into one on the CPU first and recorded as a plain copy of it. A recorded command
   reads the pixels when the frame is played: they live until the next Gpu_beginFrame. */

static BitmapData *bake_layer(int32_t w, int32_t h)
{
	if (bakeUsed >= BAKE_POOL) {
		return NULL;
	}
	BitmapData *bd = bakePool[bakeUsed];
	if (bd == NULL || bd->width < w || bd->height < h) {
		int32_t nw = bd != NULL && bd->width > w ? bd->width : w, nh = bd != NULL && bd->height > h ? bd->height : h;
		bd = BitmapData_new(nw, nh, true, 0);
		if (bd == NULL) {
			return NULL;
		}
		bakePool[bakeUsed] = bd;
	}
	bakeUsed++;
	BitmapData_fillRect(bd, Rectangle_new(0, 0, w, h), 0); /* a CPU bitmap: never recorded */
	return bd;
}

/* THE BAKED PICTURES THAT COME AGAIN: the same source through the same matrix and colours as in an earlier frame (a tinted
   button: GROW CUBE drew 5 of them on the CPU and uploaded them in every frame, 8% of it, for pictures that did not
   change). The first time only what it was made of is noted: a tint that changes every frame would take a bitmap each */
typedef struct KeptBake {
	const BitmapData *source;
	uint32_t gen;
	Matrix m;
	ColorTransform ct;
	bool smoothing;
	int32_t w, h;
	BitmapData *picture; /* NULL: seen once */
	uint32_t used;       /* the frame it was drawn in last */
} KeptBake;
#define KEPT_BAKES 48
#define KEPT_BAKE_FRAMES 120u
static KeptBake kept[KEPT_BAKES];
int Gpu_bakesKept; /* draws that needed no baking (a test counts them) */

static void kept_age(void)
{
	for (int i = 0; i < KEPT_BAKES; i++)
		if (kept[i].source != NULL && frameNo - kept[i].used > KEPT_BAKE_FRAMES) {
			memset(&kept[i], 0, sizeof kept[i]); /* (globals: they keep the bitmaps alive) */
		}
}

/* the place of this picture; *hit: it was there. NULL: every place was used in this frame */
static KeptBake *kept_find(const BitmapData *source, const Matrix *m, const ColorTransform *ct, bool smoothing, int32_t w, int32_t h, bool *hit)
{
	KeptBake *old = NULL;
	for (int i = 0; i < KEPT_BAKES; i++) {
		KeptBake *k = &kept[i];
		if (k->source == source && k->gen == source->gen && k->w == w && k->h == h && k->smoothing == smoothing && k->m.a == m->a && k->m.b == m->b &&
			k->m.c == m->c && k->m.d == m->d && k->m.tx == m->tx && k->m.ty == m->ty && k->ct.redMultiplier == ct->redMultiplier &&
			k->ct.greenMultiplier == ct->greenMultiplier && k->ct.blueMultiplier == ct->blueMultiplier && k->ct.alphaMultiplier == ct->alphaMultiplier &&
			k->ct.redOffset == ct->redOffset && k->ct.greenOffset == ct->greenOffset && k->ct.blueOffset == ct->blueOffset &&
			k->ct.alphaOffset == ct->alphaOffset) {
			k->used = frameNo;
			*hit = true;
			return k;
		}
		if ((k->source == NULL || k->used != frameNo) && (old == NULL || (old->source != NULL && (k->source == NULL || k->used < old->used)))) {
			old = k;
		}
	}
	*hit = false;
	if (old != NULL) {
		*old = (KeptBake){.source = source, .gen = source->gen, .m = *m, .ct = *ct, .smoothing = smoothing, .w = w, .h = h, .used = frameNo};
	}
	return old;
}

/* Gpu_gradientStrip: the colours of a gradient along one axis, a strip bitmap of this frame stretched over
   the rectangle (a GPU surface or picture). Own pool, one bitmap per strip of a frame, the size it was made
   with: a reused one of another size would upload more than its own pixels. */
bool Gpu_records(const BitmapData *bd)
{
	return active(bd);
}

bool Gpu_gradientStripRoom(void)
{
	return stripUsed < STRIP_POOL;
}

bool Gpu_gradientStrip(BitmapData *self, int32_t x, int32_t y, int32_t w, int32_t h, const uint32_t *colors, bool vertical)
{
	lost(self);
	if (!active(self) || w <= 0 || h <= 0 || stripUsed >= STRIP_POOL) {
		return false;
	}
	int32_t n = vertical ? h : w, sw = vertical ? 1 : n, sh = vertical ? n : 1;
	BitmapData *bd = stripPool[stripUsed];
	if (bd == NULL || bd->width != sw || bd->height != sh) {
		bd = BitmapData_new(sw, sh, true, 0);
		if (bd == NULL) {
			return false;
		}
		stripPool[stripUsed] = bd;
	}
	stripUsed++;
	bool was = Gpu_recording;
	Gpu_recording = false; /* a CPU bitmap of its own: written here, never recorded */
	/* marked written FIRST: a strip shared by a view (the PC player's copy of it, flash.h copy on write) gets
	   pixels of its own there, and the colours must go into those. The pointer taken before was the old block,
	   the view's: the strip kept the colours of the frame before (Kingdom's sky drawn with the haze's, tests
	   @gfx_strip_shared) */
	BITMAP_WRITTEN(bd);
	uint32_t *px = BitmapData_pixelsNow(bd);
	Gpu_recording = was;
	if (px == NULL) {
		return false;
	}
	for (int32_t i = 0; i < n; i++)
		px[i] = colors[i];
	bd->solid = false;
	set_target(self);
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	use_src(c, bd);
	c->sw = (float)sw, c->sh = (float)sh;
	/* strip pixel -> target: stretched across the other axis, one strip pixel per pixel along its own */
	c->a = vertical ? (float)w : 1, c->d = vertical ? 1 : (float)h;
	c->tx = (float)x, c->ty = (float)y;
	c->blend = GPUBLEND_NORMAL;
	return true;
}

bool Gpu_fillBlend(BitmapData *self, Rectangle rect, uint32_t color)
{
	if (!active(self)) {
		return false;
	}
	set_target(self);
	fill_cmd(rect, color);
	return true;
}

/* ---- GPU filters (prototype, gpu.h Gpu_surfaceFilters) -----------------------------------------
   A changing filtered object draws its tree into a GPU surface, runs each filter as recorded draws between
   surfaces (GPUCMD_IMAGE with GPUBLEND_PLUS for a box blur's weighted sum), and draws the result onto its
   target. All commands are existing IMAGE/FILL ones: the 3DS plays them on its render targets and the PC
   reference player plays them into the surfaces' CPU pixels (play_plus below). */

#define FILTER_LAYERS 10
#define FILTER_OWNERS 12
#define FILTER_IDLE 4 /* scan variants are dropped soon: 7 held filter surfaces left no VRAM for a mask layer */
#define FILTER_LARGEST_W 512
#define FILTER_LARGEST_H 512

static struct {
	BitmapData *bd;
	int capW, capH;   /* reusable capacity, including a short last band of rows */
	bool busy;
	uint32_t idle;
} filterPool[FILTER_LAYERS];

static struct {
	BitmapData *owner;
	BitmapData *scratch[2];
} filterOwners[FILTER_OWNERS];

static void filter_drop(int k)
{
	if (filterPool[k].bd != NULL) {
		BitmapData_dispose(filterPool[k].bd);
		filterPool[k].bd = NULL;
	}
	filterPool[k].capW = filterPool[k].capH = 0;
	filterPool[k].busy = false;
	filterPool[k].idle = 0;
}

static int filter_cap(int v)
{
	int p = 64;
	while (p < v) {
		p <<= 1;
	}
	return p;
}

/* once a frame: a surface not used for a while gives its video memory back */
static void filter_age(void)
{
	for (int k = 0; k < FILTER_LAYERS; k++) {
		if (filterPool[k].bd != NULL && (filterPool[k].idle > FILTER_IDLE || filterPool[k].bd->gpuLost)) {
			filter_drop(k);
		} else if (filterPool[k].bd != NULL) {
			filterPool[k].idle++;
		}
		filterPool[k].busy = false; /* (a caller always gives its surfaces back; recover if not) */
	}
	for (int k = 0; k < FILTER_OWNERS; k++) {
		filterOwners[k].owner = NULL;
		filterOwners[k].scratch[0] = filterOwners[k].scratch[1] = NULL;
	}
}

BitmapData *Gpu_filterLayer(const BitmapData *target, int w, int h)
{
	if (!Gpu_surfaceFilters || target == NULL || !active(target) || w <= 0 || h <= 0 ||
		w > FILTER_LARGEST_W || h > FILTER_LARGEST_H) {
		return NULL;
	}
	int cw = filter_cap(w), ch = filter_cap(h);
	int slot = -1, fallback = -1;
	for (int k = 0; k < FILTER_LAYERS; k++) {
		if (filterPool[k].bd != NULL && !filterPool[k].busy && filterPool[k].capW == cw && filterPool[k].capH == ch) {
			slot = k;
			break;
		}
		if (filterPool[k].bd != NULL && !filterPool[k].busy && filterPool[k].capW >= cw && filterPool[k].capH >= h &&
				(fallback < 0 || (filterPool[k].capW + filterPool[k].capH < filterPool[fallback].capW + filterPool[fallback].capH))) {
			fallback = k;
		}
	}
	if (slot < 0) {
		slot = fallback;
	}
	if (slot < 0) {
		for (int k = 0; k < FILTER_LAYERS && slot < 0; k++) {
			if (filterPool[k].bd == NULL) {
				slot = k;
			}
		}
		for (int k = 0; k < FILTER_LAYERS && slot < 0; k++) {
			if (!filterPool[k].busy) {
				slot = k;
			}
		}
		if (slot < 0) {
			return NULL; /* every surface in use by a nested filter */
		}
		if (Gpu_surfaceRoom != NULL && !Gpu_surfaceRoom(cw, ch, false)) {
			/* A 185-row filter may fit when 256 rows do not (rows_of on 3DS).
			   Prefer the normal bucket for sharing across changing sizes. */
			if (ch < 256 || h > ch * 3 / 4 || !Gpu_surfaceRoom(cw, ch * 3 / 4, false)) {
				return NULL;
			}
			ch = ch * 3 / 4;
		}
		if (filterPool[slot].bd != NULL) {
			filter_drop(slot);
		}
		BitmapData *bd = BitmapData_new(cw, ch, true, 0);
		if (bd == NULL) {
			return NULL;
		}
		bd->gpuSurface = true;
		bd->gpuScratch = true;
		filterPool[slot].bd = bd;
		filterPool[slot].capW = cw;
		filterPool[slot].capH = ch;
	}
	filterPool[slot].busy = true;
	filterPool[slot].idle = 0;
	return filterPool[slot].bd;
}

static void filter_release(BitmapData *bd)
{
	if (bd == NULL) {
		return;
	}
	for (int k = 0; k < FILTER_OWNERS; k++) {
		if (filterOwners[k].scratch[0] == bd) {
			filterOwners[k].scratch[0] = NULL;
		}
		if (filterOwners[k].scratch[1] == bd) {
			filterOwners[k].scratch[1] = NULL;
		}
	}
	for (int k = 0; k < FILTER_LAYERS; k++) {
		if (filterPool[k].bd == bd) {
			filterPool[k].busy = false;
			filterPool[k].idle = 0;
			return;
		}
	}
}

void Gpu_filterFree(BitmapData *bd)
{
	filter_release(bd);
}

/* an object's cached filter source picture stays on the CPU: drawn into a filter layer it would otherwise be
   promoted to a surface after two frames, and the CPU path could no longer copy its pixels */
void Gpu_filterSource(BitmapData *bd)
{
	if (bd != NULL) {
		bd->gpuNoAuto = true;
	}
}

bool Gpu_filterAttach(BitmapData *owner, BitmapData *s1, BitmapData *s2)
{
	if (!Gpu_surfaceFilters || owner == NULL) {
		return false;
	}
	int slot = -1, first = -1;
	for (int k = 0; k < FILTER_OWNERS; k++) {
		if (filterOwners[k].owner == owner) {
			slot = k;
		} else if (filterOwners[k].owner == NULL && first < 0) {
			first = k;
		}
	}
	if (slot < 0) {
		slot = first;
	}
	if (slot < 0) {
		return false;
	}
	filterOwners[slot].owner = owner;
	filterOwners[slot].scratch[0] = s1;
	filterOwners[slot].scratch[1] = s2;
	return true;
}

static BitmapData *filter_scratch(const BitmapData *owner, int k)
{
	for (int i = 0; i < FILTER_OWNERS; i++) {
		if (filterOwners[i].owner == owner) {
			return k >= 0 && k < 2 ? filterOwners[i].scratch[k] : NULL;
		}
	}
	return NULL;
}

void Gpu_filterDone(BitmapData *owner)
{
	if (owner == NULL) {
		return;
	}
	for (int k = 0; k < FILTER_OWNERS; k++) {
		if (filterOwners[k].owner == owner) {
			BitmapData *s1 = filterOwners[k].scratch[0], *s2 = filterOwners[k].scratch[1];
			filterOwners[k].owner = NULL;
			filterOwners[k].scratch[0] = filterOwners[k].scratch[1] = NULL;
			filter_release(s1);
			filter_release(s2);
			break;
		}
	}
	filter_release(owner);
}

/* one textured rectangle: source (sx, sy, sw, sh) of src stretched over destination (dx, dy, dw, dh) of dst.
   tint[3] scales all four channels (tint[0..2] = 1), blend is a GPUBLEND_. The corners stay inside both surfaces. */
static void filter_image_tint(BitmapData *dst, const BitmapData *src, int sx, int sy, int sw, int sh,
	int dx, int dy, int dw, int dh, float r, float g, float b, float weight, int blend)
{
	if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || !(weight > 0.0f)) {
		return;
	}
	set_target(dst);
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	use_src(c, (BitmapData *)src);
	c->sx = (float)sx, c->sy = (float)sy, c->sw = (float)sw, c->sh = (float)sh;
	float a = (float)dw / (float)sw, d = (float)dh / (float)sh;
	c->a = a, c->b = 0, c->c = 0, c->d = d;
	c->tx = (float)dx - a * (float)sx;
	c->ty = (float)dy - d * (float)sy;
	c->tint[0] = r, c->tint[1] = g, c->tint[2] = b;
	c->tint[3] = weight;
	c->blend = (uint8_t)blend;
	c->smooth = 0;
}

static void filter_image_rect(BitmapData *dst, const BitmapData *src, int sx, int sy, int sw, int sh,
	int dx, int dy, int dw, int dh, float weight, int blend)
{
	filter_image_tint(dst, src, sx, sy, sw, sh, dx, dy, dw, dh, 1.0f, 1.0f, 1.0f, weight, blend);
}

/* a weighted additive copy (GPUBLEND_PLUS): weights above 1 become several copies (tint alpha is at most 1) */
static void filter_add_piece(BitmapData *dst, const BitmapData *src, int sx, int sy, int sw, int sh,
	int dx, int dy, int dw, int dh, double weight)
{
	if (!(weight > 0.0) || sw <= 0 || sh <= 0) {
		return;
	}
	while (weight > 1.000001) {
		filter_image_rect(dst, src, sx, sy, sw, sh, dx, dy, dw, dh, 1.0f, GPUBLEND_PLUS);
		weight -= 1.0;
	}
	if (weight > 1e-5) {
		filter_image_rect(dst, src, sx, sy, sw, sh, dx, dy, dw, dh, (float)weight, GPUBLEND_PLUS);
	}
}

/* The taps of one pass of a box blur of width b (filters.c blur_box: whole ones, and one that counts in part at each end): every
   one up to eleven, else nine bins across the box (kept small: a quad per bin and side) */
#define FILTER_MAX_TAPS 11
#define FILTER_BINS 9
typedef struct { int off; float weight; } FilterTap;
static int filter_taps(double b, FilterTap *taps)
{
	if (!(b > 1)) {
		return 0;
	}
	if (b > 255) {
		b = 255;
	}
	int full = (int)(b * 0.5 - 0.5);
	double part = b * 0.5 - full - 0.5;
	int r = part > 0 ? full + 1 : full, total = 2 * r + 1;
	int n = total <= FILTER_MAX_TAPS ? total : FILTER_BINS, pos = 0;
	for (int i = 0; i < n; i++) {
		int end = (int)(((long long)(i + 1) * total + n / 2) / n);
		double weight = end - pos;
		if (part > 0 && (i == 0 || i == n - 1)) {
			weight -= 1 - part;
		}
		taps[i].off = (pos + end - 1) / 2 - r;
		taps[i].weight = (float)(weight / b);
		pos = end;
	}
	/* in whole steps of 1/255, as the console draws them, and 255 of them: 0.1 + 0.8 + 0.1 became 26 + 204 + 26, and a canvas blurred
	   again and again grew brighter (Waterlollies, 2026-12-25). What is over or missing goes to the middle one and
	   to pairs beside it, one each: both sides stay alike */
	int whole[FILTER_MAX_TAPS], left = 255;
	const int mid = n / 2;
	for (int i = 0; i < n; i++) {
		whole[i] = (int)(taps[i].weight * 255.0f + 0.499f);
		left -= whole[i];
	}
	const int one = left < 0 ? -1 : 1;
	if ((left & 1) != 0) {
		whole[mid] += one;
		left -= one;
	}
	for (int k = 1; left != 0; k = k < mid ? k + 1 : 1) {
		whole[mid - k] += one, whole[mid + k] += one;
		left -= 2 * one;
	}
	for (int i = 0; i < n; i++)
		taps[i].weight = (float)whole[i] / 255.0f;
	return n;
}

/* horizontal box blur of a w x h surface from src to dst (dst cleared first): clamped at x = 0 and x = w - 1,
   weights multiplied by scale */
static void filter_hpass(BitmapData *dst, const BitmapData *src, int w, int h, double b, double scale)
{
	Gpu_fillRect(dst, Rectangle_new(0, 0, w, h), 0);
	FilterTap taps[FILTER_MAX_TAPS];
	int n = filter_taps(b, taps);
	for (int i = 0; i < n; i++) {
		int k = taps[i].off;
		double wt = (double)taps[i].weight * scale;
		if (k == 0) {
			filter_add_piece(dst, src, 0, 0, w, h, 0, 0, w, h, wt);
		} else if (k > 0) {
			int inner = w - k;
			if (inner > 0) {
				filter_add_piece(dst, src, k, 0, inner, h, 0, 0, inner, h, wt);
			}
			int strip = k < w ? k : w;
			filter_add_piece(dst, src, w - 1, 0, 1, h, w - strip, 0, strip, h, wt);
		} else {
			int m = -k, inner = w - m;
			if (inner > 0) {
				filter_add_piece(dst, src, 0, 0, inner, h, m, 0, inner, h, wt);
			}
			int strip = m < w ? m : w;
			filter_add_piece(dst, src, 0, 0, 1, h, 0, 0, strip, h, wt);
		}
	}
}

/* vertical box blur, clamped at y = 0 and y = h - 1 */
static void filter_vpass(BitmapData *dst, const BitmapData *src, int w, int h, double b, double scale)
{
	Gpu_fillRect(dst, Rectangle_new(0, 0, w, h), 0);
	FilterTap taps[FILTER_MAX_TAPS];
	int n = filter_taps(b, taps);
	for (int i = 0; i < n; i++) {
		int k = taps[i].off;
		double wt = (double)taps[i].weight * scale;
		if (k == 0) {
			filter_add_piece(dst, src, 0, 0, w, h, 0, 0, w, h, wt);
		} else if (k > 0) {
			int inner = h - k;
			if (inner > 0) {
				filter_add_piece(dst, src, 0, k, w, inner, 0, 0, w, inner, wt);
			}
			int strip = k < h ? k : h;
			filter_add_piece(dst, src, 0, h - 1, w, 1, 0, h - strip, w, strip, wt);
		} else {
			int m = -k, inner = h - m;
			if (inner > 0) {
				filter_add_piece(dst, src, 0, 0, w, inner, 0, m, w, inner, wt);
			}
			int strip = m < h ? m : h;
			filter_add_piece(dst, src, 0, 0, w, 1, 0, 0, w, strip, wt);
		}
	}
}

/* blur passes ping-ponging between cur and other; finalScale multiplies the last pass (a shadow's scale) */
static BitmapData *filter_blur_run(BitmapData *cur, BitmapData *other, int w, int h, double bx, double by, int passes, double finalScale)
{
	for (int p = 0; p < passes; p++) {
		if (bx > 1) {
			double sc = p == passes - 1 && !(by > 1) ? finalScale : 1.0;
			filter_hpass(other, cur, w, h, bx, sc);
			BitmapData *sw = cur;
			cur = other;
			other = sw;
		}
		if (by > 1) {
			double sc = p == passes - 1 ? finalScale : 1.0;
			filter_vpass(other, cur, w, h, by, sc);
			BitmapData *sw = cur;
			cur = other;
			other = sw;
		}
	}
	return cur;
}

/* a surface's rectangle drawn at another size, smoothed, over what was there */
static void filter_resize(BitmapData *dst, const BitmapData *src, int sw, int sh, int dw, int dh)
{
	const int before = Gpu_list.count;
	filter_image_rect(dst, src, 0, 0, sw, sh, 0, 0, dw, dh, 1.0f, GPUBLEND_REPLACE);
	if (Gpu_list.count > before) {
		Gpu_list.cmds[Gpu_list.count - 1].smooth = 1;
	}
}

/* half as large: each pixel is the mean of four. What lies beside an odd edge is cleared first (a surface is larger than its picture) */
static void filter_half(BitmapData *dst, BitmapData *src, int *w, int *h)
{
	if ((*w & 1) != 0 && *w < src->width) {
		Gpu_fillRect(src, Rectangle_new(*w, 0, 1, *h + 1), 0);
	}
	if ((*h & 1) != 0 && *h < src->height) {
		Gpu_fillRect(src, Rectangle_new(0, *h, *w + 1, 1), 0);
	}
	*w = (*w + 1) / 2, *h = (*h + 1) / 2;
	filter_resize(dst, src, 2 * *w, 2 * *h, *w, *h);
}

/* ADAPTATION: A BLUR ON THE STAGE IS NOT MADE FINER THAN THE SCREEN SHOWS IT (DisplayObject.blurStep has the same for an object that is only
   blurred). Each sample of a blur is a whole layer for the GPU, up to eleven for a pass along one axis: Waterlollies' glowing scenes at 7680 to 7950 took 130 ms a frame
   of a New 3DS's GPU [estimated, platform/common/gpu_cost.h], which Azahar does not show (2026-12-31). Where the stage is seen at half its size or
   less, the picture is halved first, or quartered when at least four samples remain along both axes, blurred there, and drawn back to its size. The object that a glow
   belongs to is not touched. T: @glow_shown */
int Gpu_filterStep;
static int soft_step(int w, int h, double bx, double by)
{
	if (Gpu_filterStep < 1 || !(Gpu_shownScale > 0) || Gpu_shownScale > 0.5 || (int64_t)w * h < 4096 || (bx > 1 && bx < 3) || (by > 1 && by < 3)) {
		return 1;
	}
	/* (a layer that has a pixel for two of the stage's already: halved again only where four samples remain) */
	const int least = Gpu_filterStep == 1 ? 1 : 2, most = bx * Gpu_filterStep >= 16 && by * Gpu_filterStep >= 16 ? 4 : 2;
	return Gpu_filterStep >= most ? 1 : most / least;
}
static BitmapData *filter_soft_run(BitmapData *cur, BitmapData *other, int w, int h, double bx, double by, int passes, double finalScale)
{
	const int step = soft_step(w, h, bx, by);
	if (step == 1) {
		return filter_blur_run(cur, other, w, h, bx, by, passes, finalScale);
	}
	int sw = w, sh = h;
	for (int k = 1; k < step; k *= 2) {
		filter_half(other, cur, &sw, &sh);
		BitmapData *done = cur;
		cur = other, other = done;
	}
	BitmapData *small = filter_blur_run(cur, other, sw, sh, bx / step, by / step, passes, finalScale);
	other = small == cur ? other : cur;
	filter_resize(other, small, sw, sh, sw * step, sh * step);
	return other;
}

static void replace_rect(BitmapData *dst, const BitmapData *src, int sx, int sy, int w, int h, int dx, int dy)
{
	filter_image_rect(dst, src, sx, sy, w, h, dx, dy, w, h, 1.0f, GPUBLEND_REPLACE);
}

/* how far a pixel looks to a side in one pass (filter_taps) */
static int filter_reach(double b)
{
	if (!(b > 1)) {
		return 0;
	}
	b = b > 255 ? 255 : b;
	int full = (int)(b * 0.5 - 0.5);
	return b * 0.5 - full - 0.5 > 0 ? full + 1 : full;
}

/* A BLUR OF A CANVAS IN PLACE, IN TILES: trails, a picture of the stage's size blurred a little again and again (BitmapData.applyFilter). No
   filter surface is that large, so the canvas was read back, blurred by the CPU (120 ms for 720x576, Azahar) and sent up whole. Each tile is
   put together with a margin as wide as the blur reaches, blurred, and its middle put back. The margins above and to the left were written
   by then: `kept` has them as they were, one row of strips from the row of tiles above and one that this row leaves, and the last tile's
   right edge. ADAPTATION: each tap rounds to 1/255, as every blur on the GPU.
   Smaller tiles where three large ones find no room: 300 ms on the CPU, in every fifth frame, for want of 768 KB of video memory
   (Waterlollies, Azahar, 64 MB, 2026-12-25) */
static const struct { int w, h; } CANVAS_TILES[] = {{512, 128}, {256, 128}, {256, 64}, {128, 64}};
#define CANVAS_REACH 16
static bool canvas_blur(BitmapData *canvas, int w, int h, double bx, double by, int passes)
{
	const int rx = filter_reach(bx) * passes, ry = filter_reach(by) * passes;
	if (rx > CANVAS_REACH || ry > CANVAS_REACH) {
		return false;
	}
	BitmapData *layer[3] = {NULL, NULL, NULL};
	int tileW = 0, cw = 0, ch = 0, cols = 0;
	for (size_t k = 0; k < sizeof CANVAS_TILES / sizeof CANVAS_TILES[0] && layer[2] == NULL; k++) {
		tileW = CANVAS_TILES[k].w, cw = tileW - 2 * rx, ch = CANVAS_TILES[k].h - 2 * ry, cols = (w + cw - 1) / cw;
		if (2 * cols * ry > CANVAS_TILES[k].h) {
			continue;
		}
		for (int i = 0; i < 3; i++) {
			layer[i] = Gpu_filterLayer(canvas, tileW, CANVAS_TILES[k].h);
			if (layer[i] == NULL) {
				while (i-- > 0) {
					filter_release(layer[i]);
				}
				break;
			}
		}
	}
	if (layer[2] == NULL) {
		return false;
	}
	BitmapData *const tile = layer[0], *const other = layer[1], *const kept = layer[2];
	const int edgeAt = tileW - rx; /* in `kept`: the right edge of the tile before; the strips lie to its left */
	for (int row = 0, y0 = 0; y0 < h; row++, y0 += ch) {
		const int y1 = y0 + ch < h ? y0 + ch : h, top = y0 > 0 ? ry : 0, low = y1 + ry < h ? y1 + ry : h;
		for (int col = 0, x0 = 0; x0 < w; col++, x0 += cw) {
			const int x1 = x0 + cw < w ? x0 + cw : w, left = x0 > 0 ? rx : 0, right = x1 + rx < w ? x1 + rx : w;
			const int tw = left + right - x0, th = top + low - y0;
			replace_rect(tile, canvas, x0, y0, right - x0, low - y0, left, top);
			replace_rect(tile, kept, edgeAt, 0, left, th, 0, 0);
			const int above = ((row + 1) & 1) * cols, here = (row & 1) * cols;
			if (top > 0) {
				replace_rect(tile, kept, 0, (above + col) * ry, x1 - x0, ry, left, 0);
				replace_rect(tile, kept, 0, (above + col + 1) * ry, right - x1, ry, left + x1 - x0, 0);
			}
			if (right > x1) {
				replace_rect(kept, tile, left + x1 - x0 - rx, 0, rx, th, edgeAt, 0);
			}
			if (low > y1) {
				replace_rect(kept, tile, left, top + y1 - y0 - ry, x1 - x0, ry, 0, (here + col) * ry);
			}
			const BitmapData *res = filter_blur_run(tile, other, tw, th, bx, by, passes, 1.0);
			replace_rect(canvas, res, left, top, x1 - x0, y1 - y0, x0, y0);
		}
	}
	for (int i = 0; i < 3; i++)
		filter_release(layer[i]);
	return true;
}

bool Gpu_filterBlur(BitmapData *target, int32_t w, int32_t h, Number blurX, Number blurY, int32_t passes)
{
	if (!Gpu_surfaceFilters || target == NULL || !target->gpuSurface || w <= 0 || h <= 0 ||
		w > target->width || h > target->height) {
		return false;
	}
	if (!(blurX > 1) && !(blurY > 1)) {
		return true; /* a GPU surface already holds premultiplied pixels: nothing to change */
	}
	if (passes < 1) {
		passes = 1;
	}
	BitmapData *s1 = filter_scratch(target, 0);
	if (s1 == NULL) {
		return canvas_blur(target, w, h, blurX, blurY, passes);
	}
	BitmapData *res = filter_soft_run(target, s1, w, h, blurX, blurY, passes, 1.0);
	if (res != target) {
		filter_image_rect(target, res, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_REPLACE);
	}
	return true;
}

bool Gpu_filterShadow(BitmapData *target, int32_t w, int32_t h, uint32_t rgb, Number blurX, Number blurY, int32_t passes,
	int32_t ox, int32_t oy, Number scale, bool inner, bool knockout, bool hideObject)
{
	if (!Gpu_surfaceFilters || target == NULL || !target->gpuSurface || (!inner && knockout) || !isfinite((double)scale) ||
			w <= 0 || h <= 0 || w > target->width || h > target->height) {
		return false;
	}
	Rectangle all = Rectangle_new(0, 0, w, h);
	if (!(scale > 0.0)) {
		if ((inner && knockout) || (!inner && hideObject)) {
			Gpu_fillRect(target, all, 0); /* the object is hidden (or knocked out): a transparent picture */
		}
		return true; /* lut is all zero: otherwise the shadow changes nothing */
	}
	if (passes < 1) {
		passes = 1;
	}
	int sx0 = ox < 0 ? -ox : 0, sy0 = oy < 0 ? -oy : 0;
	int sx1 = ox > 0 ? w - ox : w, sy1 = oy > 0 ? h - oy : h;
	/* Fast path for crisp black outer DropShadowFilter (no blur, strength*alpha <= 1):
	 * multiplicative tint (0, 0, 0, scale) produces exact (0, 0, 0, src.a * scale) in one draw,
	 * avoiding s2 and halving render-target switches. */
	if (!(blurX > 1) && !(blurY > 1) && !inner && !hideObject && (rgb & 0xFFFFFFu) == 0 && scale <= 1.0) {
		BitmapData *s1 = filter_scratch(target, 0);
		if (s1 == NULL) {
			return false;
		}
		Gpu_fillRect(s1, all, 0);
		if (sx1 > sx0 && sy1 > sy0) {
			filter_image_tint(s1, target, sx0, sy0, sx1 - sx0, sy1 - sy0, sx0 + ox, sy0 + oy,
				sx1 - sx0, sy1 - sy0, 0.0f, 0.0f, 0.0f, (float)scale, GPUBLEND_NORMAL);
		}
		filter_image_rect(s1, target, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_NORMAL);
		filter_image_rect(target, s1, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_REPLACE);
		return true;
	}
	BitmapData *s1 = filter_scratch(target, 0), *s2 = filter_scratch(target, 1);
	if (s1 == NULL || s2 == NULL) {
		return false;
	}
	/* the alpha mask of the source shifted by (ox, oy): outer = source alpha, inner = 255 - source alpha */
	if (inner) {
		Gpu_fillRect(s1, all, 0xFFFFFFFFu);
		if (sx1 > sx0 && sy1 > sy0) {
			filter_image_rect(s1, target, sx0, sy0, sx1 - sx0, sy1 - sy0, sx0 + ox, sy0 + oy,
				sx1 - sx0, sy1 - sy0, 1.0f, GPUBLEND_ERASE);
		}
	} else {
		Gpu_fillRect(s1, all, 0);
		if (sx1 > sx0 && sy1 > sy0) {
			filter_image_rect(s1, target, sx0, sy0, sx1 - sx0, sy1 - sy0, sx0 + ox, sy0 + oy,
				sx1 - sx0, sy1 - sy0, 1.0f, GPUBLEND_PLUS);
		}
	}
	BitmapData *mask, *free;
	if (blurX > 1 || blurY > 1) {
		mask = filter_soft_run(s1, s2, w, h, blurX, blurY, passes, (double)scale);
		free = mask == s1 ? s2 : s1;
	} else {
		Gpu_fillRect(s2, all, 0);
		filter_add_piece(s2, s1, 0, 0, w, h, 0, 0, w, h, (double)scale);
		mask = s2;
		free = s1;
	}
	/* shadow colour with the mask as its alpha: fill opaque colour, multiply both RGB and alpha by the mask */
	Gpu_fillRect(free, all, 0xFF000000u | (rgb & 0xFFFFFFu));
	filter_image_rect(free, mask, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_ALPHA);
	if (inner) {
		filter_image_rect(free, target, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_ALPHA);
		if (knockout) {
			filter_image_rect(target, free, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_REPLACE);
		} else {
			filter_image_rect(target, free, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_NORMAL);
		}
	} else {
		if (!hideObject) {
			filter_image_rect(free, target, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_NORMAL);
		}
		filter_image_rect(target, free, 0, 0, w, h, 0, 0, w, h, 1.0f, GPUBLEND_REPLACE);
	}
	return true;
}

/* A TEXTURED TRIANGLE (flash/raster.c bitmap_triangle). The corners are cut to a box a little larger than the picture when
   some are far outside it (a face just in front of a camera): a fan of at most five commands, each with its own part of the
   bitmap. Inside the box nothing is cut, so each pixel is where the scan lines have it. */
bool (*Gpu_triangleSource)(const BitmapData *src);
#define TRI_FAR 96.0f /* beyond this outside the picture the corners are cut (a large ground face: only its visible part may name pages of a big bitmap) */
#define TRI_BOX 64.0f   /* ... to this far outside it */
#define TRI_BIG_BYTES (4.0 * 1024 * 1024) /* a picture this large (4 bytes a pixel) is never drawn whole when it is far away */
#define TRI_FAR_BYTES (64 * 64 * 4)       /* a picture of this size or more ... */
#define TRI_FAR_SIDE 16                   /* (and not a narrow one) */
/* the pictures with a small copy (quarter_of): a copy nobody drew for a while goes with its texture (Big Pixel Racing's city map:
   1.6 MB and a texture of 2 MB, needed on the title alone) */
#define QUARTERS 64
#define QUARTER_IDLE 120u
static BitmapData *quarters[QUARTERS];
static void quarter_age(void)
{
	for (int i = 0; i < QUARTERS; i++) {
		if (quarters[i] != NULL && (quarters[i]->quarter == NULL || Gpu_frameNo - quarters[i]->quarterUsed > QUARTER_IDLE)) {
			quarters[i]->quarter = NULL;
			quarters[i] = NULL;
		}
	}
}
#define TRI_MINIFY 6.0                    /* ... drawn this many times smaller (by area) is drawn from a small copy (quarter_of) */

/* the part of the polygon in[0..n) on the side of an edge: sign * (p[axis] - limit) >= 0 */
int Gpu_polyCut(GpuPoint *in, int n, GpuPoint *out, int axis, float limit, float sign)
{
	int m = 0;
	for (int i = 0; i < n; i++) {
		const float *a = in[i], *b = in[(i + 1) % n];
		float da = sign * (a[axis] - limit), db = sign * (b[axis] - limit);
		if (da >= 0) {
			out[m][0] = a[0], out[m][1] = a[1], m++;
		}
		if ((da >= 0) != (db >= 0)) {
			float t = da / (da - db);
			out[m][0] = a[0] + (b[0] - a[0]) * t, out[m][1] = a[1] + (b[1] - a[1]) * t, m++;
		}
	}
	return m;
}

uint32_t Gpu_trianglesMade, Gpu_trianglesRefused[8];

/* one GPUCMD_TRI of the corners p, p + 1, p + 2 (the map m: source pixel -> target; det its determinant) */
static void tri_record(const BitmapData *src, float p[3][2], const Number m[6], Number det, const Number mul[4], const float tilt[3])
{
	GpuCmd *c = push();
	Gpu_trianglesMade++;
	c->op = GPUCMD_TRI;
	use_src(c, src);
	c->blend = GPUBLEND_NORMAL;
	if (Stereo_maxShift > 0) {
		float scale = (float)Stereo_maxShift / 8;
		c->fx = tilt[0] * scale, c->fy = tilt[1] * scale, c->fw = tilt[2] * scale;
	}
	Number u0 = INFINITY, u1 = -INFINITY, w0 = INFINITY, w1 = -INFINITY;
	for (int k = 0; k < 3; k++) {
		Number x = p[k][0] - m[4], y = p[k][1] - m[5];
		Number u = (m[3] * x - m[2] * y) / det, w = (m[0] * y - m[1] * x) / det;
		u0 = u < u0 ? u : u0, u1 = u > u1 ? u : u1, w0 = w < w0 ? w : w0, w1 = w > w1 ? w : w1;
		c->tri[2 * k] = p[k][0], c->tri[2 * k + 1] = p[k][1];
	}
	/* the pixels it shows, inside the bitmap */
	u0 = floor(u0 < 0 ? 0 : u0), w0 = floor(w0 < 0 ? 0 : w0);
	u1 = ceil(u1 > src->width ? src->width : u1), w1 = ceil(w1 > src->height ? src->height : w1);
	c->sx = (float)u0, c->sy = (float)w0;
	c->sw = (float)(u1 > u0 ? u1 - u0 : 1), c->sh = (float)(w1 > w0 ? w1 - w0 : 1);
	c->a = (float)m[0], c->b = (float)m[1], c->c = (float)m[2], c->d = (float)m[3], c->tx = (float)m[4], c->ty = (float)m[5];
	c->tint[0] = (float)mul[0], c->tint[1] = (float)mul[1], c->tint[2] = (float)mul[2], c->tint[3] = (float)mul[3];
}

GpuCmd Gpu_triRight(const GpuCmd *c)
{
	GpuCmd r = *c;
	float gx = c->fx, gy = c->fy, g = c->fw;
	for (int k = 0; k < 6; k += 2) {
		r.tri[k] += gx * c->tri[k] + gy * c->tri[k + 1] + g;
	}
	r.a += gx * c->a + gy * c->b, r.c += gx * c->c + gy * c->d, r.tx += gx * c->tx + gy * c->ty + g;
	return r;
}

/* a triangle in target pixels, inside the bitmap (or one edge of it), to the list: nothing of it in the picture is no command; far
   corners cut to a fan */
static void tri_emit(BitmapData *self, const BitmapData *src, float poly[12][2], const Number m[6], Number det, const Number mul[4], const float tilt[3])
{
	float W = (float)self->width, H = (float)self->height;
	float minX = poly[0][0], maxX = poly[0][0], minY = poly[0][1], maxY = poly[0][1];
	for (int k = 1; k < 3; k++) {
		minX = fminf(minX, poly[k][0]), maxX = fmaxf(maxX, poly[k][0]), minY = fminf(minY, poly[k][1]), maxY = fmaxf(maxY, poly[k][1]);
	}
	if (maxX < 0 || minX > W || maxY < 0 || minY > H) {
		return; /* nothing of it in the picture */
	}
	set_target(self);
	if (minX < -TRI_FAR || maxX > W + TRI_FAR || minY < -TRI_FAR || maxY > H + TRI_FAR) {
		float cut[2][12][2];
		memcpy(cut[0], poly, sizeof(float) * 6);
		int from = 0, n = 3;
		n = Gpu_polyCut(cut[from], n, cut[1 - from], 0, -TRI_BOX, 1), from = 1 - from;
		n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 0, W + TRI_BOX, -1) : 0, from = 1 - from;
		n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 1, -TRI_BOX, 1) : 0, from = 1 - from;
		n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 1, H + TRI_BOX, -1) : 0, from = 1 - from;
		for (int k = 1; k + 1 < n; k++) {
			float t[3][2] = {{cut[from][0][0], cut[from][0][1]}, {cut[from][k][0], cut[from][k][1]}, {cut[from][k + 1][0], cut[from][k + 1][1]}};
			tri_record(src, t, m, det, mul, tilt);
		}
		return;
	}
	tri_record(src, (float(*)[2])poly, m, det, mul, tilt);
}

/* A LARGE PICTURE SEEN FROM AFAR. As textures all of it would be needed (Big Pixel Racing's city map, 2880x2321: 20 MB of
   the console's linear memory for a title screen), and on the CPU the scan lines of its few triangles were 40 ms a frame
   (Azahar, 2026-12-22). Its triangles take a copy of a quarter of its width and height, made once.
   ADAPTATION: Flash reads the nearest pixel of the full picture; here it is the mean of four in each 4x4 (at this size a
   pixel of the target covers 6 or more of the picture's: calmer, not sharper). NULL: painted again and again, not worth it */
#define QUARTER 4
#define QUARTER_AGAIN 120u /* frames at least between two copies */
static const BitmapData *quarter_of(const BitmapData *src)
{
	BitmapData *of = (BitmapData *)src;
	of->quarterUsed = Gpu_frameNo;
	if (of->quarter != NULL && of->quarterGen == of->gen) {
		return of->quarter;
	}
	if ((of->quarter != NULL && Gpu_frameNo - of->quarterFrame < QUARTER_AGAIN) || src->ctPending ||
		(src->packed == NULL && src->pixels == NULL) /* one colour, or a view */) {
		return NULL;
	}
	int32_t w = (src->width + QUARTER - 1) / QUARTER, h = (src->height + QUARTER - 1) / QUARTER;
	BitmapData *q = of->quarter != NULL ? of->quarter : BitmapData_new(w, h, src->transparent, 0);
	if (q == NULL) {
		return NULL;
	}
	BITMAP_PIXELS(q);
	BITMAP_WRITTEN(q);
	PackedPixels packed = {0};
	bool isPacked = src->packed != NULL && src->pixels == NULL;
	if (isPacked) {
		packed = Packed_open(src->packed, src->width);
	}
	for (int32_t y = 0; y < h; y++) {
		uint32_t *out = &q->pixels[y * w];
		for (int32_t x = 0; x < w; x++) {
			uint32_t a = 0, r = 0, g = 0, b = 0;
			for (int k = 0; k < 4; k++) {
				int32_t sx = x * QUARTER + (k & 1) * 2, sy = y * QUARTER + (k >> 1) * 2;
				sx = sx < src->width ? sx : src->width - 1, sy = sy < src->height ? sy : src->height - 1;
				uint32_t p = isPacked ? Packed_at(&packed, sx, sy) : src->pixels[sy * src->width + sx];
				uint32_t pa = src->transparent ? p >> 24 : 255;
				a += pa, r += ((p >> 16) & 255) * pa, g += ((p >> 8) & 255) * pa, b += (p & 255) * pa;
			}
			out[x] = a == 0 ? 0 : ((a + 2) / 4) << 24 | ((r + a / 2) / a) << 16 | ((g + a / 2) / a) << 8 | (b + a / 2) / a;
		}
	}
	q->solid = false;
	AS3_STORE_WB(BitmapData *, of->quarter, q);
	of->quarterGen = of->gen, of->quarterFrame = Gpu_frameNo;
	int place = -1;
	for (int i = 0; i < QUARTERS; i++) {
		if (quarters[i] == of) {
			return q;
		}
		place = quarters[i] == NULL ? i : place;
	}
	if (place >= 0) { /* (no place: kept as long as the picture) */
		quarters[place] = of;
	}
	return q;
}

/* v: the corners (target pixels); m: bitmap pixel -> target pixel; mul: the tint. outsideClear: the bitmap is clear beyond its edge (a
   fill that does not repeat): the corners may be anywhere and the triangle is cut to the bitmap; else (it repeats) the corners must
   be within a pixel of the bitmap, or the triangle is not taken */
bool Gpu_triangleAsk(BitmapData *self, const BitmapData *src, const Number v[6], const Number m[6], bool outsideClear, GpuTriangle *t)
{
	if (!active(self) || src == NULL || src->gpuView || src->gpuSurface || src->stageCanvas || src == self || src->width <= 0 ||
		src->height <= 0) {
		Gpu_trianglesRefused[0]++;
		return false;
	}
	if (Gpu_triangleSource != NULL && !Gpu_triangleSource(src)) {
		Gpu_trianglesRefused[1]++;
		return false;
	}
	for (int i = 0; i < 6; i++)
		if (!isfinite(v[i]) || !isfinite(m[i]) || fabs(v[i]) > 1e7 || fabs(m[i]) > 1e7) {
			Gpu_trianglesRefused[2]++;
			return false;
		}
	Number det = m[0] * m[3] - m[1] * m[2], far[6];
	if (!(fabs(det) > 1e-12)) {
		Gpu_trianglesRefused[3]++;
		return false;
	}
	/* seen from afar: the small copy. For every picture, not the large ones only: on Big Pixel Racing's title 30 pictures of cars
	   and houses (256 KB of texture each, for a few pixels of the screen) had no room and were not drawn (Azahar, 2026-12-22) */
	double bytes = (double)src->width * src->height * 4;
	if (bytes >= TRI_FAR_BYTES && src->width >= TRI_FAR_SIDE && src->height >= TRI_FAR_SIDE && fabs(det) < 1.0 / TRI_MINIFY) {
		const BitmapData *small = quarter_of(one_of(src));
		if (small == NULL && bytes >= TRI_BIG_BYTES) {
			Gpu_trianglesRefused[3]++;
			return false;
		}
		if (small != NULL) {
			src = small;
			for (int i = 0; i < 4; i++) {
				far[i] = m[i] * QUARTER;
			}
			far[4] = m[4], far[5] = m[5];
			m = far, det *= QUARTER * QUARTER;
		}
	}
	/* the bitmap pixels the corners are at */
	float (*uv)[2] = t->uv;
	bool inside = true;
	for (int k = 0; k < 3; k++) {
		Number x = v[2 * k] - m[4], y = v[2 * k + 1] - m[5];
		Number u = (m[3] * x - m[2] * y) / det, w = (m[0] * y - m[1] * x) / det;
		uv[k][0] = (float)u, uv[k][1] = (float)w;
		if (u < -1 || w < -1 || u > src->width + 1 || w > src->height + 1) {
			if (!outsideClear) {
				Gpu_trianglesRefused[4]++;
				return false; /* a fill that repeats is not a picture of one texture */
			}
		}
		if (u < 0 || w < 0 || u > src->width || w > src->height) {
			inside = false;
		}
	}
	t->src = src, t->inside = inside, t->det = det;
	memset(t->tilt, 0, sizeof t->tilt);
	memcpy(t->m, m, sizeof t->m);
	for (int k = 0; k < 6; k++) {
		t->v[k] = (float)v[k];
	}
	return true;
}

void Gpu_triangleDraw(BitmapData *self, const GpuTriangle *t, const Number mul[4])
{
	const BitmapData *src = t->src;
	const Number *m = t->m;
	Number det = t->det;
	float poly[12][2];
	if (t->inside) {
		memcpy(poly, t->v, sizeof t->v);
		tri_emit(self, src, poly, m, det, mul, t->tilt);
		return;
	}
	/* the CPU path shows nothing beyond the bitmap's edge (a fill that does not repeat), the GPU would stretch the
	   edge pixels: the triangle is cut to the bitmap here, once, for every player */
	float cut[2][12][2];
	memcpy(cut[0], t->uv, sizeof(float) * 6);
	int from = 0, n = 3;
	n = Gpu_polyCut(cut[from], n, cut[1 - from], 0, 0, 1), from = 1 - from;
	n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 0, (float)src->width, -1) : 0, from = 1 - from;
	n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 1, 0, 1) : 0, from = 1 - from;
	n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 1, (float)src->height, -1) : 0, from = 1 - from;
	for (int k = 1; k + 1 < n; k++) {
		const int at[3] = {0, k, k + 1};
		for (int j = 0; j < 3; j++) {
			float u = cut[from][at[j]][0], w = cut[from][at[j]][1];
			poly[j][0] = (float)(m[0] * u + m[2] * w + m[4]), poly[j][1] = (float)(m[1] * u + m[3] * w + m[5]);
		}
		tri_emit(self, src, poly, m, det, mul, t->tilt);
	}
}

bool Gpu_triangle(BitmapData *self, const BitmapData *src, const Number v[6], const Number m[6], const Number mul[4], bool outsideClear, const float *tilt, bool draw)
{
	for (int i = 0; i < 4; i++) {
		if (!isfinite(mul[i])) {
			Gpu_trianglesRefused[2]++;
			return false;
		}
	}
	GpuTriangle t;
	if (!Gpu_triangleAsk(self, src, v, m, outsideClear, &t)) {
		return false;
	}
	if (tilt != NULL) {
		memcpy(t.tilt, tilt, sizeof t.tilt);
	}
	if (draw) {
		Gpu_triangleDraw(self, &t, mul);
	}
	return true;
}

void Gpu_mosaicPixels(BitmapData *self, int stride)
{
	if (stride < 2 || self == NULL) {
		return;
	}
	BITMAP_PIXELS(self);
	BITMAP_SETTLE(self);
	BITMAP_WRITTEN(self); /* keeps the old pixels for commands that read them this frame */
	for (int32_t y = 0; y < self->height; y++) {
		for (int32_t x = 0; x < self->width; x++) {
			self->pixels[y * self->width + x] = self->pixels[(y - y % stride) * self->width + (x - x % stride)];
		}
	}
	self->solid = false;
}

bool Gpu_mosaic(BitmapData *self, int stride)
{
	if (!active(self) || !self->gpuView) {
		return false;
	}
	if (stride < 2) {
		return true;
	}
	set_target(self);
	GpuCmd *c = push();
	c->op = GPUCMD_MOSAIC;
	c->color = (uint32_t)stride;
	return true;
}

bool Gpu_colorMatrix(BitmapData *self, Rectangle rect, const Number matrix[20])
{
	/* a camera picture (view) or a GPU surface (translated mode: Flixel's camera buffer, Kingdom's
	   weather.ambientTransform.applyFilter(FlxG.camera.buffer)). Only views were taken: for a surface
	   Gpu_screenFilter then said "done" and the filter was lost (KingdomGen's colours, 2026-11-20,
	   tools/pictures/compare_pictures.py gpu) */
	if (!Gpu_recording || self == NULL || !(self->gpuView || self->gpuSurface)) {
		return false;
	}
	if (Gpu_list.matrixCount >= GPU_MATRICES) {
		return false; /* no room to record it: let the caller fall back instead of dropping the filter */
	}
	set_target(self);
	GpuCmd *c = push();
	c->op = GPUCMD_MATRIX;
	c->color = (uint32_t)Gpu_list.matrixCount;
	memcpy(Gpu_list.matrices[Gpu_list.matrixCount++], matrix, sizeof(Number) * 20);
	c->fx = (float)rect.x, c->fy = (float)rect.y, c->fw = (float)rect.width, c->fh = (float)rect.height;
	return true;
}

static uint32_t channel(uint32_t p, uint32_t component)
{
	/* BitmapDataChannel: 1 red, 2 green, 4 blue, 8 alpha */
	return component == 1 ? (p >> 16) & 255 : component == 2 ? (p >> 8) & 255 : component == 4 ? p & 255 : p >> 24;
}

/* one strip of the reflection: target pixels [x0,x1) x [y0,y1) showing the
   scene through pending.m, displaced by (ddx, ddy) in target pixels */
static void strip(const BitmapData *drawn, const Matrix *toScreen, Number x0, Number y0, Number x1, Number y1, Number ddx, Number ddy,
	bool cont)
{
	Matrix p = pending.m, s = *toScreen;
	/* target <- scene: q = P p - d ; screen <- target: S q */
	Matrix pd = {p.a, p.b, p.c, p.d, p.tx - ddx, p.ty - ddy};
	GpuCmd *c = push();
	c->op = GPUCMD_REFLECT;
	c->target = NULL;
	c->cont = cont;
	c->a = (float)(s.a * pd.a + s.c * pd.b);
	c->b = (float)(s.b * pd.a + s.d * pd.b);
	c->c = (float)(s.a * pd.c + s.c * pd.d);
	c->d = (float)(s.b * pd.c + s.d * pd.d);
	c->tx = (float)(s.a * pd.tx + s.c * pd.ty + s.tx);
	c->ty = (float)(s.b * pd.tx + s.d * pd.ty + s.ty);
	Number det = pd.a * pd.d - pd.b * pd.c;
	Number xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1};
	Number a0 = 1e9, b0 = 1e9, a1 = -1e9, b1 = -1e9;
	for (int i = 0; i < 4; i++) {
		Number u = xs[i] - pd.tx, v = ys[i] - pd.ty;
		Number x = (pd.d * u - pd.c * v) / det, y = (-pd.b * u + pd.a * v) / det;
		a0 = fmin(a0, x), b0 = fmin(b0, y), a1 = fmax(a1, x), b1 = fmax(b1, y);
	}
	a0 = fmax(a0, 0), b0 = fmax(b0, 0);
	a1 = fmin(a1, screen_now()->width), b1 = fmin(b1, screen_now()->height);
	c->sx = (float)a0, c->sy = (float)b0, c->sw = (float)(a1 - a0), c->sh = (float)(b1 - b0);
	memcpy(c->tint, pending.tint, sizeof c->tint);
	(void)drawn;
}

static void reflection_after(const BitmapData *drawn, const BitmapData *alias, const Matrix *toScreen)
{
	if (pending.target == NULL || (drawn != pending.target && alias != pending.target)) {
		return;
	}
	BitmapData *saved = current_target;
	current_target = NULL;
	const BitmapData *t = pending.target;
	if (pending.map == NULL) {
		strip(t, toScreen, 0, 0, t->width, t->height, 0, 0, false);
	} else {
		/* DisplacementMapFilter: out(x,y) = in(x + (C(map)-128)*scaleX/256, ...)
		   sampled per row and per 16-pixel segment */
		bool cont = false;
		for (int32_t y = 0; y < t->height; y++)
			for (int32_t x = 0; x < t->width; x += 16) {
				int32_t mx = (int32_t)(x + 8 - pending.mapPoint.x), my = (int32_t)(y - pending.mapPoint.y);
				Number ddx = 0, ddy = 0;
				if (mx >= 0 && my >= 0 && mx < pending.map->width && my < pending.map->height) {
					uint32_t m = BitmapData_pixelsNow(pending.map)[my * pending.map->width + mx];
					ddx = ((Number)channel(m, pending.cx) - 128) * pending.scaleX / 256;
					ddy = ((Number)channel(m, pending.cy) - 128) * pending.scaleY / 256;
				}
				strip(t, toScreen, x, y, x + 16 < t->width ? x + 16 : t->width, y + 1, as3_floor(ddx), as3_floor(ddy), cont);
				cont = true;
			}
	}
	pending.target = NULL;
	pending.map = NULL;
	current_target = saved;
}

/* Stereo (right eye): every command is played shifted by its Stereo_dx. A layer that covers the left
   (right) screen edge then leaves |dx| columns of that edge uncovered. The world is horizontal and
   continues past the screen edge, so the layer is extended there with its own content: the source
   pixels beside the rectangle when the bitmap has them, otherwise (a layer that is exactly screen
   sized, like the sky or the haze) its edge column stretched over the gap. The extension lies
   outside the screen for the left eye (no shift), so it is invisible there. */
/* A TILE at the edge: what lies beside it in the sheet is another tile, not what lies beside it in the world (a stripe of
   yellow and green item tiles at the left edge of the right eye: Robot Wants Kitty, New 3DS, 2026-12-04). Beside it comes
   the same tile again. A copy is a tile when the copy before or after it is one of the same size from the same sheet, on the
   same grid; a sprite at the edge has nothing beside it. (Gpu_copyJoins does not see copies at the edge: they come here) */
static struct {
	const BitmapData *target, *view, *source;
	Rectangle r;
	Point p;
	int dx;
	uint32_t epoch;
	bool wait; /* it was at the edge, and no tile yet */
} lastCopy;

static void copy_forget(void)
{
	lastCopy.target = lastCopy.view = lastCopy.source = NULL;
	lastCopy.epoch = 0;
	lastCopy.wait = false;
}

static void tile_extend(const BitmapData *source, Rectangle r, Point p, int dx, int W)
{
	int need = dx > 0 ? (int)ceil(p.x + dx) : (int)ceil(W - (p.x + r.width + dx));
	if (need <= 0) {
		return;
	}
	if (need > r.width) {
		need = (int)r.width;
	}
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	use_src(c, (BitmapData *)source);
	c->sx = (float)(dx > 0 ? r.x + r.width - need : r.x), c->sy = (float)r.y, c->sw = (float)need, c->sh = (float)r.height;
	c->a = c->d = 1;
	c->tx = (float)(dx > 0 ? p.x - need : p.x + r.width) - c->sx;
	c->ty = (float)(p.y - r.y);
}

static bool same_grid(const BitmapData *source, Rectangle r, Point p)
{
	Number x = p.x - lastCopy.p.x, y = p.y - lastCopy.p.y;
	return lastCopy.source == source && lastCopy.epoch == Gpu_epoch && lastCopy.target == current_target && lastCopy.view == current_view &&
		lastCopy.dx == Stereo_dx && lastCopy.r.width == r.width && lastCopy.r.height == r.height && (x != 0 || y != 0) &&
		fmod(x, r.width) == 0 && fmod(y, r.height) == 0;
}

/* every copy with a shift, in order (copy_record, and the pieces: only their place) */
static void copy_seen(const BitmapData *source, Rectangle r, Point p, bool wait)
{
	lastCopy.target = current_target, lastCopy.view = current_view, lastCopy.source = source;
	lastCopy.r = r, lastCopy.p = p, lastCopy.dx = Stereo_dx, lastCopy.epoch = Gpu_epoch, lastCopy.wait = wait;
}

static void stereo_extend(const BitmapData *source, Rectangle r, Point p)
{
	int dx = Stereo_dx;
	int W = dx != 0 && !Gpu_noExtend ? edge_width() : 0;
	if (W == 0) {
		return;
	}
	bool full = r.width >= W - 2; /* a screen-sized layer: nothing exists beside it */
	if (r.width < W / 2) { /* a tile or a sprite */
		bool edge = dx > 0 ? p.x <= 0 && p.x + r.width > 0 : p.x < W && p.x + r.width >= W;
		bool tile = same_grid(source, r, p);
		if (tile && lastCopy.wait) {
			tile_extend(source, lastCopy.r, lastCopy.p, dx, W);
		}
		if (tile && edge) {
			tile_extend(source, r, p, dx, W);
		}
		copy_seen(source, r, p, edge && !tile);
		return;
	}
	int need = 0;
	bool left = false;
	if (dx > 0 && p.x <= 0 && p.x + r.width > 0) {
		need = (int)ceil(p.x + dx); /* columns [0, p.x + dx) stay uncovered after the shift */
		left = true;
	} else if (dx < 0 && p.x < W && p.x + r.width >= W) {
		need = (int)ceil(W - (p.x + r.width + dx)); /* columns [p.x + w + dx, W) */
	} else {
		return;
	}
	if (need <= 0) {
		return;
	}
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	use_src(c, (BitmapData *)source);
	c->sh = (float)r.height;
	c->a = c->d = 1;
	c->ty = (float)(p.y - r.y);
	if (left) {
		if (r.x >= need) { /* real content beside the rectangle */
			c->sx = (float)(r.x - need), c->sy = (float)r.y, c->sw = (float)need;
			c->tx = (float)(p.x - r.x); /* continues at the same scale: dest = src + (p.x - r.x) */
		} else if (full) { /* stretch the first column */
			c->sx = (float)r.x, c->sy = (float)r.y, c->sw = 1;
			c->a = (float)need;
			c->tx = (float)(p.x - need) - c->a * c->sx;
		} else {
			Gpu_list.count--; /* nothing to extend with */
			return;
		}
	} else {
		if (r.x + r.width + need <= source->width) {
			c->sx = (float)(r.x + r.width), c->sy = (float)r.y, c->sw = (float)need;
			c->tx = (float)(p.x - r.x);
		} else if (full) { /* stretch the last column */
			c->sx = (float)(r.x + r.width - 1), c->sy = (float)r.y, c->sw = 1;
			c->a = (float)need;
			c->tx = (float)(p.x + r.width) - c->a * c->sx;
		} else {
			Gpu_list.count--;
			return;
		}
	}
}

/* Gpu_autoSurfaces: a GPU picture drawn into a CPU bitmap: that bitmap is composed on the GPU from now on */
static void becomes_surface(BitmapData *self)
{
	if (self == NULL || self->gpuSurface || self->width > 1024 || self->height > 1024 || self->width <= 0 || self->height <= 0) {
		return;
	}
	if (self->ctPending) {
		BitmapData_settleNow(self); /* its first picture is its pixels, and no tint of a CPU picture is left for its draws (@draw_orders) */
	}
	self->gpuSurface = true;
	self->gpuSeed = true;
	self->gpuAuto = true;
	self->cpuState = 0;
	static int told;
	if (Gpu_noteHook != NULL && told++ < 64) {
		char line[120];
		snprintf(line, sizeof line, "GPU: a %dx%d bitmap (%u) is composed on the GPU from now on, frame %u", (int)self->width, (int)self->height,
			(unsigned)self->serial, (unsigned)frameNo);
		Gpu_noteHook(line);
	}
}

/* Gpu_autoSurfaces: `source` is drawn into a recorded picture (the stage picture, a camera buffer, a GPU
   surface). New pixels each time, twice in a row, all made by drawing calls the GPU can record (fill, copy,
   draw: no setPixel, noise, shape or text): a canvas that the game paints again every frame. It is composed
   on the GPU from then on (no CPU drawing, no upload of the whole bitmap every frame). Kingdom's
   PlayState.darkness (filled, a light stamped in per torch, drawn with multiply over the camera: 288x160
   pixels on the CPU and an upload every frame, 2026-11-20). Translated programs draw into camera buffers
   (views), not the stage picture: only the stage picture counted before, so this never happened there.
   A blend mode whose texture needs another form (overlay, darken, invert: platform/3ds/gpu.c form_of)
   cannot read a surface: such a source stays on the CPU.
   Drawn onto the stage picture itself (a translated program's camera buffer, which also gets the game's
   CPU filters: Kingdom's weather colour, recorded as GPUCMD_MATRIX once it is a surface): new pixels twice
   in a row are enough, as before.
   Only large canvases (AUTO_MIN_PIXELS): a surface takes one of the console's few surface slots
   (platform/3ds/gpu.c MAX_SURFACES) and a render target switch per use, while a small bitmap is cheap to
   upload. Kingdom's 32x32 sprite frames and its 288x36 day text took all eight slots (2026-11-21): the
   3DS then showed their first picture forever (the day text stayed opaque white). */
#define AUTO_MIN_PIXELS 16384
#define REPAINT_MIN_PIXELS 65536 /* 256 KB to upload: ~6 ms */
#define REPAINT_FRAMES 60
bool (*Gpu_surfaceRoom)(int w, int h, bool opaque);
bool (*Gpu_readSurface)(BitmapData *self);
bool (*Gpu_playNow)(void);
uint32_t Gpu_playedNow, Gpu_readsLost;
uint32_t Gpu_epoch = 1;

/* promoted only while the platform has a surface slot and the video memory for it: a surface that
   cannot be made goes back to the CPU with pixels a frame old, and is promoted again two frames later:
   the picture flickered between the two (Kingdom, Level Up!, Mode on Azahar: "all surface slots in
   use", 2026-11-21). Video memory too (audit PF-06, 2026-11-25): Split Screen's 320x312 tile map buffer
   found no 1 MB block while the menu's dead 400x300 camera buffer still held its surface; three failed
   surfaces in the first frames sent it to the CPU for good (copyPixels 10-13 ms a frame) long before
   the collection that freed the dead one ended (frame 77). Refused here, it waits on the CPU and is
   promoted once the memory is there (the refusal asks for a collection). */
static void promote(BitmapData *source)
{
	if (Gpu_surfaceRoom != NULL && !Gpu_surfaceRoom((int)source->width, (int)source->height, !source->transparent)) {
		source->shownChanged = 0;
		source->gpuRefused = true; /* (canvas_handed) */
		return;
	}
	becomes_surface(source);
}

/* THE GAME'S CANVAS FROM ITS FIRST DRAW. Flixel makes a new camera buffer at every state; seen to be painted every
   frame only after two frames (shown), it was drawn on the CPU and uploaded until then: 1.4 s at KingdomGen's start
   (the whole scene, its water and filters, twice), 60-450 ms at a state of the Flixel demos (3DS, 2026-12-03). The
   sizes of the canvases that did become surfaces on the stage picture are kept: a new bitmap of such a size, shown by
   a Bitmap (Gpu_stageBitmap), is one at its first draw, while it is still one colour (nothing is lost). A size whose
   canvas was written pixel by pixel (back to the CPU for good) is not taken early any more. */
#define CANVAS_SIZES 8
static struct { int32_t w, h; bool never; } canvasSizes[CANVAS_SIZES];
static int canvas_size(const BitmapData *bd, bool add)
{
	for (int i = 0; i < CANVAS_SIZES; i++) {
		if (canvasSizes[i].w == 0 && add) {
			canvasSizes[i].w = bd->width, canvasSizes[i].h = bd->height;
		}
		if (canvasSizes[i].w == bd->width && canvasSizes[i].h == bd->height) {
			return i;
		}
	}
	return -1;
}

/* A double buffer can be cloned before its front is handed to a Bitmap. Remember only
   serial numbers, never keep a BitmapData alive. An unrelated sheet of the same size
   must still go through strips (@gfx_clone_canvas). */
#define CANVAS_PAIRS 8
static struct { uint32_t front, back; bool onStage; } canvasPairs[CANVAS_PAIRS];
void Gpu_solidClone(const BitmapData *front, const BitmapData *back)
{
	static unsigned next;
	if (Gpu_autoSurfaces && !front->transparent && front->width <= 1024 && front->height <= 1024 &&
		(int64_t)front->width * front->height >= SHEET_LEAST && back != NULL) {
		unsigned i = next++ % CANVAS_PAIRS;
		canvasPairs[i].front = front->serial;
		canvasPairs[i].back = back->serial;
		canvasPairs[i].onStage = front->stageCanvas;
	}
}

static bool back_buffer(const BitmapData *bd)
{
	for (int i = 0; i < CANVAS_PAIRS; i++) {
		if (canvasPairs[i].onStage && canvasPairs[i].back == bd->serial) {
			return true;
		}
	}
	return false;
}

void Gpu_stageBitmap(BitmapData *bd)
{
	if (bd != NULL) {
		bd->stageCanvas = true;
		for (int i = 0; i < CANVAS_PAIRS; i++) {
			if (canvasPairs[i].front == bd->serial) {
				canvasPairs[i].onStage = true;
			}
		}
	}
}

/* A NEW PICTURE EVERY FRAME. Many games do not paint one canvas again and again but make a new BitmapData each frame, paint it and
   give it to the same Bitmap: Death vs Monstars' 680x550 (32 copies a frame, 13 ms on the CPU, then 1.5 MB uploaded: 17 fps of
   30, Azahar, 2026-12-23), the particles of How to Raise a Dragon. Each was seen for one frame only, so none ever became a surface.
   What is kept per size: the pictures of that size shown for the first time in this frame and in the one before. Were they
   new ones SERIES_ROWS frames in a row, all of their picture made by drawing calls, then the next new one is a surface at its
   first draw and gets the very surface of one of the last frame. One of them shown again after all, or a size that is
   written pixel by pixel (canvasSizes never): not any more.
   ADAPTATION: a game that keeps the pictures it showed and reads one again later finds it without what was drawn into it.
   (The pictures are remembered by number and by an address that is not a reference: they may be collected) */
#define SERIES 4
#define SERIES_EACH 6
#define SERIES_ROWS 3
typedef struct CanvasSeries {
	int32_t w, h;
	uint32_t frame; /* the last recorded frame one was shown in */
	int rows, now, before;
	bool broken;
	struct { uintptr_t hidden; uint32_t serial; } last[SERIES_EACH], old[SERIES_EACH];
} CanvasSeries;
static CanvasSeries series[SERIES];

static CanvasSeries *series_of(const BitmapData *bd)
{
	for (int i = 0; i < SERIES; i++) {
		if (series[i].w == bd->width && series[i].h == bd->height) {
			return &series[i];
		}
	}
	return NULL;
}

static void series_shown(BitmapData *bd)
{
	if (bd->width * bd->height < AUTO_MIN_PIXELS || bd == Gpu_screen || bd->gpuView || !Gpu_autoSurfaces || bd->seriesFrame == frameNo) {
		return;
	}
	bool first = bd->seriesFrame == 0;
	bd->seriesFrame = frameNo;
	CanvasSeries *s = series_of(bd);
	if (s == NULL) {
		if (!first || bd->gen != bd->recGen || bd->recGen == 0) {
			return;
		}
		s = &series[0]; /* the one not seen for the longest time */
		for (int i = 1; i < SERIES; i++) {
			s = series[i].frame < s->frame ? &series[i] : s;
		}
		memset(s, 0, sizeof *s);
		s->w = bd->width, s->h = bd->height;
	}
	if (s->frame != frameNo) {
		bool next = frameNo - s->frame <= 2;
		s->rows = next && !s->broken ? s->rows + 1 : 0;
		s->broken = false;
		memcpy(s->old, s->last, sizeof s->old);
		s->before = next ? s->now : 0;
		s->now = 0;
		s->frame = frameNo;
	}
	if (!first || (!bd->gpuSurface && bd->gen != bd->recGen)) {
		s->broken = true;
		s->rows = 0;
	} else if (s->now < SERIES_EACH) {
		s->last[s->now].hidden = AS3_HIDE(bd);
		s->last[s->now++].serial = bd->serial;
	}
}

/* the game disposes of the last picture of such a row and makes the next one after it (Death vs Monstars): the surface stays for
   that one until the frame ends. Given back it was held for two frames more, while the GPU may read it, and two of 2.2 MB do not
   fit: 21 fps became 11 (Azahar, 2026-12-24) */
bool Gpu_seriesNext(const BitmapData *bd)
{
	const CanvasSeries *s = bd->gpuAuto && bd->seriesFrame != 0 ? series_of(bd) : NULL;
	return s != NULL && !s->broken && s->rows >= SERIES_ROWS && frameNo - bd->seriesFrame <= 2;
}

/* a new bitmap of such a size, at its first draw: true when it is a surface now */
static bool series_next(BitmapData *bd)
{
	CanvasSeries *s = bd->solid && bd->seriesFrame == 0 ? series_of(bd) : NULL;
	int k = s != NULL ? canvas_size(bd, true) : -1;
	if (s == NULL || s->rows < SERIES_ROWS || s->broken || frameNo - s->frame > 2 || (k >= 0 && canvasSizes[k].never)) {
		return false;
	}
	bool now = s->frame == frameNo; /* one of this frame was shown already */
	int n = now ? s->before : s->now;
	for (int i = 0; i < n; i++) {
		uintptr_t hidden = now ? s->old[i].hidden : s->last[i].hidden;
		BitmapData *from = AS3_UNHIDE(BitmapData *, hidden);
		if (hidden == 0 || !as3_gc_is_live(from) || from->serial != (now ? s->old[i].serial : s->last[i].serial) || !from->gpuSurface || !from->gpuAuto ||
			from->gpuLost || from->seriesFrame == frameNo || from->width != bd->width || from->height != bd->height) {
			continue;
		}
		bool used = false;
		for (int j = 0; j < Gpu_list.count && !used; j++) {
			used = Gpu_list.cmds[j].target == from || Gpu_list.cmds[j].src == from;
		}
		if (used) {
			continue;
		}
		bool moved = Gpu_moveSurface != NULL && Gpu_moveSurface(from, bd);
		from->gpuSurface = from->gpuAuto = from->gpuSeed = from->gpuEarly = from->gpuRoomWait = false;
		from->cpuState = 0;
		if (!moved && Gpu_releaseTexture != NULL) {
			Gpu_releaseTexture(from);
		}
		if (now) {
			s->old[i].hidden = 0;
		} else {
			s->last[i].hidden = 0;
		}
		if (moved) {
			becomes_surface(bd);
		}
		break;
	}
	if (!bd->gpuSurface) {
		promote(bd);
	}
	bd->gpuEarly = bd->gpuSurface;
	return bd->gpuSurface;
}

static void canvas_early(BitmapData *self)
{
	if (self != NULL && self->gpuAlias != NULL) {
		alias_own(self, false);
	}
	/* one colour (its first draw), or refused a surface for room at it and waiting since (gpuRoomWait) */
	if (self == NULL || self->gpuSurface || !Gpu_autoSurfaces || !Gpu_recording || !(self->solid || self->gpuRoomWait) ||
		self->gpuView || self->gpuNoAuto || self->ctPending || self == Gpu_screen || self->width * self->height < AUTO_MIN_PIXELS) {
		return;
	}
	if (series_next(self)) {
		return;
	}
	/* A CANVAS REFUSED FOR ROOM TRIES AGAIN. At a new state the last one's surfaces hold the video memory until the
	   collection gives them back: the new canvas, one colour only at its first draw, was refused there. Its later frames
	   each changed it once in a way the GPU cannot record (shown resets for that), so neither path took it again: Kingdom's
	   whole picture was drawn on the CPU after a game over, 60 -> 5 fps (2026-12-10). It asks again at a draw of a later
	   frame, once a frame (each refusal probes the video memory and asks for a collection); its CPU pixels are the new
	   surface's first picture (gpuSeed), so nothing drawn before is lost. */
	if (!self->solid && self->gpuRoomTried == frameNo) {
		return;
	}
	const bool pair = !self->stageCanvas && self->solid && !self->transparent && Gpu_surfaceRoom != NULL &&
		(int64_t)self->width * self->height >= SHEET_LEAST && back_buffer(self);
	if (!self->stageCanvas && !pair) {
		return;
	}
	int k = canvas_size(self, false);
	if (k >= 0 ? !canvasSizes[k].never : pair) {
		self->gpuRoomTried = frameNo;
		promote(self);
		self->gpuEarly = self->gpuSurface;
		self->gpuRoomWait = !self->gpuSurface && Gpu_surfaceRoom != NULL;
	}
}

bool Gpu_canvasFirst(BitmapData *self)
{
	canvas_early(self);
	return self != NULL && self->gpuSurface;
}

/* A canvas that pixel writes turned back is a surface again once it was shown BACK_QUIET frames in a row without one
   (each time it happens again: twice as long). Anodyne's camera buffer is written pixel by pixel for the half second
   of a change of map; kept on the CPU for good, the rest of the play was drawn there, 24-29 ms a frame (3DS,
   2026-12-03) */
#define BACK_QUIET 60
#define LOST_OFTEN 3 /* so many times without room for a surface: it stays on the CPU (lost) */
static void quiet_again(BitmapData *bd)
{
	if (bd->backTimes == 0 || bd->shownFrame == frameNo) {
		return; /* (0: no surface could be made for it) */
	}
	bd->shownFrame = frameNo;
	bool recordable = bd->gen - bd->shownGen == bd->recGen - bd->shownRec;
	bd->shownGen = bd->gen;
	bd->shownRec = bd->recGen;
	if (!recordable) {
		bd->backQuiet = 0;
		bd->backFrame = frameNo;
	} else if (++bd->backQuiet >= BACK_QUIET << (bd->backTimes < 6 ? bd->backTimes - 1 : 5)) {
		bd->gpuNoAuto = false;
		bd->shownChanged = 0;
	}
}

static void shown(BitmapData *source, int blend, bool toStage)
{
	series_shown(source);
	if (source->gpuNoAuto && !source->gpuSurface && !source->gpuView) {
		quiet_again(source);
	}
	if (source->gpuSurface || source->gpuView || source->gpuNoAuto || source == Gpu_screen) {
		return;
	}
	/* once a frame: a bitmap drawn twice in one frame looked unchanged the second time and its count
	   went back to 0. Level Up!'s Flixel 1 FlxGame flips two 320x240 buffers, each new every other
	   frame: they stayed on the CPU for ever (12 ms of copyPixels and a 300 KB upload a frame, 18-21 fps
	   on the 3DS, 2026-11-21) */
	if (source->shownFrame == frameNo) {
		return;
	}
	source->shownFrame = frameNo;
	if (toStage) {
		/* small ones stay on the CPU here as well: Level Up!'s 172x70 menu picture and thirty-odd 70x70
		   level icons copied out of it took every surface slot, and its 320x240 screen buffers then found
		   none (300 KB uploaded a frame, 2026-11-21) */
		if (source->width * source->height < AUTO_MIN_PIXELS) {
			source->shownChanged = 0;
			return;
		}
		if (source->gen == source->shownGen) {
			source->shownChanged = 0;
			return;
		}
		source->shownGen = source->gen;
		if (++source->shownChanged >= 2) {
			promote(source);
			if (source->gpuSurface) {
				canvas_size(source, true);
			}
		}
		return;
	}
	if (blend == GPUBLEND_OVERLAY || blend == GPUBLEND_HARDLIGHT || blend == GPUBLEND_DARKEN || blend == GPUBLEND_INVERT ||
		source->width * source->height < AUTO_MIN_PIXELS) {
		source->shownChanged = 0;
		return;
	}
	if (source->gen == source->shownGen) {
		/* unchanged this time: not a canvas, unless it is a big one changed again soon. A tile map's buffer is painted
		   anew when the camera has moved a tile, every 6-10 frames of a walk: Snailiad's three of 416x256 were drawn on
		   the CPU and uploaded each time, 50 ms frames (1.2 MB) for the first 200 frames of a room (3DS, 2026-12-03) */
		if (source->width * source->height < REPAINT_MIN_PIXELS || frameNo - source->changedFrame > REPAINT_FRAMES) {
			source->shownChanged = 0;
		}
		return;
	}
	source->changedFrame = frameNo;
	bool recordable = source->gen - source->shownGen == source->recGen - source->shownRec;
	source->shownGen = source->gen;
	source->shownRec = source->recGen;
	if (!recordable) {
		source->shownChanged = 0;
		return;
	}
	if (++source->shownChanged >= 2) {
		promote(source);
	}
}

/* an automatic surface turns back into a CPU bitmap. Its picture is read back from the GPU: the last played frame's,
   what was recorded into it in this frame is lost (the game paints such a canvas again every frame). Its CPU pixels
   were as old as the surface: the first frame of each of Anodyne's fades showed the room before (2026-12-03) */
static void back_to_cpu(BitmapData *bd, const char *why, bool forever)
{
	if (Gpu_readSurface != NULL && bd->gpuSurface && !bd->gpuLost && bd->cpuState == 0) {
		Gpu_readSurface(bd);
	}
	ink_forget(bd);
	BitmapData_changedAll(bd); /* (its pixels are the surface's now: a writer in the middle of its write tells its own part) */
	bd->copyFrom = 0;
	bd->gpuSurface = false;
	bd->gpuAuto = false;
	bd->cpuState = 0;
	bd->gpuNoAuto = forever;
	bd->shownChanged = 0;
	if (Flash_workOn) {
		Flash_workToCpu(bd);
	}
	if (Gpu_releaseTexture != NULL) {
		Gpu_releaseTexture(bd);
	}
	static int told;
	if (Gpu_noteHook != NULL && told++ < 64) {
		char line[160];
		snprintf(line, sizeof line, "GPU: a %dx%d bitmap (%u) is drawn on the CPU again (%s%s), frame %u", (int)bd->width, (int)bd->height,
			(unsigned)bd->serial, why, forever ? ", for a while" : "", (unsigned)frameNo);
		Gpu_noteHook(line);
	}
}

#define CLIPS 16 /* the rectangular masks that are open: NativePicture_clipBegin */
static struct { BitmapData *target, *view; float x, y, w, h; int first, segs; int16_t dx; } clips[CLIPS]; /* (empty between frames) */
static int clipDepth;

/* A CANVAS THE GAME READS OR WRITES PIXEL BY PIXEL STAYS ON THE GPU. What was recorded so far is played now, in the middle
   of the game's frame, and the canvas is read back once (cpuState 1). The game's pixels are then written into the CPU
   copy (2), and one command that puts them into the surface is recorded at the first of them; drawing goes on on the
   GPU after it. Before, the canvas became a CPU bitmap, and everything else the game drew into it was drawn there too:
   Anodyne's fade over its title, a dozen layers, 71 ms a frame (3DS, 2026-12-03).
   The stage picture is not finished in the middle of a frame: what draws on it stays recorded, and only the surfaces' commands are
   played. (Any of it, the frame's first fill too, made every such read fail, and the CPU went on with the canvas's old pixels: the
   pages of How to Raise a Dragon, @canvas_read.) (false: the caller goes the old way) */
static bool drawn_later(const BitmapData *surface, int from)
{
	if (surface == NULL || !surface->gpuSurface) {
		return false;
	}
	for (int i = from; i < Gpu_list.count; i++) {
		if (Gpu_list.cmds[i].target == surface) {
			return true;
		}
	}
	return false;
}

static bool playedBeside; /* ... by the last canvas_now, with commands of the stage that stayed */
static bool play_now(void)
{
	int stays = 0;
	for (int i = 0; i < Gpu_list.count; i++) {
		const GpuCmd *c = &Gpu_list.cmds[i];
		if (c->op == GPUCMD_REFLECT || (c->src != NULL && c->src->gpuView)) {
			return false;
		}
		if (c->target == NULL) {
			/* (what it shows must be the surface as it was then, not as it is after all of them) */
			if (Gpu_list.filterAt >= 0 || drawn_later(c->src, i + 1) || drawn_later(c->right, i + 1)) {
				return false;
			}
			stays++;
		}
	}
	for (int k = 0; k < clipDepth; k++) {
		if (drawn_later(clips[k].target, clips[k].first)) {
			return false; /* (cut when the mask ends) */
		}
	}
	if (Gpu_playNow != NULL) {
		if (!Gpu_playNow()) {
			return false;
		}
	} else if (Gpu_readSurface != NULL) {
		return false;
	} else {
		Gpu_playSoftwareView(&Gpu_list, NULL, NULL, false, true);
	}
	ink_fold();
	int keep = 0;
	int first[CLIPS];
	for (int k = 0; k < clipDepth; k++) {
		first[k] = 0;
	}
	for (int i = 0; i < Gpu_list.count; i++) {
		if (Gpu_list.cmds[i].target == NULL) {
			for (int k = 0; k < clipDepth; k++) {
				first[k] += i < clips[k].first;
			}
			if (keep != i) {
				Gpu_list.cmds[keep] = Gpu_list.cmds[i];
			}
			keep++;
		}
	}
	for (int k = 0; k < clipDepth; k++) {
		clips[k].first = first[k];
	}
	for (int i = keep; i < Gpu_list.count; i++) {
		Gpu_list.cmds[i].view = Gpu_list.cmds[i].target = Gpu_list.cmds[i].src = Gpu_list.cmds[i].right = NULL;
	}
	Gpu_list.count = keep;
	ink_listCut(keep);
	Gpu_list.filterAt = -1;
	if (stays == 0) { /* (else those that stay name their matrices, strips and shapes by number) */
		Gpu_list.matrixCount = 0;
		Gpu_list.segCount = Gpu_list.fieldCount = 0;
	}
	Gpu_epoch++;
	Gpu_playedNow++;
	playedBeside = stays > 0;
	return true;
}

static bool canvas_now(BitmapData *bd)
{
	playedBeside = false;
	if (bd->cpuState != 0) {
		return true;
	}
	bool drawn = false;
	for (int i = 0; i < Gpu_list.count && !drawn; i++)
		drawn = Gpu_list.cmds[i].target == bd;
	if (!bd->gpuSeed || drawn) { /* (a surface not drawn into yet: its CPU pixels are its picture) */
		FT_START(trace, FT_CANVAS_READ, bd->serial, bd->gen, (uint32_t)bd->width * (uint32_t)bd->height * 4, drawn);
		const bool read = !(bd->gpuLost || (drawn && !play_now()) || bd->gpuLost) && (Gpu_readSurface == NULL || Gpu_readSurface(bd));
		FT_STOP(trace, read ? FT_OK : FT_FAILED, 0);
		if (!read) {
			return false;
		}
	}
	BITMAP_PIXELS(bd);
	bd->cpuState = 1;
	bd->cpuEpoch = 0;
	return true;
}

/* THE CPU NEEDS A CANVAS'S PIXELS NOW, AND THE SURFACE COULD NOT GIVE THEM (canvas_now: not played early or not read back):
   it goes back to the CPU, and a canvas of its size is no longer taken early (canvas_early). For a write (Gpu_cpuWrote) it
   did already. A read went on with the CPU's old copy: a paletteMap over the whole canvas read its first pixels there and the
   rest from the surface, which the next read had brought back (@gfx_canvas_faults, each third read refused: 43 of 90 frames
   wrong) */
static void canvas_refused(BitmapData *bd, const char *why)
{
	int k = canvas_size(bd, false);
	if (k >= 0) {
		canvasSizes[k].never = true;
	}
	/* one taken early had not shown yet that it is painted every frame: it may still do that (Anodyne's state writes its
	   camera buffer pixel by pixel while it is set up, and then never again: kept on the CPU for good, it was uploaded
	   every frame and shown unsmoothed) */
	bool early = bd->gpuEarly;
	bd->gpuEarly = false;
	const bool again = bd->gpuNoAuto && bd->backTimes > 0; /* the CPU's already, a surface only for one copy (follow_source): the same time still */
	back_to_cpu(bd, why, !early);
	if (!early) {
		bd->backTimes += bd->backTimes < 255 && !again;
		bd->backQuiet = 0;
		bd->backFrame = frameNo;
		bd->shownGen = bd->gen;
		bd->shownRec = bd->recGen;
	}
}

/* A canvas that is read while the stage is being drawn was read right once: from now on it is the CPU's, as when that read could not
   be made. Such a one is mostly read or written in every frame, and waiting for the GPU each time cost more than drawing it (@canvas_read).
   Not when the stage shows it already: that is the surface's picture */
static bool canvas_leaves(BitmapData *bd, const char *why)
{
	if (!playedBeside) {
		return false;
	}
	playedBeside = false;
	for (int i = 0; i < Gpu_list.count; i++) {
		if (Gpu_list.cmds[i].src == bd || Gpu_list.cmds[i].right == bd) {
			return false;
		}
	}
	canvas_refused(bd, why);
	return true;
}

/* can its picture be had as pixels now? They are read if so */
bool Gpu_canRead(BitmapData *bd)
{
	if (!canvas_now(bd)) {
		return false;
	}
	if (bd->gpuAuto) {
		canvas_leaves(bd, "read while the stage is drawn");
	}
	return true;
}

void Gpu_cpuReads(const BitmapData *bd)
{
	if (bd->gpuAlias != NULL) {
		alias_own((BitmapData *)bd, true);
	}
	if (Gpu_recording && bd->gpuSurface) {
		if (!canvas_now((BitmapData *)bd)) {
			canvas_refused((BitmapData *)bd, "its picture could not be read back");
			Gpu_readsLost++;
		} else if (bd->gpuAuto) {
			canvas_leaves((BitmapData *)bd, "read while the stage is drawn");
		}
	}
}

void Gpu_aliasWritten(BitmapData *bd)
{
	alias_own(bd, true); /* (a writer of every pixel has let go of it first: flash.c settle_drop) */
}

static bool canvas_write(BitmapData *bd)
{
	if (!canvas_now(bd)) {
		return false;
	}
	/* the pixels written before are in a command that other commands read already: played before they change */
	if (bd->cpuState == 1 && bd->cpuEpoch == Gpu_epoch && !play_now()) {
		return false;
	}
	if (bd->cpuPatch == NULL) {
		as3_store_ptr(&bd->cpuPatch, BitmapData_new(bd->width, bd->height, bd->transparent, 0));
		bd->cpuPatch->solid = false;
	}
	BitmapData *patch = bd->cpuPatch;
	as3_store_ptr(&patch->pixels, bd->pixels);
	patch->gen++;
	BitmapData *target = current_target, *view = current_view;
	int32_t dx = Stereo_dx;
	current_target = bd, current_view = NULL, Stereo_dx = 0;
	bd->cpuState = 0;
	bd->drawSeq++;
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	c->blend = GPUBLEND_REPLACE;
	use_src(c, patch);
	c->sw = (float)bd->width, c->sh = (float)bd->height, c->a = c->d = 1;
	current_target = target, current_view = view, Stereo_dx = dx;
	bd->cpuState = 2;
	bd->cpuEpoch = Gpu_epoch;
	bd->gpuReadFrame = 0;
	return true;
}

void Gpu_cpuWrote(BitmapData *bd)
{
	/* a surface the game made by itself, written pixel by pixel while a frame is recorded (the PC's
	   reference player writes the CPU copies of the surfaces after the frame: that is not this) */
	if (!Gpu_recording || bd == NULL || !bd->gpuAuto || !bd->gpuSurface) {
		return;
	}
	ink_forget(bd);
	if (canvas_now(bd) && canvas_leaves(bd, "written while the stage is drawn")) {
		return;
	}
	if (canvas_write(bd)) {
		return;
	}
	canvas_refused(bd, "written pixel by pixel");
}

/* a surface copied or drawn into a CPU bitmap: that one becomes a surface too (the pixels are on the GPU). Not when it
   was written pixel by pixel a moment ago: it would be turned back by the next write, every frame again (Anodyne's
   fade: 64 times in a second). Then the source comes to the CPU instead, until it is drawn somewhere else */
static void waits_quiet(BitmapData *bd)
{
	bd->backTimes += bd->backTimes < 255;
	bd->backQuiet = 0;
	bd->backFrame = frameNo;
	bd->shownGen = bd->gen;
	bd->shownRec = bd->recGen;
}

static bool canvas_now(BitmapData *bd); /* below: its pixels as they are now. False: it stays where it is, or this frame's drawings in it were lost (@draw_orders) */
static void follow_source(BitmapData *self, const BitmapData *source)
{
	if (self != NULL && self->gpuNoAuto && self->gpuLostTimes >= LOST_OFTEN && source->gpuAuto && !source->gpuView &&
		(int64_t)self->width * self->height * 2 >= (int64_t)source->width * source->height && canvas_now((BitmapData *)source)) {
		/* no surface can be made for it, and it is as large as the source: both on the CPU. It became a surface here at every copy, was
		   lost at every play and uploaded each time: two canvases of 720x576 painted from each other, 1.9 MB a frame (Waterlollies,
		   Azahar, 64 MB, 2026-12-24; @gfx_canvas_pair). A small one does not take the source with it */
		back_to_cpu((BitmapData *)source, "copied into one without room for a surface", true);
		waits_quiet((BitmapData *)source);
	} else if (self != NULL && self->gpuNoAuto && self->backTimes > 0 && frameNo - self->backFrame < BACK_QUIET && source->gpuAuto &&
		canvas_now((BitmapData *)source)) {
		back_to_cpu((BitmapData *)source, "copied into one written pixel by pixel", false);
	} else {
		becomes_surface(self);
	}
}

/* the platform could not make the surface (gpuLost: no slot or no video memory left): an automatic one
   goes back to the CPU instead of showing its old CPU pixels for ever */
static void lost(const BitmapData *bd)
{
	if (bd != NULL && bd->gpuLost && bd->gpuAuto && bd->gpuSurface) {
		BitmapData *b = (BitmapData *)bd;
		b->gpuLost = false;
		/* not for good: once a collection gave memory back it becomes a surface again. A third time
		   it stays on the CPU: the slots are held by live bitmaps, and each new try cost a collection */
		b->gpuLostTimes += b->gpuLostTimes < 255;
		bool forever = b->gpuLostTimes >= LOST_OFTEN;
		back_to_cpu(b, "no GPU surface could be made", forever);
		if (forever) {
			waits_quiet(b); /* (and tries again when it was only painted for long enough: quiet_again) */
		}
		if (!forever) {
			Gpu_wantCollect = true;
		}
	}
}

/* A GPU surface whose DisplacementMapFilter was captured this frame (Gpu_skipDisplacement: Kingdom's Water
   ripples its own bitmap after drawing the camera buffer into it) read by a copy or a draw: the source
   rectangle as strips of Gpu_waterSeg x 1 pixels, each moved by the map, out(x, y) = in(x + (C(map)-128) *
   scaleX/256, ...), the same strips as Gpu_drawSprite. A translated Flixel copies Water.pixels into framePixels (FlxSprite.calcFrame) and that
   into the camera buffer, so the captured filter was never applied: the translated water had no ripple on
   the GPU (2026-11-21). m: source pixel -> target pixel. */
/* the strips of the last call: the map changes every few frames (Kingdom: perlinNoise every 0.1 s), the
   strips only with it. The same call in the next frame copies them (the CPU made ~900 strips a frame:
   4.5 ms on the 3DS). Valid for one frame only, so a bitmap freed and made again at the same address
   cannot inherit them. Several calls a frame: a surface drawn in parts (KingdomGen's port/ draws its water
   in bands, one right-eye shift each) missed a one-call cache every frame, 4.5 ms again (2026-11-28,
   tests @ripple_bands). The right-eye shift is part of the key: the strips carry it. */
#define STRIP_CACHE 16 /* (KingdomGen's water: up to ten pieces a frame with 3D) */
typedef struct {
	const BitmapData *sheet, *map, *target;
	uint32_t mapGen;
	Point mapPoint;
	uint32_t cx, cy;
	Number scaleX, scaleY;
	Rectangle r;
	Matrix m;
	float tint[4];
	int blend, seg, rowStep, tw, th, sw, sh;
	bool smooth, clipped;
	Rectangle clip;
	uint32_t frame;
	GpuCmd base;   /* the command (its seg0 is set again when it is used) */
	GpuSeg *segs;
	int count, cap;
	uint32_t outside;
	GpuSeg *hole; /* the places from outside the surface (ripple_holes) */
	int holes, holeCap;
} StripCache;
static StripCache stripCaches[STRIP_CACHE];

uint32_t Gpu_stripsMade;
/* how far (pixels) a node of the map may lie beside its strip's straight line: in strips of Gpu_waterSeg, in coarser ones */
#define LOOSE_N 0.5f
#define LOOSE_W 1.0f

/* the cache is good for the next frame only: older, its bitmaps are let go (KS-58) */
static void strip_cache_age(void)
{
	for (int i = 0; i < STRIP_CACHE; i++) {
		StripCache *e = &stripCaches[i];
		if (e->frame + 1 < frameNo) {
			e->sheet = e->map = e->target = NULL;
			memset(&e->base, 0, sizeof e->base);
		}
	}
}

/* room for n more strips in Gpu_list.segs (GpuCmd seg0/segN): the index of the first, -1 without memory */
static int seg_reserve(int n)
{
	if (Gpu_list.segCount + n > Gpu_list.segCap) {
		int cap = Gpu_list.segCap ? Gpu_list.segCap : 2048;
		while (cap < Gpu_list.segCount + n)
			cap *= 2;
		GpuSeg *grown = realloc(Gpu_list.segs, sizeof(GpuSeg) * (size_t)cap);
		if (grown == NULL) {
			return -1;
		}
		Gpu_list.segs = grown, Gpu_list.segCap = cap;
	}
	return Gpu_list.segCount;
}

/* the move of a ripple map (DisplacementMapFilter) at column px, row y of the surface: (channel - 128) * scale / 256,
   NOT rounded; 0 outside the map, as before */
static Number ripple_move(const SurfaceRipple *rp, Number px, int32_t y, uint32_t channelSel, Number scale)
{
	int32_t mx = (int32_t)as3_floor(px - rp->mapPoint.x), my = (int32_t)as3_floor(y - rp->mapPoint.y);
	if (mx < 0 || my < 0 || mx >= rp->map->width || my >= rp->map->height) {
		return 0;
	}
	uint32_t mp = BitmapData_pixelsNow(rp->map)[my * rp->map->width + mx];
	return ((Number)channel(mp, channelSel) - 128) * scale / 256;
}

/* Strip x .. x + sw0 of row y of a W x H surface, drawn through m: its horizontal move is read at both of its ends
   (the next strip starts where this one ends: no step between them) and its piece of the source is stretched
   between them, so the move changes along the strip, as Flash's (per pixel) does, instead of one move a strip
   (steps every Gpu_waterSeg pixels). The vertical move the same: whole pixels at each end, a straight line between them
   (GpuSeg.drop: the quad stays a rectangle, the rows it reads go down or up along it). One move a strip cut strong waves
   into blocks, 32 pixels wide in Kingdom's lower screen (2026-12-17). A turned surface keeps the move at the strip's
   middle. The end past the map (the surface's last strip) takes the move of the start. The part whose
   source lies outside the surface is cut off: nothing is drawn there, as the CPU filter draws nothing (stretched
   from the edge, it was a smear). smoothing and a draw's clip rectangle stay on the strip command, so both
   players draw the strips as the GPU does. false: nothing of the strip is left. */
static bool ripple_cut(const Matrix *m, int32_t x, int32_t y, Number sw0, int rows, int32_t W, int32_t H, Number dA, Number dB, Number eA, Number eB, GpuSeg *g);
static bool ripple_piece(const SurfaceRipple *rp, const Matrix *m, int32_t x, int32_t y, Number sw0, int rows, int32_t W, int32_t H, GpuSeg *g)
{
	bool endIn = x + sw0 - rp->mapPoint.x < rp->map->width;
	Number dA = ripple_move(rp, x, y, rp->cx, rp->scaleX), dB = endIn ? ripple_move(rp, x + sw0, y, rp->cx, rp->scaleX) : dA;
	Number eA, eB;
	if (m->b == 0 && m->c == 0) {
		eA = as3_floor(ripple_move(rp, x, y, rp->cy, rp->scaleY));
		eB = endIn ? as3_floor(ripple_move(rp, x + sw0, y, rp->cy, rp->scaleY)) : eA;
	} else {
		eA = eB = as3_floor(ripple_move(rp, x + as3_floor(sw0 / 2), y, rp->cy, rp->scaleY));
	}
	return ripple_cut(m, x, y, sw0, rows, W, H, dA, dB, eA, eB, g);
}

/* the strip with its moves known: dA and dB across at its ends, eA and eB down (the same in a turned surface) */
static bool ripple_cut(const Matrix *m, int32_t x, int32_t y, Number sw0, int rows, int32_t W, int32_t H, Number dA, Number dB, Number eA, Number eB, GpuSeg *g)
{
	Number sxA = x + dA, sxB = x + sw0 + dB;
	if (sxB - sxA < 0.5) { /* folded over (a very steep map): half a pixel at least */
		sxB = sxA + 0.5;
	}
	Number sy = y + eA, end = y + eB;
	if ((sy < 0 && end < 0) || (sy > H - rows && end > H - rows)) {
		return false; /* moved in from above or below the surface */
	}
	Number k = sxB - sxA == sw0 ? 1 : sw0 / (sxB - sxA); /* target pixels per source pixel */
	Number t0 = x; /* the column of the surface's picture where source sxA lands */
	Number fall = (end - sy) / (sxB - sxA); /* source rows per source pixel */
	if (sxA < 0) {
		t0 += -sxA * k, sy += -sxA * fall, sxA = 0;
	}
	if (sxB > W) {
		end -= (sxB - W) * fall, sxB = W;
	}
	if (fall != 0) { /* the part that reads above or below the surface (the nearest row: half a pixel further) */
		const Number low = -0.49, high = H - rows + 0.49;
		Number in = sy < low ? low : sy > high ? high : sy, out = end < low ? low : end > high ? high : end;
		Number cut = (in - sy) / fall;
		t0 += cut * k, sxA += cut, sy = in;
		sxB -= (end - out) / fall, end = out;
	}
	if (sxB - sxA <= 0) {
		return false;
	}
	g->drop = (float)(end - sy);
	g->sx = (float)sxA, g->sy = (float)sy, g->sw = (float)(sxB - sxA), g->sh = (float)rows;
	g->a = (float)(m->a * k), g->b = (float)(m->b * k);
	g->tx = (float)(m->a * t0 + m->c * y + m->tx - (m->a * k * sxA + m->c * sy));
	g->ty = (float)(m->b * t0 + m->d * y + m->ty - (m->b * k * sxA + m->d * sy));
	return true;
}

/* The places whose source lies outside the surface, with a filter of mode "color": Flash puts the filter's colour there.
   Nothing was drawn, and what lies behind the surface showed through (the shore's stones in Kingdom's water). One command
   more, pieces of a white picture in that colour; like = the strips' command */
enum { HOLES = 256, HOLE_ROWS = 64 };
static AS3_PLAIN GpuSeg holeNow[HOLES];
static int holeCount;
static void hole_add(const Matrix *m, Number x0, Number x1, int32_t y, int rows, int16_t dx)
{
	if (x1 - x0 < 0.01) {
		return;
	}
	GpuSeg g = {.sw = 8, .sh = (float)rows, .a = (float)(m->a * (x1 - x0) / 8), .tx = (float)(m->a * x0 + m->tx), .ty = (float)(m->d * y + m->ty), .dx = dx};
	for (int i = holeCount - 1; i >= 0 && i >= holeCount - 24; i--) { /* right below one of the same columns: one piece */
		GpuSeg *p = &holeNow[i];
		if (p->tx == g.tx && p->a == g.a && p->dx == g.dx && p->sh + rows <= HOLE_ROWS && fabsf(p->ty + p->sh * (float)m->d - g.ty) < 0.01f) {
			p->sh += (float)rows;
			return;
		}
	}
	if (holeCount < HOLES) {
		holeNow[holeCount++] = g;
	}
}

static void ripple_holes(const GpuCmd *like, const GpuSeg *holes, int n, uint32_t argb)
{
	static BitmapData *white;
	if (n <= 0) {
		return;
	}
	if (white == NULL) {
		white = BitmapData_new(8, HOLE_ROWS, true, 0xFFFFFFFFu);
	}
	int at = seg_reserve(n);
	if (at < 0) {
		return;
	}
	GpuCmd was = *like; /* (push may move the list) */
	GpuCmd *c = push();
	int16_t dx = c->dx;
	BitmapData *target = c->target, *view = c->view;
	*c = was;
	c->dx = dx, c->target = target, c->view = view;
	use_src(c, white);
	c->smooth = 0;
	c->sx = 0, c->sy = 0, c->sw = 8, c->sh = HOLE_ROWS;
	for (int i = 0; i < 3; i++) {
		c->tint[i] = was.tint[i] * (float)(argb >> (16 - 8 * i) & 255) / 255;
	}
	c->tint[3] = was.tint[3] * (float)(argb >> 24) / 255;
	c->seg0 = at, c->segN = n;
	memcpy(&Gpu_list.segs[at], holes, sizeof(GpuSeg) * (size_t)n);
	Gpu_list.segCount += n;
}

static bool ripple_strips(const BitmapData *sheet, Rectangle r, Matrix m, const ColorTransform *ct, int blendMode,
	bool smooth, const Rectangle *clip)
{
	SurfaceRipple *rp = sheet != NULL && sheet->gpuSurface ? ripple_of(sheet, false) : NULL;
	if (rp == NULL || !rp->valid || rp->map == NULL) {
		return false;
	}
	const BitmapData *tb = current_target != NULL ? current_target : screen_now();
	int32_t W = sheet->width, H = sheet->height, seg = rp->stripW > 0 ? rp->stripW : Gpu_waterSeg > 0 ? Gpu_waterSeg : 8, rowStep = rp->stripH > 0 ? rp->stripH : 1;
	float tint[4] = {1, 1, 1, 1};
	if (ct) {
		tint[0] = (float)ct->redMultiplier, tint[1] = (float)ct->greenMultiplier, tint[2] = (float)ct->blueMultiplier,
		tint[3] = (float)ct->alphaMultiplier;
	}
	int tw = tb ? (int)tb->width : 0, th = tb ? (int)tb->height : 0;
	for (int i = 0; i < STRIP_CACHE; i++) {
		StripCache *e = &stripCaches[i];
		if (!(e->frame + 1 == frameNo && e->sheet == sheet && e->map == rp->map && e->mapGen == rp->map->gen &&
				e->target == current_target && e->mapPoint.x == rp->mapPoint.x && e->mapPoint.y == rp->mapPoint.y &&
				e->cx == rp->cx && e->cy == rp->cy && e->scaleX == rp->scaleX && e->scaleY == rp->scaleY &&
				!memcmp(&e->r, &r, sizeof r) && !memcmp(&e->m, &m, sizeof m) && !memcmp(e->tint, tint, sizeof tint) &&
				e->blend == blendMode && e->smooth == smooth && e->clipped == (clip != NULL) &&
				(clip == NULL || (e->clip.x == clip->x && e->clip.y == clip->y && e->clip.width == clip->width && e->clip.height == clip->height)) &&
				e->outside == rp->outside && e->seg == seg && e->rowStep == rowStep && e->tw == tw && e->th == th && e->sw == W && e->sh == H &&
				e->base.dx == (int16_t)shift_of(current_target))) {
			continue;
		}
		int at = seg_reserve(e->count);
		if (at < 0) {
			break;
		}
		GpuCmd *c = push();
		int16_t dx = c->dx;
		BitmapData *target = c->target, *view = c->view;
		*c = e->base;
		c->dx = dx, c->target = target, c->view = view;
		use_src(c, (BitmapData *)sheet);
		c->seg0 = at, c->segN = e->count;
		memcpy(&Gpu_list.segs[at], e->segs, sizeof(GpuSeg) * (size_t)e->count);
		Gpu_list.segCount += e->count;
		ripple_holes(c, e->hole, e->holes, e->outside);
		e->frame = frameNo;
		return true;
	}
	/* one command for all the strips: its matrix, tint and blend; each strip its own piece, translation */
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	use_src(c, (BitmapData *)sheet);
	c->blend = (uint8_t)blendMode;
	c->smooth = smooth ? 1 : 0;
	if (clip != NULL) {
		c->clipped = 1;
		c->clipX = (float)clip->x, c->clipY = (float)clip->y, c->clipW = (float)clip->width, c->clipH = (float)clip->height;
	}
	c->sx = r.x, c->sy = r.y, c->sw = r.width, c->sh = r.height;
	c->a = (float)m.a, c->b = (float)m.b, c->c = (float)m.c, c->d = (float)m.d, c->tx = (float)m.tx, c->ty = (float)m.ty;
	if (ct) {
		c->tint[0] = (float)ct->redMultiplier, c->tint[1] = (float)ct->greenMultiplier;
		c->tint[2] = (float)ct->blueMultiplier, c->tint[3] = (float)ct->alphaMultiplier;
	}
	c->seg0 = Gpu_list.segCount;
	int16_t cmdDx = c->dx;
	int32_t x0 = (int32_t)r.x, y0 = (int32_t)r.y, x1 = (int32_t)(r.x + r.width), y1 = (int32_t)(r.y + r.height);
	/* the moves of all 256 channel values, and the map's row read directly (ripple_move rounds and converts for every
	   one of the three reads of a strip: 5.5 ms for KingdomGen's water at each new map, 3DS, 2026-12-03) */
	const uint32_t *mapPx = BitmapData_pixelsNow(rp->map);
	int32_t mapX = (int32_t)rp->mapPoint.x, mapY = (int32_t)rp->mapPoint.y, mapW = rp->map->width;
	bool direct = mapPx != NULL && rp->mapPoint.x == mapX && rp->mapPoint.y == mapY;
	static Number moveX[256], moveY[256], moveOfX = NAN, moveOfY = NAN; /* (a map drawn in several pieces: made once) */
	if (direct && !(moveOfX == rp->scaleX && moveOfY == rp->scaleY)) {
		moveOfX = rp->scaleX, moveOfY = rp->scaleY;
		for (int v = 0; v < 256; v++) {
			moveX[v] = ((Number)v - 128) * rp->scaleX / 256;
			moveY[v] = as3_floor(((Number)v - 128) * rp->scaleY / 256);
		}
	}
	/* the columns outside the picture, for both eyes: the right one's is shifted (a strip just right of the picture, of a
	   surface in front of the screen, is at its edge there). The same in every row unless the surface is turned */
	uint8_t out[128];
	bool outKnown = tb != NULL && m.c == 0 && (int64_t)x1 - x0 <= (int64_t)seg * 128;
	for (int32_t x = x0, column = 0; outKnown && x < x1; x += seg, column++) {
		Number colX = m.a * x + m.tx, right = colX + cmdDx;
		out[column] = (colX > right ? colX : right) + seg * fabs(m.a) <= 0 || (colX < right ? colX : right) >= tb->width;
	}
	/* ADAPTATION: spend the coarse reflection's existing row budget closer to the top of the
	   visible map. Each pair of bands still covers 2 * rowStep rows. Keep single-row water,
	   rotated surfaces and fractional maps on the original sampling grid. */
	int fineEnd = y0, movingEnd = y1;
	bool graded = direct && rowStep >= 3 && rowStep <= H && m.b == 0 && m.c == 0 && m.d > 0 && tb != NULL && mapY <= y0;
	if (graded) {
		int top = (int)fmax(y0, fmin(y1, floor(-m.ty / m.d)));
		movingEnd = (int)fmin(y1, (Number)mapY + rp->map->height);
		int bottom = (int)fmin(movingEnd, ceil((tb->height - m.ty) / m.d));
		int pairs = (bottom - top) / rowStep / 2;
		if (pairs > 0) {
			y0 = top;
			fineEnd = top + pairs * (rowStep - 1);
		} else {
			graded = false;
		}
	}
	int above[128] = {0};
	bool stackRows = rowStep == 1 && m.b == 0 && m.c == 0 && m.d > 0 && m.a > 0;
	/* An upright surface: the moves are read every `node` pixels (half a coarse strip: Gpu_rippleStrip), and a strip goes on over as many of them as lie on one
	   straight line, `loose` pixels off at most: still water costs a quad a row, and a wave has the strips it needs */
	enum { NODES = 256 };
	static float part[NODES + 2]; /* 1 / n: no division for every node */
	for (int i = 1; part[1] == 0 && i < NODES + 2; i++) {
		part[NODES + 2 - i] = 1.0f / (float)(NODES + 2 - i);
	}
	int32_t node = Gpu_waterSeg > 0 && Gpu_waterSeg < seg ? (seg / 2 > Gpu_waterSeg ? seg / 2 : Gpu_waterSeg) : seg;
	bool upright = direct && m.b == 0 && m.c == 0 && x1 > x0 && (x1 - x0 + node - 1) / node < NODES;
	float loose = seg > node ? LOOSE_W : LOOSE_N;
	holeCount = 0;
	bool fill = upright && rp->outside >> 24 != 0 && blendMode == GPUBLEND_NORMAL;
	int step;
	for (int32_t y = y0; y < y1; y += step) {
		step = rowStep;
		if (graded && y < movingEnd) {
			step = y < fineEnd ? rowStep - 1 : rowStep + 1;
			if (step > movingEnd - y) {
				step = movingEnd - y;
			}
		}
		/* A wide band samples a central row. Do not read the still tail as map data. */
		int sample = graded && y < movingEnd ? y + (step - 1) / 2 : y;
		const uint32_t *mapRow = direct && sample >= mapY && sample - mapY < rp->map->height ? mapPx + (size_t)(sample - mapY) * (size_t)mapW : NULL;
		Number rowY = m.b * x0 + m.d * y + m.ty;
		if (tb != NULL && (rowY + fabs(m.d) * step <= 0 || rowY >= tb->height)) {
			continue;
		}
		if (y - rp->mapPoint.y >= rp->map->height) {
			/* below the map nothing moves (ripple_move): the rest is one piece */
			int k = seg_reserve(1);
			if (k < 0) {
				break;
			}
			Gpu_list.segs[k] = (GpuSeg){.sx = (float)x0, .sy = (float)y, .sw = (float)(x1 - x0), .sh = (float)(y1 - y),
				.a = (float)m.a, .b = (float)m.b, .tx = (float)m.tx, .ty = (float)m.ty, .dx = cmdDx};
			Gpu_list.segCount++;
			break;
		}
		if (upright && mapRow != NULL) {
			float across[NODES + 1], down[NODES + 1];
			int n = (x1 - x0 + node - 1) / node, rows = y1 - y < step ? y1 - y : step;
			for (int i = 0; i <= n; i++) {
				int32_t at = (i < n ? x0 + i * node : x1) - mapX;
				bool in = at >= 0 && at < mapW;
				across[i] = in ? (float)moveX[channel(mapRow[at], rp->cx) & 255] : at >= mapW && i > 0 ? across[i - 1] : 0;
				down[i] = in ? (float)moveY[channel(mapRow[at], rp->cy) & 255] : at >= mapW && i > 0 ? down[i - 1] : 0;
			}
			for (int i = 0, j; i < n; i = j) {
				float lo = -1e9f, hi = 1e9f, lo2 = -1e9f, hi2 = 1e9f; /* the slopes that pass close to every node so far */
				j = i + 1;
				for (; j < n; j++) {
					float by = part[j - i], s = (across[j] - across[i]) * by, s2 = (down[j] - down[i]) * by, off = loose * by;
					/* (fmaxf and fminf are library calls on the 3DS) */
					lo = s - off > lo ? s - off : lo, hi = s + off < hi ? s + off : hi;
					lo2 = s2 - off > lo2 ? s2 - off : lo2, hi2 = s2 + off < hi2 ? s2 + off : hi2;
					float t = (across[j + 1] - across[i]) * part[j + 1 - i], t2 = (down[j + 1] - down[i]) * part[j + 1 - i];
					if (t < lo || t > hi || t2 < lo2 || t2 > hi2) {
						break;
					}
				}
				int32_t x = x0 + i * node, e = j < n ? x0 + j * node : x1;
				if (tb != NULL) {
					Number p = m.a * x + m.tx, q = m.a * e + m.tx, left = p < q ? p : q, right = p < q ? q : p;
					if (right + (cmdDx > 0 ? cmdDx : 0) <= 0 || left + (cmdDx < 0 ? cmdDx : 0) >= tb->width) {
						continue;
					}
				}
				int k = seg_reserve(1);
				if (k < 0) {
					continue; /* no memory for the strip: left out */
				}
				GpuSeg *g = &Gpu_list.segs[k];
				if (!ripple_cut(&m, x, y, e - x, rows, W, H, across[i], across[j], down[i], down[j], g)) {
					if (fill) {
						hole_add(&m, x, e, y, rows, cmdDx);
					}
					continue;
				}
				if (fill) {
					/* (in Number: a float product would be rounded to float before the Number sum) */
					Number from = ((Number)g->a * g->sx + g->tx - m.tx) / m.a;
					hole_add(&m, x, from, y, rows, cmdDx);
					hole_add(&m, from + (Number)g->sw * g->a / m.a, e, y, rows, cmdDx);
				}
				g->dx = cmdDx;
				Gpu_list.segCount++;
				if (stackRows && i < 128) { /* the same strip as the one above it: one quad for both */
					GpuSeg *p = above[i] > 0 ? &Gpu_list.segs[above[i] - 1] : NULL;
					if (p != NULL && p->sx == g->sx && p->sw == g->sw && p->sy + p->sh == g->sy && p->drop == g->drop &&
						p->a == g->a && p->tx == g->tx && p->ty == g->ty && p->dx == g->dx) {
						p->sh += g->sh;
						Gpu_list.segCount--;
						continue;
					}
					above[i] = k + 1;
				}
				Gpu_stripsMade++;
			}
			continue;
		}
		for (int32_t x = x0, column = 0; x < x1; x += seg, column++) {
			if (outKnown) {
				if (out[column]) {
					continue;
				}
			} else if (tb != NULL) {
				Number colX = m.a * x + m.c * y + m.tx;
				if (fmax(colX, colX + cmdDx) + seg * fabs(m.a) <= 0 || fmin(colX, colX + cmdDx) >= tb->width) {
					continue;
				}
			}
			int k = seg_reserve(1);
			if (k < 0) {
				continue; /* no memory for the strip: left out */
			}
			GpuSeg *g = &Gpu_list.segs[k];
			Gpu_list.segCount++;
			int32_t w0 = seg < x1 - x ? seg : x1 - x;
			int rows = y1 - y < step ? y1 - y : step;
			bool some;
			if (mapRow != NULL) {
				int32_t a = x - mapX, b = a + w0, mid = a + w0 / 2;
				Number dA = a >= 0 && a < mapW ? moveX[channel(mapRow[a], rp->cx) & 255] : 0;
				Number dB = b >= mapW ? dA : b >= 0 ? moveX[channel(mapRow[b], rp->cx) & 255] : 0;
				Number ddy = mid >= 0 && mid < mapW ? moveY[channel(mapRow[mid], rp->cy) & 255] : 0;
				some = ripple_cut(&m, x, y, w0, rows, W, H, dA, dB, ddy, ddy, g);
			} else {
				some = ripple_piece(rp, &m, x, y, w0, rows, W, H, g);
			}
			if (!some) {
				Gpu_list.segCount--;
				continue;
			}
			g->dx = cmdDx;
			/* the strip just left of it in the row with the same move: one quad for both (the same source rows, the
			   same scale and translation, the source and the picture going on where it ends: what is drawn is the
			   same, one strip fewer for the 3DS drawer, 0.7 us each in Azahar, 2026-12-10) */
			if (k > c->seg0) {
				GpuSeg *p = g - 1;
				if (p->drop == 0 && g->drop == 0 && p->sy == g->sy && p->sh == g->sh && p->a == g->a && p->b == g->b && p->tx == g->tx && p->ty == g->ty &&
					p->dx == g->dx && p->sx + p->sw == g->sx) {
					p->sw += g->sw;
					Gpu_list.segCount--;
					continue;
				}
			}
			/* Same displacement and extent directly above. Stack only adjacent rows in the same
			   column of a positive axis-aligned draw. Indices survive seg_reserve reallocations. */
			if (stackRows && column < 128) {
				if (above[column] > 0) {
					GpuSeg *p = &Gpu_list.segs[above[column] - 1];
					if (p->sx == g->sx && p->sw == g->sw && p->sy + p->sh == g->sy && p->drop == g->drop &&
						p->a == g->a && p->tx == g->tx && p->ty == g->ty && p->dx == g->dx) {
						p->sh += g->sh;
						Gpu_list.segCount--;
						continue;
					}
				}
				above[column] = k + 1;
			}
			Gpu_stripsMade++;
		}
	}
	c->segN = Gpu_list.segCount - c->seg0;
	if (c->segN == 0) { /* nothing of it shows: no command (one without strips would draw the whole rectangle) */
		GpuCmd like = *c;
		Gpu_list.count--;
		ripple_holes(&like, holeNow, holeCount, rp->outside);
		return true;
	}
	int n = c->segN, base = (int)(c - Gpu_list.cmds);
	ripple_holes(c, holeNow, holeCount, rp->outside);
	c = &Gpu_list.cmds[base];
	/* kept in the place used longest ago (an unused one: frame 0) */
	StripCache *e = &stripCaches[0];
	for (int i = 1; i < STRIP_CACHE; i++)
		if (stripCaches[i].frame < e->frame) {
			e = &stripCaches[i];
		}
	if (n > e->cap) {
		GpuSeg *grown = realloc(e->segs, sizeof(GpuSeg) * (size_t)n);
		if (grown == NULL) {
			return true;
		}
		e->segs = grown, e->cap = n;
	}
	if (holeCount > e->holeCap) {
		GpuSeg *grown = realloc(e->hole, sizeof(GpuSeg) * (size_t)holeCount);
		if (grown == NULL) {
			return true;
		}
		e->hole = grown, e->holeCap = holeCount;
	}
	if (holeCount > 0) {
		memcpy(e->hole, holeNow, sizeof(GpuSeg) * (size_t)holeCount);
	}
	e->holes = holeCount, e->outside = rp->outside;
	memcpy(e->segs, &Gpu_list.segs[c->seg0], sizeof(GpuSeg) * (size_t)n);
	e->base = *c;
	e->base.src = NULL; /* set again (use_src) when it is used: the cache holds no collector pointer */
	e->count = n;
	e->sheet = sheet, e->map = rp->map, e->mapGen = rp->map->gen, e->target = current_target;
	e->mapPoint = rp->mapPoint, e->cx = rp->cx, e->cy = rp->cy;
	e->scaleX = rp->scaleX, e->scaleY = rp->scaleY, e->r = r, e->m = m;
	memcpy(e->tint, tint, sizeof tint);
	e->blend = blendMode, e->smooth = smooth, e->clipped = clip != NULL;
	e->clip = clip != NULL ? *clip : Rectangle_new(0, 0, 0, 0);
	e->seg = seg, e->rowStep = rowStep, e->tw = tw, e->th = th, e->sw = W, e->sh = H;
	e->frame = frameNo;
	return true;
}

/* a copy that replaces the pixels (copyPixels without mergeAlpha) still carries the command's tint: the
   source's pending colour transform (defer_tint: a packed or faded picture). The 3DS draws it tinted;
   the PC player copied it without, so Snailiad's fading "GAME SAVED" was opaque in the PC pictures
   (audit AUD-010, AUD-038) */
static void replace_tint(BitmapData *part, const GpuCmd *c)
{
	if (c->tint[0] == 1 && c->tint[1] == 1 && c->tint[2] == 1 && c->tint[3] == 1) {
		return;
	}
	ColorTransform ct = ColorTransform_new(c->tint[0], c->tint[1], c->tint[2], c->tint[3], 0, 0, 0, 0);
	BitmapData_colorTransform(part, Rectangle_new(0, 0, part->width, part->height), &ct);
}

/* the alpha an opaque pixel gets from colorTransform, which cuts 255 * multiplier to a whole number (flash.c
   clamp255). The multiplier itself, rounded by the GPU, drew KingdomGen's grain (alpha 0.015: 3.8, so 3) with 4 of 255,
   a third too strong; only the first frames, drawn on the CPU, had hidden that (2026-12-03) */
static float alpha_step(float mul)
{
	return floorf(mul * 255.0f + 0.0001f) / 255.0f;
}

/* the commands recorded from index `first` on that draw `source`: its pending colour transform as tint. They read `drawn`, the
   surface source is an alias of (alias_of), or source itself. The tint of an alias was looked for on its surface and lost:
   Anodyne's darkness of alpha 0 was drawn black over whole rooms (2026-12-25, @draw_orders) */
static void defer_tint(const BitmapData *source, const BitmapData *drawn, int first)
{
	if (source == NULL || !source->ctPending) {
		return;
	}
	for (int i = first; i < Gpu_list.count; i++) {
		GpuCmd *c = &Gpu_list.cmds[i];
		if (c->op != GPUCMD_IMAGE || c->src != drawn || c->deferred) {
			continue;
		}
		c->tint[3] *= alpha_step(source->ctMul[0]), c->tint[0] *= source->ctMul[1];
		c->tint[1] *= source->ctMul[2], c->tint[2] *= source->ctMul[3];
		c->deferred = 1;
	}
	if (drawn == source) { /* (a command that reads the surface keeps its tint whatever becomes of the alias) */
		((BitmapData *)source)->ctFrame = frameNo;
	}
}

uint32_t Gpu_frameNumber(void)
{
	return frameNo;
}

void Gpu_settleTint(BitmapData *bd)
{
	/* also outside recording: the stage tree (gpu_stage) or the PC reference player (play_one: CPU
	   copyPixels/draw settle their source) can settle a bitmap whose tinted commands are still in this
	   frame's list. Leaving those tints made Snailiad's fading splash twice as dark. */
	if (bd->ctFrame != frameNo) {
		return;
	}
	for (int i = 0; i < Gpu_list.count; i++) {
		GpuCmd *c = &Gpu_list.cmds[i];
		if (c->src != bd || !c->deferred) {
			continue;
		}
		/* a factor 0 stays: the settled pixels are 0 there as well */
		if (c->right != NULL) { /* the tint is taken back for src: the right eye's picture gets it into its pixels, a copy */
			BitmapData *tinted = BitmapData_new(c->right->width, c->right->height, true, 0);
			BitmapData_copyPixels(tinted, c->right, Rectangle_new(0, 0, tinted->width, tinted->height), Point_new(0, 0), false);
			ColorTransform ct = ColorTransform_new(bd->ctMul[1], bd->ctMul[2], bd->ctMul[3], bd->ctMul[0], 0, 0, 0, 0);
			BitmapData_colorTransform(tinted, Rectangle_new(0, 0, tinted->width, tinted->height), &ct);
			c->right = tinted;
		}
		if (alpha_step(bd->ctMul[0]) != 0) { c->tint[3] /= alpha_step(bd->ctMul[0]); }
		if (bd->ctMul[1] != 0) { c->tint[0] /= bd->ctMul[1]; }
		if (bd->ctMul[2] != 0) { c->tint[1] /= bd->ctMul[2]; }
		if (bd->ctMul[3] != 0) { c->tint[2] /= bd->ctMul[3]; }
		c->deferred = 0;
	}
}

static bool copy_record(BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha);

/* A whole copy of a GPU surface into a bitmap that is not on the GPU (Flixel's stamp: camera.screen.drawFrame
   copies the camera buffer into framePixels, then that is drawn scaled into a small bitmap) is not made: the
   copy remembers the surface (gpuAlias), and a recorded draw or copy of it reads the surface itself, as long as
   nothing was drawn into the surface since. It used to make the copy a surface of its own: FlxBloom's second
   640x480 surface found no video memory, went back to the CPU and was promoted again every frame (1.2 MB
   uploaded a frame, 24 fps on the 3DS, 2026-11-28; tests @gfx_surface_alias). A copy read after the surface
   changed becomes a surface then, holding the surface as it is at that point. */
static bool whole_copy(const BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha)
{
	return source != NULL && self != NULL && self != source && !mergeAlpha && p.x == 0 && p.y == 0 && r.x == 0 && r.y == 0 &&
		r.width == source->width && r.height == source->height && self->width == source->width && self->height == source->height &&
		self->transparent == source->transparent;
}

/* A CANVAS THAT ONLY HOLDS WHOLE COPIES OF ANOTHER ONE GIVES ITS SURFACE UP. A game paints one canvas and copies all of it into
   a second, which the stage shows: both were surfaces, 2 MB of video memory each for 640x480, and with 3D and a lower screen
   there was room for one. The copy had it, the painted one stayed on the CPU: Naya's Quest, 60 -> 8 fps (Azahar,
   2026-12-18). After HANDED_FRAMES such copies with nothing else drawn into it (two, when the painted canvas was refused for
   room: it then gets this very surface) the copy has none, and is drawn from the painted one (alias_make). When something is
   drawn into it after all, it gets one again (alias_own), and the next time it must wait longer (T: @gfx_canvas_handed) */
#define HANDED_FRAMES 30
bool (*Gpu_moveSurface)(BitmapData *from, BitmapData *to);
static void canvas_handed(BitmapData *self, BitmapData *source)
{
	if (self->drawSeq != self->copySeq || self->copyFrames == 0) {
		self->copyFrames = 0;
		return;
	}
	bool refused = !source->gpuSurface && source->gpuRefused;
	uint32_t wait = (refused ? 2u : HANDED_FRAMES) << (self->aliasOwned < 5 ? self->aliasOwned * 2 : 10);
	if (self->copyFrames < wait || (!source->gpuSurface && (!refused || source->gpuNoAuto || source->gpuView || source->ctPending || source->solid))) {
		return;
	}
	for (int i = 0; i < Gpu_list.count; i++) {
		if (Gpu_list.cmds[i].target == self || Gpu_list.cmds[i].src == self) {
			return; /* drawn this frame already: its surface is needed */
		}
	}
	bool moved = !source->gpuSurface && Gpu_moveSurface != NULL && Gpu_moveSurface(self, source);
	self->gpuSurface = self->gpuAuto = self->gpuSeed = self->gpuEarly = self->gpuRoomWait = false;
	self->cpuState = 0;
	self->shownChanged = 0;
	self->copyFrames = 0;
	self->aliasGave = true;
	if (!moved && Gpu_releaseTexture != NULL) {
		Gpu_releaseTexture(self);
	}
	if (!source->gpuSurface) {
		becomes_surface(source);
		source->gpuRefused = false;
	}
}

/* tinted: the copied picture is the surface's with a kept tint, which an alias of the surface would lose */
static bool alias_make(BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha, bool tinted)
{
	if (!Gpu_autoSurfaces || !Gpu_recording || self == NULL || self->aliasNever || !whole_copy(self, source, r, p, mergeAlpha)) {
		return false;
	}
	if (self->gpuSurface && self->gpuAuto && !self->gpuLost && !self->gpuView && self != Gpu_screen) {
		canvas_handed(self, (BitmapData *)source);
	}
	/* gpuNoAuto: the CPU wrote into it a moment ago, and would again: each such copy became a surface and was read back (follow_source knows it) */
	if (!source->gpuSurface || active(self) || tinted || self->gpuNoAuto) {
		self->gpuAlias = NULL; /* (all of it is copied: nothing of an earlier copy is left) */
		return false;
	}
	if (self->gpuReadFrame != 0) {
		Gpu_sourceWritten(self); /* what drew it before the copy keeps the picture it had (@draw_orders) */
	}
	as3_store_ptr((void *)&self->gpuAlias, (const void *)source);
	self->aliasSeq = source->drawSeq;
	tail.at = -1; /* what is drawn into the surface from here on is a command of its own */
	canvas_used((BitmapData *)source);
	self->gen++; /* its picture changed (caches keyed on gen) */
	return true;
}

static bool copy_record(BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha);

/* the bitmap a recorded command reads for `bd`: the surface it is a copy of while that copy holds */
static const BitmapData *alias_of(const BitmapData *bd)
{
	if (bd == NULL || bd->gpuAlias == NULL) {
		return bd;
	}
	const BitmapData *root = bd->gpuAlias;
	if (root->gpuSurface && !root->disposed && bd->aliasSeq == root->drawSeq) {
		return root;
	}
	/* no longer the surface's picture: a surface of its own from now on, filled with the surface as it is. ADAPTATION: that is the
	   newer picture, once; the next whole copy into it is made at once (aliasNever; it was the newer one every time, @alias_late) */
	((BitmapData *)bd)->aliasNever = true;
	alias_own((BitmapData *)bd, false);
	return bd;
}

/* a whole copy of a surface that is drawn into, read by the CPU, or no longer the surface's picture: it gets a surface of its own,
   with the picture as it is now. (Drawn into as it was, its CPU pixels were those of long ago) */
/* cpu: its pixels are about to be read or written. No surface for that: it was read back and given up in the same breath, and its command
   stayed in the list (@draw_orders) */
static void alias_own(BitmapData *self, bool cpu)
{
	const BitmapData *root = self->gpuAlias;
	self->gpuAlias = NULL;
	if (root->disposed) {
		return;
	}
	if (self->aliasSeq != root->drawSeq || !root->gpuSurface) {
		self->aliasNever = true; /* it may get the newer picture, this once (alias_of) */
	}
	if (self->aliasGave) {
		self->aliasGave = false;
		self->aliasOwned += self->aliasOwned < 255;
	}
	/* the tint that waits is the copy's: it goes with the picture that is made now, not with the CPU pixels of long ago */
	const Rectangle all = Rectangle_new(0, 0, root->width, root->height);
	const bool tinted = self->ctPending, was = Gpu_recording;
	float mul[4];
	memcpy(mul, self->ctMul, sizeof mul);
	self->ctPending = false;
	if (!cpu && Gpu_recording && root->gpuSurface) {
		BitmapData *target = current_target, *view = current_view;
		const StereoField *field = Stereo_fieldNow();
		const int32_t dx = Stereo_dx;
		const int first = Gpu_list.count;
		Stereo_dx = 0;
		Stereo_field(NULL);
		const bool made = copy_record(self, root, all, Point_new(0, 0), false) && active(self);
		Stereo_field(field);
		Stereo_dx = dx;
		current_target = target, current_view = view;
		if (made) {
			BitmapData_changedAll(self);
			const float none[4] = {1, 1, 1, 1};
			Gpu_tintFrom(first, root, tinted ? mul : none); /* (also without: the tint of what is drawn into it next is not this command's, defer_tint) */
			if (tinted) {
				self->ctMul[0] = self->ctMul[1] = self->ctMul[2] = self->ctMul[3] = 1;
			}
			return;
		}
	}
	/* on the CPU: it is wanted there, nothing is recorded, the surface is the CPU's again, or the copy gets none of its own (it was not made at all, @draw_orders) */
	Gpu_cpuReads(root);
	Gpu_recording = false;
	BitmapData_copyPixels(self, root, all, Point_new(0, 0), false);
	Gpu_recording = was;
	memcpy(self->ctMul, mul, sizeof mul);
	self->ctPending = tinted;
	self->copyFrom = 0; /* (its writer goes on: not "the very same copy again") */
	BitmapData_changedAll(self);
}

void Gpu_tintFrom(int first, const BitmapData *drawn, const float mul[4])
{
	for (int i = first; i < Gpu_list.count; i++) {
		GpuCmd *c = &Gpu_list.cmds[i];
		if (c->op != GPUCMD_IMAGE || c->src != drawn) {
			continue;
		}
		c->tint[3] *= alpha_step(mul[0]), c->tint[0] *= mul[1];
		c->tint[1] *= mul[2], c->tint[2] *= mul[3];
		c->deferred = 1; /* no later copy joins it (Gpu_copyJoins) */
	}
}

bool Gpu_copyPixels(BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha)
{
	int first = Gpu_list.count;
	const BitmapData *asked = source;
	source = alias_of(source);
	if (alias_make(self, source, r, p, mergeAlpha, asked != NULL && asked->ctPending)) {
		return true;
	}
	bool done = copy_record(self, source, r, p, mergeAlpha);
	if (done) {
		defer_tint(asked, source, first);
	} else if (asked != NULL && asked->gpuAlias != NULL) {
		Gpu_cpuReads(asked); /* the CPU makes it, from the copy's own pixels */
	}
	if (self != NULL && self->gpuSurface && self->gpuAuto && whole_copy(self, source, r, p, mergeAlpha)) { /* (canvas_handed) */
		self->copySeq = self->drawSeq;
		self->copyFrames += self->copyFrames < UINT16_MAX;
	}
	return done;
}

/* Seen at once, with six comparisons: Canabalt copies ~1000 tiles of its long buildings a frame that are off the
   screen (2026-12-03). Only what copy_record would cull as well: it cuts the point toward zero (at most 1 px nearer)
   and floors the rectangle's edges (at most 1 px more), so 2 px are kept; a rectangle that begins before its source
   moves the point and goes the long way. NaN compares false: the long way too. */
bool Gpu_copyOutside(const BitmapData *self, const Rectangle *r, const Point *p)
{
	if (!active(self) || !(r->x >= 0 && r->y >= 0)) {
		return false;
	}
	return p->y >= self->height || p->y + r->height + 2 <= 0 || p->x >= self->width + OFF_TARGET_MARGIN ||
		p->x + r->width + 2 <= -OFF_TARGET_MARGIN;
}

/* floor and trunc through an int: the library's are calls of ~50 instructions each, seven of them a copy */
static inline double quick_trunc(double x)
{
	return x > -1e9 && x < 1e9 ? (double)(int32_t)x : trunc(x);
}
static inline double quick_floor(double x)
{
	if (!(x > -1e9 && x < 1e9)) {
		return as3_floor(x);
	}
	int32_t i = (int32_t)x;
	return (double)(i - ((double)i > x));
}

/* the copied pixels: r and p cut as copyPixels_impl cuts them; false: nothing of it lands in the target */
static inline bool copy_cut(const BitmapData *self, const BitmapData *source, Rectangle *rect, Point *at)
{
	Rectangle r = *rect;
	Point p = *at;
	/* BitmapData.copyPixels works on whole pixels, as the CPU path (copyPixels_impl): the source
	   rectangle floored, the destination point cut toward zero. Recording the fractional values made the
	   GPU round to nearest instead (a 1 px shift of the tilemap and every copyPixels sprite
	   whenever the camera scroll's fraction was >= 0.5). */
	double sx0 = quick_floor(r.x), sy0 = quick_floor(r.y);
	double w = quick_floor(r.x + r.width) - sx0, h = quick_floor(r.y + r.height) - sy0;
	/* the destination point is cut toward ZERO, as Flash does (int()): Flixel adds +-0.0000001 AWAY from
	   zero to every point it draws at (getScreenXY, FlxTilemap.draw) exactly so that this cut never
	   loses a pixel. as3_floor() turned the -0.0000001 of a map at x = 0 into -1: tilemapdemo's whole map
	   was drawn 1 px up and left (the edge pixels of its corner tiles missing), on the PC and the 3DS. */
	double dx0 = quick_trunc(p.x), dy0 = quick_trunc(p.y);
	/* copyPixels also clips the source rectangle to the source bitmap (copyPixels_impl).
	   Without this a rectangle outside the bitmap sampled the neighbouring bitmap of the
	   texture page: Reed.update can pick frame 3 of the 3-frame reed.png (calcFrame then
	   reads the row below the image), which drew a brown square instead of nothing. */
	if (sx0 < 0) { w += sx0; dx0 -= sx0; sx0 = 0; }
	if (sy0 < 0) { h += sy0; dy0 -= sy0; sy0 = 0; }
	if (sx0 + w > source->width) { w = source->width - sx0; }
	if (sy0 + h > source->height) { h = source->height - sy0; }
	if (w <= 0 || h <= 0) {
		return false; /* nothing to copy: the CPU path draws nothing either */
	}
	/* wholly outside the target: Flash clips it to nothing. Canabalt copies every tile of its long
	   buildings each frame, most of them off screen (2169 commands a frame on the 3DS, 10.7 ms
	   recording + 15.6 ms GPU play). Sideways a margin is kept: the depth layers shift the right
	   eye's picture (Stereo_dx, per-command dx) and can bring a column from just outside in. */
	if (self != NULL && (dy0 >= self->height || dy0 + h <= 0 || dx0 >= self->width + OFF_TARGET_MARGIN ||
		dx0 + w <= -OFF_TARGET_MARGIN)) {
		return false;
	}
	*rect = (Rectangle){sx0, sy0, w, h};
	*at = (Point){dx0, dy0};
	return true;
}

/* COPIES THAT ARE PIECES OF ONE COMMAND. A tile map is hundreds of copies of one sheet into one picture, one after the
   other: each was a command of 150 bytes, looked at again for each eye. LevelUp recorded 700 a frame: 4 ms to record and 7 ms
   to play with 3D (Azahar, 2026-12-03). A copy like the last one (the same source, unwritten since, the same target, blend and
   shift) is a piece of the last command (GpuCmd segs), remembered in `tail` */
bool Gpu_noPieces;
static int seg_reserve(int n);

bool Gpu_copyJoins(BitmapData *self, const BitmapData *source, const Rectangle *rect, const Point *point, bool mergeAlpha)
{
	if (Gpu_noPieces || Stereo_hasPicture() || tail.at < 0 || tail.at != Gpu_list.count - 1 || tail.source != source || tail.self != self || tail.mergeAlpha != mergeAlpha ||
		tail.epoch != Gpu_epoch || !Gpu_recording) {
		return false;
	}
	GpuCmd *c = &Gpu_list.cmds[tail.at];
	if (c->src != source || c->right != NULL || source->gen != tail.gen || source->gpuReadFrame != Gpu_frameNo || source->gpuSurface || source->gpuView ||
		source->ctPending || source->gpuAlias != NULL || source->solid || c->deferred || c->dx != shift_of(c->target) || c->field != 0 || Stereo_fieldNow() != NULL || !active(self) ||
		self->gpuLost || self->cpuState != 0 || c->target != (self->gpuView || self == Gpu_screen ? NULL : self) ||
		(c->target == NULL && c->view != (self->gpuView ? self : NULL)) || pending.target != NULL) {
		return false;
	}
	Rectangle r = *rect;
	Point p = *point;
	if (!copy_cut(self, source, &r, &p)) {
		return true;
	}
	if (Stereo_dx != 0 && !Gpu_noExtend) { /* at the edge of the picture it goes on beside it (stereo_extend): the long way */
		if (lastCopy.wait) {
			return false;
		}
		int w = c->target != NULL ? (self->stageCanvas ? (int)self->width : 0) : (int)self->width;
		if (w != 0 && (Stereo_dx > 0 ? p.x <= 0 && p.x + r.width > 0 : p.x < w && p.x + r.width >= w)) {
			return false;
		}
	}
	bool first = c->segN == 0;
	int at = seg_reserve(first ? 2 : 1);
	if (at < 0 || (!first && c->seg0 + c->segN != at)) {
		return false;
	}
	if (Stereo_dx != 0) {
		current_target = c->target, current_view = (BitmapData *)c->view;
		copy_seen(source, r, p, false);
	}
	if (first) {
		GpuSeg *one = &Gpu_list.segs[at++];
		*one = (GpuSeg){.sx = c->sx, .sy = c->sy, .sw = c->sw, .sh = c->sh, .a = 1, .tx = c->tx, .ty = c->ty, .dx = c->dx};
		c->seg0 = Gpu_list.segCount++, c->segN = 1;
	}
	float sx = (float)r.x, sy = (float)r.y, sw = (float)r.width, sh = (float)r.height;
	GpuSeg *g = &Gpu_list.segs[at];
	g->sx = sx, g->sy = sy, g->sw = sw, g->sh = sh, g->a = 1, g->b = 0, g->tx = (float)(p.x - r.x), g->ty = (float)(p.y - r.y), g->drop = 0, g->dx = c->dx;
	Gpu_list.segCount++, c->segN++;
	/* the command's own rectangle: all that its pieces read */
	if (sx < c->sx) {
		c->sw += c->sx - sx, c->sx = sx;
	}
	if (sy < c->sy) {
		c->sh += c->sy - sy, c->sy = sy;
	}
	if (sx + sw > c->sx + c->sw) {
		c->sw = sx + sw - c->sx;
	}
	if (sy + sh > c->sy + c->sh) {
		c->sh = sy + sh - c->sy;
	}
	return true;
}

static bool copy_record(BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha)
{
	lost(self), lost(source);
	canvas_early(self);
	if (Gpu_autoSurfaces && Gpu_recording && source != NULL && source->gpuSurface && !active(self)) {
		follow_source(self, source);
	}
	if (Gpu_recording && source != NULL && (source->gpuSurface || source->gpuView) && !active(self)) {
		return !Gpu_autoSurfaces || source->gpuView; /* e.g. calcFrame of the darkness sprite: drawn from the surface instead */
	}
	if (!active(self)) {
		return false;
	}
	/* a bitmap of one colour is copied as a fill (below), however often the colour changes: it needs no surface.
	   FlxCamera.fill has a helper bitmap, filled with two colours a frame in Fear Less! and with a translucent one in every
	   flash and fade: it became a canvas of its own for good, with two changes of the render target and whole pictures
	   each frame, and the right eye had no depth (Gpu_surfaceShifted; Fear Less!, Mode, 2026-12-03) */
	bool oneColour = source != NULL && source->solid && !source->gpuSurface && !source->gpuView && !source->ctPending;
	if (Gpu_autoSurfaces && source != NULL && !oneColour) {
		shown((BitmapData *)source, mergeAlpha || !source->transparent ? GPUBLEND_NORMAL : GPUBLEND_REPLACE, self == Gpu_screen);
	}
	set_target(self);
	if (!copy_cut(self, source, &r, &p)) {
		return true;
	}
	if (source->solid && !source->gpuSurface) {
		/* a one-colour source as a fill, which REPLACES the pixels below. With mergeAlpha (Flixel's
		   FlxTilemapBuffer.draw) a transparent colour must leave them alone and a translucent one blend
		   over them: the fill wiped whole rooms in Anodyne (an empty map_bg_2 / map_fg layer drawn after
		   the map cleared everything drawn before it; 2026-11-20, tests/crawl_compare.py) */
		uint32_t alpha = source->solidColor >> 24;
		if (mergeAlpha && alpha == 0) {
			return true;
		}
		if (!mergeAlpha || alpha == 0xFF || !source->transparent) {
			fill_cmd(stereo_fill(Rectangle_new(p.x, p.y, r.width, r.height)), source->solidColor);
			return true;
		}
		if (oneColour) {
			/* a translucent colour over the picture (a fill of a surface replaces its pixels): a small bitmap of it, made
			   as large as the rectangle */
			Rectangle to = stereo_fill(Rectangle_new(p.x, p.y, r.width, r.height));
			GpuCmd *c = push();
			c->op = GPUCMD_IMAGE;
			use_src(c, BitmapData_new(8, 8, true, source->solidColor));
			c->sw = c->sh = 8;
			c->a = (float)(to.width / 8), c->d = (float)(to.height / 8);
			c->tx = (float)to.x, c->ty = (float)to.y;
			return true;
		}
	}
	if (ripple_strips(source, r, (Matrix){1, 0, 0, 1, p.x - r.x, p.y - r.y}, NULL,
		!mergeAlpha && source->transparent ? GPUBLEND_REPLACE : GPUBLEND_NORMAL, false, NULL)) {
		return true;
	}
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	use_src(c, (BitmapData *)source);
	c->sx = (float)r.x, c->sy = (float)r.y, c->sw = (float)r.width, c->sh = (float)r.height;
	c->a = c->d = 1;
	/* without mergeAlpha the source's pixels, alpha included, replace the target's (Flash); drawing it
	   over them was wrong wherever the source is translucent. An opaque source is the same either way. */
	if (!mergeAlpha && source->transparent) {
		c->blend = GPUBLEND_REPLACE;
	}
	c->tx = (float)(p.x - r.x), c->ty = (float)(p.y - r.y);
	Matrix m = {1, 0, 0, 1, p.x - r.x, p.y - r.y};
	tail.self = self, tail.source = source, tail.epoch = Gpu_epoch, tail.gen = source->gen, tail.at = Gpu_list.count - 1, tail.mergeAlpha = mergeAlpha;
	use_right(c, source, (int)self->width);
	if (c->right == NULL) { /* (that one goes on at the sides) */
		stereo_extend(source, r, p);
	}
	if (current_target == NULL) {
		reflection_after(source, NULL, &m);
	}
	return true;
}

static bool draw_record(BitmapData *self, const BitmapData *source, const Matrix *matrix, const ColorTransform *ct,
	const char *blend, const Rectangle *clipRect, bool smoothing);

/* the picture of part of a source through m lands wholly outside self: Flash draws none of it. copy_cut drops such
   copies; draws were recorded all the same, and each was a quad on the 3DS (its texture uploaded and kept when it had
   none) though the scissor showed nothing of it. The same margins as copy_cut: 2 px around (smoothing reads a
   neighbour pixel), OFF_TARGET_MARGIN sideways (the right eye's shift). The four corners of the turned rectangle
   bound it. A corner that is not a finite number: false, the long way decides (T: @gfx_draw_outside) */
static bool draw_outside(const BitmapData *self, Rectangle part, const Matrix *m)
{
	if (self == NULL) {
		return false;
	}
	Number x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	for (int k = 0; k < 4; k++) {
		Number sx = part.x + ((k & 1) != 0 ? part.width : 0), sy = part.y + ((k & 2) != 0 ? part.height : 0);
		Number x = m->a * sx + m->c * sy + m->tx, y = m->b * sx + m->d * sy + m->ty;
		if (!isfinite(x) || !isfinite(y)) {
			return false;
		}
		if (k == 0) {
			x0 = x1 = x, y0 = y1 = y;
		} else {
			x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1;
			y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
		}
	}
	return y0 >= self->height + 2 || y1 + 2 <= 0 || x0 >= self->width + OFF_TARGET_MARGIN || x1 + OFF_TARGET_MARGIN <= 0;
}

bool Gpu_draw(BitmapData *self, const BitmapData *source, const Matrix *matrix, const ColorTransform *ct, const char *blend,
	const Rectangle *clipRect, bool smoothing)
{
	const BitmapData *asked = source;
	source = alias_of(source);
	int first = Gpu_list.count;
	bool done = draw_record(self, source, matrix, ct, blend, clipRect, smoothing);
	if (done) {
		defer_tint(asked, source, first);
	} else if (asked != NULL && asked->gpuAlias != NULL) {
		Gpu_cpuReads(asked); /* the CPU makes it, from the copy's own pixels */
	}
	return done;
}

/* the colour offsets the console draws: multipliers 0..1, a blend mode that takes the ordinary texel, and an alpha offset only
   below 0 and in one colour (a shadow: the picture's alpha, less some of it, in black) */
static bool offsets_on_gpu(const ColorTransform *ct, int blend)
{
	bool oneColour = ct->redMultiplier == 0 && ct->greenMultiplier == 0 && ct->blueMultiplier == 0 && ct->redOffset >= 0 && ct->greenOffset >= 0 && ct->blueOffset >= 0;
	return (ct->alphaOffset == 0 || (ct->alphaOffset < 0 && oneColour)) &&
		(blend == GPUBLEND_NORMAL || blend == GPUBLEND_ADD || blend == GPUBLEND_MULTIPLY || blend == GPUBLEND_SCREEN || blend == GPUBLEND_SUBTRACT ||
		blend == GPUBLEND_LIGHTEN || blend == GPUBLEND_DIFFERENCE) && ct->redMultiplier >= 0 && ct->redMultiplier <= 1 &&
		ct->greenMultiplier >= 0 && ct->greenMultiplier <= 1 && ct->blueMultiplier >= 0 && ct->blueMultiplier <= 1 &&
		ct->alphaMultiplier >= 0 && ct->alphaMultiplier <= 1;
}

bool Gpu_offsetsDrawn(const ColorTransform *ct, const char *blend) { return offsets_on_gpu(ct, Gpu_blendOf(blend)); }

/* WHERE AN UPRIGHT PICTURE LIES WITHOUT A PIXEL THAT IS EXACTLY BETWEEN TWO TEXELS. At x = 10.5, or at half its size, the middle of
   every pixel is on the edge of a texel. The PC takes the texel that begins there; the 3DS takes the one or the other, pixel by
   pixel (gpu.c middle, Canabalt on a New 3DS), and counts the edge of a picture in on its left and out at its top: a sprite at
   (10.5, 10.5) was a pixel further left than on the PC, and not further up. -> the place that gives the PC's picture on both: a
   whole pixel for a picture of its own size (flash.c BitmapData_draw rounds so), else 1/16 of a pixel less, the smallest step the
   3DS knows. Only where all edges are whole eighths of a pixel: there it can move no other edge across a pixel's middle */
static float off_the_edge(Number scale, Number at, bool ownSize)
{
	if (ownSize) {
		return (float)as3_floor(at + 0.5);
	}
	const Number s8 = scale * 8, a8 = at * 8;
	if (s8 != as3_floor(s8) || a8 != as3_floor(a8) || s8 > 65536 || fabs(a8) > 65536 * 8) {
		return (float)at;
	}
	/* (in eighths: the texels' edges lie at a8 + k * s8, the pixels' middles at 8 * n + 4) */
	const int32_t s = (int32_t)s8, step = s % 8 == 0 ? 8 : s % 4 == 0 ? 4 : s % 2 == 0 ? 2 : 1;
	return (float)(((int32_t)a8 - 4) % step == 0 ? at - 1.0 / 16 : at);
}

static bool draw_record(BitmapData *self, const BitmapData *source, const Matrix *matrix, const ColorTransform *ct,
	const char *blend, const Rectangle *clipRect, bool smoothing)
{
	lost(self), lost(source);
	canvas_early(self);
	/* A camera picture drawn into an ordinary bitmap (FlxBloom: _fx.stamp(FlxG.camera.screen)):
	   the pixels only exist on the GPU, so that bitmap becomes a GPU surface from now on. */
	if (Gpu_recording && source != NULL && source->gpuView && self != NULL && !active(self)) {
		if (self->ctPending) {
			BitmapData_settleNow(self);
		}
		self->gpuSurface = true;
	}
	if (Gpu_recording && source == Gpu_screen && self != NULL && self->gpuSurface && Gpu_screen != NULL) {
		/* Water: the flipped camera buffer composed inside the surface
		   (prototype: KG_WATER_COMPOSE) */
		Matrix m = matrix ? *matrix : Matrix_new();
		current_target = self;
		GpuCmd *c = push();
		c->op = GPUCMD_REFLECT;
		c->sw = (float)Gpu_screen->width, c->sh = (float)Gpu_screen->height;
		c->a = (float)m.a, c->b = (float)m.b, c->c = (float)m.c, c->d = (float)m.d, c->tx = (float)m.tx, c->ty = (float)m.ty;
		if (ct) {
			c->tint[0] = (float)ct->redMultiplier, c->tint[1] = (float)ct->greenMultiplier;
			c->tint[2] = (float)ct->blueMultiplier, c->tint[3] = (float)ct->alphaMultiplier;
		}
		return true;
	}
	if (Gpu_recording && source == Gpu_screen && self != Gpu_screen && Gpu_screen != NULL) {
		/* Water.draw: target <- flipped camera buffer; replayed later */
		Matrix m = matrix ? *matrix : Matrix_new();
		pending.target = self;
		pending.m = m;
		pending.tint[0] = ct ? (float)ct->redMultiplier : 1;
		pending.tint[1] = ct ? (float)ct->greenMultiplier : 1;
		pending.tint[2] = ct ? (float)ct->blueMultiplier : 1;
		pending.tint[3] = ct ? (float)ct->alphaMultiplier : 1;
		return true;
	}
	if (Gpu_autoSurfaces && Gpu_recording && source != NULL && source->gpuSurface && !active(self)) {
		follow_source(self, source);
	}
	if (Gpu_recording && source != NULL && source->gpuSurface && !active(self)) {
		return true;
	}
	if (!active(self)) {
		return false;
	}
	if (Gpu_autoSurfaces && source != NULL) {
		shown((BitmapData *)source, Gpu_blendOf(blend), self == Gpu_screen);
	}
	set_target(self);
	Matrix m = matrix ? *matrix : Matrix_new();
	/* colour offsets go into the command (GpuCmd.off). Only what the console's combiner cannot do is made on the CPU
	   (offsets_on_gpu). All of them were, at every frame for a picture that moves: the room
	   and the people of Lume's first scene, 60 ms a frame in Azahar (2026-12-22; T: @gfx_offset_draw) */
	bool anyOffset = ct != NULL && (ct->redOffset != 0 || ct->greenOffset != 0 || ct->blueOffset != 0 || ct->alphaOffset != 0);
	bool offGpu = anyOffset && offsets_on_gpu(ct, Gpu_blendOf(blend)), offsets = anyOffset && !offGpu;
	/* a clip of whole pixels around a picture that only scales and moves is a part of the source: recorded as that. (All of it
	   went through the CPU and to the GPU again in every frame: the maps of the lower screens, 1.5 .. 2.7 ms each, 2026-12-03) */
	bool part = clipRect != NULL && !offsets && m.b == 0 && m.c == 0 && m.a > 0 && m.d > 0 && clipRect->x == as3_floor(clipRect->x) &&
		clipRect->y == as3_floor(clipRect->y) && clipRect->width == as3_floor(clipRect->width) && clipRect->height == as3_floor(clipRect->height);
	if ((clipRect != NULL || offsets) && !part && !source->gpuSurface && !source->gpuView) {
		BITMAP_SETTLE(source);
	} /* a packed or not yet made source has pixels from here on: it is baked as well.
		                          It was drawn without its clip and with the offsets dropped (code scan KS-53) */
	Rectangle srcPart = Rectangle_new(0, 0, source->width, source->height);
	bool keepClip = false;
	Rectangle cmdClip = Rectangle_new(0, 0, 0, 0);
	if (clipRect != NULL && (part || source->gpuSurface || source->gpuView || source->pixels == NULL)) {
		/* no CPU pixels to bake: the clip is the part of the source that lands in it, while the matrix only
		   scales and moves (KS-53). A turned matrix keeps the whole source. */
		if (m.b == 0 && m.c == 0 && m.a > 0 && m.d > 0) {
			Number cx0 = (clipRect->x - m.tx) / m.a, cy0 = (clipRect->y - m.ty) / m.d;
			Number cx1 = (clipRect->x + clipRect->width - m.tx) / m.a, cy1 = (clipRect->y + clipRect->height - m.ty) / m.d;
			cx0 = cx0 > 0 ? cx0 : 0, cy0 = cy0 > 0 ? cy0 : 0;
			cx1 = cx1 < source->width ? cx1 : source->width, cy1 = cy1 < source->height ? cy1 : source->height;
			if (cx1 <= cx0 || cy1 <= cy0) {
				return true; /* nothing of it lands in the clip */
			}
			srcPart = Rectangle_new(cx0, cy0, cx1 - cx0, cy1 - cy0);
		} else {
			/* a turned matrix: the part of the source that lands in the clip is not an upright
			   rectangle. The players cut the picture with the clip rectangle instead (GpuCmd
			   clipped: the PC player and the 3DS scissor). CPU pixels are baked below. */
			keepClip = true;
			cmdClip = *clipRect;
		}
	}
	if (offsets && (source->gpuSurface || source->gpuView || source->pixels == NULL)) {
		static bool told; /* ADAPTATION: the GPU draws a picture with multipliers only */
		if (!told) {
			as3_report("gpu: BitmapData.draw: colour offsets on a GPU picture are drawn as multipliers only");
		}
		told = true;
	}
	if ((clipRect != NULL || offsets) && !part && !source->gpuSurface && !source->gpuView && source->pixels != NULL) {
		/* the GPU has no clip rectangle and no colour offsets per draw: the source goes through matrix,
		   colour transform and clip into a layer bitmap on the CPU, and that is drawn with the blend mode */
		Number xs[4] = {0, (Number)source->width, 0, (Number)source->width};
		Number ys[4] = {0, 0, (Number)source->height, (Number)source->height};
		Number x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
		for (int k = 0; k < 4; k++) {
			Number x = m.a * xs[k] + m.c * ys[k] + m.tx, y = m.b * xs[k] + m.d * ys[k] + m.ty;
			x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
		}
		if (clipRect != NULL) {
			x0 = x0 > clipRect->x ? x0 : clipRect->x, y0 = y0 > clipRect->y ? y0 : clipRect->y;
			x1 = x1 < clipRect->x + clipRect->width ? x1 : clipRect->x + clipRect->width;
			y1 = y1 < clipRect->y + clipRect->height ? y1 : clipRect->y + clipRect->height;
		}
		x0 = as3_floor(x0 > 0 ? x0 : 0), y0 = as3_floor(y0 > 0 ? y0 : 0);
		x1 = ceil(x1 < self->width ? x1 : self->width), y1 = ceil(y1 < self->height ? y1 : self->height);
		if (x1 <= x0 || y1 <= y0) {
			return true; /* nothing of it lands on the target */
		}
		int32_t w = (int32_t)(x1 - x0), h = (int32_t)(y1 - y0);
		Matrix lm = m;
		lm.tx -= x0, lm.ty -= y0;
		bool again = false;
		KeptBake *keep = ct != NULL ? kept_find(source, &lm, ct, smoothing, w, h, &again) : NULL;
		BitmapData *layer = again ? keep->picture : NULL;
		bool made = layer != NULL;
		if (made) {
			Gpu_bakesKept++;
		} else if (again) {
			bool was = Gpu_recording;
			Gpu_recording = false;
			layer = keep->picture = BitmapData_new(w, h, true, 0);
			Gpu_recording = was;
		} else {
			layer = bake_layer(w, h);
		}
		if (layer != NULL) {
			Rectangle lc = Rectangle_new(0, 0, w, h);
			bool was = Gpu_recording;
			Gpu_recording = false;
			if (!made) {
				BitmapData_drawPixels(layer, source, &lm, ct, NULL, &lc, smoothing);
			}
			Gpu_recording = was;
			set_target(self);
			GpuCmd *c = push();
			c->op = GPUCMD_IMAGE;
			use_src(c, layer);
			c->sw = (float)w, c->sh = (float)h;
			c->a = c->d = 1;
			c->tx = (float)x0, c->ty = (float)y0;
			c->blend = (uint8_t)Gpu_blendOf(blend);
			return true;
		}
	}
	if (ripple_strips(source, srcPart, m, ct, Gpu_blendOf(blend), smoothing, keepClip ? &cmdClip : NULL)) {
		return true;
	}
	if (draw_outside(self, srcPart, &m)) {
		if (current_target == NULL) {
			reflection_after(source, NULL, &m); /* (as below: the water's pending reflection is still played or let go) */
		}
		return true;
	}
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	c->smooth = smoothing;
	if (keepClip) {
		c->clipped = 1;
		c->clipX = (float)cmdClip.x, c->clipY = (float)cmdClip.y;
		c->clipW = (float)cmdClip.width, c->clipH = (float)cmdClip.height;
	}
	use_src(c, (BitmapData *)source);
	c->sx = (float)srcPart.x, c->sy = (float)srcPart.y; /* the clipped part (KS-53), else the whole */
	c->sw = (float)srcPart.width, c->sh = (float)srcPart.height;
	c->a = (float)m.a, c->b = (float)m.b, c->c = (float)m.c, c->d = (float)m.d, c->tx = (float)m.tx, c->ty = (float)m.ty;
	if (!smoothing && m.b == 0 && m.c == 0 && m.a > 0 && m.d > 0) {
		c->tx = off_the_edge(m.a, m.tx, clipRect == NULL && m.a == 1 && m.d == 1), c->ty = off_the_edge(m.d, m.ty, clipRect == NULL && m.a == 1 && m.d == 1);
	}
	if (ct) {
		c->tint[0] = (float)ct->redMultiplier, c->tint[1] = (float)ct->greenMultiplier;
		c->tint[2] = (float)ct->blueMultiplier, c->tint[3] = (float)ct->alphaMultiplier;
	}
	if (offGpu) {
		c->off[0] = (float)ct->redOffset, c->off[1] = (float)ct->greenOffset, c->off[2] = (float)ct->blueOffset, c->off[3] = (float)ct->alphaOffset;
	}
	c->blend = (uint8_t)Gpu_blendOf(blend);
	use_right(c, source, (int)self->width);
	if (current_target == NULL) {
		reflection_after(source, NULL, &m);
	}
	return true;
}

/* Stereo water: the surface is a plane that comes towards the viewer. Row at screen y shifts by
   Stereo_dx - round(slope * t), t = 0 at the waterline (the back) .. 1 at the bottom of the
   screen (the front), so the nearer rows move further to the left in the right eye. */
int Gpu_waterSeg = 8;
int Gpu_waterSlope = 4;
const BitmapData *Gpu_stereoWater; /* set by the platform: the Water sprite's surface bitmap */

/* the slope in pixels for this sheet: the water only, capped at 4 so the 296 px wide surface still
   covers the right screen edge */
static int water_slope(const BitmapData *sheet)
{
	if (sheet == NULL || sheet != Gpu_stereoWater || Stereo_maxShift <= 0 || current_target != NULL || screen_now() == NULL) {
		return 0;
	}
	return Stereo_maxShift < Gpu_waterSlope ? Stereo_maxShift : Gpu_waterSlope;
}

/* right-eye shift of the water surface at a screen row (0 when the water was not drawn this frame):
   what an object floating above the water at that row has to stay in front of (fog) */
int Gpu_stereoWaterDxAt(Number screenY)
{
	if (Gpu_stereoWaterTop < -1e8 || screen_now() == NULL || Stereo_maxShift <= 0) {
		return 0;
	}
	int slope = Stereo_maxShift < Gpu_waterSlope ? Stereo_maxShift : Gpu_waterSlope;
	Number span = screen_now()->height - Gpu_stereoWaterTop;
	Number t = span > 0 ? (screenY - Gpu_stereoWaterTop) / span : 0;
	t = t < 0 ? 0 : (t > 1 ? 1 : t);
	return -(int)as3_floor(slope * t + 0.5);
}

static int water_row_dx(int slope, Number rowY, Number topY)
{
	if (slope <= 0) {
		return Stereo_dx;
	}
	Number span = screen_now()->height - topY;
	Number t = span > 0 ? (rowY - topY) / span : 0;
	t = t < 0 ? 0 : (t > 1 ? 1 : t);
	return Stereo_dx - (int)as3_floor(slope * t + 0.5);
}

bool Gpu_drawSprite(BitmapData *screen, BitmapData *sheet, BitmapData *frame, Number sx, Number sy, Number w, Number h,
	const Matrix *m, const ColorTransform *ct, const char *blend, bool smoothing)
{
	if (Gpu_recording && sheet != NULL && sheet->gpuView && screen != NULL && !active(screen)) {
		screen->gpuSurface = true; /* see Gpu_draw: a camera picture stamped into a bitmap */
	}
	/* the camera buffer, or a GPU surface (stamp into PlayState.darkness / Water) */
	if (!active(screen)) {
		return false;
	}
	/* offsets cannot be expressed as a GPU tint */
	if (ct && (ct->redOffset || ct->greenOffset || ct->blueOffset || ct->alphaOffset)) {
		return false;
	}
	/* a plain single-frame sprite gains nothing (framePixels only changes
	   with the bitmap); tinted ones do: no per-frame colourTransform+upload */
	if (ct == NULL && !sheet->gpuSurface && !sheet->gpuView && sheet->width == (int32_t)w && sheet->height == (int32_t)h) {
		return false;
	}
	set_target(screen);
	SurfaceRipple *r = sheet->gpuSurface && current_target == NULL ? ripple_of(sheet, false) : NULL;
	const int slope = water_slope(sheet); /* stereo water depth: 0 unless this is the water in stereo mode */
	if (slope > 0) {
		Gpu_stereoWaterTop = m->ty;
	}
	if (r != NULL && r->valid) {
		/* DisplacementMapFilter on the surface, as strips (prototype:
		   KG_WATER_SAMPLE): out(x,y) = in(x + (C(map)-128)*scaleX/256, ...). One command, its strips in
		   Gpu_list.segs (GpuCmd seg0/segN) */
		GpuCmd *c = push();
		c->op = GPUCMD_IMAGE;
		use_src(c, sheet);
		c->sx = (float)sx, c->sy = (float)sy, c->sw = (float)w, c->sh = (float)h;
		c->a = (float)m->a, c->b = (float)m->b, c->c = (float)m->c, c->d = (float)m->d;
		c->tx = (float)m->tx, c->ty = (float)m->ty;
		if (ct) {
			c->tint[0] = (float)ct->redMultiplier, c->tint[1] = (float)ct->greenMultiplier;
			c->tint[2] = (float)ct->blueMultiplier, c->tint[3] = (float)ct->alphaMultiplier;
		}
		c->seg0 = Gpu_list.segCount;
		for (int32_t y = 0; y < (int32_t)h; y++) {
			/* only rows that land on the screen */
			Number rowY = m->b * 0 + m->d * y + m->ty;
			if (rowY + fabs(m->d) <= 0 || rowY >= screen_now()->height) {
				continue;
			}
			int16_t rowDx = (int16_t)water_row_dx(slope, rowY, m->ty); /* stereo water slope (no-op without it) */
			for (int32_t x = 0; x < (int32_t)w; x += Gpu_waterSeg) {
				Number colX = m->a * x + m->tx;
				if (colX + Gpu_waterSeg * fabs(m->a) <= 0 || colX >= screen_now()->width) {
					continue;
				}
				int k = seg_reserve(1);
				if (k < 0) {
					continue;
				}
				GpuSeg *g = &Gpu_list.segs[k];
				Gpu_list.segCount++;
				Matrix pm = {m->a, m->b, m->c, m->d, m->tx, m->ty};
				/* the frame's own rectangle (sx, sy) is its origin: pieces are of the sheet */
				if (!ripple_piece(r, &pm, x, y, fmin(Gpu_waterSeg, w - x), 1, (int32_t)w, (int32_t)h, g)) {
					Gpu_list.segCount--;
					continue;
				}
				g->dx = rowDx;
			}
		}
		c->segN = Gpu_list.segCount - c->seg0;
		if (c->segN == 0) {
			Gpu_list.count--;
		}
		return true;
	}
	GpuCmd *c = push();
	c->op = GPUCMD_IMAGE;
	use_src(c, sheet);
	c->sx = (float)sx, c->sy = (float)sy, c->sw = (float)w, c->sh = (float)h;
	/* texture pixel -> frame pixel (minus sx,sy) -> screen */
	c->a = (float)m->a, c->b = (float)m->b, c->c = (float)m->c, c->d = (float)m->d;
	c->tx = (float)(m->tx - m->a * sx - m->c * sy);
	c->ty = (float)(m->ty - m->b * sx - m->d * sy);
	if (ct) {
		c->tint[0] = (float)ct->redMultiplier, c->tint[1] = (float)ct->greenMultiplier;
		c->tint[2] = (float)ct->blueMultiplier, c->tint[3] = (float)ct->alphaMultiplier;
	}
	c->blend = (uint8_t)Gpu_blendOf(blend);
	c->smooth = smoothing;
	if (slope > 0 && current_target == NULL && m->b == 0 && m->c == 0 && m->d == 1 && h > 1) {
		/* stereo water without ripples: bands of rows that share one shift (see water_row_dx) */
		GpuCmd base = *c;
		Gpu_list.count--;
		Number span = screen_now()->height - m->ty;
		for (int k = 0; k <= slope; k++) {
			int r0 = k == 0 ? 0 : (int)ceil(span * (k - 0.5) / slope);
			int r1 = k == slope ? (int)h : (int)ceil(span * (k + 0.5) / slope);
			r0 = r0 < 0 ? 0 : r0;
			r1 = r1 > (int)h ? (int)h : r1;
			if (r1 <= r0) {
				continue;
			}
			GpuCmd *band = push();
			*band = base;
			band->dx = (int16_t)(shift_of(current_target) - k);
			band->sy = (float)(sy + r0);
			band->sh = (float)(r1 - r0);
		}
	}
	Matrix toScreen = {m->a, m->b, m->c, m->d, m->tx, m->ty};
	if (current_target == NULL) {
		reflection_after(frame, sheet, &toScreen);
	}
	return true;
}

bool Gpu_screenFilter(BitmapData *self)
{
	/* the final Weather ColorMatrix (and colourTransforms) on the camera
	   buffer are applied by the platform's present pass, at the recorded point */
	if (self == Gpu_screen && Gpu_recording && Gpu_list.filterAt < 0) {
		Gpu_list.filterAt = Gpu_list.count;
		tail.at = -1;
	}
	return active(self);
}

/* ---- CPU reference player ----------------------------------------------- */

static void play_into(const GpuList *list, int from, int upto, BitmapData *dst, const BitmapData *target, bool rightEye, BitmapData **copy);
static void play_image(const GpuCmd *c, BitmapData *dst, const BitmapData *src, float dx, bool opaque);

/* a command with a clip for one eye: the clip where this eye has it; a fill becomes the part of it that is inside */
static const GpuCmd *clip_for(const GpuCmd *c, bool rightEye, GpuCmd *own)
{
	if (!c->clipped) {
		return c;
	}
	*own = *c;
	own->clipX += rightEye ? c->clipDx : 0;
	if (c->op == GPUCMD_FILL) {
		float dx = rightEye ? c->dx : 0;
		float x0 = fmaxf(c->fx + dx, own->clipX), x1 = fminf(c->fx + dx + c->fw, own->clipX + c->clipW);
		float y0 = fmaxf(c->fy, c->clipY), y1 = fminf(c->fy + c->fh, c->clipY + c->clipH);
		own->clipped = 0;
		own->fx = x0 - dx, own->fy = y0, own->fw = x1 > x0 ? x1 - x0 : 0, own->fh = y1 > y0 ? y1 - y0 : 0;
	}
	return own;
}

/* one pixel of a picture at u, v (its own pixels, the middle of the first is 0.5), smoothed or not, 0 outside */
static uint32_t field_texel(const BitmapData *s, float u, float v, bool smooth)
{
	if (!smooth) {
		int x = (int)floorf(u), y = (int)floorf(v);
		return x < 0 || y < 0 || x >= s->width || y >= s->height ? 0 : s->pixels[y * s->width + x] | (s->transparent ? 0 : 0xFF000000u);
	}
	u -= 0.5f, v -= 0.5f;
	int x = (int)floorf(u), y = (int)floorf(v);
	float fu = u - (float)x, fv = v - (float)y, sum[4] = {0, 0, 0, 0};
	for (int k = 0; k < 4; k++) {
		int px = x + (k & 1), py = y + (k >> 1);
		float w = (k & 1 ? fu : 1 - fu) * (k >> 1 ? fv : 1 - fv);
		px = px < 0 ? 0 : px >= s->width ? s->width - 1 : px, py = py < 0 ? 0 : py >= s->height ? s->height - 1 : py;
		uint32_t p = s->pixels[py * s->width + px] | (s->transparent ? 0 : 0xFF000000u);
		float a = (float)(p >> 24) * w;
		sum[0] += a;
		sum[1] += (float)(p >> 16 & 255) * a, sum[2] += (float)(p >> 8 & 255) * a, sum[3] += (float)(p & 255) * a;
	}
	if (sum[0] < 0.5f) {
		return 0;
	}
	uint32_t p = (uint32_t)(sum[0] + 0.5f) << 24;
	for (int k = 1; k < 4; k++) {
		p |= (uint32_t)(sum[k] / sum[0] + 0.5f) << (24 - 8 * k);
	}
	return p;
}

static void play_bent_done(const GpuCmd *c, BitmapData *dst, BitmapData *bent, int left, int top, bool opaque)
{
	bent->solid = false, bent->gen++;
	GpuCmd plain = *c;
	plain.field = 0, plain.src = bent;
	plain.sx = plain.sy = 0, plain.sw = (float)bent->width, plain.sh = (float)bent->height;
	plain.a = plain.d = 1, plain.tx = (float)left, plain.ty = (float)top;
	play_image(&plain, dst, bent, 0, opaque);
	BitmapData_dispose(bent);
}

/* the right eye's picture of a command with a shape (Stereo_field): bent first, then played as any other */
static void play_bent(const GpuList *list, const GpuCmd *c, BitmapData *dst, const BitmapData *src, bool opaque)
{
	const GpuField *g = &list->fields[c->field - 1];
	float x0 = c->a * c->sx + c->tx, y0 = c->d * c->sy + c->ty, x1 = x0 + c->a * c->sw, y1 = y0 + c->d * c->sh;
	if (c->b != 0 || c->c != 0 || c->a == 0 || c->d == 0) { /* turned: as a whole */
		float mx = c->sx + c->sw / 2, my = c->sy + c->sh / 2;
		play_image(c, dst, src, floorf(Gpu_fieldAt(g, c->a * mx + c->c * my + c->tx, c->b * mx + c->d * my + c->ty) + 0.5f), opaque);
		return;
	}
	float l = fminf(x0, x1), r = fmaxf(x0, x1), t = fminf(y0, y1), b = fmaxf(y0, y1);
	const StereoField *shape = &g->f;
	if (shape->planes > 0) { /* each place of the right eye's row comes from the leftmost place that a face would bring there */
		float from = fminf(fminf(Gpu_fieldAt(g, l, t), Gpu_fieldAt(g, l, b)), 0), to = fmaxf(fmaxf(Gpu_fieldAt(g, r, t), Gpu_fieldAt(g, r, b)), 0);
		int left = (int)floorf(l + from) - 1, topY = (int)floorf(t), w = (int)ceilf(r + to) + 1 - left, h = (int)ceilf(b) - topY;
		if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
			return;
		}
		BITMAP_PIXELS(src);
		BitmapData *bent = BitmapData_new(w, h, true, 0);
		BITMAP_PIXELS(bent);
		for (int py = 0; py < h; py++) {
			float y = (float)(topY + py) + 0.5f;
			for (int px = 0; px < w; px++) {
				float x = INFINITY;
				for (int i = 0; i < shape->planes; i++) {
					const float *p = shape->plane[i];
					x = fminf(x, ((float)(left + px) + 0.5f - (p[0] + p[2] * y) * g->scale) / (1 + p[1] * g->scale));
				}
				if (x >= l && x < r && y >= t && y < b) {
					bent->pixels[py * w + px] = field_texel(src, (x - c->tx) / c->a, (y - c->ty) / c->d, c->smooth || !shape->crisp);
				}
			}
		}
		play_bent_done(c, dst, bent, left, topY, opaque);
		return;
	}
	static AS3_PLAIN GpuFieldCell cells[GPU_FIELD_CELLS];
	int n = Gpu_fieldCells(g, l, t, r, b, cells, GPU_FIELD_CELLS);
	float from = INFINITY, to = -INFINITY;
	for (int i = 0; i < n; i++) {
		from = fminf(from, cells[i].x0 + fminf(cells[i].shift[0], cells[i].shift[2]));
		to = fmaxf(to, cells[i].x1 + fmaxf(cells[i].shift[1], cells[i].shift[3]));
	}
	int left = (int)floorf(from), topY = (int)floorf(t), w = (int)ceilf(to) - left, h = (int)ceilf(b) - topY;
	if (w <= 0 || h <= 0 || w > 4096 || h > 4096) {
		return;
	}
	BITMAP_PIXELS(src);
	BitmapData *bent = BitmapData_new(w, h, true, 0);
	BITMAP_PIXELS(bent);
	for (int i = 0; i < n; i++) {
		const GpuFieldCell *q = &cells[i];
		for (int y = (int)ceilf(q->y0 - 0.5f); (float)y + 0.5f < q->y1; y++) {
			float k = ((float)y + 0.5f - q->y0) / (q->y1 - q->y0);
			float ql = q->x0 + q->shift[0] + (q->shift[2] - q->shift[0]) * k, qr = q->x1 + q->shift[1] + (q->shift[3] - q->shift[1]) * k;
			for (int x = (int)ceilf(ql - 0.5f); (float)x + 0.5f < qr; x++) {
				float at = q->x0 + (q->x1 - q->x0) * ((float)x + 0.5f - ql) / (qr - ql);
				int px = x - left, py = y - topY;
				if (px >= 0 && py >= 0 && px < w && py < h) {
					bent->pixels[py * w + px] = field_texel(src, (at - c->tx) / c->a, ((float)y + 0.5f - c->ty) / c->d, c->smooth || !shape->crisp);
				}
			}
		}
	}
	play_bent_done(c, dst, bent, left, topY, opaque);
}

/* a TRI command into dst (the reference player): the scan lines of flash/raster.c, the corners and the map moved by the eye's shift */
static void play_tri(const GpuCmd *c, BitmapData *dst, const BitmapData *src, float dx)
{
	if (src == NULL) {
		return;
	}
	Number v[6] = {c->tri[0] + dx, c->tri[1], c->tri[2] + dx, c->tri[3], c->tri[4] + dx, c->tri[5]};
	Number m[6] = {c->a, c->b, c->c, c->d, c->tx + dx, c->ty}, mul[4] = {c->tint[0], c->tint[1], c->tint[2], c->tint[3]};
	if (c->clipped) { /* drawn whole on a copy, of which the clip's part is taken (this is only the PC's player) */
		Rectangle all = Rectangle_new(0, 0, dst->width, dst->height);
		BitmapData *copy = BitmapData_new(dst->width, dst->height, dst->transparent, 0);
		BitmapData_copyPixels(copy, dst, all, Point_new(0, 0), false);
		GraphicsRaster_triangle(copy, v, src, m, mul);
		BitmapData_copyPixels(dst, copy, Rectangle_new(c->clipX, c->clipY, c->clipW, c->clipH), Point_new(c->clipX, c->clipY), false);
		BitmapData_dispose(copy);
		return;
	}
	GraphicsRaster_triangle(dst, v, src, m, mul);
}

/* an IMAGE command or a piece of one, for this eye */
static void play_eye(const GpuList *list, const GpuCmd *c, BitmapData *dst, const BitmapData *src, bool rightEye, bool opaque)
{
	if (rightEye && c->field != 0) {
		play_bent(list, c, dst, src, opaque);
	} else {
		play_image(c, dst, src, rightEye ? c->dx : 0, opaque);
	}
}

/* after this command nothing is left of what was in the surface before (for both eyes) */
static bool covers_surface(const GpuList *list, const GpuCmd *c, const BitmapData *surface)
{
	if (c->clipped) {
		return false;
	}
	if (c->op == GPUCMD_IMAGE && c->segN > 0) { /* copies that are pieces of one command (Gpu_copyJoins), or strips (smaller) */
		for (int k = 0; k < c->segN && c->sw >= surface->width && c->sh >= surface->height; k++) {
			GpuCmd one = Gpu_segCmd(list, c, k);
			if (one.sw >= surface->width && one.sh >= surface->height && covers_surface(list, &one, surface)) {
				return true;
			}
		}
		return false;
	}
	float x = c->fx, y = c->fy, w = c->fw, h = c->fh, dx = c->dx;
	if (c->op == GPUCMD_IMAGE) {
		if (c->field != 0 || !(c->a > 0) || c->b != 0 || c->c != 0 || !(c->d > 0) || c->src == NULL ||
			!(c->blend == GPUBLEND_REPLACE || (c->blend == GPUBLEND_NORMAL && !c->src->transparent && c->tint[3] == 1))) {
			return false;
		}
		x = c->sx * c->a + c->tx, y = c->sy * c->d + c->ty, w = c->sw * c->a, h = c->sh * c->d;
	} else if (c->op != GPUCMD_FILL) { /* (a fill of a surface replaces its pixels, also with a translucent colour) */
		return false;
	}
	return fmaxf(x, x + dx) <= 0 && y <= 0 && fminf(x, x + dx) + w >= surface->width && y + h >= surface->height;
}

/* A helper bitmap can be copied in full after every stamp on it. Each copy forces a GPU
   target switch before the source can change again. If the destination is never read between
   identical full replacements, only the last one is visible. Limit the search to nearby draws. */
static bool full_copy(const GpuCmd *c)
{
	return c->op == GPUCMD_IMAGE && c->blend == GPUBLEND_REPLACE && c->target && c->src &&
		c->src->gpuSurface && c->src != c->target && !c->target->gpuView && !c->right && !c->clipped &&
		!c->segN && !c->dx && c->sx >= 0 && c->sy >= 0 && c->sx + c->sw <= c->src->width &&
		c->sy + c->sh <= c->src->height && covers_surface(&Gpu_list, c, c->target);
}

void Gpu_pruneCopies(void)
{
	if (Gpu_list.filterAt >= 0) {
		return; /* the filter refers to a command index */
	}
	int keep = 0;
	GpuCmd *cmds = Gpu_list.cmds;
	for (int i = 0; i < Gpu_list.count; i++) {
		GpuCmd *c = &cmds[i];
		bool skip = false;
		if (full_copy(c)) {
			for (int j = i + 1; j < Gpu_list.count && j - i <= 32; j++) {
				const GpuCmd *next = &cmds[j];
				if (next->src == c->target || next->right == c->target || next->view == c->target) {
					break;
				}
				if (next->target == c->target) {
					skip = next->src == c->src && full_copy(next);
					break;
				}
			}
		}
		if (!skip) {
			if (keep != i) {
				cmds[keep] = *c;
			}
			keep++;
		}
	}
	if (keep < Gpu_list.count) {
		memset(cmds + keep, 0, sizeof *cmds * (size_t)(Gpu_list.count - keep));
		ink_fold();
		Gpu_list.count = keep;
		ink_listCut(keep);
		tail.at = -1;
	}
}

/* FILLS NOBODY SEES. A game clears its canvas, the stage is filled with its colour, and the next draw covers all of it:
   the fill costs the GPU as much as a picture of that size, for each eye (Kingdom on a New 3DS, 2026-12-16: 20 to 22 ms
   of drawing a frame with 3D on, a fifth of the pixels were such grounds). */

/* is every pixel of bd opaque before command `upto` of this frame? Seen from this frame's commands alone: an opaque fill
   or picture over all of it, and after it only draws that leave an opaque pixel opaque */
static bool paints_all(const GpuList *list, int i, int w, int h, int depth);
static bool opaque_before(const GpuList *list, const BitmapData *bd, int upto, int depth)
{
	if (!bd->transparent) {
		return true;
	}
	if (!bd->gpuSurface) {
		return false;
	}
	bool opaque = false;
	for (int i = 0; i < upto; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (c->target != bd) {
			continue;
		}
		if (c->op == GPUCMD_FILL) {
			if (c->color >> 24 != 0xFF) {
				opaque = false;
			} else {
				opaque = opaque || covers_surface(list, c, bd);
			}
		} else if (c->op == GPUCMD_MATRIX) {
			const Number *m = list->matrices[c->color] + 15; /* the row that makes the new alpha */
			opaque = opaque && m[0] == 0 && m[1] == 0 && m[2] == 0 && m[3] == 1 && m[4] == 0;
		} else if (c->op == GPUCMD_IMAGE) {
			if (c->blend == GPUBLEND_ALPHA || c->blend == GPUBLEND_ERASE ||
				(c->blend == GPUBLEND_REPLACE && (c->src == NULL || c->src->transparent || c->right != NULL))) {
				opaque = false;
			}
			opaque = opaque || (depth > 0 && paints_all(list, i, bd->width, bd->height, depth - 1));
		} else {
			opaque = false;
		}
	}
	return opaque;
}

/* command i paints all of a w x h picture with opaque pixels, for both eyes. depth: how many pictures made in this frame
   are looked through */
static bool paints_all(const GpuList *list, int i, int w, int h, int depth)
{
	const GpuCmd *c = &list->cmds[i];
	if (c->dx != 0 || c->clipped || c->segN > 0 || c->right != NULL || (c->field != 0 && c->op == GPUCMD_IMAGE)) {
		return false;
	}
	if (c->op == GPUCMD_FILL) {
		return c->color >> 24 == 0xFF && c->fx <= 0 && c->fy <= 0 && c->fx + c->fw >= w && c->fy + c->fh >= h;
	}
	if (c->op != GPUCMD_IMAGE || c->src == NULL || c->src->gpuView || c->smooth || c->deferred || c->tint[3] != 1 ||
		(c->blend != GPUBLEND_NORMAL && c->blend != GPUBLEND_REPLACE) || c->b != 0 || c->c != 0 || c->a <= 0 || c->d <= 0) {
		return false; /* (smooth: at its edge a picture mixes with what is beside it) */
	}
	if (c->sx < 0 || c->sy < 0 || c->sx + c->sw > c->src->width || c->sy + c->sh > c->src->height) {
		return false; /* outside the source there is nothing */
	}
	float x = c->a * c->sx + c->tx, y = c->d * c->sy + c->ty;
	return x <= 0 && y <= 0 && x + c->a * c->sw >= w && y + c->d * c->sh >= h && opaque_before(list, c->src, i, depth);
}

static bool same_place(const GpuCmd *c, const BitmapData *target, const BitmapData *view)
{
	return c->target == target && (target != NULL || c->view == view);
}

bool Gpu_matrixScale(const Number *m, bool transparent, float k[4], bool *whole)
{
	/* (an alpha made of the colours, an offset or more than 1: not done on the console) */
	double alpha = transparent && m[15] == 0 && m[16] == 0 && m[17] == 0 && m[19] == 0 && m[18] >= 0 && m[18] < 1 ? m[18] : 1;
	*whole = true;
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 5; c++) {
			double v = m[r * 5 + c];
			*whole = *whole && (c == r ? v >= 0 && v <= 1 : v == 0);
		}
	}
	bool any = alpha != 1;
	for (int r = 0; r < 3; r++) {
		k[r] = (float)(*whole ? m[r * 6] * alpha : alpha);
		any = any || k[r] != 1;
	}
	k[3] = (float)alpha;
	return any;
}

bool Gpu_matrixPlan(const Number *m, GpuMatrixPlan *p)
{
	double w[3] = {0, 0, 0}, at[3][3];
	memset(p, 0, sizeof *p);
	for (int r = 0; r < 3; r++) {
		for (int k = 0; k < 3; k++) {
			at[r][k] = m[r * 5 + k];
		}
	}
	/* the weights, up to their size: row r beside its own colour is grey[r] * weight. From the row with the largest
	   entries two of them, the third from another row */
	int best = 0;
	double most = 0;
	for (int r = 0; r < 3; r++) {
		double size = fabs(at[r][(r + 1) % 3]) + fabs(at[r][(r + 2) % 3]);
		if (size > most) {
			most = size, best = r;
		}
	}
	const double tiny = 1.0 / 1024;
	if (most > tiny) {
		int a = (best + 1) % 3, b = (best + 2) % 3;
		w[a] = at[best][a], w[b] = at[best][b];
		/* weight[best] : weight[b] is what row a has, weight[best] : weight[a] what row b has */
		if (fabs(at[a][b]) >= fabs(at[b][a]) && fabs(at[a][b]) > tiny) {
			w[best] = at[a][best] / at[a][b] * w[b];
		} else if (fabs(at[b][a]) > tiny) {
			w[best] = at[b][best] / at[b][a] * w[a];
		}
		double sum = w[0] + w[1] + w[2];
		if (fabs(sum) < tiny) {
			return false;
		}
		for (int k = 0; k < 3; k++) {
			w[k] /= sum;
			if (w[k] < -tiny || w[k] > 1 + tiny) {
				return false; /* a weight below 0: the grey could pass 0..1 */
			}
		}
	}
	double top = 0;
	int plus = 0, minus = 0;
	for (int r = 0; r < 3; r++) {
		int a = (r + 1) % 3, b = (r + 2) % 3, k = w[a] >= w[b] ? a : b;
		double grey = w[k] > tiny ? at[r][k] / w[k] : 0, own = at[r][r] - grey * w[r], bias = m[r * 5 + 3] + m[r * 5 + 4] / 255.0;
		if (fabs(at[r][a] - grey * w[a]) > tiny || fabs(at[r][b] - grey * w[b]) > tiny || own < -tiny) {
			return false;
		}
		plus += grey > tiny, minus += grey < -tiny;
		p->own[r] = (float)(own > 0 ? own : 0), p->grey[r] = (float)grey, p->weight[r] = (float)(w[r] > 0 ? w[r] : 0), p->bias[r] = (float)bias;
		top = fmax(top, fmax(p->own[r] + fmax(grey, 0), fmax(fabs(grey), fabs(bias))));
	}
	if ((plus > 0 && minus > 0) || top > 4) {
		return false;
	}
	p->greyMinus = minus > 0;
	p->scale = top <= 1 + tiny ? 1 : top <= 2 ? 2 : 4;
	return true;
}

bool Gpu_sourceBox(const GpuCmd *c, float dx, float ox, float oy, float scale, float x0, float y0, float x1, float y1, float box[4])
{
	float sx0 = c->sx, sy0 = c->sy, sx1 = c->sx + c->sw, sy1 = c->sy + c->sh;
	float det = c->a * c->d - c->b * c->c;
	if (!(sx1 > sx0) || !(sy1 > sy0) || !(x1 > x0) || !(y1 > y0)) {
		return false;
	}
	if (fabsf(det) > 1e-9f && scale > 0) { /* (else: a line or nothing of it is drawn; all of it is taken) */
		float u0 = INFINITY, v0 = INFINITY, u1 = -INFINITY, v1 = -INFINITY;
		for (int i = 0; i < 4; i++) { /* the box's corners, a pixel further out, in the picture */
			float x = ((i & 1 ? x1 + 1 : x0 - 1) - ox) / scale - c->tx - dx, y = ((i & 2 ? y1 + 1 : y0 - 1) - oy) / scale - c->ty;
			float u = (c->d * x - c->c * y) / det, v = (c->a * y - c->b * x) / det;
			u0 = fminf(u0, u), v0 = fminf(v0, v), u1 = fmaxf(u1, u), v1 = fmaxf(v1, v);
		}
		sx0 = fmaxf(sx0, floorf(u0) - 1), sy0 = fmaxf(sy0, floorf(v0) - 1);
		sx1 = fminf(sx1, ceilf(u1) + 1), sy1 = fminf(sy1, ceilf(v1) + 1);
		if (!(sx1 > sx0) || !(sy1 > sy0)) {
			return false;
		}
	}
	box[0] = sx0, box[1] = sy0, box[2] = sx1, box[3] = sy1;
	return true;
}

#define FILL_DEPTH 3
void Gpu_pruneFills(void)
{
	if (Gpu_list.filterAt >= 0) {
		return; /* the filter refers to a command index */
	}
	/* (the commands move up as the loop goes: before i, the last ones stand there twice. opaque_before may read them twice:
	   the same commands again leave it at the same answer) */
	int keep = 0;
	GpuCmd *cmds = Gpu_list.cmds;
	for (int i = 0; i < Gpu_list.count; i++) {
		const GpuCmd *c = &cmds[i];
		const BitmapData *on = c->target != NULL ? c->target : c->view != NULL ? c->view : Gpu_screen;
		bool skip = false;
		if (c->op == GPUCMD_FILL && on != NULL && paints_all(&Gpu_list, i, on->width, on->height, 0)) {
			for (int j = i + 1; j < Gpu_list.count; j++) {
				const GpuCmd *next = &cmds[j];
				if (same_place(next, c->target, c->view)) {
					skip = paints_all(&Gpu_list, j, on->width, on->height, FILL_DEPTH);
					break;
				}
				if (next->src == on || next->right == on || (c->target == NULL && next->src == NULL && next->op != GPUCMD_FILL)) {
					break; /* (a reflection or a filter reads the picture made so far) */
				}
			}
		}
		if (!skip) {
			if (keep != i) {
				cmds[keep] = *c;
			}
			keep++;
		}
	}
	if (keep < Gpu_list.count) {
		memset(cmds + keep, 0, sizeof *cmds * (size_t)(Gpu_list.count - keep));
		ink_fold();
		Gpu_list.count = keep;
		ink_listCut(keep);
		tail.at = -1;
	}
}

bool Gpu_coversAll(const GpuList *list, const BitmapData *view)
{
	const BitmapData *on = view != NULL ? view : Gpu_screen;
	for (int i = 0; i < list->count && on != NULL; i++) {
		if (same_place(&list->cmds[i], NULL, view)) {
			return paints_all(list, i, on->width, on->height, FILL_DEPTH);
		}
	}
	return false;
}

static struct SceneKept {
	GpuCmd c;
	uint32_t serial, gen; /* the picture and its pixels (the collector may give its memory to another one) */
} *sceneKept;
static int sceneCount = -1, sceneCap, sceneShift; /* count -1: not known */

void Gpu_sceneForget(void)
{
	sceneCount = -1;
}

bool Gpu_sceneAgain(const GpuList *list, const BitmapData *bottom)
{
	bool plain = list->matrixCount == 0, again = sceneCount >= 0 && sceneShift == Stereo_maxShift;
	int n = 0;
	for (int i = 0; i < list->count && plain; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (c->target != NULL) {
			again = false; /* a surface is painted: this scene is drawn, and remembered for the next frame */
			continue;
		}
		if (bottom != NULL && c->view == bottom) {
			continue;
		}
		/* (a shape's or strips' place in this frame's list says nothing: such a scene is drawn again) */
		plain = (c->op == GPUCMD_FILL || (c->op == GPUCMD_IMAGE && c->src != NULL)) && c->right == NULL &&
			c->field == 0 && c->segN == 0 && !c->deferred;
		n++;
	}
	if (!plain) {
		sceneCount = -1;
		return false;
	}
	if (n > sceneCap) {
		struct SceneKept *more = realloc(sceneKept, sizeof *more * (size_t)(n + 64));
		if (more == NULL) {
			sceneCount = -1;
			return false;
		}
		sceneKept = more, sceneCap = n + 64;
	}
	again = again && n == sceneCount;
	n = 0;
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (c->target != NULL || (bottom != NULL && c->view == bottom)) {
			continue;
		}
		struct SceneKept *k = &sceneKept[n++];
		uint32_t serial = c->src != NULL ? c->src->serial : 0, gen = c->src != NULL ? c->src->gen : 0;
		again = again && k->serial == serial && k->gen == gen && memcmp(&k->c, c, sizeof *c) == 0;
		if (!again) {
			k->c = *c, k->serial = serial, k->gen = gen;
		}
	}
	sceneCount = n, sceneShift = Stereo_maxShift;
	return again;
}

/* does the right eye see another picture of this surface? Something in it is shifted, and it is painted anew in this
   frame: one of its commands covers all of it (the first one had to, and to be an opaque fill: Fear Less! clears its
   canvas through a helper bitmap, and had no depth: 2026-12-03). Or it shows such a surface itself: a game may draw into a
   small canvas and copy that, larger, into the one on the stage (Naya's Quest, 2026-12-17; @stereo_chain). The
   platform's player and the PC's ask this */
enum { SHIFTED = 2048, SHIFTED_CHAIN = 3 }; /* surfaces a frame (a power of two, half of them used); surfaces in surfaces */
typedef struct {
	const BitmapData *surface;
	bool covered, own, yes, next;
	bool read, reused, view;
} ShiftedSurface;
/* the answers for all surfaces of a list, found together: each used to read the whole list, and Super Mario 63's file menu
   (2000 commands, 350 surfaces) took 300 ms a frame with 3D (Azahar, 2026-12-22) */
static ShiftedSurface shiftedOf[SHIFTED];
static int shiftedCount;
static bool shiftedReused;

static ShiftedSurface *shifted_entry(const BitmapData *surface, bool make)
{
	uint32_t at = (uint32_t)(((uintptr_t)surface >> 4) * 2654435761u) >> 16;
	for (;; at++) {
		ShiftedSurface *s = &shiftedOf[at % SHIFTED];
		if (s->surface == surface) {
			return s;
		}
		if (s->surface == NULL) {
			if (!make || shiftedCount >= SHIFTED / 2) {
				return NULL;
			}
			shiftedCount++;
			s->surface = surface;
			return s;
		}
	}
}

static void shifted_find(const GpuList *list)
{
	AS3_SKIP_ROOT_ONCE(shiftedOf); /* (compared only: the list keeps the surfaces) */
	memset(shiftedOf, 0, sizeof shiftedOf);
	shiftedCount = 0;
	shiftedReused = false;
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (c->src != NULL && c->src->gpuSurface && c->src != c->target) {
			ShiftedSurface *from = shifted_entry(c->src, false);
			if (from != NULL) {
				from->read = true;
			}
		}
		ShiftedSurface *s = c->target != NULL ? shifted_entry(c->target, true) : NULL;
		if (s != NULL) {
			s->reused = s->reused || s->read;
			s->view = s->view || (c->src != NULL && c->src->gpuView);
			s->covered = s->covered || c->target->gpuScratch || covers_surface(list, c, c->target);
			s->own = s->own || c->dx != 0 || c->right != NULL || c->field != 0 || (c->op == GPUCMD_TRI && (c->fx != 0 || c->fy != 0 || c->fw != 0));
		}
	}
	bool any = false;
	for (int k = 0; k < SHIFTED; k++) {
		shiftedOf[k].yes = shiftedOf[k].next = shiftedOf[k].covered && shiftedOf[k].own;
		shiftedOf[k].reused = shiftedOf[k].reused && shiftedOf[k].covered; /* (one that is not cleared would get its draws twice) */
		shiftedReused = shiftedReused || shiftedOf[k].reused;
		any = any || shiftedOf[k].yes;
	}
	for (int depth = 0; depth < SHIFTED_CHAIN && any; depth++) {
		any = false;
		for (int i = 0; i < list->count; i++) {
			const GpuCmd *c = &list->cmds[i];
			if (c->target == NULL || c->src == NULL || !c->src->gpuSurface || c->src == c->target) {
				continue;
			}
			const ShiftedSurface *from = shifted_entry(c->src, false);
			ShiftedSurface *s = from != NULL && from->yes ? shifted_entry(c->target, false) : NULL;
			if (s != NULL && s->covered && !s->next) {
				s->next = any = true;
			}
		}
		for (int k = 0; k < SHIFTED; k++) {
			shiftedOf[k].yes = shiftedOf[k].next;
		}
	}
}

static void shifted_ready(const GpuList *list)
{
	static const GpuList *of;
	static const GpuCmd *cmds;
	static int count = -1;
	static uint32_t frame;
	if (list != of || list->cmds != cmds || list->count != count || Gpu_frameNo != frame) {
		of = list, cmds = list->cmds, count = list->count, frame = Gpu_frameNo;
		shifted_find(list);
	}
}

bool Gpu_surfaceShifted(const GpuList *list, const BitmapData *surface)
{
	shifted_ready(list);
	const ShiftedSurface *s = shifted_entry(surface, false);
	return s != NULL && s->yes;
}

bool Gpu_surfaceReplayed(const GpuList *list, const BitmapData *surface, bool eye)
{
	shifted_ready(list);
	const ShiftedSurface *s = shifted_entry(surface, false);
	return s != NULL && (s->reused || (eye && (s->yes || s->view)));
}

bool Gpu_anyReused(const GpuList *list)
{
	shifted_ready(list);
	return shiftedReused;
}

/* play_into: the surface composed last (Gpu_playSoftware forgets it: its place in the list says nothing about another
   frame's list; the right eye of the PC's pictures stood still for hundreds of frames) */
static const BitmapData *composed;
static BitmapData *composedImage;
static int composedAt = -1;
static bool composedRight;

static const BitmapData *reference_scene;
static const BitmapData *reference_view; /* play_into: only the commands of this camera buffer */

static BitmapData *surface_image(const GpuList *list, int upto, const BitmapData *surface, bool rightEye)
{
	/* compose a gpuSurface from its recorded commands (CPU reference) */
	BitmapData *img = BitmapData_new(surface->width, surface->height, surface->transparent, 0);
	BitmapData *copy = (BitmapData *)reference_scene; /* REFLECT inside a surface reads the scene */
	play_into(list, 0, upto, img, surface, rightEye, &copy); /* the right eye: with each draw's shift (stereo) */
	return img;
}

static void play_into(const GpuList *list, int from, int upto, BitmapData *dst, const BitmapData *target, bool rightEye, BitmapData **copy)
{
	BITMAP_PIXELS(dst);
	for (int i = from; i < upto; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (c->target != target) {
			continue;
		}
		if (target == NULL && c->view != reference_view) {
			continue;
		}
		float dx = rightEye ? c->dx : 0;
		GpuCmd own, cut;
		c = clip_for(c, rightEye, &cut);
		if (rightEye && c->right != NULL) {
			own = Gpu_rightCmd(c);
			c = &own;
		}
		if (c->op == GPUCMD_MOSAIC) {
			Gpu_mosaicPixels(dst, (int)c->color);
			continue;
		}
		if (c->op == GPUCMD_MATRIX) {
			Rectangle r = Rectangle_new(c->fx + dx, c->fy, c->fw, c->fh);
			BitmapData_applyColorMatrixFilter(dst, dst, r, Point_new(r.x, r.y), list->matrices[c->color]);
			continue;
		}
		if (c->op == GPUCMD_FILL && target == NULL && (c->color >> 24) != 0xFF) {
			/* a translucent fill of the picture (FlxCamera.fill with BlendAlpha): blended, as the GPU does */
			int32_t x0 = (int32_t)as3_floor(c->fx + dx), y0 = (int32_t)as3_floor(c->fy);
			int32_t x1 = (int32_t)as3_floor(c->fx + dx + c->fw), y1 = (int32_t)as3_floor(c->fy + c->fh);
			x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
			x1 = x1 > dst->width ? dst->width : x1, y1 = y1 > dst->height ? dst->height : y1;
			BITMAP_OWN(dst); /* flash.h views */
			for (int32_t y = y0; y < y1; y++)
				for (int32_t x = x0; x < x1; x++)
					dst->pixels[y * dst->width + x] = BitmapData_blendOver(c->color, dst->pixels[y * dst->width + x], dst->transparent);
			dst->gen++;
			dst->solid = false;
			continue;
		}
		if (c->op == GPUCMD_FILL) {
			BitmapData_fillRect(dst, Rectangle_new(c->fx + dx, c->fy, c->fw, c->fh), c->color);
			continue;
		}
		const BitmapData *src = c->src;
		if (c->op == GPUCMD_REFLECT && target != NULL) {
			src = *copy; /* the scene so far */
		} else if (c->op == GPUCMD_REFLECT) {
			if (!c->cont) {
				if (*copy == NULL || (*copy)->width != dst->width || (*copy)->height != dst->height) {
					*copy = BitmapData_new(dst->width, dst->height, true, 0);
				}
				BITMAP_PIXELS(*copy);
				BITMAP_WRITTEN(*copy);
				(*copy)->solid = false;
				memcpy((*copy)->pixels, dst->pixels, sizeof(uint32_t) * (size_t)dst->width * (size_t)dst->height);
			}
			src = *copy;
		} else if (src->gpuSurface && src->gpuAuto && rightEye && !Gpu_surfaceShifted(list, src)) {
			/* the same picture for both eyes: the one the left eye's player keeps (Gpu_playSoftwareView), as on the 3DS.
			   It may be older than this frame: nothing to compose it from */
		} else if (src->gpuSurface) {
			/* compose once per run of draws from the same surface */
			bool fresh = composed != src || composedAt < 0 || i < composedAt || composedRight != rightEye;
			for (int k = composedAt; !fresh && k < i; k++)
				fresh = list->cmds[k].target == src;
			if (fresh) {
				reference_scene = dst;
				composedImage = surface_image(list, i, src, rightEye);
				composed = src;
				composedRight = rightEye;
			}
			composedAt = i;
			src = composedImage;
		}
		if (c->op == GPUCMD_TRI) {
			if (rightEye) {
				own = Gpu_triRight(c), c = &own;
			}
			play_tri(c, dst, src, dx);
			continue;
		}
		if (c->sw <= 0 || c->sh <= 0) {
			continue;
		}
		if (c->segN > 0) { /* strips: each as a command of its own */
			GpuCmd s;
			for (int k = 0; k < c->segN; k++) {
				for (int i = 0; Gpu_segLevel(list, c, k, i, &s); i++) {
					play_eye(list, &s, dst, src, rightEye, false);
				}
			}
			continue;
		}
		play_eye(list, c, dst, src, rightEye, false);
	}
}

/* one command of the camera-view player: into `dst`, reading `src` */
static void play_one(const GpuList *list, const GpuCmd *c, BitmapData *dst, const BitmapData *src, bool rightEye, bool replace)
{
	float dx = rightEye ? c->dx : 0;
	GpuCmd cut;
	c = clip_for(c, rightEye, &cut);
	BITMAP_PIXELS(dst);
	if (c->op == GPUCMD_MOSAIC) {
		Gpu_mosaicPixels(dst, (int)c->color);
		return;
	}
	if (c->op == GPUCMD_MATRIX) {
		Rectangle r = Rectangle_new(c->fx + dx, c->fy, c->fw, c->fh);
		BitmapData_applyColorMatrixFilter(dst, dst, r, Point_new(r.x, r.y), list->matrices[c->color]);
		return;
	}
	if (c->op == GPUCMD_FILL) {
		if (replace || (c->color >> 24) == 0xFF) {
			BitmapData_fillRect(dst, Rectangle_new(c->fx + dx, c->fy, c->fw, c->fh), c->color);
			return;
		}
		/* a translucent fill of the picture (FlxCamera.fill with BlendAlpha): blended, as the GPU does */
		int32_t x0 = (int32_t)as3_floor(c->fx + dx), y0 = (int32_t)as3_floor(c->fy);
		int32_t x1 = (int32_t)as3_floor(c->fx + dx + c->fw), y1 = (int32_t)as3_floor(c->fy + c->fh);
		x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
		x1 = x1 > dst->width ? dst->width : x1, y1 = y1 > dst->height ? dst->height : y1;
		BITMAP_OWN(dst); /* flash.h views */
		for (int32_t y = y0; y < y1; y++)
			for (int32_t x = x0; x < x1; x++)
				dst->pixels[y * dst->width + x] = BitmapData_blendOver(c->color, dst->pixels[y * dst->width + x], dst->transparent);
		dst->gen++;
		dst->solid = false;
		return;
	}
	if (c->op == GPUCMD_TRI) {
		play_tri(c, dst, src, dx);
		return;
	}
	if (c->op != GPUCMD_IMAGE || src == NULL || c->sw <= 0 || c->sh <= 0) {
		return;
	}
	if (c->segN > 0) { /* strips: each as a command of its own */
		GpuCmd s;
		for (int k = 0; k < c->segN; k++) {
			for (int i = 0; Gpu_segLevel(list, c, k, i, &s); i++) {
				play_eye(list, &s, dst, src, rightEye, true);
			}
		}
		return;
	}
	play_eye(list, c, dst, src, rightEye, true);
}

/* GPUBLEND_PLUS in the reference player (GPU filters' box blur accumulation): every channel adds in
   premultiplied space; the surfaces' CPU pixels are straight alpha, so each destination pixel is converted
   premultiplied -> sum -> straight. Source geometry is the plain scaled rectangle the filter commands record. */
static void play_plus(const GpuCmd *c, BitmapData *dst, const BitmapData *src, float dx)
{
	if (src == NULL || dst == NULL || c->sw <= 0 || c->sh <= 0 || c->a <= 0 || c->d <= 0 || c->b != 0 || c->c != 0) {
		return;
	}
	BITMAP_PIXELS((BitmapData *)src);
	BITMAP_PIXELS(dst);
	BITMAP_OWN(dst);
	uint32_t *dpx = dst->pixels;
	const uint32_t *spx = src->pixels;
	if (dpx == NULL || spx == NULL) {
		return;
	}
	float x0 = c->a * c->sx + c->tx + dx, y0 = c->d * c->sy + c->ty;
	float x1 = x0 + c->a * c->sw, y1 = y0 + c->d * c->sh;
	int ix0 = (int)ceilf(fminf(x0, x1) - 0.5f), ix1 = (int)ceilf(fmaxf(x0, x1) - 0.5f);
	int iy0 = (int)ceilf(fminf(y0, y1) - 0.5f), iy1 = (int)ceilf(fmaxf(y0, y1) - 0.5f);
	ix0 = ix0 < 0 ? 0 : ix0, iy0 = iy0 < 0 ? 0 : iy0;
	ix1 = ix1 > dst->width ? dst->width : ix1, iy1 = iy1 > dst->height ? dst->height : iy1;
	int sxlo = (int)floorf(c->sx), sylo = (int)floorf(c->sy);
	int sxhi = (int)ceilf(c->sx + c->sw) - 1, syhi = (int)ceilf(c->sy + c->sh) - 1;
	sxlo = sxlo < 0 ? 0 : sxlo, sylo = sylo < 0 ? 0 : sylo;
	sxhi = sxhi >= src->width ? src->width - 1 : sxhi, syhi = syhi >= src->height ? src->height - 1 : syhi;
	if (sxlo > sxhi || sylo > syhi) {
		return;
	}
	float kr = c->tint[0] * c->tint[3], kg = c->tint[1] * c->tint[3], kb = c->tint[2] * c->tint[3], ka = c->tint[3];
	for (int y = iy0; y < iy1; y++) {
		int sy = (int)floorf(((float)y + 0.5f - c->ty) / c->d);
		sy = sy < sylo ? sylo : sy > syhi ? syhi : sy;
		const uint32_t *srow = spx + (size_t)sy * (size_t)src->width;
		uint32_t *drow = dpx + (size_t)y * (size_t)dst->width;
		for (int x = ix0; x < ix1; x++) {
			int sx = (int)floorf(((float)x + 0.5f - c->tx - dx) / c->a);
			sx = sx < sxlo ? sxlo : sx > sxhi ? sxhi : sx;
			uint32_t s = srow[sx], d = drow[x];
			float sa = (float)(s >> 24), da = (float)(d >> 24);
			float sr = (float)((s >> 16) & 255) * sa / 255.0f, sg = (float)((s >> 8) & 255) * sa / 255.0f, sb = (float)(s & 255) * sa / 255.0f;
			float dr = (float)((d >> 16) & 255) * da / 255.0f, dg = (float)((d >> 8) & 255) * da / 255.0f, db = (float)(d & 255) * da / 255.0f;
			float na = da + sa * ka, nr = dr + sr * kr, ng = dg + sg * kg, nb = db + sb * kb;
			na = na > 255.0f ? 255.0f : na;
			nr = nr > 255.0f ? 255.0f : nr, ng = ng > 255.0f ? 255.0f : ng, nb = nb > 255.0f ? 255.0f : nb;
			uint32_t oa = (uint32_t)(na + 0.5f);
			uint32_t orr = oa == 0 ? 0 : (uint32_t)(nr * 255.0f / na + 0.5f);
			uint32_t og = oa == 0 ? 0 : (uint32_t)(ng * 255.0f / na + 0.5f);
			uint32_t ob = oa == 0 ? 0 : (uint32_t)(nb * 255.0f / na + 0.5f);
			if (orr > 255) {
				orr = 255;
			}
			if (og > 255) {
				og = 255;
			}
			if (ob > 255) {
				ob = 255;
			}
			drow[x] = (oa << 24) | (orr << 16) | (og << 8) | ob;
		}
	}
	dst->solid = false;
	dst->gen++;
}

/* an IMAGE command without strips into dst, reading src (the end of both players). opaque: an opaque source's
   alpha is set (the camera-view player) */
static void play_image(const GpuCmd *c, BitmapData *dst, const BitmapData *src, float dx, bool opaque)
{
	if (c->sw <= 0 || c->sh <= 0) {
		return;
	}
	if (c->blend == GPUBLEND_PLUS) {
		play_plus(c, dst, src, dx);
		return;
	}
	/* the part from the first whole pixel (copyPixels floors the rectangle), placed there: a stretched strip of a
	   DisplacementMapFilter starts between pixels. The same for whole-pixel rectangles (every other command) */
	Number fsx = as3_floor(c->sx), fsy = as3_floor(c->sy);
	int32_t pw = (int32_t)ceil(c->sx + c->sw - fsx), ph = (int32_t)ceil(c->sy + c->sh - fsy);
	bool fullSrc = fsx == 0 && fsy == 0 && pw == src->width && ph == src->height;
	bool ctIdentity = c->tint[0] == 1 && c->tint[1] == 1 && c->tint[2] == 1 && c->tint[3] == 1 && c->off[0] == 0 && c->off[1] == 0 && c->off[2] == 0 && c->off[3] == 0;
	bool needPart = !fullSrc || (opaque && !src->transparent) || (c->blend == GPUBLEND_REPLACE && !ctIdentity);
	BitmapData *part = NULL;
	const BitmapData *drawSrc = src;
	if (needPart) {
		part = BitmapData_new(pw, ph, true, 0);
		BitmapData_copyPixels(part, src, Rectangle_new(fsx, fsy, pw, ph), Point_new(0, 0), false);
		drawSrc = part;
	}
	if (opaque && !src->transparent && part != NULL) { /* an opaque source (a camera picture) has no alpha to copy */
		if (part->solid) {
			part->solidColor |= 0xFF000000u;
		} else {
			BITMAP_PIXELS(part);
			for (int32_t i = 0; i < part->width * part->height; i++) {
				part->pixels[i] |= 0xFF000000u;
			}
		}
	}
	Matrix m = {c->a, c->b, c->c, c->d, c->a * fsx + c->c * fsy + c->tx + dx, c->b * fsx + c->d * fsy + c->ty};
	ColorTransform ct = ColorTransform_new(c->tint[0], c->tint[1], c->tint[2], c->tint[3], c->off[0], c->off[1], c->off[2], c->off[3]);
	/* a stretched piece is clipped to its place (its whole pixels reach past it); a turned one has no upright place: that
	   box cut FlxBloom's spinning squares and FlxTeroids' shots out of the PC's pictures (2026-12-03) */
	bool upright = c->b == 0 && c->c == 0;
	Number x0 = c->a * c->sx + c->c * c->sy + c->tx + dx, y0 = c->b * c->sx + c->d * c->sy + c->ty;
	/* both edges rounded, not an edge and the size: two strips that meet left a column empty between them. A pixel whose
	   centre is right on the edge belongs to the piece that begins there, as the draw below and the GPU have it: rounded up
	   to the one before it, nobody drew it (strips of 3 rows at 1.5x: a black row in every 9, 2026-12-04) */
	/* the multiplies in Number: the fields are float, and a float result was only then widened (CodeQL, 2026-12-07) */
	Number xw = (Number)c->a * c->sw, yh = (Number)c->d * c->sh;
	Number cx0 = ceil(fmin(x0, x0 + xw) - 0.5), cy0 = ceil(fmin(y0, y0 + yh) - 0.5);
	Rectangle clipTo = Rectangle_new(cx0, cy0, ceil(fmax(x0, x0 + xw) - 0.5) - cx0, ceil(fmax(y0, y0 + yh) - 0.5) - cy0);
	/* not a plain copy: starts between pixels, or scaled (a strip of a DisplacementMapFilter stretched between
	   the moves at its ends: copied 1:1, its own move only, the PC pictures showed the steps the GPU has not) */
	bool stretched = c->sx != fsx || c->sy != fsy || c->sw != as3_floor(c->sw) || c->a != 1 || c->b != 0 || c->c != 0 || c->d != 1;
	Rectangle clipUse = clipTo;
	bool clipOn = stretched && upright;
	if (c->clipped) {
		/* the draw's own clip rectangle (a turned matrix): exactly it, as the CPU draw takes it */
		clipUse = Rectangle_new(c->clipX, c->clipY, c->clipW, c->clipH);
		clipOn = true;
	}
	if (clipOn && (clipUse.width <= 0 || clipUse.height <= 0)) {
		if (part != NULL) {
			BitmapData_dispose(part);
		}
		return;
	}
	if (c->blend == GPUBLEND_REPLACE && !stretched && !clipOn) {
		if (part != NULL) {
			replace_tint(part, c);
		}
		BitmapData_copyPixels(dst, drawSrc, Rectangle_new(0, 0, drawSrc->width, drawSrc->height), Point_new(m.tx, m.ty), false);
	} else if (c->blend == GPUBLEND_REPLACE) {
		if (part != NULL) {
			replace_tint(part, c);
		}
		BitmapData_drawReplacePixels(dst, (BitmapData *)drawSrc, &m, NULL, clipOn ? &clipUse : NULL, c->smooth); /* tint already applied */
	} else {
		BitmapData_draw(dst, (BitmapData *)drawSrc, &m, ctIdentity ? NULL : &ct, Gpu_blendName(c->blend), clipOn ? &clipUse : NULL, c->smooth);
	}
	if (part != NULL) {
		BitmapData_dispose(part);
	}
}

/* THE KEPT TINTS BEFORE A LIST IS PLAYED ON THE CPU. A command holds its picture's kept tint already, and the drawing that
   plays it settled the picture as well: every such draw had its tint twice on the PC (a tint of 0.8 was 0.64: the PC's pictures of
   Anodyne's darkness, 2026-12-25, @draw_orders). Settled first, a command draws the settled pixels without it, or the pixels
   as they were with it. The console draws textures and has nothing to settle */
static void settle_sources(const GpuList *list)
{
	const bool was = Gpu_recording;
	Gpu_recording = list == &Gpu_list; /* (a command recorded before the tint gets the pixels as they were: Gpu_sourceWritten) */
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (c->src != NULL && c->src->ctPending && !c->src->gpuSurface && !c->src->gpuView) {
			BitmapData_settleNow((BitmapData *)c->src);
		}
	}
	Gpu_recording = was;
}

#ifndef __3DS__
/* THE PC HAS NO TEXTURES, so a writer that tells too small a part of what it changed (flash.h BitmapData_changedIn) was right here and
   wrong on the console: Anodyne showed the floor of the room before in every room (platform/common/relief.c told one pixel of a
   whole room, Azahar, 2026-12-25). What a texture would hold is kept for the pictures a list draws, and compared */
#define SHOWN_KEPT 128
#define SHOWN_LEAST 1024 /* pixels */
static void texture_told(const BitmapData *bd)
{
	static struct { uint32_t serial, gen; int32_t w, h; uint32_t *px; } kept[SHOWN_KEPT];
	if (bd == NULL || bd->pixels == NULL || bd->gpuSurface || bd->gpuView || bd->serial == 0 || (int64_t)bd->width * bd->height < SHOWN_LEAST) {
		return;
	}
	const size_t row = (size_t)bd->width * sizeof(uint32_t);
	const uint32_t at = bd->serial % SHOWN_KEPT;
	const bool same = kept[at].px != NULL && kept[at].serial == bd->serial && kept[at].w == bd->width && kept[at].h == bd->height;
	if (same && kept[at].gen == bd->gen) {
		return;
	}
	int32_t box[4];
	if (same && BitmapData_changedSince(bd, kept[at].gen, box)) {
		for (int32_t y = 0; y < bd->height; y++) {
			for (int32_t x = 0; x < bd->width; x++) {
				const size_t i = (size_t)y * (size_t)bd->width + (size_t)x;
				if ((x < box[0] || x >= box[2] || y < box[1] || y >= box[3]) && bd->pixels[i] != kept[at].px[i]) {
					as3_report("a picture of %dx%d changed at %d,%d, but its writer told %d,%d to %d,%d only: its texture would stay old (flash.h BitmapData_changedIn)",
						(int)bd->width, (int)bd->height, (int)x, (int)y, (int)box[0], (int)box[1], (int)box[2], (int)box[3]);
#ifdef FLASH_BITMAP_CHECK
					abort();
#endif
					x = bd->width, y = bd->height;
				}
			}
		}
	}
	if (!same) {
		free(kept[at].px);
		kept[at].px = malloc(row * (size_t)bd->height);
		if (kept[at].px == NULL) {
			return;
		}
	}
	memcpy(kept[at].px, bd->pixels, row * (size_t)bd->height);
	kept[at].serial = bd->serial, kept[at].gen = bd->gen, kept[at].w = bd->width, kept[at].h = bd->height;
	BitmapData_boxSeen((BitmapData *)bd);
}
#endif

void Gpu_playSoftwareView(const GpuList *list, BitmapData *dst, const BitmapData *view, bool rightEye, bool surfaces)
{
	bool was = Gpu_recording;
	Gpu_recording = false;
	settle_sources(list);
#ifndef __3DS__
	for (int i = 0; i < list->count; i++) {
		texture_told(list->cmds[i].src);
	}
#endif
	Flash_workPlayer(true);
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		GpuCmd own;
		if (rightEye && c->right != NULL && c->target == NULL) {
			own = Gpu_rightCmd(c);
			c = &own;
		}
		/* a camera picture as the source: the picture being built (for the right eye, its twin) */
		const BitmapData *src = c->src;
		if (src != NULL && src->gpuView) {
			src = src == view ? dst : (rightEye && src->stereoTwin != NULL ? src->stereoTwin : src);
		}
		if (c->target != NULL) {
			if (surfaces) {
				play_one(list, c, c->target, src, false, true);
			}
			continue;
		}
		if (c->view != view || dst == NULL) { /* (NULL: only the surfaces, play_now) */
			continue;
		}
		if (c->lowerOnly && view == NULL) {
			continue;
		}
		play_one(list, c, dst, src, rightEye, false);
	}
	Flash_workPlayer(false);
	Gpu_recording = was;
}

void Gpu_playSoftware(const GpuList *list, BitmapData *dst, bool rightEye)
{
	bool was = Gpu_recording;
	Gpu_recording = false;
	settle_sources(list);
	composed = composedImage = NULL;
	composedAt = -1;
	BitmapData *copy = NULL;
	play_into(list, 0, list->count, dst, NULL, rightEye, &copy);
	Gpu_recording = was;
}

void Gpu_playSoftwareFiltered(const GpuList *list, BitmapData *dst, bool rightEye, void (*filter)(BitmapData *dst))
{
	bool was = Gpu_recording;
	Gpu_recording = false;
	settle_sources(list);
	BitmapData *copy = NULL;
	int at = list->filterAt >= 0 && list->filterAt <= list->count ? list->filterAt : list->count;
	play_into(list, 0, at, dst, NULL, rightEye, &copy);
	if (filter != NULL && list->filterAt >= 0) {
		filter(dst);
	}
	play_into(list, at, list->count, dst, NULL, rightEye, &copy);
	Gpu_recording = was;
}

bool Gpu_skipDisplacement(const BitmapData *self, const BitmapData *map, Point mapPoint, uint32_t componentX,
	uint32_t componentY, Number scaleX, Number scaleY)
{
	/* Water ripples its own bitmap after drawing the camera buffer into it.
	   On the GPU path the reflection is drawn from the scene, so the filter
	   is captured and applied to the reflection strips; the bitmap itself is
	   still displaced on the CPU (torch reflections etc. ripple as before).
	   ADAPTATION: of the filter's modes the strips take "color" (Gpu_rippleOutside) and "ignore" is not
	   known: a place moved outside the surface is transparent there, also in "wrap" and "clamp" (the CPU
	   filter has those since code scan KS-56). */
	BITMAP_PIXELS(map); /* read when the strips are drawn (flash.h: made when first used) */
	if (Gpu_recording && self != NULL && self->gpuSurface) {
		SurfaceRipple *r = ripple_of(self, true);
		if (r) {
			r->map = map, r->mapPoint = mapPoint, r->cx = componentX, r->cy = componentY;
			r->scaleX = scaleX, r->scaleY = scaleY, r->valid = true;
			r->outside = 0; /* (mode "color" sets it: Gpu_rippleOutside) */
			/* the strips read the map's columns at their ends (x - mapPoint.x, x a multiple of Gpu_waterSeg):
			   perlinNoise computes every (Gpu_waterSeg / 2)-th column from 0 only (filters.c), which holds them when
			   mapPoint.x is a multiple of that; else every column */
			int32_t half = Gpu_waterSeg / 2 > 0 ? Gpu_waterSeg / 2 : 1;
			if (map != NULL) {
				((BitmapData *)map)->gpuSparse = mapPoint.x == as3_floor(mapPoint.x) && ((int32_t)mapPoint.x % half) == 0 ? 0 : -1;
			}
			return true; /* applied by the GPU when the surface is drawn */
		}
	}
	if (Gpu_recording && self != NULL && self == pending.target) {
		pending.map = map;
		pending.mapPoint = mapPoint;
		pending.cx = componentX;
		pending.cy = componentY;
		pending.scaleX = scaleX;
		pending.scaleY = scaleY;
	}
	return false;
}

BitmapData *Gpu_debugSurface(const BitmapData *surface)
{
	bool was = Gpu_recording;
	Gpu_recording = false;
	BitmapData *b = surface_image(&Gpu_list, Gpu_list.count, surface, false);
	Gpu_recording = was;
	return b;
}

int32_t NativePicture_gen(const BitmapData *bd)
{
	return bd != NULL ? (int32_t)bd->gen : 0;
}

int32_t NativePicture_serial(const BitmapData *bd)
{
	return bd != NULL ? (int32_t)bd->serial : 0;
}

bool NativePicture_recorded(const BitmapData *bd)
{
	return Gpu_recording && bd != NULL && bd != Gpu_screen && (bd->gpuSurface || bd->gpuView);
}

/* RECTANGULAR MASKS. What a mask cuts is drawn into a layer, the mask into another, and their product is shown: two
   surfaces for each masked object, and on the CPU where video memory has no room for them. Every day the same dream has all
   it shows under masks as large as its room: 420 to 470 ms a frame in Azahar (2026-12-22). Its masks, and many games', are
   upright rectangles, and the GPU cuts to those by itself: the commands recorded in between get the rectangle.
   ADAPTATION: the edge is a whole pixel of the screen, where Flash mixes one that is covered in part. */

bool NativePicture_clipBegin(BitmapData *bd, double x, double y, double w, double h)
{
	if (!Gpu_maskLayers || clipDepth == CLIPS || !Gpu_recording || bd == NULL || !active(bd) || Gpu_list.filterAt >= 0) {
		return false;
	}
	set_target(bd);
	clips[clipDepth].target = current_target, clips[clipDepth].view = current_view;
	clips[clipDepth].x = (float)x, clips[clipDepth].y = (float)y, clips[clipDepth].w = (float)w, clips[clipDepth].h = (float)h;
	clips[clipDepth].first = Gpu_list.count;
	clips[clipDepth].dx = (int16_t)shift_of(current_target);
	clipDepth++;
	tail.at = -1; /* no command from outside goes on inside */
	return true;
}

/* nothing of the command is inside the clip, for either eye (only where that is easy to say) */
static bool clip_misses(const GpuCmd *c)
{
	if (c->segN > 0 || c->field != 0 || c->right != NULL) {
		return false;
	}
	float x0, y0, x1, y1;
	if (c->op == GPUCMD_IMAGE) {
		float cx = c->a * (c->sx + c->sw / 2) + c->c * (c->sy + c->sh / 2) + c->tx, cy = c->b * (c->sx + c->sw / 2) + c->d * (c->sy + c->sh / 2) + c->ty;
		float rx = (fabsf(c->a) * c->sw + fabsf(c->c) * c->sh) / 2, ry = (fabsf(c->b) * c->sw + fabsf(c->d) * c->sh) / 2;
		x0 = cx - rx, x1 = cx + rx, y0 = cy - ry, y1 = cy + ry;
	} else if (c->op == GPUCMD_FILL) {
		x0 = c->fx, y0 = c->fy, x1 = x0 + c->fw, y1 = y0 + c->fh;
	} else {
		return false;
	}
	float dx = (float)(c->dx - c->clipDx);
	return fmaxf(x1, x1 + dx) < c->clipX - 1 || fminf(x0, x0 + dx) > c->clipX + c->clipW + 1 || y1 < c->clipY - 1 || y0 > c->clipY + c->clipH + 1;
}

void NativePicture_clipEnd(void)
{
	if (clipDepth == 0) {
		return;
	}
	clipDepth--;
	tail.at = -1;
	BitmapData *target = clips[clipDepth].target, *view = clips[clipDepth].view;
	float x0 = clips[clipDepth].x, y0 = clips[clipDepth].y, x1 = x0 + clips[clipDepth].w, y1 = y0 + clips[clipDepth].h;
	int keep = clips[clipDepth].first;
	for (int i = keep; i < Gpu_list.count; i++) {
		GpuCmd *c = &Gpu_list.cmds[i];
		if (c->target == target && c->view == view && (c->op == GPUCMD_IMAGE || c->op == GPUCMD_FILL || c->op == GPUCMD_TRI)) {
			float cx0 = x0, cy0 = y0, cx1 = x1, cy1 = y1;
			if (c->clipped) { /* a clip of its own, or of a mask inside this one: what both show */
				cx0 = fmaxf(cx0, c->clipX), cy0 = fmaxf(cy0, c->clipY);
				cx1 = fminf(cx1, c->clipX + c->clipW), cy1 = fminf(cy1, c->clipY + c->clipH);
			} else {
				c->clipDx = clips[clipDepth].dx;
			}
			c->clipped = 1;
			c->clipX = cx0, c->clipY = cy0, c->clipW = cx1 > cx0 ? cx1 - cx0 : 0, c->clipH = cy1 > cy0 ? cy1 - cy0 : 0;
			if (c->clipW == 0 || c->clipH == 0 || clip_misses(c)) {
				continue; /* it goes from the list: its picture need not be a texture */
			}
		}
		if (keep != i) {
			Gpu_list.cmds[keep] = *c;
		}
		keep++;
	}
	if (keep < Gpu_list.count) {
		memset(Gpu_list.cmds + keep, 0, sizeof *Gpu_list.cmds * (size_t)(Gpu_list.count - keep));
		Gpu_list.count = keep;
	}
	if (clips[clipDepth].target != NULL) {
		ink_forget(clips[clipDepth].target); /* (its last commands were cut or taken away) */
	}
	clips[clipDepth].target = clips[clipDepth].view = NULL;
}

int32_t NativePicture_solidEdges(const BitmapData *bd)
{
	if (bd == NULL || bd->width < 3 || bd->height < 3) {
		return -1;
	}
	if (!bd->transparent) {
		return 0;
	}
	const uint32_t *px = BitmapData_pixelsNow((BitmapData *)bd);
	if (px == NULL) {
		return -1;
	}
	int w = bd->width, h = bd->height, edges = 0, full = (int)(px[w + 1] >> 24); /* (what the edges are measured by) */
	if (full == 0) {
		return -1;
	}
	for (int y = 1; y < h - 1; y++) {
		for (int x = 1; x < w - 1; x++) {
			if ((int)(px[y * w + x] >> 24) != full) {
				return -1;
			}
		}
	}
	const int from[4] = {w, 1, w + w - 1, (h - 1) * w + 1}, step[4] = {w, 1, w, 1}, count[4] = {h - 2, w - 2, h - 2, w - 2};
	for (int e = 0; e < 4; e++) {
		int a = (int)(px[from[e]] >> 24);
		for (int k = 1; k < count[e]; k++) { /* (one step of rounding: the drawing tool's) */
			int b = (int)(px[from[e] + k * step[e]] >> 24);
			if (b - a > 1 || a - b > 1) {
				return -1;
			}
		}
		edges |= (a >= full - 1 ? 0 : a * 2 >= full ? 1 : 2) << (2 * e);
	}
	/* a corner is covered as much as its two edges together: one that is less is round */
	const int corner[4] = {0, w - 1, (h - 1) * w, h * w - 1}, side[4] = {0, 2, 0, 2}, flat[4] = {1, 1, 3, 3};
	for (int k = 0; k < 4; k++) {
		int both = (int)(px[from[side[k]]] >> 24) * (int)(px[from[flat[k]]] >> 24) / full;
		if ((int)(px[corner[k]] >> 24) < both - 24) {
			return -1;
		}
	}
	return edges;
}
