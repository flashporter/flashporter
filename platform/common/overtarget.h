/* The object under the mouse, and whether it is still on the stage (platform/flash/flash_port.c; test @mouse_left) */
#ifndef OVERTARGET_H
#define OVERTARGET_H
#include "as3/as3rt.h"

static inline Any OverTarget_parent(Any o)
{
	return o.tag == ANY_T_OBJ && dyn_has(o, any_str("parent")) ? dyn_get(o, "parent") : ANY_NULL;
}

/* container is o or one of its parents */
static inline bool OverTarget_inside(Any o, Any container)
{
	for (; o.tag == ANY_T_OBJ; o = OverTarget_parent(o)) {
		if (o.u.p == container.u.p) {
			return true;
		}
	}
	return false;
}

/* The object the mouse was over has left the stage (its screen was changed): it is told nothing, as in Flash, and is not kept.
   Growcube's old game, 7 MB, lived on after "again" until the next touch (2026-12-22). */
static inline void OverTarget_keep(Any *o, Any stage)
{
	if (o->tag == ANY_T_OBJ && !OverTarget_inside(*o, stage)) {
		*o = ANY_NULL;
	}
}
#endif
