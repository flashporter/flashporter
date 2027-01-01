/* SMOOTH EDGES: the scene at twice its size on both axes, and the mean of four of its pixels for each pixel of the screen.

   Flash smooths the edges of what a program draws (StageQuality.HIGH). The GPU does not: the triangles of a drawing
   (flash/raster_polygons.h), of a 3D scene in a 2D game and the rim of a turned picture end in steps. The 3DS's GPU has nothing
   for it, but it can draw larger than the screen, and a picture shown at half its size with the texture unit's smoothing is just
   that mean: a pixel's middle lies between four texels. It costs 2 MB of the 6 MB of video memory and four times the pixels, and
   pixel art gains nothing, so a game asks for it (port.json "smooth") and gets the plain scene whenever the room is wanted for
   something else. platform/3ds/gpu.c; test @smooth_scene */
#ifndef SMOOTHSCENE_H
#define SMOOTHSCENE_H
#include <stdbool.h>
#include "gpuview.h"

#define SMOOTH_TEXTURE 1024 /* the GPU's largest texture */

/* scene pixels for one that is shown, on each axis: 2 or 1. other: shown 1:1 as it is (Port_windowed, Port_tall), for two eyes, or
   with a Stage3D picture, which smooths its own edges (stage3d_pica.inc s3d_prepare_targets) */
static inline int SmoothScene_times(bool wanted, bool other, int w, int h)
{
	return wanted && !other && w > 0 && h > 0 && w * 2 <= SMOOTH_TEXTURE && h * 2 <= SMOOTH_TEXTURE ? 2 : 1;
}

/* a view of the picture, in a scene so many times as large */
static inline PortView SmoothScene_view(PortView v, int times)
{
	v.x *= (float)times, v.y *= (float)times, v.w *= (float)times, v.h *= (float)times;
	v.scale *= (float)times;
	return v;
}

/* how large the picture (w x h, whatever the scene's size) is on the upper screen: as large as fits; one that is a little smaller than
   the screen stays 1:1 (sharp pixels) */
static inline float SmoothScene_fit(float w, float h)
{
	const float sx = 400.0f / w, sy = 240.0f / h, s = sx > sy ? sy : sx;
	return s > 1.0f && s < 2.0f ? 1.0f : s;
}
#endif
