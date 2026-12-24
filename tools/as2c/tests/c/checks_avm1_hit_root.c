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

/* @avm1_hit_pixel: hitTest(x, y, true) asks for a whole Stage pixel, and an edge is in at the top and right, out at the left and
   bottom. Rows of Flash 32's avm1_hittest_drawing_edge_rule (SWFRecomp-CC), which has 140 of them. */
static int check_avm1_hit_pixel(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const struct { Number box[4], x, y; bool hit; } rows[] = {
		{{100, 20, 200, 120}, 100, 70, false}, {{100, 20, 200, 120}, 100.5, 70, false}, {{100, 20, 200, 120}, 100.55, 70, true},
		{{100, 20, 200, 120}, 200.54, 70, true}, {{100, 20, 200, 120}, 200.55, 70, false}, {{100, 20, 200, 120}, 150, 19.5, true},
		{{100, 20, 200, 120}, 150, 119.5, false}, {{230.5, 20.5, 330.5, 120.5}, 230.54, 71, false},
		{{230.5, 20.5, 330.5, 120.5}, 281, 120.54, true}, {{360.1, 20.1, 460.9, 120.9}, 460.55, 71, true},
		{{360.1, 20.1, 460.9, 120.9}, 411, 19.5, true}, {{490.15, 20.15, 590.85, 120.85}, 590.55, 71, false},
		{{490.15, 20.15, 590.85, 120.85}, 541, 20, false}, {{490.15, 20.15, 590.85, 120.85}, 541, 20.55, true}};
	for (unsigned i = 0; i < sizeof rows / sizeof *rows; i++) {
		const Number *b = rows[i].box;
		const Number corners[5][2] = {{b[0], b[1]}, {b[2], b[1]}, {b[2], b[3]}, {b[0], b[3]}, {b[0], b[1]}};
		Avm1 *vm = Avm1_new();
		Any clip = Avm1Clip_new(vm, ANY_UNDEF, "clip"), colour = any_num(255), out;
		Avm1_callMethodArgs(vm, clip, "beginFill", 1, &colour, &out);
		for (int k = 0; k < 5; k++) {
			Any to[] = {any_num(corners[k][0]), any_num(corners[k][1])};
			Avm1_callMethodArgs(vm, clip, k == 0 ? "moveTo" : "lineTo", 2, to, &out);
		}
		Avm1_callMethodArgs(vm, clip, "endFill", 0, NULL, &out);
		Any args[] = {any_num(rows[i].x), any_num(rows[i].y), any_bool(true)};
		Avm1_callMethodArgs(vm, clip, "hitTest", 3, args, &out);
		if (any_to_bool(out) != rows[i].hit) {
			printf("row %u: hitTest(%g, %g, true) is %s\n", i, rows[i].x, rows[i].y, rows[i].hit ? "false" : "true");
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}
