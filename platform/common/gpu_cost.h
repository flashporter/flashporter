/* WHAT A FRAME COSTS THE GPU, FROM ITS DRAWS. Azahar draws with the PC's graphics card and says 0.3 ms for every frame (C3D_GetDrawingTime),
 * so a run in it does not show a scene that is too much for the console's GPU: Kingdom's took 21 ms on a New 3DS. This counts the work in the
 * command lists and gives the time by the factors that CitroGX measured there (EstebanPdN, MIT, docs/book/10-cost.md: 3,539 draws on
 * a New 3DS, half of them within 11.2 %): a pixel, a triangle, a vertex, and a KB of texels that comes from the linear heap.
 *
 * Tried on five plays of a person on a New 3DS with 3D on (December 2026), the same recordings in Azahar with this counter: what was missing
 * grew with the texels read from video memory, 0.6 ms a MB (GPU_COST_VRAM_KB_NS, ours). With it LevelUp 7.9 ms estimated and 7.9 measured, Snailiad 9.4 to 10.5
 * and 9.3 to 11.7, Kingdom 19.5 to 21.5 and 20.4 to 21.5.
 *
 * [estimated]: a number of this file is never a measurement of the console. */
#ifndef GPU_COST_H
#define GPU_COST_H
#include <math.h>
#include <stdint.h>

#define GPU_COST_PIXEL_NS 5.3f
#define GPU_COST_TRIANGLE_NS 143.0f /* 27 pixels */
#define GPU_COST_VERTEX_NS 60.0f    /* 49 pixels with a program of 130 instructions, 1.5 ns each; citro2d's has some twenty */
#define GPU_COST_KB_NS 1230.0f      /* 232 pixels */
#define GPU_COST_VRAM_KB_NS 600.0f  /* (from our own logs, above) */
#define GPU_COST_LINE 64            /* bytes the texture cache reads at once at most for one pixel of a picture made much smaller */

typedef struct GpuCost {
	double pixels, linearKB, vramKB;
	uint32_t triangles, vertices, draws;
} GpuCost;

static inline float GpuCost_ms(const GpuCost *c)
{
	return (float)((c->pixels * GPU_COST_PIXEL_NS + c->triangles * GPU_COST_TRIANGLE_NS + c->vertices * GPU_COST_VERTEX_NS + c->linearKB * GPU_COST_KB_NS + c->vramKB * GPU_COST_VRAM_KB_NS) / 1e6);
}

/* one quad, its corners in pixels of the target, cut to x0..y1; u, v in texels of a texture with so many bits a texel */
static inline void GpuCost_quad(GpuCost *c, const float x[4], const float y[4], const float u[4], const float v[4], float x0, float y0, float x1, float y1,
	int texelBits, int vram)
{
	/* corners: left top, right top, left bottom, right bottom */
	const float area = fabsf((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]));
	float l = x[0], r = x[0], t = y[0], b = y[0], ul = u[0], ur = u[0], vt = v[0], vb = v[0];
	for (int i = 1; i < 4; i++) {
		l = fminf(l, x[i]), r = fmaxf(r, x[i]), t = fminf(t, y[i]), b = fmaxf(b, y[i]);
		ul = fminf(ul, u[i]), ur = fmaxf(ur, u[i]), vt = fminf(vt, v[i]), vb = fmaxf(vb, v[i]);
	}
	c->triangles += 2, c->vertices += 4;
	const float whole = (r - l) * (b - t);
	const float w = fminf(r, x1) - fmaxf(l, x0), h = fminf(b, y1) - fmaxf(t, y0);
	if (whole <= 0 || w <= 0 || h <= 0) {
		return;
	}
	const float part = w * h / whole;
	const double pixels = area * part;
	c->pixels += pixels;
	const double read = (double)(ur - ul) * (vb - vt) * part * texelBits / 8, most = pixels * GPU_COST_LINE;
	*(vram ? &c->vramKB : &c->linearKB) += (read < most ? read : most) / 1024;
}
#endif
