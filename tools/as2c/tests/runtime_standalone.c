/* runtime_standalone.c: the AS3 runtime and the collector ALONE - no Flash class, no game (run_tests.py
 * "standalone"). It provides what a program has to: the translated class table (empty here; a game's is
 * game/gen/classes.c), the engine's reflection table, the embed root and the Flash layer's embed object and geometry.
 * If this builds, as3/ depends on neither flash/ nor platform/.
 */
#include "as3/as3rt.h"

const As3Class *const As3_classTable[] = {NULL};
const As3ClassInfo *const As3_engineReflectTable = NULL;
const char *Embed_root = NULL;
Any (*as3_embed_object)(const char *embedName) = NULL;
const char *(*as3_embed_string)(const char *embedName) = NULL;

/* flash/geom.c: a method of a Point or Rectangle called by its name. None is made without the Flash layer */
bool As3_geomCall(Any object, const char *name, int argc, const Any *argv, Any *out)
{
	return false;
}

int main(void)
{
	int anchor;
	as3_gc_set_stack_base((const char *)&anchor + 256);
	As3List *l = List_new();
	for (int i = 0; i < 1000; i++) {
		List_push(l, any_num(i * 2));
	}
	as3_gc_enabled = true;
	as3_gc_collect();
	int got = (int)any_to_num(List_get(l, 999));
	printf("standalone: %u items, last %d\n", (unsigned)l->length, got);
	return l->length == 1000 && got == 1998 ? 0 : 1;
}
