/* the stylus as a mouse: pen.h */
#include "pen.h"

bool Pen_step(Pen *pen, bool touching, double x, double y, bool onRelease)
{
	if (pen->phase == PEN_UP) {
		if (!touching) {
			return false;
		}
		pen->phase = PEN_OVER;
		pen->onRelease = onRelease;
		pen->x = x, pen->y = y;
		return false;
	}
	if (pen->phase == PEN_OVER) {
		if (touching) {
			pen->x = x, pen->y = y;
		}
		if (pen->onRelease && touching) {
			return false;
		}
		pen->ended = !touching;
		pen->phase = PEN_DOWN; /* (also when the touch was one frame long: no tap is lost) */
		return true;
	}
	if (pen->ended) {
		if (!touching) {
			pen->phase = PEN_UP;
			return false;
		}
		/* a new touch right after one that ended on release starts as a new touch: its first frame only
		   moves the mouse there (the next frame goes OVER, then DOWN), and the old position stays until then */
		pen->ended = false;
		pen->phase = PEN_UP;
		return false;
	}
	if (touching) {
		pen->x = x, pen->y = y;
		return true;
	}
	pen->phase = PEN_UP;
	return false;
}
