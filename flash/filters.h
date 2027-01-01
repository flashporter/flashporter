#ifndef FLASHPORTER_FLASH_FILTERS_H
#define FLASHPORTER_FLASH_FILTERS_H
#include "flash.h"

void Matrix_createGradientBox(Matrix *m, Number width, Number height, Number rotation, Number tx, Number ty);

/* the AS3 library's Graphics polygon fill (tools/as2c/lib/flash/display/Graphics.as), in C: flash/raster.c */
struct As3List;
/* a GPUCMD_TRI on the CPU (flash/raster.c): corners v, src pixel -> dst pixel m, colour multipliers mul */
void GraphicsRaster_triangle(BitmapData *dst, const Number v[6], const BitmapData *src, const Number m[6], const Number mul[4]);
void GraphicsRaster_fillPolygon(BitmapData *target, struct As3List *pts, struct As3List *fill, struct As3List *m, struct As3List *ct);
/* the fill is drawn by the GPU itself when target is recorded (flash/raster.c) */
void GraphicsRaster_stageBitmap(BitmapData *bd);
void GraphicsRaster_measured(BitmapData *bd); /* its size is in someone's bounds: dispose() is seen by them */
uint32_t GraphicsRaster_displayStamp(void);
struct As3Object *GraphicsRaster_shownAt(uint32_t stamp);
int32_t GraphicsRaster_shownKind(uint32_t stamp);
void GraphicsRaster_shownChildren(const void *container);
As3List *GraphicsRaster_pointsNew(void);
void GraphicsRaster_pointsClear(As3List *points);
void GraphicsRaster_pointsAdd(As3List *to, const As3List *from, Number a, Number b, Number c, Number d, Number tx, Number ty);
void GraphicsRaster_pointsCorners(As3List *to, Number l, Number t, Number r, Number bo, Number a, Number b, Number c, Number d, Number tx, Number ty);
void GraphicsRaster_pointsFew(As3List *points);
bool GraphicsRaster_pointsBox(const As3List *points, Number a, Number b, Number c, Number d, Number tx, Number ty);
Number GraphicsRaster_boxL(void);
Number GraphicsRaster_boxT(void);
Number GraphicsRaster_boxR(void);
Number GraphicsRaster_boxB(void);
uint32_t GraphicsRaster_shownKept(void);
/* flash/bitmap_sheet.h, for DisplayObject.drawOnto */
BitmapData *GraphicsRaster_smallOf(BitmapData *target);
void GraphicsRaster_smallDrawn(BitmapData *target);
bool GraphicsRaster_sheets(BitmapData *target);
BitmapData *GraphicsRaster_sheetPart(BitmapData *target, Number l, Number t, Number r, Number b);
int32_t GraphicsRaster_sheetX(void);
int32_t GraphicsRaster_sheetY(void);
bool GraphicsRaster_sheetBack(BitmapData *target, BitmapData *part, int32_t x, int32_t y);
bool GraphicsRaster_sheetStrip(BitmapData *target, BitmapData *part, int32_t x, int32_t y);
BitmapData *GraphicsRaster_maskLayer(BitmapData *target, int32_t w, int32_t h);
void GraphicsRaster_maskDone(BitmapData *layer);
Number GraphicsRaster_shownScale(void);
BitmapData *GraphicsRaster_filterLayer(BitmapData *target, int32_t w, int32_t h);
bool GraphicsRaster_filterAttach(BitmapData *owner, BitmapData *s1, BitmapData *s2);
void GraphicsRaster_filterDone(BitmapData *owner);
void GraphicsRaster_filterStep(int32_t step);
void GraphicsRaster_filterFree(BitmapData *bd);
void GraphicsRaster_filterSource(BitmapData *bd);
bool GraphicsRaster_strokeLine(BitmapData *target, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color);
void GraphicsRaster_face(struct As3List *fill);
bool GraphicsRaster_triangles(BitmapData *target, struct As3List *paths, struct As3List *m, struct As3List *ct);
bool GraphicsRaster_polygons(BitmapData *target, struct As3List *paths, struct As3List *m, struct As3List *ct, int32_t most);
bool GraphicsRaster_recordable(BitmapData *target, struct As3List *pts, struct As3List *fill, struct As3List *m, struct As3List *ct);

void BitmapData_perlinNoise(BitmapData *self, Number baseX, Number baseY, uint32_t numOctaves, int32_t randomSeed,
	bool stitch, bool fractalNoise, uint32_t channelOptions, bool grayScale, const Point *offsets, uint32_t offsetCount);

/* a DisplacementMapFilter's values (FilterNative_displacement passes them on) */
typedef struct NativeDisplacementMapFilter {
	BitmapData *mapBitmap;
	Point mapPoint;
	uint32_t componentX, componentY;
	Number scaleX, scaleY;
	const char *mode;
	uint32_t color;
	Number alpha;
} NativeDisplacementMapFilter;
#define DisplacementMapFilterMode_COLOR "color"
void BitmapData_applyDisplacementFilter(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, const NativeDisplacementMapFilter *f);
void BitmapData_applyColorMatrixFilter(BitmapData *self, const BitmapData *source, Rectangle sourceRect,
	Point destPoint, const Number matrix[20]);
/* matrix: 4 rows of 5 (r g b a offset) */

/* for the AS3 library's ColorMatrixFilter / DisplacementMapFilter (tools/as2c/lib_native/flash/filters/
   FilterNative.as): the same C work as above, the filter's values passed one by one */
struct As3List;
void FilterNative_colorMatrix(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	struct As3List *matrix);
void FilterNative_displacement(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	BitmapData *mapBitmap, Point mapPoint, uint32_t componentX, uint32_t componentY, Number scaleX, Number scaleY,
	const char *mode, uint32_t color, Number alpha);
void FilterNative_blur(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	Number blurX, Number blurY, int32_t quality);
void FilterNative_shadow(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	uint32_t color, Number alpha, Number blurX, Number blurY, Number strength, int32_t quality,
	Number dx, Number dy, bool inner, bool knockout, bool hideObject);
void FilterNative_gradient(BitmapData *target, const BitmapData *source, Rectangle sourceRect, Point destPoint,
	struct As3List *colors, struct As3List *alphas, struct As3List *ratios, Number blurX, Number blurY, Number strength, int32_t quality,
	Number dx, Number dy, bool bevel, int32_t place, bool knockout);

/* Platform hook: run fn over rows [0, rows) possibly split across cores
   (fn(ctx, y0, y1) for disjoint ranges); NULL = single thread. */
extern void (*FlashParallel_split)(void (*fn)(void *ctx, int32_t y0, int32_t y1), void *ctx, int32_t rows);

#endif
