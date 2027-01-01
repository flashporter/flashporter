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

bool Pen_aim(Pen *pen, bool touching, double x, double y, bool button, double tapRoom)
{
	if (pen->ended) { /* the click of a tap is over */
		pen->ended = pen->aims = false;
		pen->phase = PEN_UP;
		return false;
	}
	if (touching) {
		if (pen->phase == PEN_UP) {
			pen->aims = true, pen->noTap = false, pen->frames = 0;
			pen->beganX = x, pen->beganY = y;
		}
		pen->x = x, pen->y = y;
		pen->frames++;
		const double dx = x - pen->beganX, dy = y - pen->beganY;
		pen->noTap = pen->noTap || button || dx * dx + dy * dy > tapRoom * tapRoom;
		pen->phase = button ? PEN_DOWN : PEN_OVER;
		return button;
	}
	if (pen->phase == PEN_DOWN && button) {
		return true; /* the stylus is gone, the button is still held */
	}
	if (pen->phase == PEN_OVER && !pen->noTap && pen->frames <= PEN_TAP_FRAMES) {
		pen->phase = PEN_DOWN;
		pen->ended = true;
		return true;
	}
	pen->phase = PEN_UP;
	pen->aims = false;
	return false;
}
