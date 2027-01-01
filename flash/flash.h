/* Software implementation of the flash.* API surface used by Flixel and
 * Kingdom: Point, Rectangle, Matrix, ColorTransform and BitmapData.
 *
 * Pixels are stored as unpremultiplied 0xAARRGGBB, the format AS3 code sees
 * through getPixel32/setPixel32. Blending follows the documented Flash
 * formulas with 8-bit channels; Flash's exact internal rounding (it stores
 * premultiplied pixels) is not reproduced bit for bit. Every such place is
 * marked "ADAPTATION" so it can be checked against a Flash reference later.
 */
#ifndef FLASHPORTER_FLASH_H
#define FLASHPORTER_FLASH_H
#include "../as3/as3.h"
#include "../as3/as3rt.h" /* Any: the filter of BitmapData_applyFilter */
#include "../platform/common/joblog.h"

/* ---- flash.geom ------------------------------------------------------- */

typedef struct Point {
	Number x, y;
} Point;

typedef struct Rectangle {
	Number x, y, width, height;
} Rectangle;

/* A class extending Point / Rectangle (as2c; Flex's mx.geom.RoundedRectangle): an object (its class
   first) whose x, y (, width, height) are also one Point / Rectangle value, point_ / rect_, for the
   C functions that take one */
#define POINT_FIELDS AS3_OBJECT_FIELDS union { Point point_; struct { Number x, y; }; };
#define RECTANGLE_FIELDS AS3_OBJECT_FIELDS union { Rectangle rect_; struct { Number x, y, width, height; }; };

typedef struct Matrix {
	Number a, b, c, d, tx, ty;
} Matrix;

typedef struct ColorTransform {
	Number redMultiplier, greenMultiplier, blueMultiplier, alphaMultiplier;
	Number redOffset, greenOffset, blueOffset, alphaOffset;
} ColorTransform;

/* A class extending ColorTransform (as2c; Bite Jacker's fl.motion.Color): an object (its class first)
   whose fields are also one ColorTransform value, colorTransform_, for the C functions that take one */
#define COLORTRANSFORM_FIELDS AS3_OBJECT_FIELDS union { ColorTransform colorTransform_; struct { \
	Number redMultiplier, greenMultiplier, blueMultiplier, alphaMultiplier; \
	Number redOffset, greenOffset, blueOffset, alphaOffset; }; };

/* toString of the value structs (Flash's text; null for a null one). As a String or a Number they have no
   class header to read (code scan KS-03, T_ScanStruct) */
const char *Point_toString(const Point *p);
const char *Rectangle_toString(const Rectangle *r);
const char *Matrix_toString(const Matrix *m);
const char *ColorTransform_toString(const ColorTransform *c);

static inline uint32_t flash_clamp255(Number v)
{
	if (!(v > 0)) {
		return 0;
	}
	if (v >= 255) {
		return 255;
	}
	return (uint32_t)v;
}

static inline Point Point_new(Number x, Number y) { return (Point){x, y}; }
static inline Rectangle Rectangle_new(Number x, Number y, Number w, Number h) { return (Rectangle){x, y, w, h}; }
/* the constructors a class extending Point / Rectangle calls (super(x, y, ...)): self is that object
   (POINT_FIELDS / RECTANGLE_FIELDS: its class first), not a plain Point / Rectangle value */
typedef struct PointObject { POINT_FIELDS } PointObject;
typedef struct RectangleObject { RECTANGLE_FIELDS } RectangleObject;
typedef struct ColorTransformObject { COLORTRANSFORM_FIELDS } ColorTransformObject;
static inline void Point_ctor(Point *self, Number x, Number y)
{
	PointObject *o = (PointObject *)(void *)self;
	o->x = x, o->y = y;
}
static inline void Rectangle_ctor(Rectangle *self, Number x, Number y, Number w, Number h)
{
	RectangleObject *o = (RectangleObject *)(void *)self;
	o->x = x, o->y = y, o->width = w, o->height = h;
}
static inline void ColorTransform_ctor(ColorTransform *self, Number redMultiplier, Number greenMultiplier,
	Number blueMultiplier, Number alphaMultiplier, Number redOffset, Number greenOffset, Number blueOffset,
	Number alphaOffset)
{
	ColorTransformObject *o = (ColorTransformObject *)(void *)self;
	o->redMultiplier = redMultiplier, o->greenMultiplier = greenMultiplier, o->blueMultiplier = blueMultiplier;
	o->alphaMultiplier = alphaMultiplier, o->redOffset = redOffset, o->greenOffset = greenOffset;
	o->blueOffset = blueOffset, o->alphaOffset = alphaOffset;
}
/* a value without a type as a Point / Rectangle / ColorTransform, in a program with a class that extends it: the struct inside
   such an object (T_PointSubclass), else the value itself. NULL: null, a number, a text */
void *any_to_Point(Any value);
void *any_to_Rectangle(Any value);
void *any_to_ColorTransform(Any value);
/* `value as Point`: NULL when it is something else */
void *any_as_Point(Any value);
void *any_as_Rectangle(Any value);
void *any_as_Matrix(Any value);
void *any_as_ColorTransform(Any value);
/* `new Point(x, y)` / `new Rectangle(...)` kept as an object reference (code translated by as2c) */
Point *Point_alloc(Number x, Number y);
/* flash.display.Bitmap: only the holder of a BitmapData (what `new EmbeddedImage()` gives) */
struct BitmapData;
extern const As3Class NativeBitmap_class;
/* the parent class of a class extending BitmapData (a plain BitmapData has klass NULL) */
extern const As3Class BitmapData_class;
/* the parent classes of a class extending Point / Rectangle / ColorTransform (POINT_FIELDS /
   RECTANGLE_FIELDS / COLORTRANSFORM_FIELDS) */
extern const As3Class Point_class, Rectangle_class, Matrix_class, ColorTransform_class;
typedef struct NativeBitmap {
	AS3_OBJECT_FIELDS
	struct BitmapData *bitmapData;
} NativeBitmap;
NativeBitmap *NativeBitmap_new(struct BitmapData *bitmapData);
Rectangle *Rectangle_alloc(Number x, Number y, Number w, Number h);
/* flash.geom methods: flash/geom.c */
Number Point_get_length(const Point *p);
Point *Point_add(const Point *p, const Point *v);
Point *Point_subtract(const Point *p, const Point *v);
Point *Point_clone(const Point *p);
bool Point_equals(const Point *p, const Point *v);
void Point_offset(Point *p, Number dx, Number dy);
void Point_setTo(Point *p, Number x, Number y);
void Point_copyFrom(Point *p, const Point *v);
void Point_normalize(Point *p, Number thickness);
Number Point_distance(const Point *a, const Point *b);
Point *Point_interpolate(const Point *pt1, const Point *pt2, Number f);
Point *Point_polar(Number len, Number angle);
bool Rectangle_isEmpty(const Rectangle *r);
void Rectangle_setEmpty(Rectangle *r);
Rectangle *Rectangle_clone(const Rectangle *r);
void Rectangle_copyFrom(Rectangle *r, const Rectangle *s);
void Rectangle_setTo(Rectangle *r, Number x, Number y, Number w, Number h);
void Rectangle_offset(Rectangle *r, Number dx, Number dy);
void Rectangle_offsetPoint(Rectangle *r, const Point *p);
bool Rectangle_equals(const Rectangle *r, const Rectangle *s);
void Rectangle_inflate(Rectangle *r, Number dx, Number dy);
void Rectangle_inflatePoint(Rectangle *r, const Point *p);
bool Rectangle_containsPoint(const Rectangle *r, const Point *p);
bool Rectangle_containsRect(const Rectangle *r, const Rectangle *s);
bool Rectangle_intersects(const Rectangle *r, const Rectangle *s);
Rectangle *Rectangle_intersection(const Rectangle *r, const Rectangle *s);
Rectangle *Rectangle_union(const Rectangle *r, const Rectangle *s);
/* flash.geom.Rectangle.right/bottom/contains */
static inline Number Rectangle_get_right(const Rectangle *r) { return r->x + r->width; }
static inline Point Rectangle_get_topLeft(const Rectangle *r) { return (Point){r->x, r->y}; }
static inline Point Rectangle_get_bottomRight(const Rectangle *r) { return (Point){r->x + r->width, r->y + r->height}; }
static inline Point Rectangle_get_size(const Rectangle *r) { return (Point){r->width, r->height}; }
static inline Number Rectangle_get_bottom(const Rectangle *r) { return r->y + r->height; }
static inline Number Rectangle_get_left(const Rectangle *r) { return r->x; }
static inline Number Rectangle_get_top(const Rectangle *r) { return r->y; }
/* Flash: left / top move that edge and keep the opposite one; right / bottom change the size */
static inline void Rectangle_set_left(Rectangle *r, Number v) { r->width += r->x - v; r->x = v; }
static inline void Rectangle_set_top(Rectangle *r, Number v) { r->height += r->y - v; r->y = v; }
static inline void Rectangle_set_right(Rectangle *r, Number v) { r->width = v - r->x; }
static inline void Rectangle_set_bottom(Rectangle *r, Number v) { r->height = v - r->y; }
/* Flash: topLeft moves that corner and keeps bottomRight; bottomRight and size change the size.
   A null Point is TypeError #1009, as Flash reads its x. */
static inline void Rectangle_set_topLeft(Rectangle *r, const Point *p)
{
	p = AS3_NN(const Point *, p);
	r->width += r->x - p->x;
	r->height += r->y - p->y;
	r->x = p->x;
	r->y = p->y;
}
static inline void Rectangle_set_bottomRight(Rectangle *r, const Point *p)
{
	p = AS3_NN(const Point *, p);
	r->width = p->x - r->x;
	r->height = p->y - r->y;
}
static inline void Rectangle_set_size(Rectangle *r, const Point *p)
{
	p = AS3_NN(const Point *, p);
	r->width = p->x;
	r->height = p->y;
}
static inline bool Rectangle_contains(const Rectangle *r, Number x, Number y)
{
	return x >= r->x && x < r->x + r->width && y >= r->y && y < r->y + r->height;
}

static inline Matrix Matrix_new(void) { return (Matrix){1, 0, 0, 1, 0, 0}; }
void Matrix_identity(Matrix *m);
void Matrix_translate(Matrix *m, Number dx, Number dy);
void Matrix_scale(Matrix *m, Number sx, Number sy);
void Matrix_rotate(Matrix *m, Number angle);
void Matrix_concat(Matrix *m, const Matrix *other);
Matrix *Matrix_clone(const Matrix *m);
void Matrix_copyFrom(Matrix *m, const Matrix *s);
void Matrix_setTo(Matrix *m, Number a, Number b, Number c, Number d, Number tx, Number ty);
void Matrix_invert(Matrix *m);
Point *Matrix_transformPoint(const Matrix *m, const Point *p);
Point *Matrix_deltaTransformPoint(const Matrix *m, const Point *p);
/* vector3D is the library's Vector3D (AS3: tools/as2c/lib/flash/geom), read and written by its fields' names */
void Matrix_copyRowTo(const Matrix *m, uint32_t row, Any vector3D);
void Matrix_copyRowFrom(Matrix *m, uint32_t row, Any vector3D);
void Matrix_copyColumnTo(const Matrix *m, uint32_t column, Any vector3D);
void Matrix_copyColumnFrom(Matrix *m, uint32_t column, Any vector3D);
void Matrix_createBox(Matrix *m, Number scaleX, Number scaleY, Number rotation, Number tx, Number ty);

ColorTransform ColorTransform_new(Number redMultiplier, Number greenMultiplier, Number blueMultiplier,
	Number alphaMultiplier, Number redOffset, Number greenOffset, Number blueOffset, Number alphaOffset);
void ColorTransform_concat(ColorTransform *t, const ColorTransform *s); /* flash/geom.c */
uint32_t ColorTransform_get_color(const ColorTransform *t);
void ColorTransform_set_color(ColorTransform *t, uint32_t c);

/* ---- flash.display.BitmapData ------------------------------------------ */

/* the fields of a BitmapData; a class extending BitmapData (as2c) starts with them. klass: NULL for a
   plain BitmapData, the subclass's class for an instance of a subclass */
#define BITMAPDATA_FIELDS AS3_OBJECT_FIELDS \
	uint32_t serial;     /* unique for every BitmapData made (BitmapData_ctor) */ \
	uint32_t copyFrom;   /* the source's serial of the last whole copyPixels into this bitmap (flash.c) */ \
	uint32_t copyFromGen, copyGen; /* the source's gen then, this bitmap's gen after it */ \
	Number copyKey[6];   /* its source rectangle and destination point */ \
	int32_t width; \
	int32_t height; \
	bool transparent; \
	uint32_t *pixels; /* width*height, row-major, 0xAARRGGBB unpremultiplied */ \
	uint32_t gen;     /* bumped on every pixel write (GPU texture cache) */ \
	uint32_t boxFrom, boxTo; /* what changed from gen boxFrom to boxTo is inside box (x0, y0, x1, y1): BitmapData_changedSince */ \
	uint32_t allGen;  /* the gen at which all of it changed inside another write (BitmapData_changedAll) */ \
	int16_t box[4]; \
	void *gpu;        /* platform texture, owned by the GPU backend */ \
	uint32_t gpuGiven; /* the frame it gave its texture up for others though it was in use (tiletexels.h TileTexels_thrifty) */ \
	void *gpuHalf;    /* ... of this picture at half its size, for where it is drawn that small (platform/3ds/gpu.c half_wanted) */ \
	uint32_t gpuGen;  /* gen the texture was uploaded from */ \
	bool gpuLost;     /* set by the platform: the GPU surface could not be made, its content must be drawn again */ \
	bool gpuSurface;  /* composed on the GPU: draws into it are recorded, not rasterised (e.g. PlayState.darkness) */ \
	bool gpuView;     /* shown through the GPU as a view of the scene (gpuview.h) */ \
	int8_t gpuSparse;  /* >= 0: the ripple map's columns at steps of Gpu_waterSeg/2 from 0 are computed (GPU strips); -1: every column */ \
	struct BitmapData *stereoTwin; /* 3DS stereo: the right-eye copy of this bitmap (camera buffers), else NULL */ \
	uint32_t shownGen; /* Gpu_autoSurfaces: gen when it was last drawn onto the stage picture */ \
	uint8_t shownChanged; /* ... and how many times in a row it had changed since the time before */ \
	uint32_t shownFrame; /* ... the recorded frame it was last seen in (once a frame counts) */ \
	bool gpuSeed;     /* a new GPU surface starts with this bitmap's CPU pixels (Gpu_autoSurfaces) */ \
	bool gpuAuto;     /* became a GPU surface by itself (Gpu_autoSurfaces): a CPU write turns it back */ \
	bool ctPending;   /* a colorTransform (multipliers only) not applied to pixels yet: GPU draws of it */ \
	float ctMul[4];   /* ... carry it as a tint (a, r, g, b); a CPU use applies it first (BITMAP_SETTLE) */ \
	uint32_t ctFrame; /* ... the recorded frame it was last drawn in with that tint (gpu.c) */ \
	uint32_t gpuReadFrame; /* the recorded frame a command took it as its source (gpu.c use_src), 0 none */ \
	bool gpuScratch;  /* a filter's surface (flash/gpu.c filterPool): painted anew for every object of a frame */ \
	bool gpuNoAuto;   /* turned back: stays a CPU bitmap (until it was left alone for a while: flash/gpu.c quiet_again) */ \
	uint8_t backTimes; /* how often pixel writes turned it back: it waits longer each time */ \
	uint16_t backQuiet; /* ... the frames in a row it was shown without one */ \
	uint32_t backFrame; /* ... the frame of the last one seen */ \
	uint32_t changedFrame; /* the last frame it was shown with new pixels (flash/gpu.c shown) */ \
	bool gpuEarly;    /* a surface since its first draw (flash/gpu.c canvas_early) */ \
	uint32_t seriesFrame; /* the recorded frame it was last drawn from in, 0 never (flash/gpu.c series_shown) */ \
	bool gpuRoomWait; /* refused a surface for room at its first draw: asks again at later draws (flash/gpu.c canvas_early) */ \
	uint32_t gpuRoomTried; /* the frame it last asked (once a frame) */ \
	bool stageCanvas; /* shown by a Bitmap of the display list (flash/gpu.c Gpu_stageBitmap) */ \
	bool partsOnly;   /* such a one, drawn into in parts: there was no room for its pixels (BitmapData_inParts) */ \
	uint8_t sheetDays; /* the frames in a row it was drawn into in parts (BitmapData_inParts) */ \
	uint32_t sheetFrame; /* ... the last of them */ \
	uint32_t sheetWork; /* the pixels unpacked and packed again for that */ \
	bool gpuWhole;    /* drawn smoothed once: its 3DS texture is not split into power-of-two pieces (seams) */ \
	uint8_t stage3dFormat; /* Stage3D texture format tag: 0 RGBA8, 1 RGB565, 2 RGBA4 */ \
	bool stage3dMipmap; /* Stage3D texture asked for a mip chain (uploadFromBitmapData miplevel > 0) */ \
	const char *embedName; /* embedded picture path while untouched (build-time pre-swizzled .swz lookup) */ \
	uint32_t embedGen; /* gen of the untouched embedded pixels */ \
	bool away;        /* its pixels were given back (Embed_rest): in its file, and its texture still on the GPU; or in `small` */ \
	struct BitmapData *small; /* the picture at half its size (flash/bitmap_sheet.h BitmapData_smallOf); it is `away` then */ \
	bool isSmall;     /* it is such a one itself */ \
	bool piece;       /* a tile of a larger picture (SwfCharacter.tile): at its edge another one begins, it does not fade there */ \
	uint32_t viewSeen; /* flash/bitmap_store.h: the look in which a view still looked at its block */ \
	struct BitmapRecipe *recipe; /* what was drawn into it since it was new (flash/bitmap_recipe.h), true while gen is recipeGen */ \
	uint32_t recipeAt; /* ... or its place + 1 in the file of recipes */ \
	uint32_t recipeGen; \
	uint32_t inFile; /* the recipe it was painted from as a source (bitmap_recipe.h madeOpen); 0: none */ \
	struct RecipeSource *inRecipes; /* ... and its place in others' recipes */ \
	uint32_t drawnGen; /* gen + 1 when it was last drawn from (flash/bitmap_recipe.h) */ \
	uint32_t storeBack; /* Gpu_frameNo + 1 when it came back from there last; 0: never */ \
	uint32_t store, storeGen; /* its place in the file of flash/bitmap_store.h (0: none), and the gen it was written with */ \
	bool texDirtyValid; /* Stage3D dynamic texture: a changed rectangle is recorded (texDirtyX/Y/W/H) */ \
	int32_t texDirtyX, texDirtyY, texDirtyW, texDirtyH; \
	uint8_t gpuLostTimes; /* how often no surface could be made for it (flash/gpu.c lost) */ \
	uint32_t pixelFrame; /* the recorded frame pixels were last written one by one (flash/gpu.c Gpu_pixelsFew) */ \
	uint16_t pixelCount; /* ... how many in it */ \
	bool pixelsMany;  /* ... and the frame before it had too many to record */ \
	uint32_t recGen;  /* the part of gen that drawing calls the GPU can record made (fill, copy, draw) */ \
	uint32_t shownRec; /* recGen when it was last drawn */ \
	bool solid;       /* last write was a fillRect over the whole bitmap */ \
	uint32_t solidColor; \
	uint32_t rowsGen; /* gen + 1 when every row was last known to be one colour (BitmapData_rowsUniform), 0 = never */ \
	bool disposed;    /* dispose() was called: a second call does nothing */ \
	bool measured;    /* a display object took its size for its bounds (GraphicsRaster_measured) */ \
	uint32_t lazyColor; /* while pixels == NULL: the colour of every pixel (BITMAP_PIXELS) */ \
	uint32_t *viewPixels; /* while pixels == NULL: a VIEW, its pixels are a part of this block (flash.h) */ \
	int32_t viewStride, viewX, viewY; /* ... the block's row length, the part's corner */ \
	bool pixelsShared; /* views look at these pixels: a write makes them this bitmap's own first */ \
	uint8_t viewUnshares; /* how often a write had to copy them: written often, it gets no more views */ \
	bool viewAsked; /* a small part of it was copied once: the next small part is a view (flash.c copy_as_view) */ \
	uint32_t *packed; /* while pixels == NULL: PACKED (Packed_open): its colours, then an index byte a pixel */ \
	struct { /* PACKED (flash.c): the list of bitmaps that may be packed, and when (audit T1: grouped) */ \
		uint32_t slot; /* its place + 1 in that list, 0 = none */ \
		uint32_t gen; /* gen when last seen by BitmapData_packIdle */ \
		uint16_t idle; /* frames since its pixels last changed, were made or needed; packed: since it was packed */ \
		uint32_t seen; /* BitmapData_packIdle's frame when idle was last brought up to date */ \
		uint8_t again; /* how often it was unpacked soon after: it waits longer each time */ \
		bool never; /* more than 256 colours: not packed (until it changes) */ \
		bool keep; /* never packed: a video's, whose next picture needs the same room again */ \
		bool used; /* its pixels were needed (BITMAP_PIXELS, BITMAP_SETTLE) since packIdle last saw it */ \
		uint32_t *old; /* the packed block it had before its pixels were made again: packed again at once if */ \
		uint32_t oldGen; /* ... gen is still this (views may still look at that block) */ \
		uint32_t urgentNo; /* gen + 1 when BitmapData_packUrgent found that it would hardly get smaller */ \
		uint32_t urgentYes; /* ... and when it would: not measured again before there is room */ \
	} pack; \
	uint8_t *etc;     /* while pixels == NULL: a Stage3D texture's ETC1 blocks (Stage3DRender_textureFromETC1), level after \
	                     level; only the Stage3D renderers see such a bitmap */ \
	uint8_t etcLevels; /* ... how many levels: each half as large as the one before, 8x8 the smallest */ \
	bool etcAlpha;    /* ... every level's colours are followed by its alpha as a grey ETC1 picture */ \
	bool viewPacked; /* a view whose block is a PACKED one (viewStride: its row length) */ \
	uint32_t viewSlot; /* its place + 1 in the list of views (flash.c), 0 = none */ \
	const void *viewOf; /* a view: the BitmapData whose block it looks at (the GPU draws the view from its texture) */ \
	const void *packedOf; /* PACKED: the bitmap this block was first read for (flash.c embed_packed); while both have it, the GPU \
	                         takes that one's texture (gpu.c use_src) */ \
	const void *gpuAlias; /* a whole copy of this GPU surface (gpu.c alias_of): drawn from it */ \
	uint32_t aliasSeq;   /* ... its drawSeq at the copy: it holds while nothing was drawn into the surface since */ \
	uint32_t drawSeq;    /* how often something was recorded into this surface (gpu.c set_target) */ \
	uint32_t copySeq;    /* ... after the last whole copy of another bitmap into it */ \
	uint16_t copyFrames; /* whole copies into it one after the other with nothing else (gpu.c canvas_handed) */ \
	uint8_t aliasOwned;  /* how often it needed a surface again after it gave its own up */ \
	bool aliasGave;      /* it gave its surface up for this alias */ \
	bool aliasNever;     /* it was read after its surface had changed: whole copies into it are made from then on */ \
	bool gpuRefused;     /* painted every frame, and there was no room for a surface */ \
	uint8_t cpuState; /* a GPU surface's CPU pixels (flash/gpu.c canvas_now): 0 old, 1 the surface's picture, 2 newer */ \
	uint32_t cpuEpoch; /* ... Gpu_epoch when the command that puts them back was recorded, 0 none */ \
	struct BitmapData *cpuPatch; /* ... the bitmap that command draws: it has the same pixels */ \
	struct BitmapData *whiteMask; /* this bitmap's alpha with white colours, for views painted one colour (flash.c) */ \
	uint32_t whiteGen;   /* ... this bitmap's gen when it was made */ \
	struct BitmapData *quarter; /* this bitmap at a quarter of its size, for triangles seen from afar (gpu.c quarter_of) */ \
	uint32_t quarterGen, quarterFrame, quarterUsed; /* ... this bitmap's gen and the frame when it was made; the last frame it was drawn */ \
	struct BitmapData *stamped; /* a part of this bitmap in a clear one of another size (flash.c copy_as_stamp) */ \
	int32_t stampAt[6];  /* ... the part (x, y, width, height) and that size */ \
	uint32_t stampGen;   /* ... this bitmap's gen when it was made */ \
	int32_t inkW, inkH;  /* a stamped one: everything not clear is inside this size at its corner, 0 = unknown */
typedef struct BitmapData {
	BITMAPDATA_FIELDS
} BitmapData;

/* EVERY ROW ONE COLOUR, known without looking: a gradient or a fill over the whole width of a bitmap that was so
   before, a whole copy of one. Any other write raises gen and so ends it. Kingdom's sky and haze (288x160, painted
   anew whenever the weather moves): the blend is worked out once a row instead of 288 times, and the 3DS player need
   not read all 46080 pixels to find out that one column is enough (platform/3ds/gpu.c rows_uniform). */
static inline bool BitmapData_rowsUniform(const BitmapData *bd)
{
	return bd->solid || (bd->rowsGen != 0 && bd->rowsGen == bd->gen + 1);
}

/* n pixels of one colour. The ARM11 stores 8 registers with one instruction; a loop of single stores took 3
   instructions a pixel (6 % of KingdomGen's time, Azahar, 2026-12-03) */
static inline void BitmapData_fillSpan(uint32_t *p, uint32_t color, int32_t n)
{
#if defined(__arm__) && !defined(__thumb__)
	if (n >= 16) {
		int32_t k = n & ~7;
		n -= k;
		__asm__ volatile(
			"mov r3, %2\n\tmov r4, %2\n\tmov r5, %2\n\tmov r6, %2\n\t"
			"mov r8, %2\n\tmov r9, %2\n\tmov r10, %2\n\tmov r12, %2\n"
			"1:\n\tstmia %0!, {r3, r4, r5, r6, r8, r9, r10, r12}\n\t"
			"subs %1, %1, #8\n\tbne 1b\n"
			: "+r"(p), "+r"(k) : "r"(color) : "r3", "r4", "r5", "r6", "r8", "r9", "r10", "r12", "cc", "memory");
	}
#elif defined(_M_X64) || defined(__x86_64__)
	if (n >= 8) {
		uint64_t pair = (uint64_t)color | ((uint64_t)color << 32);
		uint64_t *p64 = (uint64_t *)p;
		int32_t q = n >> 1;
		int32_t i = 0;
		for (; i + 4 <= q; i += 4) {
			p64[i] = pair;
			p64[i + 1] = pair;
			p64[i + 2] = pair;
			p64[i + 3] = pair;
		}
		for (; i < q; i++) {
			p64[i] = pair;
		}
		p += q << 1;
		n &= 1;
	}
#endif
	while (n-- > 0) {
		*p++ = color;
	}
}

/* every write into a bitmap's CPU pixels. A bitmap that became a GPU surface by itself (Gpu_autoSurfaces)
   and is written on the CPU while a frame is recorded would lose that write (its pixels are on the GPU):
   it turns back into a CPU bitmap (flash/gpu.c, Gpu_cpuWrote) */
void Gpu_cpuWrote(struct BitmapData *bd);
extern uint32_t Gpu_epoch; /* counts every time the recorded commands were played or dropped */
/* debug builds (-DFLASH_BITMAP_CHECK, run_tests.py): what BITMAPDATA_FIELDS promises is checked at every
   BITMAP_* use (flash.c BitmapData_check): the storage states never mix, the view and pack lists agree */
#ifdef FLASH_BITMAP_CHECK
void BitmapData_check(const struct BitmapData *bd, const char *where);
#define BITMAP_CHECK(bd, where) BitmapData_check((const struct BitmapData *)(bd), where)
void BitmapData_checkAll(const char *where, int step); /* every bitmap of the pack and view lists (platform/flash/flash_port.c) */
#define BITMAP_CHECK_ALL(where, step) BitmapData_checkAll(where, step)
#else
#define BITMAP_CHECK(bd, where) ((void)0)
#define BITMAP_CHECK_ALL(where, step) ((void)0)
#endif
/* the CPU is about to read bd's pixels: those of a GPU surface are brought up to date first */
void Gpu_cpuReads(const struct BitmapData *bd);
bool Gpu_canRead(struct BitmapData *bd);
/* the same before a write into a whole copy of a GPU surface (gpuAlias) */
void Gpu_aliasWritten(struct BitmapData *bd);
/* (every function that reads a SOURCE bitmap's pixels itself asks first, before anything turns the recording off: @canvas_read) */
#define BITMAP_READ(bd) do { if (((bd)->gpuAuto && (bd)->cpuState == 0) || (bd)->gpuAlias != NULL) Gpu_cpuReads(bd); BITMAP_CHECK(bd, "READ"); } while (0)
/* the pending colour transform of bd applied to its pixels, before the CPU reads or writes them
   (flash.c BitmapData_colorTransform: Flixel's FlxSprite.calcFrame transforms its frame on every alpha or
   colour change; Snailiad's fading story pictures cost 18 ms a frame on the 3DS, 2026-11-21) */
void BitmapData_settleNow(struct BitmapData *bd);
#define BITMAP_SETTLE(bd) do { if ((bd) != NULL && ((bd)->ctPending || (bd)->pixels == NULL)) BitmapData_settleNow((struct BitmapData *)(bd)); BITMAP_USED(bd); BITMAP_CHECK(bd, "SETTLE"); } while (0)
/* who needs the pixels of a packed bitmap (PACKED, below) has them made again: one whose pixels are needed is not idle */
#define BITMAP_USED(bd) do { if ((bd) != NULL) ((struct BitmapData *)(bd))->pack.used = true; } while (0)
/* Pixels made when first used (BitmapData_lazyPixels): a new bitmap has pixels == NULL, every pixel its
   fill colour (lazyColor), until something reads or writes them. Flixel makes bitmaps that are never
   touched: Snailiad's FlxSprite and FlxText keep a bounds bitmap each (_bbb, drawn only with
   FlxG.showBounds) and FlxConsole an 800x480 one; 21 of its 44 MB of bitmaps (3DS out of memory,
   2026-11-22). Every engine function reaches the pixels through BITMAP_PIXELS or BITMAP_SETTLE.
   On in every game (platform/flash; FLASH_NO_LAZY=1 turns it off on the PC); off in the translator
   tests' own main. */
extern bool BitmapData_lazyPixels;
uint32_t *BitmapData_pixelsNow(const struct BitmapData *bd);
extern void (*BitmapData_etcRead)(const struct BitmapData *bd, uint32_t *px); /* flash/stage3d_render.c: bd->etc's first level */
#define BITMAP_PIXELS(bd) do { if ((bd) != NULL && (bd)->pixels == NULL) BitmapData_pixelsNow((const struct BitmapData *)(bd)); BITMAP_USED(bd); BITMAP_CHECK(bd, "PIXELS"); } while (0)
/* VIEWS (copy on write): a copyPixels of a whole lazy bitmap from a part of another one (Flixel's calcFrame:
   a sprite's frame from its sheet into _framePixels) copies nothing. The bitmap keeps pixels == NULL and
   viewPixels = the source's pixel block; its pixels are made from there when something needs them
   (BITMAP_PIXELS). The source is marked pixelsShared: before its next write (BITMAP_WRITTEN, which every
   writer calls before it writes) it takes a copy of its own, and the views keep the old block, as a copy
   would have. Pooled objects that are never drawn (bullets, bubbles, damage numbers) held a frame
   bitmap each: Snailiad, 12 MB of them, out of memory in Mare Carelina (2026-11-22). Translated games
   only (BitmapData_lazyPixels). */
void BitmapData_unshare(struct BitmapData *bd);
/* PACKED pixels (translated games): a bitmap whose pixels were not changed or needed for a while and that has at
   most 256 colours keeps them as a palette and a byte a pixel (a quarter), with pixels == NULL; they are
   made again when something needs them (BITMAP_PIXELS) and packed again when idle. Its GPU texture stays
   (the platform uploads from the pixels only when they changed). Snailiad's 22.7 MB of pixel art on the
   3DS: most of the heap the game had left to work in (2026-11-22). BitmapData_packIdle: once a frame,
   between frames (platform). */
void BitmapData_packIdle(void);
/* memory has run out (as3.h as3_gc_last_hook): the pictures the program made (of 256 KB and more; when none is left, smaller ones), that nobody works on just now, are packed
   without waiting for them to be idle, by squares when they have more than 256 colours. Returns how many were. Hack Slash Crawl
   draws the sheets of a dungeon, 960x960 each, in one frame: OUT OF MEMORY at the sixth with 64 MB (Azahar, 2026-12-23; T: @pack_urgent) */
uint32_t BitmapData_packUrgent(void);
extern uint32_t BitmapData_smoothLooked; /* tests: pixels of smoothed drawings that were looked at one by one */
extern uint32_t BitmapData_turnedLooked; /* tests: the same of turned drawings without smoothing */
extern uint32_t BitmapData_fineRows; /* tests: rows of squares counted or written (packed_fine.h) */
/* before that: pictures that were unpacked to be drawn or read, whose packed form is still there and right, lose their pixels: at
   once, without a file or any work. Happy Wheels draws its level's 56 pictures of 256x256 into its backdrops: 14 MB of pixels that
   were looked at once, and the files were read again and again instead (Azahar, 64 MB, 2026-12-23; T: @pack_again) */
uint32_t BitmapData_packAgain(void);
void BitmapData_urgentSpareGive(void); /* the spare block it keeps to pack into goes back: nothing else is left */
enum { URGENT_IN_WORK, URGENT_NO_SMALLER, URGENT_NO_ROOM, URGENT_WHYS };
/* flash/bitmap_sheet.h: a large picture without pixels never gets them for a small drawing. Set by the first
   BitmapData_packUrgent that packed one. sheetPart: a picture of the squares under l, t .. r, b (at *x, *y), to draw into; NULL:
   draw into the picture itself. sheetBack: what was drawn there goes back; `whole`: false and nothing changed when the drawing
   reached the part's edge, for one whose bounds are not sure */
extern bool BitmapData_sheets;
extern const struct BitmapData *BitmapData_sheetWork; /* the part that is drawn into now, or NULL */
/* how many pixels of the screen one of the stage has (the platform); 1: not known */
extern Number BitmapData_screenFit;
/* is it drawn into in parts now? Also one that was shown, when there is no room for all its pixels at once (then every other of 1 MB
   or more from now on, BitmapData_sheets): Hack Slash Crawl clears a sheet of 3.6 MB and fills it anew (Azahar, 64 MB, 2026-12-24) */
bool BitmapData_inParts(const struct BitmapData *bd);
/* a picture of more than 4 MB never gets pixels for a drawing, memory or not */
#define SHEET_ALWAYS (1 << 20)
/* ... and one of 1 MB or more gets them only once it was shown: until then it is being filled (a level's map, a sheet of
   figures), piece by piece, and needs one block of its whole size for that. Relic of War's three maps of 1280x384 found none
   (Azahar, 64 MB, 2026-12-24; T: @sheets). A canvas that is drawn anew in each frame was shown in the frame before */
#define SHEET_LEAST (1 << 18)
/* ... and one of 64 KB or more only when there was no room for its own (partsOnly) */
#define SHEET_CAN (1 << 14)
#define BITMAP_SHEET(bd) ((bd)->partsOnly || (BitmapData_sheets && (int64_t)(bd)->width * (bd)->height >= SHEET_LEAST) || (bd)->isSmall || (int64_t)(bd)->width * (bd)->height > SHEET_ALWAYS || \
	((bd)->gpuReadFrame == 0 && (int64_t)(bd)->width * (bd)->height >= SHEET_LEAST))
/* ADAPTATION: such a picture on a screen that shows no more than half of the stage's pixels each way is kept and drawn at half its
   size, as a SWF's large pictures are (tools/swftimeline screen_scale). Happy Wheels draws eleven of them when a level starts, 38
   million pixels: 38 s of one frame (Azahar, 2026-12-23; T: @sheet_small). NULL: not such a picture. smallFill: a fill with bd's
   small one instead, its matrix (a, b, c, d, tx, ty) changed to it */
struct BitmapData *BitmapData_smallOf(struct BitmapData *bd);
const struct BitmapData *BitmapData_smallFill(const struct BitmapData *bd, Number m[6]);
void BitmapData_smallBack(struct BitmapData *bd); /* its whole size again (Embed_back) */
struct BitmapData *BitmapData_sheetPart(struct BitmapData *self, Number l, Number t, Number r, Number b, int32_t *x, int32_t *y);
bool BitmapData_sheetBack(struct BitmapData *self, struct BitmapData *part, int32_t x, int32_t y, bool whole);
extern uint32_t BitmapData_urgentLeft[URGENT_WHYS]; /* the large ones the last call left as pixels, by the reason */
/* A packed block: [colours][the colours][an index byte a pixel]; or, for a picture of more than 256 colours,
   PACKED_SQUARES: every square of 32x32 pixels has its own 256 at most:
   [PACKED_SQUARES | colours][width][height][a square's first colour ...][the colours][an index byte a pixel].
   Big Pixel Racing's track (2880x2321, 11,201 colours): 6.7 MB, not 25.5. Made by tools/argb_squares.py.
   PACKED_PATCHED (with PACKED_SQUARES): such a picture with a few squares changed by the program (flash.c squares_changed):
   [flags][width][height][words in this block][the block of the rest: a pointer, PATCH_BASE][a square's place in this block,
   0 = as in the rest ...][the changed squares: its colours' number, the colours, 32x32 index bytes]. A second whole block was
   7.6 MB for the start line on that track: out of memory with 64 MB (Azahar, 2026-12-22).
   PACKED_FINE (with PACKED_SQUARES): squares of 16x16, which never have more than 256 colours; each row of them is a block of its
   own, so that a picture needs no large hole: [flags][width][height][0][the rows' blocks: pointers, FINE_ROWS]. A row: [its words
   in use, FINE_HELD: another table has it too][a square's place in the row ...][the squares]. A square: [0][its one colour], or [the
   number of colours][the colours][an index byte a pixel; half a byte for FINE_HALF colours at most], or [FINE_RAW][the pixels].
   What BitmapData_packUrgent makes: Hack Slash Crawl's 31 sheets of drawn figures, 960x960 each, are 12.6 MB so, 110 MB as
   pixels (2026-12-23).
   PACKED_HELD (with PACKED_FINE): a view looks at the block, or did: it is never written any more (flash/bitmap_sheet.h writes
   into the others).
   Read through the functions below, never by hand. */
#define PACKED_SQUARES 0x80000000u
#define PACKED_PATCHED 0x40000000u
#define PACKED_FINE 0x20000000u
#define PACKED_HELD 0x10000000u
#define FINE_ROWS 4
#define FINE_SHIFT 4
#define FINE_HELD 0x80000000u
#define FINE_HALF 16u
#define FINE_RAW 257u
#define FINE_WORDS (1 + 256 + 64) /* the most words of a square while it is made */
static inline uint32_t *Fine_row(const uint32_t *table, int32_t r)
{
	return ((uint32_t *const *)(const void *)(table + FINE_ROWS))[r];
}
/* the words of a square */
static inline uint32_t Fine_words(const uint32_t *q)
{
	return q[0] == 0 ? 2 : q[0] == FINE_RAW ? 1 + 256 : 1 + q[0] + (q[0] <= FINE_HALF ? 32 : 64);
}
/* its pixel k: row * 16 + column */
static inline uint32_t Fine_at(const uint32_t *q, int32_t k)
{
	if (q[0] == 0) {
		return q[1];
	}
	if (q[0] == FINE_RAW) {
		return q[1 + k];
	}
	const uint8_t *ix = (const uint8_t *)(q + 1 + q[0]);
	return q[1 + (q[0] <= FINE_HALF ? (ix[k >> 1] >> ((k & 1) * 4)) & 15 : ix[k])];
}
#define PATCH_BASE 4 /* words: on 8 bytes, where the collector looks for pointers */
#define PATCH_TABLE 6
#define PACKED_SHIFT 5
typedef struct PackedPixels {
	const uint32_t *pal, *first; /* first: a square's first colour in pal; NULL: one palette for all */
	const uint8_t *ix;
	int32_t stride, across;
	const uint32_t *patch; /* PACKED_PATCHED: this block, or NULL */
	const uint32_t *fine; /* PACKED_FINE: this block, or NULL; no pal, no first, no ix */
} PackedPixels;
static inline PackedPixels Packed_open(const uint32_t *block, int32_t stride)
{
	const uint32_t *patch = NULL;
	if ((block[0] & PACKED_SQUARES) != 0 && (block[0] & PACKED_FINE) != 0) {
		PackedPixels f = {NULL, NULL, NULL, stride, (stride + (1 << FINE_SHIFT) - 1) >> FINE_SHIFT, NULL, block};
		return f;
	}
	if ((block[0] & PACKED_SQUARES) != 0 && (block[0] & PACKED_PATCHED) != 0) {
		patch = block;
		block = *(const uint32_t *const *)(const void *)(patch + PATCH_BASE);
	}
	PackedPixels p = {block + 1, NULL, (const uint8_t *)(block + 1 + (block[0] & ~PACKED_SQUARES)), stride, 0, patch, NULL};
	if ((block[0] & PACKED_SQUARES) != 0) {
		int32_t side = 1 << PACKED_SHIFT;
		p.across = (stride + side - 1) >> PACKED_SHIFT;
		p.first = block + 3;
		p.pal = p.first + (size_t)p.across * (size_t)(((int32_t)block[2] + side - 1) >> PACKED_SHIFT);
		p.ix = (const uint8_t *)(p.pal + (block[0] & ~PACKED_SQUARES));
	}
	return p;
}
/* the whole picture has one palette, `pal`, and `ix` is a byte a pixel. Not `first == NULL` alone: a PACKED_FINE picture has none of the three.
   The console's texture was made from address 0 then: Hack Slash Crawl's quick bar was missing (Azahar, 64 MB, 2026-12-23), on a
   console it would have been a crash */
static inline bool Packed_onePalette(const PackedPixels *p)
{
	return p->first == NULL && p->fine == NULL;
}
static inline uint32_t Packed_at(const PackedPixels *p, int32_t x, int32_t y)
{
	if (p->fine != NULL) {
		const uint32_t *row = Fine_row(p->fine, y >> FINE_SHIFT);
		return Fine_at(row + row[1 + (x >> FINE_SHIFT)], (y & 15) * 16 + (x & 15));
	}
	if (p->patch != NULL) {
		uint32_t at = p->patch[PATCH_TABLE + (size_t)(y >> PACKED_SHIFT) * (size_t)p->across + (size_t)(x >> PACKED_SHIFT)];
		if (at != 0) {
			const uint32_t *q = p->patch + at;
			const int32_t side = 1 << PACKED_SHIFT;
			return q[1 + ((const uint8_t *)(q + 1 + q[0]))[(y & (side - 1)) * side + (x & (side - 1))]];
		}
	}
	uint32_t i = p->ix[(size_t)y * (size_t)p->stride + (size_t)x];
	return p->pal[p->first == NULL ? i : i + p->first[(size_t)(y >> PACKED_SHIFT) * (size_t)p->across + (size_t)(x >> PACKED_SHIFT)]];
}
/* a part of the picture as 32-bit pixels */
void Packed_read(const PackedPixels *p, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t *out, int32_t outStride);
size_t Packed_bytes(const uint32_t *block, int32_t width, int32_t height);
extern bool BitmapData_packing; /* on in translated games (platform/flash); FLASH_NO_PACK=1 turns it off on the PC */
/* the image cache's limit in bytes (flash.c, small decoded images kept between Embed_bitmapData calls): the
   platform makes it smaller when the console gave the program little memory */
extern size_t Embed_cacheBytes;
/* no pixels and nothing to make them from but its colour (lazyColor): not a view, not packed */
#define BITMAP_ONE_COLOUR(bd) ((bd)->pixels == NULL && (bd)->viewPixels == NULL && (bd)->packed == NULL && !(bd)->away)
extern void (*BitmapData_viewHook)(const struct BitmapData *bd); /* diagnosis: a view's pixels are made (PC FLASH_VIEW_TRACE) */
#define BITMAP_OWN(bd) do { if ((bd)->pixelsShared) BitmapData_unshare(bd); BITMAP_CHECK(bd, "OWN"); } while (0)
/* A bitmap a command recorded in this frame draws from, written by the CPU before the frame is played: the
   commands take a copy of its pixels as they are now (flash/gpu.c Gpu_sourceWritten). They read the bitmap
   when played, after the write, and so drew its later pixels (audit GFX-02). */
void Gpu_sourceWritten(struct BitmapData *bd);
/* ... and the same for the recipes it is in (flash/bitmap_recipe.h) */
void BitmapData_recipeSource(struct BitmapData *bd);
/* a filter of a picture that nobody has looked at: true when it is done once somebody does. more: what the filter's function takes after the point */
enum { RECIPE_BLUR, RECIPE_SHADOW, RECIPE_MATRIX };
bool BitmapData_recipeFilter(struct BitmapData *self, const struct BitmapData *source, int filter, Rectangle r, Point at, const Number *more, int mores);
/* a vector shape the same way: raster.c's path as numbers, and the picture it is filled with (NULL: none); and the painting of it later on */
bool BitmapData_recipeReady(const struct BitmapData *self);
bool BitmapData_recipeShape(struct BitmapData *self, struct BitmapData *picture, const Number *n, int count);
void GraphicsRaster_paintShape(struct BitmapData *target, struct BitmapData *picture, const Number *n, int count);
extern uint32_t BitmapData_measured; /* pictures painted only because their bounds were asked for */
extern bool BitmapData_recipes;
extern uint32_t BitmapData_recipesMade, BitmapData_recipesPainted, BitmapData_boundsKnown; /* copies kept as recipes, recipes painted, bounds that were known */
/* as a game starts, when As3_dataRoot is set: the bounds learned the last time (bounds.bin), if this program wrote them: program, bytes: its code */
void BitmapData_boundsBegin(const void *program, size_t bytes);
void BitmapData_boundsKeep(void); /* what was learned since to the file: now and then, and at the end */
#define BITMAP_WRITTEN(bd) do { if ((bd)->inRecipes != NULL) BitmapData_recipeSource(bd); if ((bd)->gpuReadFrame != 0) Gpu_sourceWritten(bd); BITMAP_OWN(bd); (bd)->gen++; if ((bd)->gpuAlias != NULL) Gpu_aliasWritten(bd); if ((bd)->gpuAuto && ((bd)->cpuState != 2 || (bd)->cpuEpoch != Gpu_epoch)) Gpu_cpuWrote(bd); BITMAP_CHECK(bd, "WRITTEN"); } while (0)

/* The part of a picture that writers changed since its gen was `since`; false: not known, all of it. A writer that knows its rectangle
   tells it (changedIn, right after it: before is the gen it found). A texture gets that part only (platform/3ds/gpu.c): Hack Slash Crawl
   draws a figure into each of its sheets of 960x960 at each of 62 frames and shows them, 560 ms of uploads a frame (Azahar, 2026-12-23) */
bool BitmapData_changedSince(const struct BitmapData *bd, uint32_t since, int32_t box[4]);
void BitmapData_boxSeen(struct BitmapData *bd);
/* Refine x0 and x1 for the eight rows from y, if the last copy is the only change. */
bool BitmapData_copyBand(const struct BitmapData *bd, uint32_t since, int32_t y, int32_t box[4]);
/* for code that writes a whole picture by itself: its pixels, its own, and every part of it told as changed */
uint32_t *BitmapData_rewrite(struct BitmapData *bd);
void BitmapData_changedIn(struct BitmapData *bd, uint32_t before, int32_t x0, int32_t y0, int32_t x1, int32_t y1);
/* all of it got other pixels inside somebody's write (a copy of a surface is made real when it is written, gpu.c alias_own): what that
   writer tells afterwards is not all */
void BitmapData_changedAll(struct BitmapData *bd);

/* new BitmapData(width, height, transparent=true, fillColor=0xFFFFFFFF) */
BitmapData *BitmapData_new(int32_t width, int32_t height, bool transparent, uint32_t fillColor);
/* the constructor of a class extending BitmapData: self allocated by the subclass (as2c SUPER) */
void BitmapData_ctor(BitmapData *self, int32_t width, int32_t height, bool transparent, uint32_t fillColor);
BitmapData *BitmapData_clone(const BitmapData *self);
void BitmapData_dispose(BitmapData *self);

uint32_t BitmapData_getPixel(const BitmapData *self, int32_t x, int32_t y);
uint32_t BitmapData_getPixel32(const BitmapData *self, int32_t x, int32_t y);
/* as3_floor(v) as an int32 for v inside the int32 range: the same value as (int32_t)as3_floor(v), without the call of
   the C library (a function on the 3DS: 5.5% of Kingdom's time in text and gradient drawing, 2026-11-27) */
static inline int32_t Flash_ifloor(double v)
{
	int32_t i = (int32_t)v; /* toward zero */
	return i - (v < (double)i);
}
/* x / d for d = 1..255, x < 131588, without a divide (flash.c over(); tests @blend_div) */
uint32_t Flash_divSmall(uint32_t x, uint32_t d);
bool BitmapData_hitTest(const BitmapData *self, Point firstPoint, uint32_t firstAlphaThreshold, Any second, Point secondPoint, uint32_t secondAlphaThreshold);
void BitmapData_setPixel(BitmapData *self, int32_t x, int32_t y, uint32_t color);
void BitmapData_setPixel32(BitmapData *self, int32_t x, int32_t y, uint32_t color);
void BitmapData_scroll(BitmapData *self, int32_t x, int32_t y);
/* many pixels at once, the part of rect that is inside the picture, row by row: bytes from their position on (4 a pixel, a, r, g, b, or the
   other way round in a little-endian ByteArray), or a Vector.<uint> */
As3Bytes *BitmapData_getPixels(BitmapData *self, Rectangle rect);
void BitmapData_copyPixelsToByteArray(BitmapData *self, Rectangle rect, As3Bytes *data);
void BitmapData_setPixels(BitmapData *self, Rectangle rect, As3Bytes *bytes);
As3List *BitmapData_getVector(BitmapData *self, Rectangle rect);
void BitmapData_setVector(BitmapData *self, Rectangle rect, As3List *colors);
/* Source-over of one unpremultiplied pixel (shared by the rasterisers). */
uint32_t BitmapData_blendOver(uint32_t src, uint32_t dst, bool dstTransparent);
void BitmapData_fillRect(BitmapData *self, Rectangle rect, uint32_t color);
/* stereo mirror (3DS): writes into Stereo_left are repeated into Stereo_right
   shifted by Stereo_dx; inactive while Stereo_right is NULL */
extern BitmapData *Stereo_left, *Stereo_right;
/* generic form (any number of cameras): while Stereo_twins is true, a write into a bitmap that has a
   stereoTwin is repeated into the twin, shifted by Stereo_dx; a twin source is read from its own twin */
extern bool Stereo_twins;
extern int32_t Stereo_dx;
/* the configured maximum right-eye shift in pixels (0 = stereo off); read by the GPU recorder for
   effects that live outside the game (water depth slope, layer edge extension) */
extern int32_t Stereo_maxShift;
/* the depth of what is drawn until Stereo_leave: -1 out of the screen .. 0 on it .. +1 far behind it,
   as a right-eye shift of up to Stereo_maxShift pixels (Stereo_dx; 0 while stereo is off). Returns the
   shift before, for Stereo_leave (calls nest). A game's port/ override sets it around its draws
   (docs/PORTING_GUIDE.md 7.2): ADAPTATION, Flash has no stereo picture. */
int32_t Stereo_enter(float depth);
void Stereo_leave(int32_t was);
/* A game seen from above: what is drawn until Stereo_lie() stands upright on the ground at row `ground` of the picture. Its
   feet have the depth that Stereo_enter gave; every row above them is nearer, `rise` pixels of shift (at a Stereo_maxShift of
   8) for one pixel of height, never nearer than `nearest` (a depth as Stereo_enter's). What jumps or flies is drawn above
   its ground row and so comes nearer as a whole; a shadow drawn at the ground stays there. A turned or scaled picture gets one
   shift, its middle's. */
void Stereo_stand(Number ground, Number rise, float nearest);
void Stereo_lie(void);
/* One picture in relief: until Stereo_lie() a bitmap of w x h that is drawn into the picture of the player has a depth for
   each of its pixels. values(key): w * h bytes, 0 the farthest .. 255 the nearest (asked for only when the right eye's
   picture is made; the key names them for good). farthest, nearest: pixels of shift at a Stereo_maxShift of 8, on top of
   Stereo_enter's; every value between them has its own shift, in parts of a pixel. The right eye gets a picture of its own,
   made once; the left eye's draw is the game's own, also faded, coloured or scaled. platform/common/relief.h
   Relief_picture finds the values by name */
typedef struct StereoDepth {
	uint32_t key;
	const uint8_t *(*values)(uint32_t key);
	int32_t w, h;
	float farthest, nearest;
	float level;                /* this shift is a whole number of pixels wherever the slider is, as Stereo_enter's are: things stand there. Also the shift when no picture can be made */
	int32_t across, down, x, y; /* across > 0: the values are across x down, the bitmap is the part of them at x, y */
	bool block;                 /* a part of a map, which fills its place: nothing of it moves over its sides */
} StereoDepth;
void Stereo_picture(const StereoDepth *depth);
/* (flash/gpu.c) the right eye's picture of `source`, STEREO_MARGIN pixels wider at each side; NULL: it has none.
   left, right: the source reaches that side of the picture it is drawn into, and goes on there */
enum { STEREO_MARGIN = 8 };
struct BitmapData *Stereo_rightPicture(const struct BitmapData *source, bool left, bool right);
bool Stereo_hasPicture(void);
/* the picture in relief ends (Stereo_lie ends it too, and what stands) */
void Stereo_pictureEnd(void);
/* what has none is drawn flat, at this shift (StereoDepth.level) */
int32_t Stereo_flatShift(void);
/* THE SHAPE OF A SURFACE: what is drawn until Stereo_field(NULL) has a right-eye shift at every PLACE of the picture, not one for
   each draw. A game drawn as solid things seen at an angle (Grow Cube's cube of blocks) has floors and walls that go away from
   the eye: with one depth for a draw they are steps, and the pieces come apart. With the same field for all pieces of one
   body, neighbours have the same shift where they touch, so nothing opens between them. Shifts are pixels of the picture at a
   Stereo_maxShift of 8, + is behind the screen, parts of a pixel count. Only pictures that are not turned are bent; a turned
   one is moved by the shift in its middle. The left eye is never touched. ADAPTATION: Flash has no stereo picture. */
typedef struct StereoField {
	const float *grid;          /* cols x rows shifts, the first at x0, y0, then every stepX, stepY; between them in a straight
	                               line, outside as at the edge. Read when the frame is drawn: static. NULL: a plane or more, below */
	int cols, rows;
	float x0, y0, stepX, stepY;
	float at, perX, perY;       /* the plane: at + perX * x + perY * y */
	uint32_t version;           /* another number whenever the grid holds something else, so that the work done for it is kept; 0: none is kept */
	int planes;                 /* 2 or 3: no grid but a body with so many flat faces (a box: its top and its two sides), and the shift */
	float plane[3][3];          /* at a place is the largest of at, perX, perY. Exact at the edges, and three quads where a grid has hundreds */
	bool crisp;                 /* pixel art: the right eye's picture is made of whole pixels too, not smoothed between them. Smoothed, a line
	                               one pixel wide became two dim ones, and two pieces that touch let what is behind them through (dark
	                               lines on a wall of tiles). A picture under one shift (no perX, perY) stays exactly as it is */
} StereoField;
void Stereo_field(const StereoField *field); /* (copied, but not its grid) */
const StereoField *Stereo_fieldNow(void);    /* NULL: none */
/* A FACE OF A 3D SCENE (Papervision3D draws each as a bitmap fill of a Graphics): the bitmap fills begun until Stereo_face(NULL)
   have a right-eye shift that is a plane through three corners: x, y (in the shape's coordinates, as its lineTo takes them) and
   shift (pixels at a Stereo_maxShift of 8, + is behind the screen, parts of a pixel count), nine numbers in all. In a picture made
   by perspective the shift of a flat face, k * (1 - d0 / distance), IS such a plane, so the depth is exact, and faces that share
   an edge stay joined in the right eye. Only triangles that the GPU draws (GPUCMD_TRI) follow it */
void Stereo_face(const float *corners);
bool Stereo_faceNow(float plane[3]); /* shift = plane[0] * x + plane[1] * y + plane[2]; false: none */
/* a Stereo_enter was made: the game has depth (the platform shows the right eye only then) */
extern bool Stereo_wanted;

/* copyPixels(source, sourceRect, destPoint, alphaBitmapData=null,
   alphaPoint=null, mergeAlpha=false): without an alpha bitmap. With one: BitmapData_copyPixelsMasked
   (tools/as2c emit.py picks it when the 4th argument is not null). */
void BitmapData_copyPixels(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, bool mergeAlpha);
void BitmapData_copyPixelsMasked(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	const BitmapData *alphaBitmap, Point alphaPoint, bool mergeAlpha);

/* getColorBoundsRect(mask, color, findColor): the smallest rectangle around the pixels whose value ANDed with mask is color
   (findColor false: is not color); 0, 0, 0, 0 when there is none */
Rectangle BitmapData_getColorBoundsRect(const BitmapData *self, uint32_t mask, uint32_t color, bool findColor);

/* compare(other): 0 when every pixel is the same, -3 / -4 when the widths / heights differ, else a new transparent
   BitmapData of the differences: 0 where two pixels are the same, 0xFF and self - other of each colour channel where the
   colours differ, the alphas' difference and FFFFFF where only the alphas do */
Any BitmapData_compare(BitmapData *self, BitmapData *otherBitmapData);

/* histogram(hRect = the whole picture): Vector.<Vector.<Number>> of 4: how many pixels have each of the 256 values of
   red, green, blue, alpha */
As3List *BitmapData_histogram(BitmapData *self, const Rectangle *hRect);

/* floodFill(x, y, color): the pixel's colour, and that of all its neighbours (left, right, up, down) of the same colour */
void BitmapData_floodFill(BitmapData *self, int32_t x, int32_t y, uint32_t color);

/* threshold(source, sourceRect, destPoint, operation, threshold, color, mask, copySource): each pixel of the source's
   part, ANDed with mask, is compared with threshold ("<" "<=" ">" ">=" "==" "!="); where it holds the target at
   destPoint gets color, else (copySource) the source's pixel. Gives the number of pixels that were set. */
uint32_t BitmapData_threshold(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	const char *operation, uint32_t threshold, uint32_t color, uint32_t mask, bool copySource);

/* merge(source, sourceRect, destPoint, red, green, blue, alpha): per channel
   (source * multiplier + target * (256 - multiplier)) / 256 */
void BitmapData_merge(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	uint32_t redMultiplier, uint32_t greenMultiplier, uint32_t blueMultiplier, uint32_t alphaMultiplier);

/* copyChannel(source, sourceRect, destPoint, sourceChannel, destChannel): copies one channel
   (BitmapDataChannel: 1=R, 2=G, 4=B, 8=A) from source into destChannel of self. */
void BitmapData_copyChannel(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	uint32_t sourceChannel, uint32_t destChannel);

/* applyFilter(source, sourceRect, destPoint, filter): the filter applied to source's part, written
   into self at destPoint. The filter does the work itself (its applyTo, tools/as2c/lib/flash/filters:
   ColorMatrixFilter and DisplacementMapFilter through flash/filters.c); one without an applyTo
   changes nothing, as filters on display objects are not drawn (ADAPTATION). */
void BitmapData_applyFilter(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, Any filter);
Rectangle BitmapData_generateFilterRect(const BitmapData *self, Rectangle sourceRect, Any filter);

void BitmapData_colorTransform(BitmapData *self, Rectangle rect, const ColorTransform *colorTransform);

/* paletteMap(source, sourceRect, destPoint, redArray, greenArray, blueArray, alphaArray): each pixel of source's
   part becomes redArray[its red] + greenArray[its green] + blueArray[its blue] + alphaArray[its alpha] (an
   unsigned 32-bit sum) at destPoint. A null (or empty) array keeps its channel (v << its shift); an index past
   an array's end reads 0. */
void BitmapData_paletteMap(BitmapData *self, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	const uint32_t *redArray, uint32_t redCount, const uint32_t *greenArray, uint32_t greenCount,
	const uint32_t *blueArray, uint32_t blueCount, const uint32_t *alphaArray, uint32_t alphaCount);

/* Blend modes accepted by draw(). NULL / "normal" is BLEND_NORMAL. BLEND_REPLACE is not a draw() name: it is the
   CPU player's GPUBLEND_REPLACE (the source's pixels, alpha included, overwrite the target). */
typedef enum NativeBlendMode {
	BLEND_NORMAL = 0,
	BLEND_MULTIPLY,
	BLEND_SCREEN,
	BLEND_ADD,
	BLEND_OVERLAY,
	BLEND_HARDLIGHT,
	BLEND_LIGHTEN,    /* max(s, d) */
	BLEND_DARKEN,     /* min(s, d) */
	BLEND_DIFFERENCE, /* |s - d| */
	BLEND_SUBTRACT,   /* max(d - s, 0) */
	BLEND_INVERT,     /* 255 - d where the source covers */
	BLEND_ALPHA,      /* the destination's alpha times the source's (colour kept) */
	BLEND_ERASE,      /* the destination's alpha times (1 - the source's) */
	BLEND_REPLACE,    /* copy: the source pixel replaces the destination (internal, not draw()) */
} NativeBlendMode;
/* BitmapData.draw on the CPU even while GPU commands are recorded (flash/gpu.c bakes a clipped or
   colour-offset draw into a layer bitmap with it) */
void BitmapData_drawPixels(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, const char *blendMode, const Rectangle *clipRect, bool smoothing);
NativeBlendMode BlendMode_fromString(const char *blend);

/* draw(source, matrix=null, colorTransform=null, blendMode=null,
   clipRect=null, smoothing=false). Nearest-neighbour sampling through the
   inverse matrix by default; `smoothing` selects bilinear filtering on the
   CPU path (axis-aligned scales) and is recorded for the GPU path's replay
   (ADAPTATION: the GPU sampler itself is nearest-neighbour). */
void BitmapData_draw(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, const char *blendMode, const Rectangle *clipRect, bool smoothing);
/* BitmapData_draw with the source's pixels replacing the target's (alpha included) instead of blending: the CPU
   player's GPUBLEND_REPLACE, honouring matrix, colour transform, clip rectangle and smoothing. */
void BitmapData_drawReplacePixels(BitmapData *self, const BitmapData *source, const Matrix *matrix,
	const ColorTransform *colorTransform, const Rectangle *clipRect, bool smoothing);

/* noise(randomSeed, low=0, high=255, channelOptions=7, grayScale=false).
   ADAPTATION: Flash's internal generator is undocumented; this uses the
   Park-Miller generator, which matches documented range/channel behaviour. */
void BitmapData_noise(BitmapData *self, int32_t randomSeed, uint32_t low, uint32_t high,
	uint32_t channelOptions, bool grayScale);

/* Bitmap/Shape stand-in for `(new Graphic).bitmapData` of embedded images.
   Loaded once from the generated asset store. */
Rectangle BitmapData_get_rect(const BitmapData *self); /* BitmapData.rect */
/* BitmapData.lock() / unlock(): a speed hint for Flash's screen updates; nothing to do here */
static inline void BitmapData_lock(BitmapData *self) { (void)self; }
static inline void BitmapData_unlock(BitmapData *self, const Rectangle *changeRect) { (void)self, (void)changeRect; }
BitmapData *Embed_bitmapData(const char *embedName);
/* a class extending BitmapData with [Embed(source=picture)]: self becomes that picture (its own copy) */
void BitmapData_fromEmbed(BitmapData *self, const char *embedName);
/* the same for the AS3 library (tools/as2c/lib_native/flash/display/NativePicture.as: Loader of a picture) */
static inline BitmapData *NativePicture_load(const char *path) { return Embed_bitmapData(path); }
/* READ AHEAD: a picture the game will likely need (the pictures of a SWF's timeline). The platform calls
   Embed_readAhead() in a frame that had time to spare: it reads the next such picture into the picture cache (half of
   Embed_cacheBytes at most), so that its first show reads no file. Microputt's score card read 17 pictures and 6 fonts
   in one frame: 120 of 166 ms in Azahar (2026-12-18). True: a file was read */
void Embed_ahead(const char *embedName);
bool Embed_readAhead(void);
/* A worker can hand over one complete native picture. True transfers the
   malloc block. Borrowed views are valid only until the next cache change. */
bool Embed_accept(const char *name, void *data, size_t bytes);
bool Embed_pending(int index, BitmapData *view);
extern uint32_t Embed_delivered; /* files from the worker taken without a copy */
extern uint32_t Embed_epoch; /* invalidates retained texture keys on restart */
static inline void NativePicture_ahead(const char *path) { Embed_ahead(path); }
/* a picture that will be shown within seconds (SwfClip.look: the timeline's next frames): read before those of Embed_ahead,
   in the order asked, and kept until it is shown (Embed_cacheBytes at most in all, beside the cache). Lume's rooms read 70 to
   80 pictures in the frame that showed them, 0.9 s in Azahar (2026-12-22) */
void Embed_soon(const char *embedName, bool likely); /* likely: some time; after the others, and it makes room for them */
static inline void NativePicture_soon(const char *path, bool likely) { Embed_soon(path, likely); }
void Embed_now(const char *embedName); /* it is placed in this frame and will be asked for when the frame is drawn: another core may read it till then */
static inline void NativePicture_now(const char *path) { Embed_now(path); }
uint32_t NativePicture_hintStamp(uint32_t previous, uint32_t evictions); /* SwfCharacter repeat suppression only */
bool NativePicture_visibleAhead(void);
void NativePicture_promote(const char *path);
bool Embed_exists(const char *embedName); /* the image is in the game's files (a missing one: false) */
/* A LARGE BUFFER FOR A MOMENT (a filter's, a mask's): malloc's, else the collector makes room for it. FlashWork_give gives it back.
   NULL: no room at all. (malloc alone finds none in the heap of a console with 64 MB: blurs and shadows were left out, @filter_no_room) */
typedef struct FlashWork { void *p; bool ofGc; } FlashWork;
void *FlashWork_take(FlashWork *w, size_t bytes);
void FlashWork_give(FlashWork *w);
extern uint32_t FlashWork_wholes; /* tests: blurs that took a second picture, or went over the whole one in strips (@blur_rows) */
extern uint32_t FlashWork_blurred; /* tests: pixels that went through FilterNative_blur (@blur_strips) */
extern bool FlashWork_fails; /* tests: malloc has no room */
static inline bool NativePicture_exists(const char *path) { return Embed_exists(path); }
/* NativePicture.piece: bd is a tile of a larger picture */
static inline void NativePicture_piece(BitmapData *bd) { if (bd != NULL) { bd->piece = true; } }
/* NativePicture.recorded(bd): is what is drawn into bd now recorded as GPU commands (a GPU surface or
   camera view while a frame is recorded)? Then pixels written straight into it are never shown:
   DisplayObject.drawContent draws vector shapes and text through a layer bitmap instead (gpu.c) */
/* A snapshot for repeated shape tests on an immutable picture. */
As3Bytes *NativePicture_alphaMask(const BitmapData *bd);
BitmapData *NativePicture_decodeJpeg(const As3Bytes *bytes);
bool NativePicture_pngDeflated(BitmapData *bd, const As3Bytes *data, int32_t depth, int32_t ctype, const As3Bytes *palette, const As3Bytes *alphas);
bool NativePicture_pngRows(BitmapData *bd, const As3Bytes *data, int32_t depth, int32_t ctype, const As3Bytes *palette, const As3Bytes *alphas);
BitmapData *NativePicture_video(const char *name, int32_t frame); /* a frame of a SWF's embedded video (video_decode.c) */
void NativePicture_videoRoom(const char *name); /* its pixels' room is taken now */
void Video_drop(void);            /* the videos' memory given back; they are opened again when asked for */
void Video_exit(void);            /* the program ends: its thread too */
void Flash_squeezeVideos(void);   /* Video_drop is called when memory runs out */
/* DisplayObject.stereoDepth (tools/as2c/lib): Stereo_enter, Stereo_leave under the library's names */
int32_t NativePicture_stereoEnter(double depth);
void NativePicture_stereoLeave(int32_t was);
bool NativePicture_recorded(const BitmapData *bd);
/* the cameras and the microphone (capture.c): flash.media.NativeCapture of tools/as2c/lib_native */
extern bool NativeCapture_allowed; /* port.json "capture" */
void NativeCapture_test(bool on);
int32_t NativeCapture_cameras(void);
bool NativeCapture_hasMicrophone(void);
int32_t NativeCapture_nearest(int32_t w, int32_t h);
bool NativeCapture_openCamera(int32_t which, int32_t w, int32_t h, int32_t fps);
void NativeCapture_closeCamera(void);
bool NativeCapture_picture(BitmapData *into);
int32_t NativeCapture_openMicrophone(int32_t rate, int32_t gain);
void NativeCapture_closeMicrophone(void);
void NativeCapture_setGain(int32_t gain);
int32_t NativeCapture_samples(As3Bytes *into);
/* What is recorded into bd between the two is cut to the rectangle (bd's pixels): a rectangular mask or a scrollRect
   without a picture of its own. They nest. false: bd is not recorded, clipEnd must not be called (flash/gpu.c) */
bool NativePicture_clipBegin(BitmapData *bd, double x, double y, double w, double h);
void NativePicture_clipEnd(void);
/* Is a picture a rectangle filled evenly (translucent too)? -1 no; else how its edges are, 2 bits each (left, top, right,
   bottom from the lowest): 0 as the inside, 1 the outermost pixels are half covered or more, 2 less than half */
int32_t NativePicture_solidEdges(const BitmapData *bd);
/* A PICTURE THE ENGINE COULD DO WITHOUT (a cache that saves time) asks here first: is there room for its pixels as things are, without
   a collection? The block is kept for it until the frame ends. No: the slower way. Such a picture must never end the program: two
   games ended for SwfClip's (Azahar, 64 MB, 2026-12-24; T: @bake_room) */
bool NativePicture_roomFor(int32_t w, int32_t h);
/* neither its pixels nor a texture of it is left (Embed_rest, and the texture went after that): a draw reads its file again */
static inline bool NativePicture_gone(const BitmapData *bd) { return bd->away && bd->gpu == NULL && bd->gpuHalf == NULL; }
/* platform/common/joblog.h: how long the library takes for a copy that it keeps (diagnosis, else nothing) */
static inline void NativePicture_keepBegin(void) { JobLog_keepBegin(); }
static inline void NativePicture_keepEnd(int32_t which, int32_t pixels, int32_t parts) { JobLog_keepEnd(which, pixels, parts); }
int32_t NativePicture_gen(const BitmapData *bd); /* changes whenever its pixels change (bd->gen) */
int32_t NativePicture_serial(const BitmapData *bd); /* which picture it is: two of them can have the same gen (bd->serial) */
/* `(new Graphic).bitmapData.width` without decoding the pixels. */
int32_t Embed_bitmapWidth(const char *embedName);
/* `new EmbeddedTextFile` (a .txt/.csv/.fgr embedded with mimeType="application/octet-stream"):
   the file's text, loaded once from <Embed_root>/<embedName>. Returns "" when the file is missing. */
const char *Embed_string(const char *embedName);
/* the embedded pictures and texts kept so far are read again from their files when next asked for (a new start of the
   game in another language: as3_embed_path finds that language's own files) */
void Embed_forget(void);
/* The last way out of a memory with room only in small holes: the pixels of every embedded picture that is as its file has it
   go, all at once, so that the holes between them close (-> how many): they are `away` until they are asked for. A picture that a
   function up the stack works on stays, and pixels someone else looks at (a view, a C function further up) */
uint32_t Embed_letGo(void);
/* A picture as it is in its file, with a texture on the GPU: its pixels go, the texture goes on being drawn, and whoever needs the
   pixels has them read again (BITMAP_PIXELS). false: not such a one, nothing changed. Lume's speech bubble was read from its
   files at every sentence, 180 ms (Azahar, 2026-12-22) */
bool Embed_rest(BitmapData *bd);
static inline bool NativePicture_rest(BitmapData *bd) { return Embed_rest(bd); }
void Embed_back(BitmapData *bd); /* away: its pixels (or packed ones) again */
/* Is it a picture nobody writes in: as its file has it, or one the program made that went to the card and is as it was then? Its texture
   may have the smallest texels that hold it (platform/3ds/gpu.c tight_page). Battle Panic's river is twenty pictures of 157x653 the
   program cut out of a clip, one byte a texel instead of four: 27 ms a frame went into sending them again and again (Azahar, 64 MB,
   2026-12-24, @still_picture) */
static inline bool BitmapData_still(const BitmapData *bd)
{
	return (bd->embedName != NULL && bd->gen == bd->embedGen) || (bd->store != 0 && bd->storeGen == bd->gen);
}
/* flash/bitmap_store.h: pictures the program made go to a file in the game's folder, about `want` bytes of them (-> how many); they are
   `away` then. storeBegin: as the program starts, the file of the last run goes */
uint32_t BitmapData_storeUrgent(size_t want);
enum { STORE_IN_WORK, STORE_SMALL, STORE_NO_FILE, STORE_WHYS };
extern uint32_t BitmapData_storeLeft[STORE_WHYS]; /* the last call: how many stayed, and why */
void BitmapData_storeBegin(void);
extern uint32_t BitmapData_storeWrites; /* tests: pictures written so far */
extern uint32_t BitmapData_storeSeeks; /* tests (@store_stays): moves in their file so far, to read */
extern bool Embed_noScratch; /* tests (@embed_again) */
/* diagnosis: the bitmaps of the lists above by what keeps their pixels in memory, a line each given to `say` */
void Bitmap_report(void (*say)(const char *line));
uint32_t Embed_kept(void); /* (tests) how many records of pictures the names lead to */
/* Math.random() seed (the platform seeds it from the clock) */
void Math_random_seed(uint32_t seed);
extern const char *Embed_root;

/* Speed profile of the drawing calls (GCC builds: the 3DS): FLASH_PROF(kind) at the top of a
   function adds the time until it returns to Flash_prof[kind], outermost call only. The platform sets
   Flash_profClock (microseconds) and prints / clears Flash_prof (platform/flash/main_3ds.c). */
enum { FLASH_PROF_FILL, FLASH_PROF_COPY, FLASH_PROF_DRAW, FLASH_PROF_COLOR, FLASH_PROF_FILTER, FLASH_PROF_NOISE,
	FLASH_PROF_SHAPE, FLASH_PROF_KINDS };
extern uint64_t (*Flash_profClock)(void);
extern uint64_t Flash_prof[FLASH_PROF_KINDS];
extern int Flash_profDepth;
/* the same time by drawing site: the kind, the target's and the source's size, and where the target was after
   the call (the stage picture, a camera view, a GPU surface, a CPU bitmap): which bitmaps cost the CPU time.
   Flash_profSitesText writes the costliest ones and clears the table (flash.c). */
void Flash_profSite(int kind, const BitmapData *target, const BitmapData *source, uint64_t us);
/* files of the game read (pictures, fonts): microseconds and how many, added up (the platform reads the change of a
   slow frame: was it reading?). Flash_fileClock() before, Flash_fileDone(that, the file's name) after a read */
extern uint64_t Flash_fileUs;
extern uint32_t Flash_fileReads;
uint64_t Flash_fileClock(void);
void Flash_fileDone(uint64_t since, const char *name);
extern char Flash_slowFiles[160]; /* " name ms," for each that took 20 ms or more, until the platform empties it */
void Flash_profSitesText(char *out, size_t n, double frames);
/* flash/work.h: the work that is slow on the console, counted on the PC (FLASH_WORK=1, tools/speed_check.py) */
extern bool Flash_workOn;
extern int Flash_workKind;
void Flash_workToCpu(const BitmapData *bd);
void Flash_workFrame(void);
void Flash_workPlayer(bool begins);
#if defined(__GNUC__) && !defined(__clang__)
#ifdef PORT_FRAME_TRACE
#include "../platform/common/frame_trace.h"
static inline void flash_filter_end(FtScope *s)
{
	FT_STOP(*s, FT_OK, 0);
}
#define FLASH_FILTER_TRACE(k) FtScope _filterTrace __attribute__((cleanup(flash_filter_end))) = \
	(Ft_main.active && ((k) == FLASH_PROF_FILTER || (Ft_main.peak && ((k) == FLASH_PROF_COPY || (k) == FLASH_PROF_DRAW))) ? \
		Ft_start((k) == FLASH_PROF_FILTER ? FT_FILTER : (k) == FLASH_PROF_COPY ? FT_COPY : FT_BLIT, 0, 0, 0, __LINE__) : (FtScope){0, 0});
#else
#define FLASH_FILTER_TRACE(k)
#endif
typedef struct FlashProf { int kind; uint64_t t0; const BitmapData *target, *source; } FlashProf;
static inline void flash_prof_end(FlashProf *p)
{
	if (p->kind >= 0) {
		uint64_t us = Flash_profClock() - p->t0;
		Flash_prof[p->kind] += us;
		Flash_profSite(p->kind, p->target, p->source, us);
		Flash_profDepth = 0;
	}
}
#define FLASH_PROF(k, target, source) FLASH_FILTER_TRACE(k) FlashProf _prof __attribute__((cleanup(flash_prof_end))) = { \
	(Flash_profClock != NULL && Flash_profDepth++ == 0) ? (k) : -1, Flash_profClock != NULL ? Flash_profClock() : 0, (target), (source)}
#else
#define FLASH_PROF(k, target, source) ((void)(Flash_workKind = (k)))
#endif

/* TCP sockets (net_socket.c): flash.net.NativeSocket of tools/as2c/lib_native, a number each. state: 0 being made, 1 connected,
   2 the other side closed it, 3 it failed */
extern bool NativeSocket_allowed; /* port.json "network" */
int32_t NativeSocket_open(const char *host, int32_t port);
int32_t NativeSocket_state(int32_t id);
int32_t NativeSocket_receive(int32_t id, As3Bytes *into);
int32_t NativeSocket_send(int32_t id, As3Bytes *from, uint32_t at);
void NativeSocket_close(int32_t id);
int32_t NativeSocket_listen(int32_t port);
int32_t NativeSocket_accept(int32_t id);
int32_t NativeSocket_port(int32_t id);

#endif
