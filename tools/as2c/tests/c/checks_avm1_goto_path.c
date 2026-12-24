/* @avm1_goto_path: gotoAndStop, gotoAndPlay and the GotoFrame2 action with a clip's path before the frame ("kid:2", "kid.b"), and
   with a number that is not whole: 2.5 is frame 5 of the clip "2", so nothing goes anywhere. The rule is Ruffle's (avm1
   movie_clip.rs goto_frame), as IsaacRecomp has it (frameFromValue); not run in Flash Player. */
static int check_avm1_goto_path(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const int32_t first[] = {0, 0, 0, 0, 0};
	static const unsigned char *const empty[] = {NULL};
	static const uint32_t lengths[] = {0};
	static const char *const labels[] = {NULL, "b", NULL, "c.d"};
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), kid = Avm1Clip_new(vm, root, "kid"), out;
	Dict_set(root.u.p, any_str("kid"), kid);
	Avm1Clip_setTimeline(root, 4, first, empty, lengths, labels, NULL, 0);
	Avm1Clip_setTimeline(kid, 4, first, empty, lengths, labels, NULL, 0);
	const struct { Any to; int root, kid; } gotos[] = {{any_num(3), 3, 1}, {any_str("b"), 2, 1}, {any_str("c.d"), 4, 1}, {any_num(2.5), 1, 1},
		{any_str("kid:2"), 1, 2}, {any_str("kid.3"), 1, 3}, {any_str("kid:B"), 1, 2}, {any_str("kid:c.d"), 1, 1}, {any_str("none:2"), 1, 1},
		{any_str("kid:x"), 1, 1}, {any_str("none"), 1, 1}, {ANY_UNDEF, 1, 1}};
	static const unsigned char action[] = {0x9f, 1, 0, 0};
	for (unsigned i = 0; i < 3 * sizeof gotos / sizeof *gotos; i++) {
		const int at = (int)(i / 3);
		Avm1Clip_gotoAndStop(vm, root, 1);
		Avm1Clip_gotoAndStop(vm, kid, 1);
		if (i % 3 == 2) {
			vm->thisArg = root;
			List_push(vm->stack, gotos[at].to);
			Avm1_run(vm, action, sizeof action);
		} else {
			Avm1_callMethodArgs(vm, root, i % 3 == 0 ? "gotoAndStop" : "gotoAndPlay", 1, &gotos[at].to, &out);
		}
		int r = (int)any_to_num(Dict_gets(root.u.p, "_currentframe")), k = (int)any_to_num(Dict_gets(kid.u.p, "_currentframe"));
		if (r != gotos[at].root || k != gotos[at].kid) {
			printf("goto %s (%u): root at %d and kid at %d, not %d and %d\n", any_to_str(gotos[at].to), i % 3, r, k, gotos[at].root, gotos[at].kid);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}
