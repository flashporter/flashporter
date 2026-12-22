/* Relief: pictures and tile maps with a depth for every pixel, for the 3D slider. The depth maps are by iw3 (Depth Anything;
   tools/pictures/relief.py), grey PNG files in the game's port/depth/, as the model made them: one value 0 (far) .. 255 (near) for each
   pixel, no steps. `port.py assets` packs them into assets/_depth/. The left eye is the game's own picture, pixel for pixel; the
   right eye gets a picture of its own (flash.h Stereo_picture). */
#ifndef RELIEF_H
#define RELIEF_H
#include "flash/flash.h"

/* ONE PICTURE: a big painted one, or the frames of an animation. Until Stereo_lie() the sprite that is drawn, a bitmap of w x h, has
   the depth map `name` (its frames lie below each other in the PNG: name@<height of a frame>.png). farthest, nearest: the
   shifts of 0 and 255 in pixels at a Stereo_maxShift of 8. false: there is no such map or frame, nothing changes */
bool Relief_picture(const char *name, int frame, int w, int h, float farthest, float nearest);
/* a smaller picture of w x h that lies at x, y of that frame's picture (a piece of it drawn again over what stands before it): it
   gets that part of the same depth map, so it matches the picture under it. A part past the edge goes on as the edge */
bool Relief_part(const char *name, int frame, int w, int h, int x, int y, float farthest, float nearest);
/* the shift at pixel x, y of that frame's picture, with farthest and nearest as Relief_picture's (the edge past it); `none` when
   there is no such depth map. For what stands on the picture (a ball, a flag): its foot there */
float Relief_shiftAt(const char *name, int frame, int x, int y, float farthest, float nearest, float none);
/* the shifts of the whole frame, row by row, into out[count] (count: its width * height, the grid of a Stereo_field). false,
   and out is not touched: there is no such depth map, or it has another size */
bool Relief_shifts(const char *name, int frame, float farthest, float nearest, float *out, int count);

/* A TILE MAP whose rooms each have a depth map (a game seen from above, Anodyne): one frame of the file is one room. The whole
   room is one picture, so a tree, a wall or a cave goes from tile to tile without an edge */
typedef struct Relief {
	const void *map;                      /* whose tiles: a name for the pictures that are kept */
	BitmapData *sheet;                    /* the tiles, in rows; tile 0 is empty */
	int tileW, tileH, cols, rows;         /* a tile in pixels, the map in tiles */
	int (*tile)(const void *map, int col, int row);
	const char *depth;                    /* the depth map */
	int first, across;                    /* its frame for the room in the map's corner; how many of its frames are a row of rooms */
	float farthest, nearest;              /* as Relief_picture's */
	float floor;                          /* the shift of what one walks on: a whole number of pixels, or sprites on it would swim */
} Relief;

/* the map with its corner at x, y of dst. Draws only what is seen. */
void Relief_draw(BitmapData *dst, const Relief *r, int x, int y);
/* the shift at a pixel of the map (as farthest and nearest are); floor where there is no depth map */
float Relief_at(const Relief *r, int x, int y);
/* a sprite of w x h that belongs to the map (a door in a wall, a lid on a hole) and lies with its corner at x, y of it: it gets the
   depth of the map's own pixels until Stereo_lie(). false: there is none there */
bool Relief_on(const Relief *r, int x, int y, int w, int h);
/* a TALL sprite of w x h that stands upright, its feet at row `foot` of it (Stereo_stand does it in rows of whole pixels, which is sharper
   for a small one; on a tree one sees the steps): until Stereo_lie(). feet, nearest: shifts; rise: of shift for one pixel of height */
void Relief_stand(int w, int h, int foot, float feet, float rise, float nearest);

#endif
