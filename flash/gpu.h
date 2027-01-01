/* GPU display list for the camera buffer (3DS speed path).
 *
 * When Gpu_recording is on, writes into Gpu_screen (FlxG.camera.buffer) are
 * not rasterised on the CPU: copyPixels / draw / fillRect become commands that
 * the platform plays back on the GPU (platform/3ds/gpu.c, built on the
 * previous native prototype's Citro2D path). Sprites keep their CPU
 * BitmapData; the GPU backend uploads one texture per BitmapData and only
 * re-uploads it when its `gen` changed.
 *
 * ADAPTATION (speed over pixel identity, by request): blends are done by the
 * GPU (normal / multiply / screen are exact equations, rounding differs);
 * Water's reflection is a flipped copy of the scene without the displacement
 * ripple; the final Weather ColorMatrix is the prototype's TEV approximation;
 * colour-transform offsets on the camera buffer are ignored.
 */
#ifndef FLASHPORTER_GPU_H
#define FLASHPORTER_GPU_H
#include "flash.h"

/* MOSAIC: everything drawn so far into the camera picture becomes squares of `color` x `color`
   pixels, each showing its top-left pixel (Gpu_mosaic) */
/* MATRIX: a colour matrix (ColorMatrixFilter, colorTransform) over everything drawn so far into
   a camera picture, rectangle fx fy fw fh; the matrix is list->matrices[color] (Gpu_colorMatrix) */
/* TRI: one triangle of a bitmap fill (Graphics.beginBitmapFill, moveTo, lineTo, lineTo, endFill: a textured triangle of
   Papervision3D). Its corners are tri[0..5] (target pixels); the bitmap src is mapped by a, b, c, d, tx, ty (source pixel ->
   target, as for IMAGE) and read at the nearest pixel; sx, sy, sw, sh are the part of src the triangle shows (inside src).
   Normal blending, tint like IMAGE. Gpu_triangle makes it. */
enum { GPUCMD_FILL, GPUCMD_IMAGE, GPUCMD_REFLECT, GPUCMD_MOSAIC, GPUCMD_MATRIX, GPUCMD_TRI };
/* OVERLAY on the 3DS is HARDLIGHT with the two pictures exchanged, over a copy of the picture below (platform/3ds/gpu.c
   overlay_now); turned ones and strips are 2 * source * destination: exact where the picture below is darker than half,
   too bright above. The PC runner uses Flash's exact formula. */
/* The 3DS (platform/3ds/gpu.c) does LIGHTEN, DARKEN, SUBTRACT, INVERT, ALPHA, ERASE and REPLACE
   exactly with its blend unit, HARDLIGHT in two draws (one is OVERLAY's: with strips or offsets only); DIFFERENCE as max(d - s, s - d)
   cannot be made from one fixed-function pass (d - s is drawn): it needs the picture below in a
   shader. The PC reference player uses Flash's formulas for all of them.
   REPLACE: copyPixels without mergeAlpha (the source's pixels, alpha included, replace the target's). */
enum { GPUBLEND_NORMAL, GPUBLEND_MULTIPLY, GPUBLEND_SCREEN, GPUBLEND_ADD, GPUBLEND_OVERLAY, GPUBLEND_HARDLIGHT,
	GPUBLEND_LIGHTEN, GPUBLEND_DARKEN, GPUBLEND_DIFFERENCE, GPUBLEND_SUBTRACT, GPUBLEND_INVERT, GPUBLEND_ALPHA,
	GPUBLEND_ERASE, GPUBLEND_REPLACE, GPUBLEND_PLUS };
/* GPUBLEND_PLUS (internal, GPU filters): premultiplied additive accumulation of every channel including alpha
   (alpha = src + dst, not source-over). Not a Flash blend mode name. */
/* the BitmapData.draw name of a GPUBLEND_ (REPLACE: "normal"; the players copy it instead) */
const char *Gpu_blendName(int mode);
int Gpu_blendOf(const char *blend); /* "multiply" -> GPUBLEND_MULTIPLY ...; unknown names are NORMAL */

typedef struct GpuCmd {
	uint8_t op, blend;
	uint8_t cont;          /* REFLECT strip: reuse the scene copy of the previous strip */
	uint8_t smooth;        /* IMAGE: bilinear filtering (BitmapData.draw smoothing=true) */
	uint8_t deferred;      /* IMAGE: tint includes src's pending colour transform (flash.h ctPending) */
	uint8_t clipped;       /* cut to clipX, clipY, clipW, clipH by the players (a turned matrix with a clip: IMAGE; under a
	                          rectangular mask, NativePicture_clipBegin: IMAGE, FILL, TRI) */
	uint8_t upper;         /* the top screen's only: not in the stage's part on the lower screen (Gpu_upperOnly) */
	uint8_t lowerOnly;     /* the lower screen's only: skipped on the top screen, still drawn in lower_stage (Gpu_lowerOnly) */
	BitmapData *view;      /* the camera buffer this command draws into (gpuView); NULL = Gpu_screen */
	int16_t dx;
	BitmapData *target;    /* NULL = screen, else a gpuSurface bitmap */            /* right-eye shift (Stereo_dx when recorded) */
	BitmapData *src;       /* IMAGE source; REFLECT: NULL = scene so far */
	float sx, sy, sw, sh;  /* source rectangle in source pixels */
	float a, b, c, d, tx, ty; /* source pixel -> screen */
	float tint[4];         /* r, g, b, a multipliers */
	float off[4];          /* IMAGE: r, g, b, a offsets (-255..255) after the multipliers: a ColorTransform's, where the
	                          console's combiner can do it (gpu.c offsets_on_gpu) */
	uint32_t color;        /* FILL: ARGB */
	float fx, fy, fw, fh;  /* FILL rectangle. TRI: the right eye's shift is fx * x + fy * y + fw at target pixel x, y (Stereo_face) */
	float clipX, clipY, clipW, clipH; /* clipped: the clip rectangle in target pixels */
	int16_t clipDx;        /* the right eye's shift of the clip rectangle: a mask lies at its own depth */
	/* IMAGE drawn as strips (segN > 0): list->segs[seg0 .. seg0 + segN) are pieces of src, each drawn with this
	   command's matrix, tint and blend but its own source rectangle, translation and stereo shift; sx..sh is
	   their bounds. A DisplacementMapFilter on a GPU surface (flash/gpu.c ripple_strips): one command, one
	   texture and one blend for ~1300 strips instead of a command each (Kingdom's water, 2026-11-27) */
	int32_t seg0, segN;
	float tri[6];          /* TRI: the three corners x0, y0, x1, y1, x2, y2 in target pixels */
	BitmapData *right;     /* IMAGE: the right eye's own picture instead of src (Stereo_picture), NULL = the same for both */
	int32_t field;         /* IMAGE: the right eye's shift is list->fields[field - 1] (Stereo_field), 0 = dx */
} GpuCmd;
/* while true, the commands recorded are the top screen's only (PortHooks_upperOnly, platform/flash/port_hooks.h) */
extern bool Gpu_upperOnly;
/* while true, the commands recorded are skipped on the top screen and kept for PortHooks_bottomStage2d */
extern bool Gpu_lowerOnly;
bool Gpu_offsetsDrawn(const ColorTransform *ct, const char *blend); /* a draw with these needs no layer made by the CPU */
typedef struct GpuSeg {
	float sx, sy, sw, sh;  /* the piece of src */
	float a, b;            /* its source x axis (the command's a, b): a piece stretched to its place on the target */
	float tx, ty;          /* the translation of this piece (the command's tx, ty) */
	float drop;            /* the source row at its right end minus the one at its left end (sy): the rows read go down or up
	                          along the piece, its place on the target stays a rectangle. Only with b = 0 and the command's c = 0 */
	int16_t dx;            /* the right eye's shift of this piece (the command's dx) */
} GpuSeg;

typedef struct GpuField {
	StereoField f;
	float scale;           /* the slider: Stereo_maxShift / 8 when recorded */
} GpuField;

typedef struct GpuList {
	GpuCmd *cmds;
	int count, cap;
	/* index of the first command after the camera-buffer ColorMatrix filter
	   (PlayState.draw's weather.ambientTransform.applyFilter), -1 if none. The
	   original filters the buffer there, so what is drawn after it (camera
	   flash/fade in FlxGame.draw -> FlxCamera.drawFX) must not be filtered. */
	int filterAt;
	/* GPUCMD_MATRIX: the 4x5 matrices of this frame (Flash's ColorMatrixFilter order, offsets 0..255) */
#define GPU_MATRICES 32
	Number matrices[GPU_MATRICES][20];
	int matrixCount;
	/* the strips of IMAGE commands with segN > 0 (malloc'd; no collector pointers) */
	GpuSeg *segs;
	int segCount, segCap;
	/* the shapes of this frame (Stereo_field; malloc'd; no collector pointers) */
	GpuField *fields;
	int fieldCount, fieldCap;
} GpuList;
/* A picture at x0, y0 .. x1, y1 of its target, cut into pieces on each of which the shift is a straight line in both
   directions: shift[] at the corners x0 y0, x1 y0, x0 y1, x1 y1 of the piece. Returns how many (at least 1, at most max) */
typedef struct GpuFieldCell {
	float x0, y0, x1, y1, shift[4];
} GpuFieldCell;
#define GPU_FIELD_CELLS 1024
int Gpu_fieldCells(const GpuField *g, float x0, float y0, float x1, float y1, GpuFieldCell *out, int max);
float Gpu_fieldAt(const GpuField *g, float x, float y);
/* the same for a body with faces (StereoField.planes): the part of the picture on each face, a polygon of up to 6 corners */
typedef struct GpuFieldFace {
	int n;
	float at[6][3]; /* x, y, the shift */
} GpuFieldFace;
int Gpu_fieldFaces(const GpuField *g, float x0, float y0, float x1, float y1, GpuFieldFace out[3]);
/* command c's strip k as a plain command (players): its piece, translation and stereo shift. A strip with a drop: the row
   at its middle all along (Gpu_segLevel has its parts) */
static inline GpuCmd Gpu_segCmd(const GpuList *list, const GpuCmd *c, int k)
{
	GpuCmd s = *c;
	const GpuSeg *g = &list->segs[c->seg0 + k];
	s.sx = g->sx, s.sy = g->sy, s.sw = g->sw, s.sh = g->sh, s.a = g->a, s.b = g->b, s.tx = g->tx, s.ty = g->ty, s.dx = g->dx;
	s.seg0 = s.segN = 0;
	if (g->drop != 0) {
		s.sy = floorf(g->sy + g->drop / 2 + 0.5f);
		s.ty = g->ty + c->d * (g->sy - s.sy);
	}
	return s;
}
/* the same strip as the parts on which the nearest source row is one and the same, as a GPU reads it: part i = 0, 1, ...,
   false after the last one */
static inline bool Gpu_segLevel(const GpuList *list, const GpuCmd *c, int k, int i, GpuCmd *s)
{
	const GpuSeg *g = &list->segs[c->seg0 + k];
	float first = floorf(g->sy + 0.5f), last = floorf(g->sy + g->drop + 0.5f), dir = last < first ? -1 : 1;
	*s = Gpu_segCmd(list, c, k);
	if (g->drop == 0) {
		return i == 0;
	}
	if (i > (int)fabsf(last - first)) {
		return false;
	}
	float row = first + dir * (float)i;
	float t0 = i == 0 ? 0 : (row - dir * 0.5f - g->sy) / g->drop, t1 = row == last ? 1 : (row + dir * 0.5f - g->sy) / g->drop;
	s->sx = g->sx + g->sw * t0, s->sw = g->sw * (t1 - t0);
	s->sy = row, s->ty = g->ty + c->d * (g->sy - row);
	return true;
}

/* command c (with a `right`) as the right eye sees it: the picture is STEREO_MARGIN pixels wider at each side than src */
static inline GpuCmd Gpu_rightCmd(const GpuCmd *c)
{
	GpuCmd r = *c;
	r.src = c->right, r.right = NULL;
	r.sw += 2 * STEREO_MARGIN;
	r.tx -= c->a * STEREO_MARGIN, r.ty -= c->b * STEREO_MARGIN;
	return r;
}

extern bool Gpu_recording;
extern uint32_t Gpu_frameNo; /* Gpu_beginFrame counts the recorded frames */
/* the platform could not make a GPU surface or put a texture in video memory: collect at the next safe
   point, the dead bitmaps give theirs back (their finalizers). FlxTeroids made a new 640x480 camera
   surface at each restart; the old ones were dead but not collected, video memory filled up and the new
   one stayed on the CPU: 60 -> 21 fps after a few minutes (2026-11-21) */
extern bool Gpu_wantCollect;
/* A translated Flash program (platform/flash/flash_port.c): Gpu_screen is the stage picture. A bitmap
   that is drawn onto it (BitmapData.draw: a Bitmap of the display list) and has new pixels every time
   becomes a GPU surface by itself: a game's canvas (Flixel's camera buffer, any version) is then
   composed on the GPU instead of pixel by pixel. Its CPU pixels go into the new surface first
   (gpuSeed). A draw from a surface into a CPU bitmap makes that bitmap a surface too. */
extern bool Gpu_autoSurfaces;
bool Gpu_canvasFirst(struct BitmapData *self); /* before a draw into it: is it a surface now? (canvas_early) */
/* a line for the platform's log ("a bitmap is composed on the GPU from now on"); NULL = quiet */
extern void (*Gpu_noteHook)(const char *line);
/* true = every FlxCamera buffer is a GPU view (FlxCamera's constructor marks its buffer) */
extern bool Gpu_cameraViews;
/* true while a tile map is recorded: its tiles are neighbours on the screen but not in the tile
   sheet, so the stereo edge extension (which reads the pixels beside the source rectangle) is off. Also for fills: a game's
   port sets it round thin lines that begin beside the picture by themselves */
extern bool Gpu_noExtend;
extern BitmapData *Gpu_screen;
extern GpuList Gpu_list;

void Gpu_beginFrame(BitmapData *screen);
void Gpu_pruneCopies(void); /* after recording both screens, before GPU submission */
void Gpu_pruneFills(void);  /* after it: fills that the next picture covers whole */
/* the part of picture command c's source that the box x0, y0, x1, y1 of its target can show (its place there: moved by dx, then
   scaled by `scale` and put at ox, oy), in `box` as x0, y0, x1, y1; a pixel is left around it for a smoothed draw. false: nothing */
bool Gpu_sourceBox(const GpuCmd *c, float dx, float ox, float oy, float scale, float x0, float y0, float x1, float y1, float box[4]);
/* does the first command on this picture (NULL: the stage) paint all of it, opaque? Its black ground is not needed then */
bool Gpu_coversAll(const GpuList *list, const BitmapData *view);
/* asked once for each frame that is to be shown: is the scene (all but the commands into `bottom`) the one of the call
   before, and nothing drawn into a surface? Then the platform keeps the pictures it has, of both eyes, and draws nothing. A game
   with a clock of its own (Naya's Quest: 40 pictures a second on a stage of 60) draws nothing in some frames; its canvas, a
   surface, then held the picture of the eye drawn last, and both eyes showed that one: no depth in every third frame
   (2026-12-21, @scene_again). Gpu_sceneForget: the kept pictures are gone (or not of the last call) */
bool Gpu_sceneAgain(const GpuList *list, const BitmapData *bottom);
void Gpu_sceneForget(void);

/* A colour matrix that is out[r] = own[r] * in[r] + grey[r] * (weight . in) + bias[r], over 0..1 (an opaque picture):
   brightness, contrast, tint, saturation, colorize and any of them one after the other. The console's combiner does one
   in a single pass (platform/3ds/gpu.c), any other matrix in three. scale: 1, 2 or 4, what the sums are divided by */
typedef struct {
	float own[3], grey[3], weight[3], bias[3];
	bool greyMinus; /* no grey[r] is above 0 (else none is below) */
	int scale;
} GpuMatrixPlan;
bool Gpu_matrixPlan(const Number *m, GpuMatrixPlan *p);
/* What a matrix does with a picture that has transparent places, as one product: every premultiplied channel (r, g, b, a) times
   k. Returns false if there is nothing to multiply. *whole: that product is all the matrix does (no pass for the colours) */
bool Gpu_matrixScale(const Number *m, bool transparent, float k[4], bool *whole);
/* platform: frees the texture of a bitmap being disposed */
extern void (*Gpu_releaseTexture)(BitmapData *self);
/* platform: the surface of `from` becomes the one of `to`, a bitmap of the same size, its picture unknown; false: it has none.
   NULL: `from` gives its surface back and `to` gets a new one */
bool Gpu_seriesNext(const BitmapData *bd); /* its surface is kept for the picture that comes after it (gpu.c CanvasSeries) */
extern bool (*Gpu_moveSurface)(BitmapData *from, BitmapData *to);
/* the platform writes a GPU surface's picture (as the last played frame left it) into its CPU pixels; false: it cannot.
   NULL on the PC: its player keeps the CPU pixels of the surfaces up to date */
extern bool (*Gpu_readSurface)(BitmapData *self);
/* the platform plays the commands recorded so far, all of them into GPU surfaces, now, while the game runs (flash/gpu.c
   canvas_now); false: it cannot. NULL: the PC, its reference player does it */
extern bool (*Gpu_playNow)(void);
extern uint32_t Gpu_playedNow; /* how often (runtime.log) */
/* the part of a canvas on the GPU that is not empty, from what was drawn into it since the last answer that was read (flash/ink_bounds.h).
   False: it has to be read; tell Gpu_inkRead what came out */
bool Gpu_inkBounds(const BitmapData *bd, Rectangle *box);
void Gpu_inkRead(const BitmapData *bd, Rectangle box);
extern uint32_t Gpu_inkAnswers;
/* how often a surface could not be read while the stage is drawn (it was shown, then painted on, then read, in one frame): the reader got
   the picture from before, once; the bitmap is the CPU's from then on */
extern uint32_t Gpu_readsLost;
/* platform: is there room for one more automatic GPU surface of w x h pixels (a slot and the video
   memory for it; opaque: it has no transparency)? NULL = always (the PC) */
extern bool (*Gpu_surfaceRoom)(int w, int h, bool opaque);
void BitmapData_flushDisposed(void);
/* hooks used by flash.c / filters.c; return true when the call was recorded
   (or must be skipped) instead of rasterised */
bool Gpu_fillRect(BitmapData *self, Rectangle rect, uint32_t color);
/* setPixel32: true: recorded as a fill of one pixel (color: with its alpha). Gpu_pixelsFew counts the pixel, true: so few in this
   frame that they could be recorded (asked first, once a pixel) */
bool Gpu_pixelsFew(BitmapData *self);
extern uint32_t Gpu_pixelsRecorded; /* so many in a frame (tests: 0) */
bool Gpu_setPixel(BitmapData *self, int32_t x, int32_t y, uint32_t color);
/* a translucent rectangle blended over the picture (not a Flash call: used by the console's
   lower-screen helpers). Returns false when `self` is not being recorded. */
bool Gpu_fillBlend(BitmapData *self, Rectangle rect, uint32_t color);
/* A textured triangle of a bitmap fill (flash/raster.c GraphicsRaster_fillPolygon): corners v (x0, y0, x1, y1, x2, y2 in
   target pixels), src pixel -> target pixel by m (a, b, c, d, tx, ty), colour multipliers mul (r, g, b, a). One GPU command
   (two when the corners are far outside the picture and it is cut) instead of the pixels, which the CPU wrote one by one and
   the GPU then got as a texture again every frame. Normal blending; the nearest source pixel, as the scan lines read it.
   False: not taken (tilt: GpuTriangle.tilt, or NULL. The target is not recorded, src is not a plain bitmap or is larger than the platform draws, it shows more
   than src has, or the numbers are not usable): the caller draws it as before. The same test with draw false only asks. */
bool Gpu_triangle(BitmapData *self, const BitmapData *src, const Number v[6], const Number m[6], const Number mul[4], bool outsideClear, const float *tilt, bool draw);
/* its two halves, for a scene of many triangles that goes to the GPU whole or not at all (GraphicsRaster_triangles): what
   Ask found out is kept for Draw. mul: finite numbers (the caller looks) */
typedef struct GpuTriangle {
	const BitmapData *src;
	Number m[6], det;
	float v[6], uv[3][2];
	float tilt[3]; /* the right eye's shift at target pixel x, y: tilt[0] * x + tilt[1] * y + tilt[2], at a Stereo_maxShift of 8 (Ask: none) */
	bool inside;
} GpuTriangle;
/* the command as the right eye has it: corners and map moved by its plane of shifts (c->dx comes on top, as for the others) */
GpuCmd Gpu_triRight(const GpuCmd *c);
bool Gpu_triangleAsk(BitmapData *self, const BitmapData *src, const Number v[6], const Number m[6], bool outsideClear, GpuTriangle *t);
void Gpu_triangleDraw(BitmapData *self, const GpuTriangle *t, const Number mul[4]);
/* a polygon in[0..n) cut to the side of one edge, into out (room for n + 1 corners): the corners with sign * (p[axis] - limit) >= 0,
   axis 0 = x, 1 = y. Returns how many corners are left (Sutherland-Hodgman). A triangle cut four times has at most 7 */
typedef float GpuPoint[2]; /* x, y (the header reader of tools/as2c/model.py does not take array parameters) */
int Gpu_polyCut(GpuPoint *in, int n, GpuPoint *out, int axis, float limit, float sign);
/* diagnosis (runtime.log, the PC's summary): triangle commands recorded, and the triangles asked about that were not taken, by
   why: 0 the target is not recorded or the source is not a plain bitmap, 1 the platform does not draw that bitmap, 2 numbers that
   are not usable, 3 a flat map, 4 the corners are beyond the bitmap (a fill that repeats) */
extern uint32_t Gpu_trianglesMade, Gpu_trianglesRefused[8];
/* shapes the GPU could not draw as polygons (flash/raster_polygons.h), counted by their reason: the CPU paints each into a layer.
   In runtime.log and at the end of a PC run: a game that is slow for it shows it there */
enum { POLY_OTHER, POLY_LINE, POLY_MANY, POLY_PICTURE, POLY_WHYS };
extern uint32_t Gpu_shapesLeft[POLY_WHYS];
/* platform: can the GPU draw triangles of this bitmap? NULL: always (the PC) */
extern bool (*Gpu_triangleSource)(const BitmapData *src);
/* a linear gradient over the rectangle x, y, w, h whose colour changes along one axis only: colors[] holds the
   colour of each row (vertical, h of them) or each column (w of them), blended normally over the target
   (flash/raster.c: Kingdom's Sky and Haze redraw a 288x160 gradient while the weather changes). False = the
   target is not recorded. */
bool Gpu_gradientStrip(BitmapData *self, int32_t x, int32_t y, int32_t w, int32_t h, const uint32_t *colors, bool vertical);
bool Gpu_gradientStripRoom(void); /* one more strip fits in this frame */
/* drawing into bd is recorded now (the stage picture, a camera view, a GPU surface) */
/* a Bitmap of the display list shows bd: see canvas_early in gpu.c */
void Gpu_solidClone(const BitmapData *front, const BitmapData *back);
void Gpu_stageBitmap(BitmapData *bd);
/* a copy into a recorded picture that lands wholly beside it (gpu.c copy_record culls it, after a long way there) */
bool Gpu_copyOutside(const BitmapData *self, const Rectangle *r, const Point *p);
/* THINGS UNDER A MASK ARE PUT TOGETHER ON THE GPU (DisplayObject.renderClipped): what is masked is drawn into one surface, the
   mask into another, that one into the first with "alpha", and the first onto the target. Gpu_maskLayer: the next such
   surface of this frame, its first w x h pixels empty; NULL: the caller does it on the CPU (target is not recorded, no room,
   too large, enough of them in this frame). Gpu_maskLayers: the platform has it on (off: the PC, its pictures are the
   reference). GROW CUBE's scenery that moves under a mask took 20 ms of a frame on the CPU (Azahar, 2026-12-18) */
extern bool Gpu_maskLayers;
extern Number Gpu_shownScale; /* the pixels of the screen for one of the stage picture (1: as many, or not known) */
BitmapData *Gpu_maskLayer(const BitmapData *target, int w, int h);
void Gpu_maskDone(const BitmapData *layer); /* its picture has been used: free for the next mask in the same frame */
/* GPU filters (prototype): a pool of GPU surfaces for DisplayObject.renderFiltered's changing filters. A filtered
   object draws its tree into a filter layer, applies the filters as recorded draws (blur box passes, shadow/glow
   composition, colour matrix) and draws the result onto its target. The surfaces are handed out for one use and
   given back when the object's command is recorded (the command list keeps the order of surface reads/writes).
   Off on the PC unless enabled (FLASH_FILTER_GPU or tests); on for the 3DS (Flash_gpu). */
extern bool Gpu_surfaceFilters;
BitmapData *Gpu_filterLayer(const BitmapData *target, int w, int h);
bool Gpu_filterAttach(BitmapData *owner, BitmapData *s1, BitmapData *s2);
void Gpu_filterDone(BitmapData *owner);
/* how many pixels of the stage a pixel of the filter surfaces is, for the filters that follow (0: not on the stage picture, or not known).
   DisplayObject.filteredPiece says it; the blurs of glows and shadows are made as fine as the screen shows them (gpu.c filter_soft_run) */
extern int Gpu_filterStep;
void Gpu_filterFree(BitmapData *bd);
void Gpu_filterSource(BitmapData *bd);
/* filtered rectangle w x h (top-left of the surface: it is rounded up to a capacity bucket and reused) */
bool Gpu_filterBlur(BitmapData *target, int32_t w, int32_t h, Number blurX, Number blurY, int32_t passes);
bool Gpu_filterShadow(BitmapData *target, int32_t w, int32_t h, uint32_t rgb, Number blurX, Number blurY, int32_t passes,
	int32_t ox, int32_t oy, Number scale, bool inner, bool knockout, bool hideObject);
bool Gpu_drawsInto(const BitmapData *self); /* a copy into it may become a command: the screen, a surface, a canvas of the stage */
/* a copy like the last recorded one becomes a piece of that command (flash/gpu.c); false: the usual way */
extern bool Gpu_noPieces; /* every copy a command of its own (tests, to compare) */
bool Gpu_copyJoins(BitmapData *self, const BitmapData *source, const Rectangle *r, const Point *p, bool mergeAlpha);
bool Gpu_records(const BitmapData *bd);
/* not a Flash call: the "downsample" screen effect that games write with getPixel32/setPixel32
   loops over the camera buffer (too slow on the console, and the buffer is not in memory there).
   False = the bitmap is not recorded: use Gpu_mosaicPixels. */
bool Gpu_mosaic(BitmapData *self, int stride);
void Gpu_mosaicPixels(BitmapData *self, int stride);
bool Gpu_copyPixels(BitmapData *self, const BitmapData *source, Rectangle r, Point p, bool mergeAlpha);
/* bd's pending colour transform is being applied to its pixels: the commands of this frame that carry it
   as a tint lose it (the played texture will have it) */
void Gpu_settleTint(BitmapData *bd);
/* the commands recorded from index `first` on that draw `drawn` get this tint (a, r, g, b): a tinted view drawn
   from its root (flash.c view_copy_gpu) */
void Gpu_tintFrom(int first, const BitmapData *drawn, const float mul[4]);
uint32_t Gpu_frameNumber(void); /* the recorded frame (counts up in Gpu_beginFrame) */
bool Gpu_draw(BitmapData *self, const BitmapData *source, const Matrix *m, const ColorTransform *ct, const char *blend,
	const Rectangle *clipRect, bool smoothing);
bool Gpu_screenFilter(BitmapData *self);
/* A colour matrix over a camera picture (a GPU view): recorded as GPUCMD_MATRIX where it is
   applied, so what is drawn after it (a camera flash or fade) stays unfiltered. Kingdom's night
   colour (weather.ambientTransform.applyFilter(FlxG.camera.buffer)). False = not recorded. */
bool Gpu_colorMatrix(BitmapData *self, Rectangle rect, const Number matrix[20]);
/* right after a captured filter of mode "color": the colour (ARGB) of a place moved in from outside the surface */
void Gpu_rippleOutside(const BitmapData *surface, uint32_t argb);
bool Gpu_skipDisplacement(const BitmapData *self, const BitmapData *map, Point mapPoint, uint32_t componentX,
	uint32_t componentY, Number scaleX, Number scaleY);
/* diagnosis and tests: ripple strips computed so far (not taken from the strip cache) */
extern uint32_t Gpu_stripsMade;
/* FlxSprite adapter: draw frame (sx,sy,w,h) of a sprite sheet with the frame
   matrix m (frame pixel -> screen); ct multipliers become the GPU tint */
bool Gpu_drawSprite(BitmapData *screen, BitmapData *sheet, BitmapData *frame, Number sx, Number sy, Number w, Number h,
	const Matrix *m, const ColorTransform *ct, const char *blend, bool smoothing);

bool Gpu_surfaceShifted(const GpuList *list, const BitmapData *surface);
/* must a player that shows the list once more (the right eye, a second camera, the stage's part on the lower screen) paint the
   surface again too? eye: the picture differs there (it is shifted, or shows a camera's picture). Always: the surface is painted
   again in this frame after it was read, so it holds only what came last (@surface_reused) */
bool Gpu_surfaceReplayed(const GpuList *list, const BitmapData *surface, bool eye);
bool Gpu_anyReused(const GpuList *list);
/* reference player on the CPU (host checks of the recorded list) */
void Gpu_playSoftware(const GpuList *list, BitmapData *dst, bool rightEye);
/* same for one camera: plays the commands recorded for the camera buffer `view` into dst.
   surfaces = true also plays the commands that draw into GPU surfaces (into the surface bitmaps'
   own pixels, which stay from frame to frame like the GPU's render targets): pass it for the
   first camera only. */
void Gpu_playSoftwareView(const GpuList *list, BitmapData *dst, const BitmapData *view, bool rightEye, bool surfaces);
/* same, applying filter(dst) at the recorded filter point (commands before it
   first, the camera FX after it on the filtered image) */
/* stereo: the Water sprite's surface bitmap (set by the platform each frame); the recorder gives it a
   depth slope (rows shift further in the right eye towards the front). NULL = no water effect. */
/* GPU water ripple: the DisplacementMapFilter is applied in strips that end at multiples of this many pixels (the map is read at the
   strips' ends; perlinNoise fills every SEG/2-th column). Smaller = closer to the exact per-pixel
   filter (the original) but more draw commands. Must divide 16 and be >= 4 (the lower screen's deep water
   reads map columns x + 8). */
extern int Gpu_waterSlope; /* 3D water: extra right-eye shift (px) reached at the screen bottom: 0 mirror, 2 soft, 4 tilt */
extern int Gpu_waterSeg; /* 4, 8 or 16; 8 on the host and New 3DS, 16 on Old 3DS (cost: ~700 more commands at 8) */
/* the strips of one surface's DisplacementMapFilter w x h source pixels instead of Gpu_waterSeg x 1 (w a multiple of 8;
   0, 0: the usual), from this frame on while the filter is applied every frame: a large one need not be as fine
   (KingdomGen's deep water on the lower screen: 5000 strips, 700 of 32 x 2) */
void Gpu_rippleStrip(const BitmapData *surface, int w, int h);
extern const BitmapData *Gpu_stereoWater;
/* right-eye shift of the water at a screen row (0 if the water was not recorded yet this frame) */
int Gpu_stereoWaterDxAt(Number screenY);
void Gpu_playSoftwareFiltered(const GpuList *list, BitmapData *dst, bool rightEye, void (*filter)(BitmapData *dst));
#endif
