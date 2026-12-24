/* @avm1_hit_root: the point of clip.hitTest(x, y, shapeFlag) is in _root's space, so moving or scaling _root does not change
   the answer (Flash 32: rows C and E of avm1_hittest_shape_stale_matrix of SWFRecomp-CC). It was taken as the Stage's. */
static int check_avm1_hit_root(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), clip = Avm1Clip_new(vm, root, "clip"), out;
	dyn_callv(Dict_gets(root.u.p, "@display"), "addChild", 1, (Any[]){Dict_gets(clip.u.p, "@display")});
	static const struct { const char *name; int argc; Number args[2]; } square[] = {{"beginFill", 1, {255}}, {"moveTo", 2, {0, 0}},
		{"lineTo", 2, {100, 0}}, {"lineTo", 2, {100, 100}}, {"lineTo", 2, {0, 100}}, {"lineTo", 2, {0, 0}}, {"endFill", 0, {0}}};
	for (unsigned i = 0; i < sizeof square / sizeof *square; i++) {
		Any args[] = {any_num(square[i].args[0]), any_num(square[i].args[1])};
		Avm1_callMethodArgs(vm, clip, square[i].name, square[i].argc, args, &out);
	}
	Avm1_storeMember(clip, any_str("_x"), any_num(100));
	static const struct { const char *name; Number value; } roots[] = {{"_x", 0}, {"_x", 100}, {"_xscale", 225}, {"_rotation", 90}};
	static const struct { Number x, y; bool hit; } points[] = {{150, 50, true}, {250, 50, false}, {50, 50, false}, {150, 150, false}};
	for (unsigned r = 0; r < sizeof roots / sizeof *roots; r++) {
		Avm1_storeMember(root, any_str(roots[r].name), any_num(roots[r].value));
		for (unsigned p = 0; p < 2 * sizeof points / sizeof *points; p++) {
			Any args[] = {any_num(points[p / 2].x), any_num(points[p / 2].y), any_bool(p % 2 != 0)};
			Avm1_callMethodArgs(vm, clip, "hitTest", 3, args, &out);
			if (any_to_bool(out) != points[p / 2].hit) {
				printf("_root.%s = %g: hitTest(%g, %g, %s) is %s\n", roots[r].name, roots[r].value, points[p / 2].x, points[p / 2].y,
					p % 2 != 0 ? "true" : "false", points[p / 2].hit ? "false" : "true");
				return 1;
			}
		}
	}
	Any nowhere[] = {ANY_UNDEF, any_num(50), any_bool(true)};
	Avm1_callMethodArgs(vm, clip, "hitTest", 3, nowhere, &out);
	if (any_to_bool(out)) {
		printf("a point without a place is hit\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}
