/* 2026-12-12: clip actions and move-only tags were discarded (Super Mario 63).
   avm1_case.py builds the SWF from scratch. */
static int check_avm1_places(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	vm->program = &avm1_program;
	for (uint32_t pos = 0; pos < avm1_program.length; pos++) {
		unsigned id = avm1_program.sites[pos];
		if (id != 0) {
			Avm1Sequence seq = avm1_program.sequences[id];
			const unsigned char *code = avm1_program.source + pos;
			if (seq(vm, code, 0, 100, &vm->thisArg) || seq(vm, code, avm1_program.length - pos, 0, &vm->thisArg) ||
				vm->stack->length || vm->steps || vm->at) {
				printf("sequence crossed a block or step limit\n");
				return 1;
			}
		}
	}
	Any root = Avm1Movie_new(vm, avm1_clips, avm1_clipCount);
	Any kid = Dict_get(root.u.p, any_str("child"));
	if (kid.tag != ANY_T_OBJ || any_to_num(Dict_get(kid.u.p, any_str("start"))) != 10) {
		printf("load did not see its placement\n");
		return 1;
	}
	Any sprite = Dict_gets(kid.u.p, "@display");
	if (sprite.tag != ANY_T_OBJ || any_to_num(dyn_get(sprite, "alpha")) != 0) {
		printf("transparent placement was drawn as an opaque picture\n");
		return 1;
	}
	Any ctorValue = Dict_gets(vm->global, "MovieClip");
	if (ctorValue.tag != ANY_T_OBJ || Dict_gets(ctorValue.u.p, "prototype").u.p != vm->clipProto) {
		printf("MovieClip.prototype is not shared with placed clips\n");
		return 1;
	}
	As3List *points = List_new();
	Avm1_storeMember(any_obj(points), any_num(0), any_num(17));
	if (points->length != 1 || any_to_num(Avm1_loadMember(any_obj(points), any_str("0"))) != 17) {
		printf("indexed array write did not grow the array\n");
		return 1;
	}
	Any canvas = Avm1Clip_new(vm, root, "canvas");
	static const unsigned char draw[] = {0x52, 0};
	const char *methods[] = {"clear", "beginFill", "moveTo", "lineTo", "lineTo", "lineTo", "endFill"};
	int coords[][2] = {{0,0}, {255,50}, {0,0}, {30,0}, {30,40}, {0,0}, {0,0}};
	for (int i = 0; i < 7; i++) {
		int count = i > 0 && i < 6 ? 2 : 0;
		for (int k = count; k > 0; k--) {
			List_push(vm->stack, any_num(coords[i][k - 1]));
		}
		List_push(vm->stack, any_num(count));
		List_push(vm->stack, canvas);
		List_push(vm->stack, any_str(methods[i]));
		if (!Avm1_run(vm, draw, sizeof draw)) {
			return 1;
		}
		List_pop(vm->stack);
	}
	Any displayCanvas = Dict_gets(canvas.u.p, "@display");
	if (any_to_num(dyn_get(displayCanvas, "width")) != 30 || any_to_num(dyn_get(displayCanvas, "height")) != 40) {
		printf("MovieClip drawing did not reach Graphics\n");
		return 1;
	}
	Any loaded = Dict_get(kid.u.p, any_str("getBytesLoadedResult"));
	Any total = Dict_get(kid.u.p, any_str("getBytesTotalResult"));
	if (!(any_to_num(loaded) > 0) || any_to_num(total) != any_to_num(loaded)) {
		printf("packed movie must already be loaded\n");
		return 1;
	}
	if (any_to_num(Dict_get(kid.u.p, any_str("ok"))) != 8) {
		printf("the second frame script did not run\n");
		return 1;
	}
	Avm1 *reference = Avm1_new();
	Any plain = Avm1Movie_new(reference, avm1_clips, avm1_clipCount);
	Any child = Dict_gets(plain.u.p, "child");
	if (!vm->compiledSteps || reference->compiledSteps || child.tag != ANY_T_OBJ ||
		any_to_num(Dict_gets(child.u.p, "ok")) != any_to_num(Dict_gets(kid.u.p, "ok")) ||
		any_to_num(Dict_gets(child.u.p, "start")) != any_to_num(Dict_gets(kid.u.p, "start"))) {
		printf("compiled clip disagrees with interpreter\n");
		return 1;
	}
	vm->thisArg = root;
	vm->scope = root.u.p;
	static const unsigned char target_x[] = {0x8b,6,0,'c','h','i','l','d',0,0x96,7,0,0,0,7,0,0,0,0,0x22,0};
	if (!Avm1_run(vm, target_x, sizeof target_x) || any_to_num(Avm1_top(vm)) != 10) {
		printf("GetProperty ignored tellTarget\n");
		return 1;
	}
	vm->thisArg = kid;
	static const unsigned char self_x[] = {0x96,7,0,0,0,7,0,0,0,0,0x22,0};
	if (!Avm1_run(vm, self_x, sizeof self_x) || any_to_num(Avm1_top(vm)) != 10) {
		printf("empty GetProperty target did not select current clip\n");
		return 1;
	}
	vm->scope = kid.u.p;
	static const unsigned char read_x[] = {0x96,4,0,0,'_','x',0,0x1c,0};
	if (!Avm1_run(vm, read_x, sizeof read_x) || any_to_num(Avm1_top(vm)) != 10) {
		printf("unqualified _x missed the clip display\n");
		return 1;
	}
	Avm1Movie_advance(vm, root);
	Any display = Dict_get(kid.u.p, any_str("@display"));
	if (any_to_num(dyn_get(display, "x")) != 20 || any_to_num(dyn_get(display, "rotation")) != 90 ||
		any_to_num(Dict_get(kid.u.p, any_str("ticks"))) != 1) {
		printf("a move must keep the clip and its handlers\n");
		return 1;
	}
	Avm1Movie_advance(vm, root);
	if (Dict_get(root.u.p, any_str("child")).tag != ANY_T_OBJ ||
		any_to_num(Dict_get(kid.u.p, any_str("ticks"))) != 2) {
		printf("enterFrame must run while stopped\n");
		return 1;
	}
	Avm1Clip_gotoAndStop(vm, root, 3);
	Avm1Movie_advance(vm, root);
	if (any_to_num(Dict_get(kid.u.p, any_str("ticks"))) != 2) {
		printf("enterFrame ran after removal\n");
		return 1;
	}
	As3List *kids = Dict_get(root.u.p, any_str("@childlist")).u.p;
	for (int i = 0; i < 128; i++) {
		Avm1Clip_gotoAndPlay(vm, root, 1);
		Avm1Movie_advance(vm, root);
		Avm1Clip_gotoAndStop(vm, root, 3);
		Avm1Movie_advance(vm, root);
	}
	if (kids->length != 0) {
		printf("%u removed clips still held by the timeline\n", (unsigned)kids->length);
		return 1;
	}
	/* A concatenated frame number arrives as a string. */
	static const unsigned char jump[] = {0x52, 0};
	List_push(vm->stack, any_str("6"));
	List_push(vm->stack, any_num(1));
	List_push(vm->stack, root);
	List_push(vm->stack, any_str("gotoAndStop"));
	if (!Avm1_run(vm, jump, sizeof jump) || any_to_num(Dict_gets(root.u.p, "_currentframe")) != 6) {
		printf("numeric string did not select frame 6\n");
		return 1;
	}
	List_pop(vm->stack);
	Any late = Dict_get(root.u.p, any_str("child"));
	if (late.tag != ANY_T_OBJ || any_to_num(dyn_get(Dict_get(late.u.p, any_str("@display")), "x")) != 20) {
		printf("jump skipped a placement and move\n");
		return 1;
	}
	/* Calling MovieClip.prevFrame and nextFrame is different from the single-byte actions. */
	vm->thisArg = root;
	static const unsigned char prev[] = {0x96, 11, 0, 7,0,0,0,0, 0,'t','h','i','s',0, 0x1c,
		0x96, 11,0, 0,'p','r','e','v','F','r','a','m','e',0, 0x52, 0};
	static const unsigned char next[] = {0x96, 11, 0, 7,0,0,0,0, 0,'t','h','i','s',0, 0x1c,
		0x96, 11,0, 0,'n','e','x','t','F','r','a','m','e',0, 0x52, 0};
	if (!Avm1_run(vm, prev, sizeof prev) || any_to_num(Dict_get(root.u.p, any_str("_currentframe"))) != 5 ||
		!Avm1_run(vm, next, sizeof next) || any_to_num(Dict_get(root.u.p, any_str("_currentframe"))) != 6) {
		printf("MovieClip frame methods did not step and stop\n");
		return 1;
	}
	Avm1Clip_gotoAndStop(vm, root, 4);
	if (Dict_get(root.u.p, any_str("child")).u.p != late.u.p ||
		any_to_num(dyn_get(Dict_get(late.u.p, any_str("@display")), "x")) != 10) {
		printf("rewind must restore the matrix on the same instance\n");
		return 1;
	}
	Avm1Clip_gotoAndStop(vm, root, 3);
	if (Dict_get(root.u.p, any_str("child")).tag == ANY_T_OBJ) {
		printf("rewind left a future child on stage\n");
		return 1;
	}
	Avm1Clip_gotoAndStop(vm, root, 2);
	if (Dict_get(root.u.p, any_str("child")).tag != ANY_T_OBJ) {
		printf("rewind missed an earlier placement\n");
		return 1;
	}
	/* Sparse depths are ordering keys. Adding at 20 after 100 puts the
	   second clip behind the first, even when the parent has only two. */
	Any layer = Avm1Clip_new(vm, ANY_UNDEF, "layer");
	static const unsigned char invoke[] = {0x52, 0};
	for (int i = 0; i < 2; i++) {
		List_push(vm->stack, any_num(i ? 20 : 100));
		List_push(vm->stack, any_str(i ? "back" : "front"));
		List_push(vm->stack, any_num(2));
		List_push(vm->stack, layer);
		List_push(vm->stack, any_str("createEmptyMovieClip"));
		if (!Avm1_run(vm, invoke, sizeof invoke)) {
			return 1;
		}
	}
	Any back = Dict_gets(layer.u.p, "back");
	Any zero = any_num(0);
	Any first = dyn_callv(Dict_gets(layer.u.p, "@display"), "getChildAt", 1, &zero);
	if (first.tag != ANY_T_OBJ || first.u.p != Dict_gets(back.u.p, "@display").u.p) {
		printf("wrong display order for sparse depths\n");
		return 1;
	}
	List_push(vm->stack, layer);
	List_push(vm->stack, any_num(1));
	List_push(vm->stack, back);
	List_push(vm->stack, any_str("getBounds"));
	if (!Avm1_run(vm, invoke, sizeof invoke) || Avm1_top(vm).tag != ANY_T_OBJ ||
		!Dict_has(Avm1_top(vm).u.p, "xMin") || !Dict_has(Avm1_top(vm).u.p, "yMax")) {
		printf("missing AS2 bounds\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @avm1_control: frame numbers in GotoFrame are zero-based, stack arguments are one-based. */
static int check_avm1_control(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const int32_t first[] = {0, 0, 0, 0, 0};
	static const unsigned char *const empty[] = {NULL};
	static const uint32_t lengths[] = {0};
	static const char *const labels[] = {NULL, "b", NULL, NULL};
	Avm1 *vm = Avm1_new();
	Any clip = Avm1Clip_new(vm, ANY_UNDEF, "test");
	Avm1Clip_setTimeline(clip, 4, first, empty, lengths, labels, NULL, 0);
	vm->thisArg = clip;
	static const unsigned char actions[][13] = {
		{0x81, 2, 0, 2, 0}, {5}, {4}, {0x8c, 2, 0, 'b', 0}, {0x8c, 2, 0, 'z', 0},
		{0x96, 5, 0, 7, 2, 0, 0, 0, 0x9f, 1, 0, 1}
	};
	static const int expected[] = {3, 2, 3, 2, 2, 3};
	for (int i = 0; i < 6; i++) {
		if (!Avm1_run(vm, actions[i], sizeof actions[i])) {
			return 1;
		}
		Avm1Clip_advance(vm, clip);
		if (any_to_num(Dict_get(clip.u.p, any_str("_currentframe"))) != expected[i]) {
			printf("wrong frame after action %d\n", i);
			return 1;
		}
	}
	/* DefineFunction2, register 8 holds the preloaded root after a StoreRegister. */
	static const unsigned char high[] = {
		0x8e, 9,0, 'f',0, 0,0, 8, 0x40,0, 15,0,
		0x96, 2,0, 4,1, 0x87, 1,0, 8, 0x96, 2,0, 4,8, 0x3e,
		0x96, 8,0, 7,0,0,0,0, 0,'f',0, 0x3d, 0};
	vm->scope = clip.u.p;
	if (!Avm1_run(vm, high, sizeof high) || Avm1_top(vm).u.p != clip.u.p) {
		printf("missing preloaded root or high register\n");
		return 1;
	}
	static const unsigned char rng[] = {0x96, 5, 0, 7, 0, 0, 0, 0, 0x30, 0};
	static const unsigned char timer[] = {0x34, 0};
	if (!Avm1_run(vm, rng, sizeof rng) || any_to_num(Avm1_top(vm)) != 0 ||
		!Avm1_run(vm, timer, sizeof timer) || Avm1_top(vm).tag != ANY_T_NUM) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

static bool gotCommand;
static void avm1_fs_test(const char *command, const char *arg)
{
	gotCommand = strcmp(command, "x") == 0 && strcmp(arg, "y") == 0;
}

/* @avm1_extra: the target changes during a block. The clip running it must come back afterwards. */
static int check_avm1_extra(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Movie_new(vm, avm1_clips, avm1_clipCount);
	Any kid = Dict_get(root.u.p, any_str("child"));
	vm->scope = root.u.p;
	vm->thisArg = root;
	static const unsigned char tell[] = {
		0x20, 0x96, 8, 0, 0, 'q', 0, 7, 65, 0, 0, 0, 0x33, 0x1d,
		0x8b, 1, 0, 0, 0x96, 3, 0, 0, 'q', 0, 0x41, 0
	};
	List_push(vm->stack, kid);
	if (!Avm1_run(vm, tell, sizeof tell) || !Dict_has(root.u.p, "q") ||
		Dict_get(kid.u.p, any_str("q")).tag != ANY_T_STR || strcmp(any_to_str(Dict_get(kid.u.p, any_str("q"))), "A")) {
		return 1;
	}
	static const unsigned char del[] = {0x3b, 0};
	List_push(vm->stack, any_str("q"));
	if (!Avm1_run(vm, del, sizeof del) || !any_to_bool(Avm1_top(vm)) || Dict_has(root.u.p, "q")) {
		return 1;
	}
	static const unsigned char create[] = {0x53, 0};
	static const unsigned char instance[] = {0x54, 0};
	Any ctor = Dict_get(vm->global, any_str("Array"));
	List_push(vm->stack, any_num(0));
	List_push(vm->stack, any_obj(vm->global));
	List_push(vm->stack, any_str("Array"));
	if (!Avm1_run(vm, create, sizeof create)) {
		return 1;
	}
	List_push(vm->stack, ctor);
	if (!Avm1_run(vm, instance, sizeof instance) || !any_to_bool(Avm1_top(vm))) {
		return 1;
	}
	static const unsigned char keys[] = {0x55, 0};
	List_push(vm->stack, any_obj(Dict_of(1, "field", any_num(1))));
	if (!Avm1_run(vm, keys, sizeof keys) || Avm1_top(vm).tag != ANY_T_STR ||
		strcmp(any_to_str(List_pop(vm->stack)), "field") || List_pop(vm->stack).tag != ANY_T_NULL) {
		return 1;
	}
	vm->fsCommand = avm1_fs_test;
	static const unsigned char command[] = {0x83, 14, 0, 'F','S','C','o','m','m','a','n','d',':','x',0,'y',0, 0};
	if (!Avm1_run(vm, command, sizeof command) || !gotCommand) {
		return 1;
	}
	static const unsigned char drop[] = {0x25, 0};
	List_push(vm->stack, any_str("child"));
	if (!Avm1_run(vm, drop, sizeof drop) || Dict_get(root.u.p, any_str("child")).tag != ANY_T_UNDEF) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
