/* @avm1_by_script: the timeline's later tags do not move, scale or fade a clip that a script moved, scaled, turned or faded (Flash;
   Ruffle: transformed_by_script); after a script set only its colour (Color.setRGB) they still move it, and leave the colour
   (IsaacRecomp, from the original game in Flash Player). _visible takes nothing over. Not run in Flash Player here. */
static int check_avm1_by_script(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const int32_t first[] = {0, 0, 0, 0};
	static const unsigned char *const empty[] = {NULL};
	static const uint32_t lengths[] = {0};
	/* frame 1 puts clip 7 at (10, 0), frame 2 moves it to (20, 0) at half alpha (128 / 256), frame 3 to (30, 0) */
	static const Avm1Place places[] = {{.frame = 1, .depth = 1, .id = 7, .name = "kid", .x = 10, .sx = 1, .sy = 1, .hasMatrix = true},
		{.frame = 2, .depth = 1, .id = -1, .x = 20, .sx = 1, .sy = 1, .hasMatrix = true, .alphaPlusOne = 129},
		{.frame = 3, .depth = 1, .id = -1, .x = 30, .sx = 1, .sy = 1, .hasMatrix = true}};
	static const int32_t kidFirst[] = {0, 0};
	static const Avm1ClipData clips[] = {{0, 3, first, empty, lengths, NULL, places, 3, NULL, NULL, 0},
		{7, 1, kidFirst, empty, lengths, NULL, NULL, 0, NULL, NULL, 0}};
	static const struct { const char *set; Number value, x, alpha; } cases[] = {{NULL, 0, 30, 50}, {"_visible", 0, 30, 50}, {"_x", 5, 5, 100},
		{"_alpha", 25, 10, 25}, {"_rotation", 45, 10, 100}, {"_xscale", 200, 10, 100}, {"_x", NAN, 30, 50}, {"colour", 255, 30, 100}};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		Avm1 *vm = Avm1_new();
		Any root = Avm1Movie_new(vm, clips, 2), kid = Dict_get(root.u.p, any_str("kid")), out;
		if (kid.tag != ANY_T_OBJ) {
			printf("the clip was not placed\n");
			return 1;
		}
		if (cases[i].set != NULL && cases[i].set[0] == 'c') {
			Any colour = any_obj(Dict_new()), rgb = any_num(cases[i].value);
			Dict_set(colour.u.p, any_str("__proto__"), any_obj(vm->colorProto));
			Dict_set(colour.u.p, any_str("@colorTarget"), kid);
			Avm1_callMethodArgs(vm, colour, "setRGB", 1, &rgb, &out);
		} else if (cases[i].set != NULL) {
			Avm1_storeMember(kid, any_str(cases[i].set), any_num(cases[i].value));
		}
		Avm1Clip_gotoAndStop(vm, root, 2);
		Avm1Clip_gotoAndStop(vm, root, 3);
		Number x = any_to_num(Avm1_loadMember(kid, any_str("_x"))), alpha = any_to_num(Avm1_loadMember(kid, any_str("_alpha")));
		if (x != cases[i].x || alpha != cases[i].alpha) {
			printf("after %s = %g: _x %g and _alpha %g, not %g and %g\n", cases[i].set != NULL ? cases[i].set : "nothing", cases[i].value, x, alpha,
				cases[i].x, cases[i].alpha);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}
