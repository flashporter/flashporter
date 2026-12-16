/* a window on a map: mapview.h */
#include "mapview.h"
#include "../../as3/as3.h" /* as3_floor */
#include <math.h>

/* the middle of the window so that the map fills it; a map that is smaller stands in the middle */
static double inside(double at, double window, double map)
{
	if (window >= map) {
		return map / 2;
	}
	return at < window / 2 ? window / 2 : at > map - window / 2 ? map - window / 2 : at;
}

void MapView_step(MapView *v, int w, int h, double mapW, double mapH, double hereX, double hereY, bool touching, int penX, int penY,
	int *left, int *top)
{
	if (v->zoom <= 0) {
		v->zoom = 1;
	}
	double ww = w / v->zoom, hh = h / v->zoom;
	if (!v->started) {
		v->started = true;
		v->x = hereX, v->y = hereY;
	}
	if (touching) {
		if (v->held && (penX != v->penX || penY != v->penY)) {
			v->x -= (penX - v->penX) / v->zoom, v->y -= (penY - v->penY) / v->zoom;
			v->away = true;
		}
		v->penX = penX, v->penY = penY;
		v->fromX = hereX, v->fromY = hereY;
	} else if (v->away && fabs(hereX - v->fromX) + fabs(hereY - v->fromY) > 24 / v->zoom) {
		v->away = false; /* the player goes on: back to him */
	}
	v->held = touching;
	if (!v->away && !touching) { /* (nearer than half a pixel: there) */
		double dx = inside(hereX, ww, mapW) - v->x, dy = inside(hereY, hh, mapH) - v->y;
		v->x += fabs(dx) * v->zoom < 0.5 ? dx : dx * 0.2;
		v->y += fabs(dy) * v->zoom < 0.5 ? dy : dy * 0.2;
	}
	v->x = inside(v->x, ww, mapW), v->y = inside(v->y, hh, mapH);
	*left = (int)as3_floor(w / 2.0 - v->x * v->zoom + 0.5);
	*top = (int)as3_floor(h / 2.0 - v->y * v->zoom + 0.5);
}

bool MapView_zoom(MapView *v, const double *zooms, int count, int step)
{
	if (count <= 0 || step == 0) {
		return false;
	}
	if (step > 0) {
		int i = 0;
		while (i < count && zooms[i] <= v->zoom) {
			i++;
		}
		if (i >= count) {
			return false;
		}
		v->zoom = zooms[i];
		return true;
	}
	int i = count - 1;
	while (i >= 0 && zooms[i] >= v->zoom) {
		i--;
	}
	if (i < 0) {
		return false;
	}
	v->zoom = zooms[i];
	return true;
}
