static Any test_shape_picture(int id)
{
	(void)id;
	Any empty = ANY_NULL;
	return as3_newv(as3_class_named("SwfShape"), 1, &empty);
}

/* 2026-12-12: clip actions and move-only tags were discarded (Super Mario 63).
   avm1_case.py builds the SWF from scratch. */
static int check_avm1_places(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	vm->program = &avm1_program;
	if (avm1_program.sites != NULL) {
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
	}
	uint32_t interpBefore = vm->interpSteps;
	Any root = Avm1Movie_new(vm, avm1_clips, avm1_clipCount);
	if (avm1_program.bodyCount == 0 || vm->compiledSteps == 0 || vm->interpSteps != interpBefore) {
		printf("AOT fell back during movie init: bodies=%u compiled=%u interp=%u\n",
			(unsigned)avm1_program.bodyCount, (unsigned)vm->compiledSteps, (unsigned)(vm->interpSteps - interpBefore));
		return 1;
	}
	Any kid = Dict_get(root.u.p, any_str("child"));
	if (kid.tag != ANY_T_OBJ || any_to_num(Dict_get(kid.u.p, any_str("start"))) != 10) {
		printf("load did not see its placement\n");
		return 1;
	}
	/* 2026-12-22: the clip that has a name of its own, in whichever nameless clip it is (Lume's saveGame) */
	if (Avm1_ownerOf(root, "start").u.p != kid.u.p || Avm1_ownerOf(root, "child").u.p != root.u.p ||
		Avm1_ownerOf(root, "nowhere").tag != ANY_T_UNDEF) {
		printf("Avm1_ownerOf found the wrong clip\n");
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
	{ /* 2026-12-21: Color.setTransform({ra: 50}) put the terms it does not name back to plain */
		As3Dict *color = Dict_new(), *first = Dict_new(), *second = Dict_new();
		Any holder = any_obj(color), arg, unused;
		Dict_set(color, any_str("__proto__"), any_obj(vm->colorProto));
		Dict_set(color, any_str("@colorTarget"), canvas);
		Dict_set(first, any_str("gb"), any_num(40));
		Dict_set(second, any_str("ra"), any_num(50));
		arg = any_obj(first);
		bool ok = Avm1_callMethodArgs(vm, holder, "setTransform", 1, &arg, &unused);
		arg = any_obj(second);
		ok = ok && Avm1_callMethodArgs(vm, holder, "setTransform", 1, &arg, &unused);
		Any now = dyn_callv(displayCanvas, "ownColorTransform", 0, NULL);
		if (!ok || List_getNum(now.u.p, 0) != 0.5 || List_getNum(now.u.p, 5) != 40) {
			printf("Color.setTransform forgot a term it was not given\n");
			return 1;
		}
	}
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
		any_to_num(Dict_gets(child.u.p, "start")) != any_to_num(Dict_gets(kid.u.p, "start")) ||
		any_to_num(Dict_gets(root.u.p, "aotSum")) != 15 ||
		any_to_num(Dict_gets(root.u.p, "aotClosure")) != 77 ||
		any_to_num(Dict_gets(root.u.p, "aotBits")) != 4 ||
		any_to_num(Dict_gets(root.u.p, "aotWith")) != 9 ||
		!any_to_bool(Dict_gets(root.u.p, "aotInst")) ||
		strcmp(any_to_str(Dict_gets(root.u.p, "aotType")), "object") != 0 ||
		/* a clip and the root are "movieclip", a plain object stays "object" */
		strcmp(any_to_str(Avm1_typeOf(plain)), "movieclip") != 0 ||
		strcmp(any_to_str(Avm1_typeOf(child)), "movieclip") != 0 ||
		any_to_num(Dict_gets(root.u.p, "aotSum")) != any_to_num(Dict_gets(plain.u.p, "aotSum")) ||
		any_to_num(Dict_gets(root.u.p, "aotClosure")) != any_to_num(Dict_gets(plain.u.p, "aotClosure")) ||
		any_to_num(Dict_gets(root.u.p, "aotBits")) != any_to_num(Dict_gets(plain.u.p, "aotBits")) ||
		any_to_num(Dict_gets(root.u.p, "aotWith")) != any_to_num(Dict_gets(plain.u.p, "aotWith"))) {
		printf("compiled clip disagrees with interpreter\n");
		return 1;
	}
	for (int i = 0; i < 2; i++) { /* the compiled movie, the interpreted one (The Prowlies at the River looked at its own address) */
		As3Dict *of = i == 0 ? root.u.p : plain.u.p;
		if (strcmp(any_to_str(Dict_gets(of, "aotCut")), "http://a.net") != 0 || strcmp(any_to_str(Dict_gets(of, "aotCutRest")), "abcdefcd") != 0 ||
			any_to_bool(Dict_gets(of, "aotTexts"))) {
			printf("%s: substring '%s' '%s', '10' > '9' %d\n", i == 0 ? "compiled" : "interpreted", any_to_str(Dict_gets(of, "aotCut")),
				any_to_str(Dict_gets(of, "aotCutRest")), any_to_bool(Dict_gets(of, "aotTexts")));
			return 1;
		}
	}
	for (int i = 0; i < 2; i++) { /* bodies whose stack has no fixed depth (avm1_case.py no_fixed_depth), compiled and interpreted */
		As3Dict *of = i == 0 ? root.u.p : plain.u.p;
		const Number digits = any_to_num(Dict_gets(of, "aotIn"));
		if ((digits != 136 && digits != 631) || digits != any_to_num(Dict_gets(root.u.p, "aotIn")) || any_to_num(Dict_gets(of, "aotPairs")) != 36 ||
			strcmp(any_to_str(Dict_gets(of, "aotBreak")), "b") != 0 || any_to_num(Dict_gets(of, "aotCounted")) != 10 ||
			any_to_num(Dict_gets(of, "aotUnder")) != 7 || any_to_num(Dict_gets(of, "aotSwapped")) != 9 || any_to_num(Dict_gets(of, "aotTwice")) != 25) {
			printf("%s: for..in %g, two of them %g, left at '%s', counted call %g, under a branch %g, swapped %g, twice %g\n", i == 0 ? "compiled" : "interpreted",
				digits, any_to_num(Dict_gets(of, "aotPairs")), any_to_str(Dict_gets(of, "aotBreak")), any_to_num(Dict_gets(of, "aotCounted")),
				any_to_num(Dict_gets(of, "aotUnder")), any_to_num(Dict_gets(of, "aotSwapped")), any_to_num(Dict_gets(of, "aotTwice")));
			return 1;
		}
	}
	static const struct { const char *name, *want; } rare[] = { /* avm1_case.py rare_actions */
		{"aotDeleted", "true"}, {"aotGone", "undefined"}, {"aotAgain", "false"}, {"aotInt", "-7"}, {"aotCodes", "8429"}, {"aotLetters", "\xc3\xa9" "ll2" "\xcf\x80"},
		{"aotPath", "_level0"}, {"aotNoPath", "undefined"}, {"aotNames", "3"}, {"aotKin", "5"}, {"aotCast", "5"}, {"aotNoCast", "true"}, {"aotEnd", "1"},
		/* try_actions */ {"tryA", "af"}, {"tryReturn", "5"}, {"tryNotes", "r"}, {"tryDeep", "deep!"}, {"tryOut", "f2gdeep"}, {"trySum", "204"},
		{"tryTimes", "4"}, {"tryDeepSum", "4"}, {"tryBag", "33"}, {"withOnce", "2"}, {"withNone", "undefined"}, {"tryEnd", "1"}};
	for (size_t i = 0; i < sizeof rare / sizeof *rare; i++) {
		const char *compiled = any_to_str(Dict_gets(root.u.p, rare[i].name)), *interpreted = any_to_str(Dict_gets(plain.u.p, rare[i].name));
		if (strcmp(compiled, rare[i].want) != 0 || strcmp(interpreted, rare[i].want) != 0) {
			printf("%s: compiled %s, interpreted %s, not %s\n", rare[i].name, compiled, interpreted, rare[i].want);
			return 1;
		}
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
	uint32_t interpAdvance = vm->interpSteps;
	Avm1Movie_advance(vm, root);
	if (vm->interpSteps != interpAdvance) {
		printf("AOT fell back during movie advance: interp=%u\n", (unsigned)(vm->interpSteps - interpAdvance));
		return 1;
	}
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
	/* Stopped deep subtrees without EnterFrame handlers skip Avm1Clip_advance until reactivated. */
	static const int32_t stopFirst[] = {0, 0, 0};
	static const unsigned char *const stopCode[] = {NULL};
	static const uint32_t stopLen[] = {0};
	Any subRoot = Avm1Clip_new(vm, ANY_UNDEF, "_root");
	Avm1Clip_setTimeline(subRoot, 2, stopFirst, stopCode, stopLen, NULL, NULL, 0);
	Avm1Clip_gotoAndStop(vm, subRoot, 1);
	vm->scope = subRoot.u.p;
	vm->thisArg = subRoot;
	static const unsigned char mkChild[] = {0x52, 0};
	Any parentChain = subRoot;
	const char *chainNames[] = {"branch", "mid", "leaf"};
	for (int i = 0; i < 3; i++) {
		List_push(vm->stack, any_num(1));
		List_push(vm->stack, any_str(chainNames[i]));
		List_push(vm->stack, any_num(2));
		List_push(vm->stack, parentChain);
		List_push(vm->stack, any_str("createEmptyMovieClip"));
		if (!Avm1_run(vm, mkChild, sizeof mkChild)) {
			return 1;
		}
		Any ch = List_pop(vm->stack);
		Avm1Clip_setTimeline(ch, 2, stopFirst, stopCode, stopLen, NULL, NULL, 0);
		Avm1Clip_gotoAndStop(vm, ch, 1);
		parentChain = ch;
	}
	Any leaf = parentChain;
	Avm1Clip_advance(vm, subRoot);
	vm->advanceVisits = 0;
	for (int i = 0; i < 5; i++) {
		Avm1Clip_advance(vm, subRoot);
	}
	if (vm->advanceVisits != 0) {
		printf("stopped subtree still visited %u times\n", (unsigned)vm->advanceVisits);
		return 1;
	}
	/* Trigger 1: assign leaf.onEnterFrame via SetMember, then clear and verify deactivation. */
	static const unsigned char setLeafEf[] = {
		0x9b, 5, 0, 0, 0, 0, 25, 0,
		0x96, 6, 0, 0, 't','h','i','s',0, 0x1c,
		0x96, 11, 0, 0, 'h','i','t','s',0, 7, 1, 0, 0, 0,
		0x4f,
		0
	};
	List_push(vm->stack, leaf);
	List_push(vm->stack, any_str("onEnterFrame"));
	if (!Avm1_run(vm, setLeafEf, sizeof setLeafEf)) {
		return 1;
	}
	static const unsigned char setMem[] = {0x4f, 0};
	if (!Avm1_run(vm, setMem, sizeof setMem)) {
		return 1;
	}
	vm->advanceVisits = 0;
	Avm1Clip_advance(vm, subRoot);
	if (vm->advanceVisits == 0) {
		printf("active subtree did not count advanceVisits\n");
		return 1;
	}
	if (any_to_num(Dict_gets(leaf.u.p, "hits")) != 1) {
		printf("leaf.onEnterFrame did not reactivate stopped subtree\n");
		return 1;
	}
	/* Clear leaf.onEnterFrame and confirm it deactivates again. */
	List_push(vm->stack, leaf);
	List_push(vm->stack, any_str("onEnterFrame"));
	List_push(vm->stack, ANY_UNDEF);
	if (!Avm1_run(vm, setMem, sizeof setMem)) {
		return 1;
	}
	Avm1Clip_advance(vm, subRoot);
	Avm1Clip_advance(vm, subRoot);
	vm->advanceVisits = 0;
	Avm1Clip_advance(vm, subRoot);
	if (vm->advanceVisits != 0) {
		printf("clearing onEnterFrame did not deactivate subtree (%u)\n", (unsigned)vm->advanceVisits);
		return 1;
	}
	/* Trigger 2: leaf.play(), then leaf.stop(). */
	List_push(vm->stack, any_num(0));
	List_push(vm->stack, leaf);
	List_push(vm->stack, any_str("play"));
	if (!Avm1_run(vm, mkChild, sizeof mkChild)) {
		return 1;
	}
	List_pop(vm->stack);
	Avm1Clip_advance(vm, subRoot);
	if (any_to_num(Dict_gets(leaf.u.p, "_currentframe")) != 2) {
		printf("leaf.play did not reactivate subtree\n");
		return 1;
	}
	List_push(vm->stack, any_num(0));
	List_push(vm->stack, leaf);
	List_push(vm->stack, any_str("stop"));
	if (!Avm1_run(vm, mkChild, sizeof mkChild)) {
		return 1;
	}
	List_pop(vm->stack);
	Avm1Clip_advance(vm, subRoot);
	Avm1Clip_advance(vm, subRoot);
	vm->advanceVisits = 0;
	Avm1Clip_advance(vm, subRoot);
	if (vm->advanceVisits != 0) {
		printf("leaf.stop did not deactivate subtree (%u)\n", (unsigned)vm->advanceVisits);
		return 1;
	}
	/* Trigger 3: leaf.gotoAndPlay(1), then stop. */
	List_push(vm->stack, any_num(1));
	List_push(vm->stack, any_num(1));
	List_push(vm->stack, leaf);
	List_push(vm->stack, any_str("gotoAndPlay"));
	if (!Avm1_run(vm, mkChild, sizeof mkChild)) {
		return 1;
	}
	List_pop(vm->stack);
	Avm1Clip_advance(vm, subRoot);
	if (any_to_num(Dict_gets(leaf.u.p, "_currentframe")) != 2) {
		printf("leaf.gotoAndPlay did not reactivate subtree\n");
		return 1;
	}
	List_push(vm->stack, any_num(0));
	List_push(vm->stack, leaf);
	List_push(vm->stack, any_str("stop"));
	if (!Avm1_run(vm, mkChild, sizeof mkChild)) {
		return 1;
	}
	List_pop(vm->stack);
	Avm1Clip_advance(vm, subRoot);
	Avm1Clip_advance(vm, subRoot);
	vm->advanceVisits = 0;
	Avm1Clip_advance(vm, subRoot);
	if (vm->advanceVisits != 0) {
		printf("gotoAndPlay->stop did not deactivate subtree (%u)\n", (unsigned)vm->advanceVisits);
		return 1;
	}
	/* Trigger 4: attach dynamic child with onEnterFrame under stopped leaf, then removeMovieClip(). */
	List_push(vm->stack, any_num(5));
	List_push(vm->stack, any_str("dyn"));
	List_push(vm->stack, any_num(2));
	List_push(vm->stack, leaf);
	List_push(vm->stack, any_str("createEmptyMovieClip"));
	if (!Avm1_run(vm, mkChild, sizeof mkChild)) {
		return 1;
	}
	Any dyn = List_pop(vm->stack);
	List_push(vm->stack, dyn);
	List_push(vm->stack, any_str("onEnterFrame"));
	if (!Avm1_run(vm, setLeafEf, sizeof setLeafEf) || !Avm1_run(vm, setMem, sizeof setMem)) {
		return 1;
	}
	Avm1Clip_advance(vm, subRoot);
	if (any_to_num(Dict_gets(dyn.u.p, "hits")) != 1) {
		printf("attached child under stopped leaf did not run onEnterFrame\n");
		return 1;
	}
	List_push(vm->stack, any_num(0));
	List_push(vm->stack, dyn);
	List_push(vm->stack, any_str("removeMovieClip"));
	if (!Avm1_run(vm, mkChild, sizeof mkChild)) {
		return 1;
	}
	List_pop(vm->stack);
	Avm1Clip_advance(vm, subRoot);
	Avm1Clip_advance(vm, subRoot);
	As3List *leafKids = Dict_gets(leaf.u.p, "@childlist").u.p;
	vm->advanceVisits = 0;
	Avm1Clip_advance(vm, subRoot);
	if (leafKids->length != 0 || vm->advanceVisits != 0) {
		printf("removeMovieClip left %u kids or %u visits\n", (unsigned)leafKids->length, (unsigned)vm->advanceVisits);
		return 1;
	}
	/* Trigger 5: MovieClip.prototype.onEnterFrame wakes even a stopped leaf. */
	Dict_delete(leaf.u.p, "onEnterFrame");
	List_push(vm->stack, any_obj(vm->clipProto));
	List_push(vm->stack, any_str("onEnterFrame"));
	if (!Avm1_run(vm, setLeafEf, sizeof setLeafEf) || !Avm1_run(vm, setMem, sizeof setMem)) {
		return 1;
	}
	Dict_sets(leaf.u.p, "hits", any_num(0));
	Avm1Clip_advance(vm, subRoot);
	if (any_to_num(Dict_gets(leaf.u.p, "hits")) != 1) {
		printf("MovieClip.prototype.onEnterFrame did not run on stopped leaf\n");
		return 1;
	}
	/* PlaceObject3 blendMode, clipDepth masking (and removal), and 2x2 skew matrix. */
	static const Avm1Place fidPlaces[] = {
		{1, 1, 2, "masker", 0, 0, 1, 1, 0, true, NULL, 0, 0, 0, 3, false, 1, 0, 0, 1},
		{1, 2, 2, "maskedA", 0, 0, 1, 1, 0, true, NULL, 0, 0, 8, 0, true, 1, 0, 0.5, 1},
		{1, 4, 2, "aboveB", 0, 0, 1, 1, 0, true, NULL, 0, 0, 0, 0, false, 1, 0, 0, 1},
		{2, 1, 0, NULL, 0, 0, 1, 1, 0, false, NULL, 0, 0, 0, 0, false, 1, 0, 0, 1}
	};
	static const int32_t fidRootFirst[] = {0, 0, 0};
	static const int32_t fidKidFirst[] = {0, 0};
	static const Avm1ClipData fidMovie[] = {
		{0, 2, fidRootFirst, stopCode, stopLen, NULL, fidPlaces, 4, NULL, NULL, 0},
		{2, 1, fidKidFirst, stopCode, stopLen, NULL, NULL, 0, NULL, NULL, 0}
	};
	/* Plain artwork needs no extra MovieClip. A changing picture keeps its named
	   container and its transform across a move, a repeated ratio and a rewind. */
	{
		static const Avm1Place pics[] = {
			{.frame=1, .depth=1, .id=4},
			{.frame=1, .depth=2, .id=5, .name="tween", .x=13, .sx=1, .sy=1, .hasMatrix=true, .pictureId=5},
			{.frame=2, .depth=2, .id=-1, .pictureId=6}
		};
		static const Avm1ClipData clips[] = {
			{0, 2, fidRootFirst, stopCode, stopLen, NULL, pics, 3, NULL, NULL, 0}
		};
		Avm1 *pv = Avm1_new();
		pv->picture = test_shape_picture;
		Any stage = Avm1Movie_new(pv, clips, 1);
		Any leafClip = Dict_gets(stage.u.p, "depth1");
		Any leafDisplay = Dict_gets(leafClip.u.p, "@display");
		if (leafDisplay.tag != ANY_T_OBJ || ((As3Object *)leafDisplay.u.p)->klass != as3_class_named("SwfShape")) {
			printf("static shape has a redundant MovieClip wrapper\n");
			return 1;
		}
		Any tween = Dict_gets(stage.u.p, "tween");
		Any layerDisplay = Dict_gets(tween.u.p, "@display");
		for (int pass = 0; pass < 2; pass++) {
			Any previous = Dict_gets(tween.u.p, "@poseObject");
			Avm1Movie_advance(pv, stage);
			Any now = Dict_gets(tween.u.p, "@poseObject");
			if (now.tag != ANY_T_OBJ || now.u.p == previous.u.p ||
				Dict_gets(stage.u.p, "tween").u.p != tween.u.p ||
				any_to_num(dyn_get(layerDisplay, "numChildren")) != 1 ||
				any_to_num(dyn_get(layerDisplay, "x")) != 13 ||
				any_to_num(Dict_gets(tween.u.p, "@pose")) != (pass ? 5 : 6)) {
				printf("morph pose lost its identity, transform or depth\n");
				return 1;
			}
		}
	}
	Avm1 *fvm = Avm1_new();
	Any froot = Avm1Movie_new(fvm, fidMovie, 2);
	Any maskerDisp = dyn_get(Dict_gets(froot.u.p, "masker"), "@display");
	Any aDisp = Dict_gets(Dict_gets(froot.u.p, "maskedA").u.p, "@display");
	Any bDisp = Dict_gets(Dict_gets(froot.u.p, "aboveB").u.p, "@display");
	if (strcmp(any_to_str(dyn_get(aDisp, "blendMode")), "add") != 0) {
		printf("blendMode was %s, expected add\n", any_to_str(dyn_get(aDisp, "blendMode")));
		return 1;
	}
	if (!any_to_bool(dyn_callv(maskerDisp, "isMaskObject", 0, NULL)) ||
		dyn_get(aDisp, "mask").u.p != maskerDisp.u.p ||
		dyn_get(bDisp, "mask").tag == ANY_T_OBJ) {
		printf("clipDepth mask wiring failed on frame 1\n");
		return 1;
	}
	/* Point is a value (ANY_T_POINT), not a class in As3_classTable: as3_class_named("Point") was NULL here and
	   this check never ran (until 2026-12-16) */
	{
		struct { Number x, y; } local = {0, 10};
		Any pt = any_point(&local);
		Any gp = dyn_callv(aDisp, "localToGlobal", 1, &pt);
		if (gp.tag != ANY_T_POINT || ((const Number *)gp.u.p)[0] != 5.0) {
			printf("skewed localToGlobal.x was %g, expected 5\n", gp.tag == ANY_T_POINT ? ((const Number *)gp.u.p)[0] : NAN);
			return 1;
		}
	}
	/* AS2 MovieClip.localToGlobal / globalToLocal change the point object's own x and y in place and return
	   undefined; a point whose x is not a number stays as it is. getRect answers like getBounds. */
	{
		static const unsigned char call[] = {0x52, 0};
		Any maskedA = Dict_gets(froot.u.p, "maskedA");
		As3Dict *pt = Dict_of(2, "x", any_num(0), "y", any_num(10));
		List_push(fvm->stack, any_obj(pt));
		List_push(fvm->stack, any_num(1));
		List_push(fvm->stack, maskedA);
		List_push(fvm->stack, any_str("localToGlobal"));
		if (!Avm1_run(fvm, call, sizeof call) || List_pop(fvm->stack).tag != ANY_T_UNDEF ||
			any_to_num(Dict_gets(pt, "x")) != 5.0 || any_to_num(Dict_gets(pt, "y")) != 10.0) {
			printf("AS2 localToGlobal gave (%g, %g), expected (5, 10)\n", any_to_num(Dict_gets(pt, "x")),
				any_to_num(Dict_gets(pt, "y")));
			return 1;
		}
		List_push(fvm->stack, any_obj(pt));
		List_push(fvm->stack, any_num(1));
		List_push(fvm->stack, maskedA);
		List_push(fvm->stack, any_str("globalToLocal"));
		if (!Avm1_run(fvm, call, sizeof call) || List_pop(fvm->stack).tag != ANY_T_UNDEF ||
			any_to_num(Dict_gets(pt, "x")) != 0.0 || any_to_num(Dict_gets(pt, "y")) != 10.0) {
			printf("AS2 globalToLocal gave (%g, %g), expected (0, 10)\n", any_to_num(Dict_gets(pt, "x")),
				any_to_num(Dict_gets(pt, "y")));
			return 1;
		}
		As3Dict *text = Dict_of(2, "x", any_str("0"), "y", any_num(10));
		List_push(fvm->stack, any_obj(text));
		List_push(fvm->stack, any_num(1));
		List_push(fvm->stack, maskedA);
		List_push(fvm->stack, any_str("localToGlobal"));
		if (!Avm1_run(fvm, call, sizeof call) || Dict_gets(text, "x").tag != ANY_T_STR) {
			printf("AS2 localToGlobal changed a point whose x is a string\n");
			return 1;
		}
		List_pop(fvm->stack);
		List_push(fvm->stack, froot);
		List_push(fvm->stack, any_num(1));
		List_push(fvm->stack, maskedA);
		List_push(fvm->stack, any_str("getRect"));
		Any rect = Avm1_run(fvm, call, sizeof call) ? Avm1_top(fvm) : ANY_UNDEF;
		if (rect.tag != ANY_T_OBJ || !Dict_has(rect.u.p, "xMax")) {
			printf("AS2 getRect did not answer an xMin/yMin/xMax/yMax object\n");
			return 1;
		}
		List_pop(fvm->stack);
	}
	Avm1Clip_gotoAndStop(fvm, froot, 2);
	if (dyn_get(aDisp, "mask").tag == ANY_T_OBJ) {
		printf("mask was not cleared when clipDepth layer was removed on frame 2\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @avm1_ahead: vm->soon. A clip that plays tells the pictures of its next AVM1_AHEAD frames before they are asked for, each
   once, with those of the clips they place; one that stands still tells its next placing frame, as likely */
static int soonIds[64], soonAt[64], soonCount, soonFrame;
static bool soonLikely[64];
static int shownEarly;
static void soon_note(int id, bool likely)
{
	if (soonCount < 64) {
		soonIds[soonCount] = id, soonAt[soonCount] = soonFrame, soonLikely[soonCount++] = likely;
	}
}
static Any soon_picture(int id)
{
	bool told = false;
	for (int i = 0; i < soonCount; i++) {
		told = told || soonIds[i] == id;
	}
	if (!told && id != 11) { /* (11 is on the first frame: nothing comes before it) */
		shownEarly++;
	}
	return ANY_UNDEF;
}
static int check_avm1_ahead(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { FRAMES = 200 };
	static AS3_PLAIN int32_t first[FRAMES + 1];
	static const unsigned char stop[] = {0x07};
	static const unsigned char *const code[] = {stop};
	static const uint32_t length[] = {1};
	/* the root plays to frame 120 and stops there; 13 is in sprite 2, which 60 places; sprite 3 stops at once */
	static const Avm1Place rootPlaces[] = {{.frame = 1, .depth = 1, .id = 11}, {.frame = 5, .depth = 2, .id = 12}, {.frame = 60, .depth = 3, .id = 2},
		{.frame = 61, .depth = 1, .id = 0}, {.frame = 110, .depth = 4, .id = 12}, {.frame = 110, .depth = 5, .id = 14}, {.frame = 150, .depth = 6, .id = 0},
		{.frame = 180, .depth = 6, .id = 15}, {.frame = 190, .depth = 7, .id = 16}};
	static const Avm1Place kidPlaces[] = {{.frame = 1, .depth = 1, .id = 13}};
	for (int f = 120; f <= FRAMES; f++) {
		first[f] = 1;
	}
	static const int32_t kidFirst[] = {0, 0};
	const Avm1ClipData clips[] = {{.id = 0, .frameCount = FRAMES, .frameFirst = first, .code = code, .length = length, .places = rootPlaces, .placeCount = 9},
		{.id = 2, .frameCount = 1, .frameFirst = kidFirst, .code = code, .length = length, .places = kidPlaces, .placeCount = 1}};
	Avm1 *vm = Avm1_new();
	vm->soon = soon_note, vm->picture = soon_picture;
	soonCount = shownEarly = 0, soonFrame = 1;
	Any movie = Avm1Movie_new(vm, clips, 2);
	for (soonFrame = 2; soonFrame < 160; soonFrame++) {
		Avm1Movie_advance(vm, movie);
	}
	static const int want[] = {12, 13, 14, 15}, from[] = {2, 10, 60, 120}, till[] = {2, 11, 61, 140};
	bool good = soonCount == 4 && shownEarly == 0;
	for (int i = 0; i < soonCount; i++) {
		printf("%d at frame %d%s\n", soonIds[i], soonAt[i], soonLikely[i] ? ", likely" : "");
		good = good && soonIds[i] == want[i] && soonAt[i] >= from[i] && soonAt[i] <= till[i] && soonLikely[i] == (i == 3);
	}
	printf(good ? "ok\n" : "FAILED: %d early\n", shownEarly);
	return !good;
}

/* Repeated imminent placements must reach the real image queue after a
   ready entry expires. Two placements in one step and a cyclic sprite
   must still be visited once. Stop before the cyclic sprite is created. */
static void soon_forward(int id, bool likely)
{
	soon_note(id, likely);
	SwfTimeline_soon(id, likely, false);
}

static void soon_renew_picture(int id)
{
	soon_note(id, false);
	SwfTimeline_soon(id, false, true);
}

static int check_avm1_ahead_revisit(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { FRAMES = 400 };
	static AS3_PLAIN int32_t first[FRAMES + 1];
	static const unsigned char stop[] = {0x07};
	static const unsigned char *const code[] = {stop};
	static const uint32_t length[] = {1};
	static const Avm1Place places[] = {
		{.frame = 60, .depth = 1, .id = 1}, {.frame = 60, .depth = 2, .id = 1},
		{.frame = 120, .depth = 3, .id = 1}, {.frame = 305, .depth = 4, .id = 1},
		{.frame = 360, .depth = 5, .id = 2}, {.frame = 361, .depth = 6, .id = 2}};
	static const Avm1Place nested[] = {{.frame = 1, .depth = 1, .id = 2}, {.frame = 1, .depth = 2, .id = 3}};
	static const int32_t kidFirst[] = {0, 0};
	for (int f = 320; f <= FRAMES; f++) {
		first[f] = 1;
	}
	const Avm1ClipData clips[] = {
		{.id = 0, .frameCount = FRAMES, .frameFirst = first, .code = code, .length = length, .places = places, .placeCount = 6},
		{.id = 2, .frameCount = 1, .frameFirst = kidFirst, .places = nested, .placeCount = 2}};
	uint32_t saved = Gpu_frameNo;
	BitmapData_packing = true;
	As3List *old = SwfTimeline__characters;
	SwfCharacter *picture = SwfCharacter_new();
	/* A small overview is imminent. The nine full-size pages are
	   guesses and must not be resubmitted with each confirmation. */
	picture->kind = 5;
	picture->quarter = true;
	picture->_drawn = 1; /* this overview was used by an earlier scene */
	picture->width = picture->height = 768;
	picture->id = 1;
	SwfTimeline__characters = List_new();
	List_push(SwfTimeline__characters, ANY_UNDEF);
	List_push(SwfTimeline__characters, any_obj(picture));
	Avm1 *vm = Avm1_new();
	vm->soon = soon_forward;
	vm->renewSoon = soon_renew_picture;
	vm->picture = soon_picture;
	soonCount = shownEarly = 0;
	Gpu_frameNo = soonFrame = 1;
	Any movie = Avm1Movie_new(vm, clips, 2);
	bool accepted = false, expired = false, retried = false;
	for (soonFrame = 2; soonFrame <= 370; soonFrame++) {
		Gpu_frameNo = soonFrame;
		Avm1Movie_advance(vm, movie);
		if (soonFrame == 11 || soonFrame == 256) {
			uint32_t *data = malloc(12);
			data[0] = data[1] = 1;
			data[2] = 0xff112233u;
			bool ok = Embed_accept("_swf/1", data, 12);
			if (!ok) {
				free(data);
			}
			if (soonFrame == 11) {
				accepted = ok;
			} else {
				retried = ok;
			}
		}
		if (soonFrame == 140) {
			for (int i = 0; i < 192; i++) {
				char name[32];
				snprintf(name, sizeof name, "prev_%d", i);
				Embed_soon(name, false);
			}
			BitmapData view;
			expired = !Embed_pending(0, &view);
		}
		if (soonFrame == 210) {
			Embed_soon("after_cut", false);
		}
	}
	uint32_t *guess = malloc(12);
	guess[0] = guess[1] = 1;
	guess[2] = 0xff00abcd;
	bool flooded = Embed_accept("_swf/1_0", guess, 12);
	if (!flooded) {
		free(guess);
	}
	bool ok = accepted && expired && retried && !flooded && soonCount == 6 && !shownEarly;
	static const int at[] = {10, 70, 255, 310, 311, 320};
	for (int i = 0; i < soonCount && i < 6; i++) {
		ok = ok && soonIds[i] == (i < 3 ? 1 : 3) && soonLikely[i] == (i == 5) &&
			soonAt[i] >= at[i] && soonAt[i] <= at[i] + (i == 5 ? 16 : 1);
	}
	SwfTimeline__characters = old;
	Gpu_frameNo = saved;
	as3_gc_squeeze_hook();
	if (!ok) {
		printf("accepted %d expired %d retried %d guesses reissued %d notices %d early %d\n", accepted, expired, retried, flooded, soonCount, shownEarly);
		return 1;
	}
	puts("ok");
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
	/* a clip property given no number (undefined, null, NaN) stays as it was */
	static const char *const props[] = {"_x", "_xscale", "_alpha", "_rotation", "_visible"};
	const Any none[] = {ANY_UNDEF, ANY_NULL, any_num(NAN), any_str("word")};
	for (int i = 0; i < 5; i++) {
		Any name = any_str(props[i]);
		Avm1_storeMember(clip, name, any_num(i == 4 ? 1 : 50));
		double set = any_to_num(Avm1_loadMember(clip, name));
		for (int j = 0; j < 4; j++) {
			Avm1_storeMember(clip, name, none[j]);
			double now = any_to_num(Avm1_loadMember(clip, name));
			if (!(fabs(set - (i == 4 ? 1 : 50)) < 0.5) || !(fabs(now - set) < 0.001)) {
				printf("%s became %g after no number %d\n", props[i], now, j);
				return 1;
			}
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

static int tl_sound_load(const char *name)
{
	return strcmp(name, "sound3") == 0 ? 3 : -1;
}

/* one action block on a fresh stack, its result */
static Any as1_run(Avm1 *vm, const unsigned char *code, uint32_t length)
{
	List_setLength(vm->stack, 0, ANY_UNDEF);
	return Avm1_run(vm, code, length) ? Avm1_top(vm) : any_str("(failed)");
}

/* SWF 6 and older convert as Flash Player 6 did (Ruffle core/src/avm1/value.rs): undefined is 0 as a number and
   "" as a text, and a text is true when its number is neither 0 nor NaN. SWF 7 keeps the ECMA rules. */
static bool check_as1_conversions(Avm1 *vm)
{
	static const unsigned char incUndef[] = {0x96, 1, 0, 3, 0x50, 0};
	static const unsigned char notZero[] = {0x96, 3, 0, 0, '0', 0, 0x12, 0};
	static const unsigned char notWord[] = {0x96, 5, 0, 0, 'a', 'b', 'c', 0, 0x12, 0};
	static const unsigned char addText[] = {0x96, 1, 0, 3, 0x96, 3, 0, 0, 'x', 0, 0x47, 0};
	static const unsigned char addNum[] = {0x96, 1, 0, 3, 0x96, 5, 0, 7, 2, 0, 0, 0, 0x47, 0};
	static const unsigned char textUndef[] = {0x96, 1, 0, 3, 0x4b, 0};
	static const unsigned char lessUndef[] = {0x96, 1, 0, 3, 0x96, 5, 0, 7, 1, 0, 0, 0, 0x48, 0};
	bool ok = true;
	Avm1_swfVersion = 6;
	Any r = as1_run(vm, incUndef, sizeof incUndef);
	if (r.tag != ANY_T_NUM || r.u.n != 1) {
		printf("SWF 6: undefined + 1 gave %s, expected 1\n", any_String(r));
		ok = false;
	}
	r = as1_run(vm, notZero, sizeof notZero);
	if (r.tag != ANY_T_BOOL || !r.u.b) {
		printf("SWF 6: !\"0\" gave %s, expected true\n", any_String(r));
		ok = false;
	}
	r = as1_run(vm, notWord, sizeof notWord);
	if (r.tag != ANY_T_BOOL || !r.u.b) {
		printf("SWF 6: !\"abc\" gave %s, expected true\n", any_String(r));
		ok = false;
	}
	r = as1_run(vm, addText, sizeof addText);
	if (r.tag != ANY_T_STR || strcmp(r.u.s, "x") != 0) {
		printf("SWF 6: undefined add2 \"x\" gave %s, expected x\n", any_String(r));
		ok = false;
	}
	r = as1_run(vm, addNum, sizeof addNum);
	if (r.tag != ANY_T_NUM || r.u.n != 2) {
		printf("SWF 6: undefined add2 2 gave %s, expected 2\n", any_String(r));
		ok = false;
	}
	r = as1_run(vm, textUndef, sizeof textUndef);
	if (r.tag != ANY_T_STR || r.u.s[0] != 0) {
		printf("SWF 6: String(undefined) gave %s, expected an empty text\n", any_String(r));
		ok = false;
	}
	r = as1_run(vm, lessUndef, sizeof lessUndef);
	if (r.tag != ANY_T_BOOL || !r.u.b) {
		printf("SWF 6: undefined < 1 gave %s, expected true\n", any_String(r));
		ok = false;
	}
	Avm1_swfVersion = 7;
	r = as1_run(vm, incUndef, sizeof incUndef);
	if (r.tag != ANY_T_NUM || r.u.n == r.u.n) {
		printf("SWF 7: undefined + 1 gave %s, expected NaN\n", any_String(r));
		ok = false;
	}
	r = as1_run(vm, notZero, sizeof notZero);
	if (r.tag != ANY_T_BOOL || r.u.b) {
		printf("SWF 7: !\"0\" gave %s, expected false\n", any_String(r));
		ok = false;
	}
	r = as1_run(vm, textUndef, sizeof textUndef);
	if (r.tag != ANY_T_STR || strcmp(r.u.s, "undefined") != 0) {
		printf("SWF 7: String(undefined) gave %s, expected undefined\n", any_String(r));
		ok = false;
	}
	Avm1_swfVersion = 0;
	List_setLength(vm->stack, 0, ANY_UNDEF);
	return ok;
}

/* AS2 classes: C extends B extends A, each constructor calls super(n), each greet calls super.greet()
   (B's through a DefineFunction2 register, C's through the "super" variable).
     function A(n) { this.n = n; }  A.prototype.greet = function () { return "A:" + this.n; };
     function B(n) { super(n + 1); }  B extends A;  B.prototype.greet = function () { return "B>" + super.greet(); };
     function C(n) { super(n * 10); }  C extends B;  C.prototype.greet = function () { return "C>" + super.greet(); };
     var c = new C(1); c.greet() + "|" + c.n */
static bool check_avm1_super(void)
{
	static const unsigned char code[] = {
		0x96, 0x03, 0x00, 0x00, 0x41, 0x00, 0x9b, 0x07, 0x00, 0x00, 0x01, 0x00, 0x6e, 0x00, 0x18, 0x00, 0x96, 0x06,
		0x00, 0x00, 0x74, 0x68, 0x69, 0x73, 0x00, 0x1c, 0x96, 0x03, 0x00, 0x00, 0x6e, 0x00, 0x96, 0x03, 0x00, 0x00,
		0x6e, 0x00, 0x1c, 0x4f, 0x1d, 0x96, 0x03, 0x00, 0x00, 0x41, 0x00, 0x1c, 0x96, 0x0b, 0x00, 0x00, 0x70, 0x72,
		0x6f, 0x74, 0x6f, 0x74, 0x79, 0x70, 0x65, 0x00, 0x4e, 0x96, 0x07, 0x00, 0x00, 0x67, 0x72, 0x65, 0x65, 0x74,
		0x00, 0x9b, 0x05, 0x00, 0x00, 0x00, 0x00, 0x1a, 0x00, 0x96, 0x04, 0x00, 0x00, 0x41, 0x3a, 0x00, 0x96, 0x06,
		0x00, 0x00, 0x74, 0x68, 0x69, 0x73, 0x00, 0x1c, 0x96, 0x03, 0x00, 0x00, 0x6e, 0x00, 0x4e, 0x47, 0x3e, 0x4f,
		0x96, 0x03, 0x00, 0x00, 0x42, 0x00, 0x9b, 0x07, 0x00, 0x00, 0x01, 0x00, 0x6e, 0x00, 0x21, 0x00, 0x96, 0x03,
		0x00, 0x00, 0x6e, 0x00, 0x1c, 0x96, 0x05, 0x00, 0x07, 0x01, 0x00, 0x00, 0x00, 0x47, 0x96, 0x0c, 0x00, 0x07,
		0x01, 0x00, 0x00, 0x00, 0x00, 0x73, 0x75, 0x70, 0x65, 0x72, 0x00, 0x3d, 0x17, 0x1d, 0x96, 0x03, 0x00, 0x00,
		0x42, 0x00, 0x1c, 0x96, 0x03, 0x00, 0x00, 0x41, 0x00, 0x1c, 0x69, 0x96, 0x03, 0x00, 0x00, 0x42, 0x00, 0x1c,
		0x96, 0x0b, 0x00, 0x00, 0x70, 0x72, 0x6f, 0x74, 0x6f, 0x74, 0x79, 0x70, 0x65, 0x00, 0x4e, 0x96, 0x07, 0x00,
		0x00, 0x67, 0x72, 0x65, 0x65, 0x74, 0x00, 0x8e, 0x08, 0x00, 0x00, 0x00, 0x00, 0x03, 0x11, 0x00, 0x21, 0x00,
		0x96, 0x04, 0x00, 0x00, 0x42, 0x3e, 0x00, 0x96, 0x05, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x96, 0x02, 0x00,
		0x04, 0x02, 0x96, 0x07, 0x00, 0x00, 0x67, 0x72, 0x65, 0x65, 0x74, 0x00, 0x52, 0x47, 0x3e, 0x4f, 0x96, 0x03,
		0x00, 0x00, 0x43, 0x00, 0x9b, 0x07, 0x00, 0x00, 0x01, 0x00, 0x6e, 0x00, 0x21, 0x00, 0x96, 0x03, 0x00, 0x00,
		0x6e, 0x00, 0x1c, 0x96, 0x05, 0x00, 0x07, 0x0a, 0x00, 0x00, 0x00, 0x0c, 0x96, 0x0c, 0x00, 0x07, 0x01, 0x00,
		0x00, 0x00, 0x00, 0x73, 0x75, 0x70, 0x65, 0x72, 0x00, 0x3d, 0x17, 0x1d, 0x96, 0x03, 0x00, 0x00, 0x43, 0x00,
		0x1c, 0x96, 0x03, 0x00, 0x00, 0x42, 0x00, 0x1c, 0x69, 0x96, 0x03, 0x00, 0x00, 0x43, 0x00, 0x1c, 0x96, 0x0b,
		0x00, 0x00, 0x70, 0x72, 0x6f, 0x74, 0x6f, 0x74, 0x79, 0x70, 0x65, 0x00, 0x4e, 0x96, 0x07, 0x00, 0x00, 0x67,
		0x72, 0x65, 0x65, 0x74, 0x00, 0x9b, 0x05, 0x00, 0x00, 0x00, 0x00, 0x27, 0x00, 0x96, 0x04, 0x00, 0x00, 0x43,
		0x3e, 0x00, 0x96, 0x05, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x96, 0x07, 0x00, 0x00, 0x73, 0x75, 0x70, 0x65,
		0x72, 0x00, 0x1c, 0x96, 0x07, 0x00, 0x00, 0x67, 0x72, 0x65, 0x65, 0x74, 0x00, 0x52, 0x47, 0x3e, 0x4f, 0x96,
		0x03, 0x00, 0x00, 0x63, 0x00, 0x96, 0x0d, 0x00, 0x07, 0x01, 0x00, 0x00, 0x00, 0x07, 0x01, 0x00, 0x00, 0x00,
		0x00, 0x43, 0x00, 0x40, 0x1d, 0x96, 0x05, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x96, 0x03, 0x00, 0x00, 0x63,
		0x00, 0x1c, 0x96, 0x07, 0x00, 0x00, 0x67, 0x72, 0x65, 0x65, 0x74, 0x00, 0x52, 0x96, 0x03, 0x00, 0x00, 0x7c,
		0x00, 0x47, 0x96, 0x03, 0x00, 0x00, 0x63, 0x00, 0x1c, 0x96, 0x03, 0x00, 0x00, 0x6e, 0x00, 0x4e, 0x47, 0x00
	};
	Avm1 *vm = Avm1_new();
	Any r = as1_run(vm, code, sizeof code);
	if (r.tag != ANY_T_STR || strcmp(r.u.s, "C>B>A:11|11") != 0) {
		printf("AVM1 super gave %s, expected C>B>A:11|11\n", any_String(r));
		return false;
	}
	return true;
}

/* for (k in o): the object's own names newest first, then its prototype's that it does not have, up to
   Object.prototype, whose built-in members are hidden. ASSetPropFlags(..., 1) hides one more.
     function A() {}  A.prototype.p = 1;  A.prototype.q = 2;
     var o = new A();  o.x = 1;  o.q = 3;  ASSetPropFlags(A.prototype, "p", 1);  o */
static bool check_avm1_forin(void)
{
	static const unsigned char code[] = {
		0x96, 0x03, 0x00, 0x00, 0x41, 0x00, 0x9b, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1d, 0x96, 0x03, 0x00,
		0x00, 0x41, 0x00, 0x1c, 0x96, 0x0b, 0x00, 0x00, 0x70, 0x72, 0x6f, 0x74, 0x6f, 0x74, 0x79, 0x70, 0x65, 0x00,
		0x4e, 0x96, 0x03, 0x00, 0x00, 0x70, 0x00, 0x96, 0x05, 0x00, 0x07, 0x01, 0x00, 0x00, 0x00, 0x4f, 0x96, 0x03,
		0x00, 0x00, 0x41, 0x00, 0x1c, 0x96, 0x0b, 0x00, 0x00, 0x70, 0x72, 0x6f, 0x74, 0x6f, 0x74, 0x79, 0x70, 0x65,
		0x00, 0x4e, 0x96, 0x03, 0x00, 0x00, 0x71, 0x00, 0x96, 0x05, 0x00, 0x07, 0x02, 0x00, 0x00, 0x00, 0x4f, 0x96,
		0x03, 0x00, 0x00, 0x6f, 0x00, 0x96, 0x08, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0x00, 0x40, 0x1d,
		0x96, 0x03, 0x00, 0x00, 0x6f, 0x00, 0x1c, 0x96, 0x03, 0x00, 0x00, 0x78, 0x00, 0x96, 0x05, 0x00, 0x07, 0x01,
		0x00, 0x00, 0x00, 0x4f, 0x96, 0x03, 0x00, 0x00, 0x6f, 0x00, 0x1c, 0x96, 0x03, 0x00, 0x00, 0x71, 0x00, 0x96,
		0x05, 0x00, 0x07, 0x03, 0x00, 0x00, 0x00, 0x4f, 0x96, 0x05, 0x00, 0x07, 0x01, 0x00, 0x00, 0x00, 0x96, 0x03,
		0x00, 0x00, 0x70, 0x00, 0x96, 0x03, 0x00, 0x00, 0x41, 0x00, 0x1c, 0x96, 0x0b, 0x00, 0x00, 0x70, 0x72, 0x6f,
		0x74, 0x6f, 0x74, 0x79, 0x70, 0x65, 0x00, 0x4e, 0x96, 0x15, 0x00, 0x07, 0x03, 0x00, 0x00, 0x00, 0x00, 0x41,
		0x53, 0x53, 0x65, 0x74, 0x50, 0x72, 0x6f, 0x70, 0x46, 0x6c, 0x61, 0x67, 0x73, 0x00, 0x3d, 0x17, 0x96, 0x03,
		0x00, 0x00, 0x6f, 0x00, 0x1c, 0x00
	};
	Avm1 *vm = Avm1_new();
	Any o = as1_run(vm, code, sizeof code);
	char names[64] = "";
	List_setLength(vm->stack, 0, ANY_UNDEF);
	Avm1_enumerate2(vm, o);
	for (Any k = List_pop(vm->stack); k.tag == ANY_T_STR && strlen(names) < 40; k = List_pop(vm->stack)) {
		strcat(names, k.u.s);
		strcat(names, ",");
	}
	if (strcmp(names, "q,x,") != 0) {
		printf("AVM1 for-in gave %s, expected q,x,\n", names);
		return false;
	}
	return true;
}

static void mouse_on(Any clip, const char *name)
{
	Any type = any_str(name), ev = as3_newv(as3_class_named("MouseEvent"), 1, &type);
	dyn_callv(Dict_gets(clip.u.p, "@display"), "dispatchEvent", 1, &ev);
}

/* a clip without a handler lets the mouse through to what is behind it, and a clip with one takes it from everything inside */
static bool check_avm1_pick(void)
{
	/* a.onPress = function () {}; a.in.onRelease = function () { gotoAndStop("bad"); }; b.onRelease = ... "good"; stop */
	static const unsigned char code[] = {
		0x96, 3, 0, 0, 'a', 0, 0x1c, 0x96, 9, 0, 0, 'o', 'n', 'P', 'r', 'e', 's', 's', 0, 0x9b, 5, 0, 0, 0, 0, 0, 0, 0x4f,
		0x96, 3, 0, 0, 'a', 0, 0x1c, 0x96, 4, 0, 0, 'i', 'n', 0, 0x4e, 0x96, 11, 0, 0, 'o', 'n', 'R', 'e', 'l', 'e', 'a', 's', 'e', 0,
		0x9b, 5, 0, 0, 0, 0, 7, 0, 0x8c, 4, 0, 'b', 'a', 'd', 0, 0x4f,
		0x96, 3, 0, 0, 'b', 0, 0x1c, 0x96, 11, 0, 0, 'o', 'n', 'R', 'e', 'l', 'e', 'a', 's', 'e', 0,
		0x9b, 5, 0, 0, 0, 0, 8, 0, 0x8c, 5, 0, 'g', 'o', 'o', 'd', 0, 0x4f, 0x07, 0};
	static const unsigned char stop[] = {0x07, 0};
	static const unsigned char *rootCode[] = {code, stop, stop}, *kidCode[] = {stop};
	static const uint32_t rootLength[] = {sizeof code, sizeof stop, sizeof stop}, kidLength[] = {sizeof stop};
	static const int32_t first[] = {0, 1, 2, 3};
	static const char *const labels[] = {NULL, "bad", "good"};
	static const Avm1Place places[] = {{1, 1, 5, "a", 0, 0, 1, 1}, {1, 2, 6, "b", 100, 0, 1, 1}, {1, 3, 6, "front", 100, 0, 1, 1}};
	static const Avm1Place inside[] = {{1, 1, 6, "in", 0, 0, 1, 1}};
	static const Avm1ClipData clips[] = {
		{0, 3, first, rootCode, rootLength, labels, places, 3, NULL, NULL, 0},
		{5, 1, first, kidCode, kidLength, NULL, inside, 1, NULL, NULL, 0},
		{6, 1, first, kidCode, kidLength, NULL, NULL, 0, NULL, NULL, 0}};
	Avm1 *vm = Avm1_new();
	Any root = Avm1Movie_new(vm, clips, 3);
	Any a = Dict_get(root.u.p, any_str("a")), b = Dict_get(root.u.p, any_str("b")), front = Dict_get(root.u.p, any_str("front"));
	Any in = Dict_get(a.u.p, any_str("in"));
	Any painted[] = {in, b, front};
	for (int i = 0; i < 3; i++) {
		Any g = dyn_get(Dict_gets(painted[i].u.p, "@display"), "graphics"), red = any_num(0xFF0000);
		dyn_callv(g, "beginFill", 1, &red);
		dyn_callv(g, "drawRect", 4, (Any[]){any_num(0), any_num(0), any_num(20), any_num(20)});
		dyn_callv(g, "endFill", 0, NULL);
	}
	Any top = Dict_gets(root.u.p, "@display");
	Avm1Movie_ownMouse(true);
	Any at = dyn_callv(top, "mouseTargetAt", 2, (Any[]){any_num(105), any_num(5)});
	Any none = dyn_callv(top, "mouseTargetAt", 2, (Any[]){any_num(60), any_num(5)});
	Avm1Movie_ownMouse(false);
	if (at.tag != ANY_T_OBJ || at.u.p != Dict_gets(b.u.p, "@display").u.p || none.tag == ANY_T_OBJ) {
		printf("the picture in front took the button's mouse\n");
		return false;
	}
	mouse_on(in, "mouseDown");
	mouse_on(in, "mouseUp");
	int frame = (int)any_to_num(Dict_get(root.u.p, any_str("_currentframe")));
	if (frame != 1) {
		printf("a clip inside one with a handler got the mouse: frame %d\n", frame);
		return false;
	}
	mouse_on(b, "mouseDown");
	mouse_on(b, "mouseUp");
	frame = (int)any_to_num(Dict_get(root.u.p, any_str("_currentframe")));
	if (frame != 3) {
		printf("the button behind the picture did nothing: frame %d\n", frame);
		return false;
	}
	return true;
}

/* clip.hitArea = another clip: its shape takes the mouse in place of the clip's own, seen or not, as soon as the clip has a mouse
   handler. It was a name nobody read: the clip answered where it is drawn */
static bool check_avm1_hit_area(void)
{
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), kids[2];
	static const char *const names[] = {"button", "area"};
	Any top = Dict_gets(root.u.p, "@display");
	for (int i = 0; i < 2; i++) {
		kids[i] = Avm1Clip_new(vm, root, names[i]);
		Any display = Dict_gets(kids[i].u.p, "@display"), g = dyn_get(display, "graphics"), red = any_num(0xFF0000);
		dyn_callv(g, "beginFill", 1, &red);
		dyn_callv(g, "drawRect", 4, (Any[]){any_num(i * 50), any_num(0), any_num(20), any_num(20)});
		dyn_callv(g, "endFill", 0, NULL);
		dyn_callv(top, "addChild", 1, &display);
	}
	Avm1_storeMember(kids[1], any_str("_visible"), any_bool(false));
	Avm1_storeMember(kids[0], any_str("hitArea"), kids[1]);
	Any button = Dict_gets(kids[0].u.p, "@display");
	Avm1Movie_ownMouse(true);
	Any without = dyn_callv(top, "mouseTargetAt", 2, (Any[]){any_num(60), any_num(5)}); /* (no handler: no button) */
	Avm1_storeMember(kids[0], any_str("onPress"), Dict_get(vm->global, any_str("MovieClip")));
	Any in = dyn_callv(top, "mouseTargetAt", 2, (Any[]){any_num(60), any_num(5)});
	Any own = dyn_callv(top, "mouseTargetAt", 2, (Any[]){any_num(5), any_num(5)});
	Avm1_storeMember(kids[0], any_str("hitArea"), ANY_UNDEF);
	Any again = dyn_callv(top, "mouseTargetAt", 2, (Any[]){any_num(5), any_num(5)});
	Avm1Movie_ownMouse(false);
	if (without.tag == ANY_T_OBJ || in.tag != ANY_T_OBJ || in.u.p != button.u.p || own.tag == ANY_T_OBJ || again.tag != ANY_T_OBJ ||
		again.u.p != button.u.p) {
		printf("hitArea: no handler %d, in the area %d, on the clip itself %d, without hitArea %d; expected 0 1 0 1\n",
			without.tag == ANY_T_OBJ, in.tag == ANY_T_OBJ, own.tag == ANY_T_OBJ, again.tag == ANY_T_OBJ);
		return false;
	}
	return true;
}

/* a button's own actions run in the clip that holds the button: gotoAndStop("main") moves that clip, and a label is found
   whatever its letters' size (Bubble Spinner's "Start game" did nothing, 2026-12-22) */
static bool check_avm1_button_clip(void)
{
	static const unsigned char onRelease[] = {0x8c, 5, 0, 'm', 'a', 'i', 'n', 0, 0};
	static const uint16_t conditions[] = {0x08};
	static const unsigned char *const codes[] = {onRelease};
	static const uint32_t lengths[] = {sizeof onRelease};
	static const Avm1ButtonData buttons[] = {{5, 1, conditions, codes, lengths}};
	static const unsigned char stop[] = {0x07, 0};
	static const unsigned char *rootCode[] = {stop, stop, stop};
	static const uint32_t rootLength[] = {sizeof stop, sizeof stop, sizeof stop};
	static const int32_t first[] = {0, 1, 2, 3};
	static const char *const labels[] = {"Start", NULL, "Main"};
	static const Avm1Place places[] = {{1, 1, 5, "btn", 0, 0, 1, 1}};
	static const Avm1ClipData clips[] = {{0, 3, first, rootCode, rootLength, labels, places, 1, NULL, NULL, 0}};
	Avm1 *vm = Avm1_new();
	Avm1Movie_setButtons(vm, buttons, 1);
	Any root = Avm1Movie_new(vm, clips, 1);
	Any button = Dict_get(root.u.p, any_str("btn"));
	if (button.tag != ANY_T_OBJ) {
		printf("no button to press\n");
		return false;
	}
	mouse_on(button, "mouseUp"); /* not pressed on it: no release (Lume's bubble went as soon as it came) */
	int frame = (int)any_to_num(Dict_get(root.u.p, any_str("_currentframe")));
	if (frame != 1) {
		printf("a button that was not pressed was released: frame %d\n", frame);
		return false;
	}
	mouse_on(button, "mouseDown");
	mouse_on(button, "mouseUp");
	frame = (int)any_to_num(Dict_get(root.u.p, any_str("_currentframe")));
	if (frame != 3) {
		printf("the button's gotoAndStop left its clip at frame %d\n", frame);
		return false;
	}
	return true;
}

/* btn.onRelease = function () { gotoAndStop("main"); } written in the root: called with the button as `this`, it moves the
   root, not the button (Lume's film could not be skipped, 2026-12-22); the clip of the function is gone: `this` moves */
static bool check_avm1_function_clip(void)
{
	static const unsigned char code[] = {
		0x96, 5, 0, 0, 'b', 't', 'n', 0, 0x1c, 0x96, 11, 0, 0, 'o', 'n', 'R', 'e', 'l', 'e', 'a', 's', 'e', 0,
		0x9b, 5, 0, 0, 0, 0, 8, 0, 0x8c, 5, 0, 'm', 'a', 'i', 'n', 0, 0x4f, 0x07, 0};
	static const unsigned char stop[] = {0x07, 0};
	static const unsigned char *rootCode[] = {code, stop, stop}, *kidCode[] = {stop, stop, stop};
	static const uint32_t rootLength[] = {sizeof code, sizeof stop, sizeof stop};
	static const uint32_t kidLength[] = {sizeof stop, sizeof stop, sizeof stop};
	static const int32_t first[] = {0, 1, 2, 3};
	static const char *const labels[] = {NULL, NULL, "main"}, *const kidLabels[] = {NULL, "main", NULL};
	static const Avm1Place places[] = {{1, 3, 5, "btn", 0, 0, 1, 1}};
	static const Avm1ClipData clips[] = {
		{0, 3, first, rootCode, rootLength, labels, places, 1, NULL, NULL, 0},
		{5, 3, first, kidCode, kidLength, kidLabels, NULL, 0, NULL, NULL, 0}};
	Avm1 *vm = Avm1_new();
	Any root = Avm1Movie_new(vm, clips, 2);
	Any button = Dict_get(root.u.p, any_str("btn")), out;
	if (button.tag != ANY_T_OBJ || !Avm1_callMethodArgs(vm, button, "onRelease", 0, NULL, &out)) {
		printf("no clip with a handler\n");
		return false;
	}
	int frame = (int)any_to_num(Dict_get(root.u.p, any_str("_currentframe")));
	int own = (int)any_to_num(Dict_get(button.u.p, any_str("_currentframe")));
	if (frame != 3 || own != 1) {
		printf("a handler's gotoAndStop: the clip it was written in is at %d, the button at %d; expected 3 and 1\n", frame, own);
		return false;
	}
	return true;
}

static Any number_field(int id)
{
	Any field = as3_newv(as3_class_named("TextField"), 0, NULL);
	dyn_set(field, "text", any_str(id == 7 ? "0" : id == 8 ? "old" : ""));
	return field;
}

/* A field placed with the name of a variable makes that variable, with the text it was drawn with, when there is none; one
   that is there stays and is shown (the door's lock in Lume counted up from an undefined number, 2026-12-22) */
static bool check_avm1_field_variable(void)
{
	static const unsigned char set[] = {0x96, 10, 0, 0, 'h', 'a', 's', 0, 0, 'n', 'e', 'w', 0, 0x1d, 0};
	static const unsigned char *code[] = {set, set};
	static const uint32_t length[] = {sizeof set, 1};
	static const int32_t first[] = {0, 1, 1};
	static const char *const labels[] = {NULL, NULL};
	static const Avm1Place places[] = {{1, 1, 7, "a", 0, 0, 1, 1}, {1, 2, 9, "c", 0, 0, 1, 1}, {2, 3, 8, "b", 0, 0, 1, 1}};
	static const Avm1ClipData clips[] = {{0, 2, first, code, length, labels, places, 3, NULL, NULL, 0}};
	static const Avm1TextVar vars[] = {{7, "count", false}, {8, "has", false}, {9, "empty", false}};
	Avm1 *vm = Avm1_new();
	vm->picture = number_field;
	Avm1Movie_setTextVars(vm, vars, 3);
	Any root = Avm1Movie_new(vm, clips, 1);
	Avm1Movie_advance(vm, root);
	Any count = Dict_get(root.u.p, any_str("count")), has = Dict_get(root.u.p, any_str("has")), empty = Dict_get(root.u.p, any_str("empty"));
	if (count.tag != ANY_T_STR || strcmp(count.u.s, "0") != 0 || has.tag != ANY_T_STR || strcmp(has.u.s, "new") != 0 || empty.tag != ANY_T_UNDEF) {
		printf("the fields' variables: count %s, has %s, empty %s; expected 0, new, undefined\n", any_String(count), any_String(has), any_String(empty));
		return false;
	}
	return true;
}

/* AS2's SharedObject writes an object's own members that for-in lists: no function, no __proto__, a clip as undefined
   (Monster Evolution's Object.prototype.copy was followed into the engine's own values: a crash, 2026-12-22) */
static bool check_avm1_save_object(void)
{
	Avm1 *vm = Avm1_new();
	static const unsigned char addCopy[] = {
		0x96, 8, 0, 0, 'O', 'b', 'j', 'e', 'c', 't', 0, 0x1c, 0x96, 11, 0, 0, 'p', 'r', 'o', 't', 'o', 't', 'y', 'p', 'e', 0, 0x4e,
		0x96, 6, 0, 0, 'c', 'o', 'p', 'y', 0, 0x9b, 5, 0, 0, 0, 0, 0, 0, 0x4f, 0};
	Any made, inner;
	uint32_t hint = 0;
	if (!Avm1_run(vm, addCopy, sizeof addCopy) || !Avm1_newObjectArgs(vm, "Object", 0, NULL, &made) || !Avm1_newObjectArgs(vm, "Object", 0, NULL, &inner)) {
		printf("no object to save\n");
		return false;
	}
	Avm1_setMemberPlain(inner, "gold", any_num(7), &hint);
	Avm1_setMemberPlain(made, "level", any_num(3), &hint);
	Avm1_setMemberPlain(made, "call", Avm1_getMemberPlain(made, "copy", &hint), &hint);
	Avm1_setMemberPlain(made, "in", inner, &hint);
	Avm1_setMemberPlain(inner, "back", made, &hint); /* (a circle: the second time it is undefined) */
	Any cls = Avm1_getVarPlain(vm, "SharedObject", &hint);
	Any text = dyn_callv(cls, "encode", 1, &made);
	const char *want = "o2:s5:leveld3;s2:ino2:s4:goldd7;s4:backu";
	if (text.tag != ANY_T_STR || strcmp(any_to_str(text), want) != 0) {
		printf("saved as %s\n", any_String(text));
		return false;
	}
	return true;
}

static int display_place(Any root, const char *name)
{
	Any clip = Dict_get(root.u.p, any_str(name));
	Any kid = clip.tag == ANY_T_OBJ ? dyn_get(clip, "@display") : ANY_UNDEF;
	return kid.tag == ANY_T_OBJ ? (int)any_to_num(dyn_callv(dyn_get(root, "@display"), "getChildIndex", 1, &kid)) : -1;
}

/* The timeline's depths are 16384 below a script's: what attachMovie puts at depth 0 is above all of the timeline and takes
   nobody's place (Bubble Spinner's board, at depth 0, was behind the background, 2026-12-22). swapDepths to an empty depth
   moves the clip there; removeMovieClip leaves the timeline's own clips. */
static bool check_avm1_depths(void)
{
	static const int32_t first[] = {0, 0, 0}, kidFirst[] = {0, 0};
	static const unsigned char *code[] = {(const unsigned char *)""};
	static const uint32_t length[] = {1};
	static const Avm1Place places[] = {{1, 1, 2, "back", 0, 0, 1, 1}, {1, 5, 2, "front", 0, 0, 1, 1}};
	static const Avm1ClipData clips[] = {{0, 2, first, code, length, NULL, places, 2, NULL, NULL, 0}, {2, 1, kidFirst, code, length, NULL, NULL, 0, NULL, NULL, 0}};
	Avm1 *vm = Avm1_new();
	Any root = Avm1Movie_new(vm, clips, 2), r;
	uint32_t h = 0;
	Any low[] = {any_str("low"), any_num(0)}, five[] = {any_str("five"), any_num(5)};
	Avm1_callMethodPlain(vm, root, "createEmptyMovieClip", 2, low, &r, &h);
	h = 0;
	Avm1_callMethodPlain(vm, root, "createEmptyMovieClip", 2, five, &r, &h);
	Any front = Dict_get(root.u.p, any_str("front")), to = any_num(3), depth = ANY_UNDEF, next = ANY_UNDEF;
	if (front.tag != ANY_T_OBJ || display_place(root, "front") != 1 || display_place(root, "low") != 2 || display_place(root, "five") != 3) {
		printf("a script's clip is not above the timeline: front %d, low %d, five %d\n", display_place(root, "front"), display_place(root, "low"), display_place(root, "five"));
		return false;
	}
	h = 0;
	Avm1_callMethodPlain(vm, front, "getDepth", 0, NULL, &depth, &h);
	h = 0;
	Avm1_callMethodPlain(vm, front, "removeMovieClip", 0, NULL, &r, &h);
	bool stays = Dict_get(root.u.p, any_str("front")).tag == ANY_T_OBJ;
	h = 0;
	Avm1_callMethodPlain(vm, front, "swapDepths", 1, &to, &r, &h);
	h = 0;
	Avm1_callMethodPlain(vm, root, "getNextHighestDepth", 0, NULL, &next, &h);
	if (any_to_num(depth) != 5 - 16384 || !stays || any_to_num(next) != 6 || display_place(root, "low") != 1 || display_place(root, "front") != 2 ||
		display_place(root, "five") != 3) {
		printf("depth %g, stays %d, next %g; low %d, front %d, five %d\n", any_to_num(depth), stays, any_to_num(next), display_place(root, "low"),
			display_place(root, "front"), display_place(root, "five"));
		return false;
	}
	h = 0;
	Avm1_callMethodPlain(vm, front, "removeMovieClip", 0, NULL, &r, &h);
	if (Dict_get(root.u.p, any_str("front")).tag == ANY_T_OBJ) {
		printf("a clip moved to a script's depth was not removed\n");
		return false;
	}
	return true;
}

static int hostCalls;
static Any host_called(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	hostCalls += argc == 2 && any_to_num(args[0]) == 4 && thisArg.tag == ANY_T_OBJ ? 1 : argc == 1 && args[0].tag == ANY_T_BOOL && !args[0].u.b ? 100 : 1000;
	return ANY_UNDEF;
}

static const char *hostLog;
static Any host_logged(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	uint32_t h = 0;
	hostLog = as3_str_add_any(hostLog, Avm1_getMemberPlain(thisArg, "tag", &h));
	if (vm->clipProto != NULL) { /* what super() of a class that extends MovieClip does */
		Any out;
		Any movieClip = Avm1_getVarName(vm, "MovieClip"), call[] = {thisArg};
		Avm1_callMethodArgs(vm, movieClip, "call", 1, call, &out);
	}
	hostLog = as3_str_add_any(hostLog, any_num(argc));
	hostLog = as3_str_add_any(hostLog, argc > 0 ? args[argc - 1] : any_str("-"));
	return any_num(7);
}

/* Function.call and apply (mx.utils.Delegate), Object.registerClass: there were none, so Bloons' monkey threw no dart and its
   balloons were clips without a class (2026-12-22) */
static bool check_avm1_functions(void)
{
	Avm1 *vm = Avm1_new();
	uint32_t h = 0;
	Any self, fn = Avm1_nativeFunction("logged", host_logged), r = ANY_UNDEF, r2 = ANY_UNDEF;
	Avm1_newObjectArgs(vm, "Object", 0, NULL, &self);
	Avm1_setMemberPlain(self, "tag", any_str("T"), &h);
	hostLog = "";
	Any two[] = {any_num(1), any_num(2)}, call[] = {self, any_num(1), any_num(5)}, apply[] = {self, any_obj(List_of(2, two))};
	Avm1_callMethodPlain(vm, fn, "call", 3, call, &r, &h);
	Avm1_callMethodArgs(vm, fn, "apply", 2, apply, &r2);
	Avm1_callMethodPlain(vm, fn, "apply", 1, apply, &r2, &h);
	if (strcmp(hostLog, "T25T22T0-") != 0 || any_to_num(r) != 7 || any_to_num(r2) != 7) {
		printf("Function.call / apply: %s\n", hostLog);
		return false;
	}
	static const Avm1Symbol symbols[] = {{"ball", 5}};
	static const Avm1Place places[] = {{.frame = 1, .depth = 2, .id = 5, .sx = 1, .sy = 1, .name = "placed"}};
	static const Avm1ClipData clips[] = {{.id = 0, .frameCount = 1, .places = places, .placeCount = 1}, {.id = 5, .frameCount = 1}};
	static const int32_t firsts[] = {0, 0};
	Avm1ClipData all[2] = {clips[0], clips[1]};
	all[0].frameFirst = all[1].frameFirst = firsts;
	static const unsigned char *const none[] = {(const unsigned char *)""};
	all[0].code = all[1].code = none;
	Avm1Movie_setSymbols(vm, symbols, 1);
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "maker"); /* (makes the VM's MovieClip) */
	Any proto = Avm1_getMemberPlain(fn, "prototype", &h), klass[] = {any_str("ball"), fn}, attach[] = {any_str("ball"), any_str("made"), any_num(3), self};
	if (proto.tag != ANY_T_OBJ) {
		Avm1_newObjectArgs(vm, "Object", 0, NULL, &proto);
		Avm1_setMemberPlain(fn, "prototype", proto, &h);
	}
	Avm1_setMemberPlain(proto, "tag", any_str("P"), &h);
	Avm1_setMemberPlain(proto, "kind", any_str("bloon"), &h);
	Avm1_callMethodArgs(vm, Avm1_getVarName(vm, "Object"), "registerClass", 2, klass, &r);
	hostLog = "";
	root = Avm1Movie_new(vm, all, 2);
	Avm1_callMethodArgs(vm, root, "attachMovie", 4, attach, &r2);
	Any placed = Avm1_getMemberPlain(root, "placed", &h);
	if (r.tag != ANY_T_BOOL || !r.u.b || strcmp(hostLog, "P0-T0-") != 0 || placed.tag != ANY_T_OBJ || r2.tag != ANY_T_OBJ ||
		strcmp(any_String(Avm1_getMemberPlain(placed, "kind", &h)), "bloon") != 0 || strcmp(any_String(Avm1_getMemberPlain(r2, "kind", &h)), "bloon") != 0) {
		printf("registerClass: %s (%d %d)\n", hostLog, placed.tag, r2.tag);
		return false;
	}
	if (strcmp(any_String(Avm1_getMemberPlain(placed, "_name", &h)), "placed") != 0) {
		printf("super() of a clip's class made the clip anew\n");
		return false;
	}
	return true;
}

/* Stage, System, the listeners of Key and Mouse, on(keyPress): there were none, so a dart of Bloons that left the screen
   (this._x > Stage.width - 20) never came back (2026-12-22) */
static bool check_avm1_listeners(void)
{
	Avm1 *vm = Avm1_new();
	uint32_t h = 0;
	Avm1_setStage(vm, 640, 480);
	Any st = Avm1_getVarName(vm, "Stage"), key = Avm1_getVarName(vm, "Key"), mouse = Avm1_getVarName(vm, "Mouse"), r, ears, fn = Avm1_nativeFunction("heard", host_logged);
	Avm1_newObjectArgs(vm, "Object", 0, NULL, &ears);
	Avm1_setMemberPlain(ears, "tag", any_str("E"), &h);
	Avm1_setMemberPlain(ears, "onKeyDown", fn, &h);
	Avm1_setMemberPlain(ears, "onMouseUp", fn, &h);
	Avm1_callMethodArgs(vm, key, "addListener", 1, &ears, &r);
	Avm1_callMethodArgs(vm, key, "addListener", 1, &ears, &r);
	Avm1_callMethodArgs(vm, mouse, "addListener", 1, &ears, &r);
	static const unsigned char set[] = {0x96, 8, 0, 0, 'k', 0, 7, 1, 0, 0, 0, 0x1d, 0}; /* k = 1 */
	static const uint16_t on[] = {32 << 9};
	static const unsigned char *const codes[] = {set};
	static const uint32_t lengths[] = {sizeof set};
	static const Avm1ButtonData button = {.recordCount = 1, .conditions = on, .code = codes, .length = lengths};
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "keyed"), kid = Avm1Clip_new(vm, root, "press");
	Dict_set(kid.u.p, any_str("@button"), any_raw((void *)&button));
	List_push(Dict_gets(root.u.p, "@childlist").u.p, kid);
	hostLog = "";
	Avm1Movie_key(vm, root, 65, 97, true);
	bool early = Avm1_getMemberPlain(root, "k", &h).tag != ANY_T_UNDEF;
	Avm1Movie_key(vm, root, 32, 32, true);
	Avm1Movie_key(vm, root, 32, 32, false);
	Avm1Movie_mouse(vm, root, false);
	Any code = ANY_UNDEF;
	Avm1_callMethodArgs(vm, key, "getCode", 0, NULL, &code);
	Avm1_callMethodArgs(vm, key, "removeListener", 1, &ears, &r);
	Avm1Movie_key(vm, root, 32, 32, true);
	if (strcmp(hostLog, "E0-E0-E0-") != 0 || early || any_to_num(Avm1_getMemberPlain(root, "k", &h)) != 1 || any_to_num(code) != 32 ||
		any_to_num(Avm1_getMemberPlain(st, "width", &h)) != 640) {
		printf("listeners: %s, early %d, k %g, code %g, width %g\n", hostLog, early, any_to_num(Avm1_getMemberPlain(root, "k", &h)), any_to_num(code),
			any_to_num(Avm1_getMemberPlain(st, "width", &h)));
		return false;
	}
	return true;
}

/* LoadVars, setInterval, escape: there were none (Bloons reads its levels with LoadVars.decode: an empty sky, 2026-12-22) */
static bool check_avm1_host(void)
{
	Avm1 *vm = Avm1_new();
	uint32_t h = 0;
	Any vars, text = any_str("name=First+one&0-3=12&note=%C3%A7+%26&empty"), r;
	if (!Avm1_newObjectArgs(vm, "LoadVars", 0, NULL, &vars) || vars.tag != ANY_T_OBJ || !Avm1_callMethodArgs(vm, vars, "decode", 1, &text, &r) ||
		strcmp(any_String(Avm1_getMemberPlain(vars, "name", &h)), "First one") != 0 || strcmp(any_String(Avm1_getMemberPlain(vars, "0-3", &h)), "12") != 0 ||
		strcmp(any_String(Avm1_getMemberPlain(vars, "note", &h)), "\xC3\xA7 &") != 0) {
		printf("LoadVars.decode did not make the members\n");
		return false;
	}
	Avm1_callMethodArgs(vm, vars, "toString", 0, NULL, &r);
	if (strcmp(any_String(r), "name=First%20one&0%2D3=12&note=%C3%A7%20%26&empty=") != 0) {
		printf("LoadVars.toString: %s\n", any_String(r));
		return false;
	}
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "base"), id;
	Any fn = Avm1_nativeFunction("called", host_called);
	Any every[] = {root, any_str("tick"), any_num(1), any_num(4), any_num(5)}, url = any_str("http://nowhere/");
	Avm1_setMemberPlain(root, "tick", fn, &h);
	Avm1_setMemberPlain(vars, "onLoad", fn, &h);
	int32_t saved = As3_fixedClockMs;
	As3_fixedClockMs = 1000;
	Avm1_callFunctionArgs(vm, "setInterval", 5, every, &id);
	Avm1_callMethodArgs(vm, vars, "load", 1, &url, &r);
	hostCalls = 0;
	for (int i = 0; i < 3; i++) {
		As3_fixedClockMs += 100;
		Avm1Movie_advance(vm, root);
	}
	int before = hostCalls;
	Avm1_callFunctionArgs(vm, "clearInterval", 1, &id, &r);
	As3_fixedClockMs += 100;
	Avm1Movie_advance(vm, root);
	As3_fixedClockMs = saved;
	if (before != 103 || hostCalls != 103) {
		printf("three ticks and one failed load gave %d, after clearInterval %d; expected 103\n", before, hostCalls);
		return false;
	}
	return true;
}

static Any prop_get(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	uint32_t h = 0;
	return any_num(any_to_num(Avm1_getMemberPlain(thisArg, "inside", &h)) * 2);
}

static Any prop_set(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	uint32_t h = 0;
	Avm1_setMemberPlain(thisArg, "inside", any_num(argc > 0 ? any_to_num(args[0]) + 1 : -1), &h);
	return ANY_UNDEF;
}

/* Object.addProperty: what `function get x()` of an ActionScript 2 class is compiled to. The player had none: every such member was
   undefined (found by tools/gamescan in the text of six games, 2026-12-23). Read and written by each way the program has */
static bool check_avm1_properties(void)
{
	Avm1 *vm = Avm1_new();
	uint32_t h = 0;
	Any proto, one, two, r = ANY_UNDEF;
	Any get = Avm1_nativeFunction("get", prop_get), set = Avm1_nativeFunction("set", prop_set);
	Avm1_newObjectArgs(vm, "Object", 0, NULL, &proto);
	Avm1_newObjectArgs(vm, "Object", 0, NULL, &one);
	Avm1_newObjectArgs(vm, "Object", 0, NULL, &two);
	Avm1_setMemberName(one, "__proto__", proto);
	Avm1_setMemberName(two, "__proto__", proto);
	Any both[] = {any_str("size"), get, set}, reads[] = {any_str("fixed"), get, ANY_NULL};
	Avm1_callMethodArgs(vm, proto, "addProperty", 3, both, &r);
	Avm1_callMethodPlain(vm, proto, "addProperty", 3, reads, &r, &h);
	uint32_t hs = 0, hg = 0;
	Avm1_setMemberPlain(one, "size", any_num(4), &hs);  /* inside = 5 */
	Avm1_setMemberName(two, "size", any_num(9));        /* inside = 10 */
	Avm1_setMemberPlain(one, "fixed", any_num(1), &hs); /* nobody sets it */
	Number got[] = {any_to_num(Avm1_getMemberPlain(one, "size", &hg)), any_to_num(Avm1_getMemberName(two, "size")), any_to_num(Avm1_getMemberPlain(one, "fixed", &hg)),
		any_to_num(Avm1_loadMember(two, any_str("size")))};
	/* a clip's own, read and written as a variable of its code */
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root");
	Avm1_callMethodArgs(vm, root, "addProperty", 3, both, &r);
	static const unsigned char vars[] = {0x96, 11, 0, 0, 's', 'i', 'z', 'e', 0, 7, 6, 0, 0, 0, 0x1d, /* size = 6 */
		0x96, 11, 0, 0, 'o', 'u', 't', 0, 0, 's', 'i', 'z', 'e', 0, 0x1c, 0x1d, 0};               /* out = size */
	vm->scope = root.u.p;
	bool ran = Avm1_run(vm, vars, sizeof vars);
	Number out = any_to_num(Avm1_getMemberName(root, "out"));
	uint32_t hv = 0, hw = 0;
	Avm1_setVarPlain(vm, "size", any_num(20), &hw);
	Number plain = any_to_num(Avm1_getVarPlain(vm, "size", &hv));
	if (!ran || plain != 42 || got[0] != 10 || got[1] != 20 || got[2] != 10 || got[3] != 20 || out != 14) {
		printf("addProperty: %g %g %g %g, as a variable %g %g (10 20 10 20, 14 42)\n", got[0], got[1], got[2], got[3], out, plain);
		return false;
	}
	/* Flash 8's classes, by their own names and with ActionScript 2's arguments */
	{
		Any flash = Avm1_getVarName(vm, "flash"), display = Avm1_getMemberName(flash, "display"), geom = Avm1_getMemberName(flash, "geom"), filters = Avm1_getMemberName(flash, "filters");
		Any size[] = {any_num(20), any_num(10), any_bool(true), any_num(0)}, dot[] = {any_num(3), any_num(4), any_num(0xFF336699)}, at[] = {any_num(3), any_num(4)};
		Any bd, m, glow, moved[] = {any_num(5), any_num(6)}, p, px = ANY_UNDEF, clip = Avm1Clip_new(vm, root, "pic");
		uint32_t hm = 0;
		if (!Avm1_newMethodArgs(vm, display, any_str("BitmapData"), 4, size, &bd) || !Avm1_newMethodArgs(vm, geom, any_str("Matrix"), 0, NULL, &m) ||
			!Avm1_newMethodArgs(vm, filters, any_str("GlowFilter"), 1, dot, &glow) || !Avm1_newMethodArgs(vm, geom, any_str("Point"), 2, at, &p)) {
			printf("no Flash 8 classes\n");
			return false;
		}
		Avm1_callMethodArgs(vm, bd, "setPixel32", 3, dot, &r);
		Avm1_callMethodPlain(vm, bd, "getPixel", 2, at, &px, &hm);
		Avm1_callMethodArgs(vm, m, "translate", 2, moved, &r);
		Any one1[] = {glow}, list = any_obj(List_of(1, one1)), depth[] = {bd, any_num(7)};
		Avm1_setMemberPlain(clip, "filters", list, &hm);
		Avm1_setMemberName(clip, "blendMode", any_num(8));
		Avm1_callMethodArgs(vm, clip, "attachBitmap", 2, depth, &r);
		Any seen = Avm1_displayOf(clip), kids = dyn_get(seen, "numChildren"), drawn[] = {clip, m};
		Avm1_setMemberName(clip, "blendMode", any_str("normal"));
		Avm1_setMemberName(clip, "filters", ANY_NULL);
		Any without = Avm1_getMemberName(clip, "filters");
		Avm1_setMemberPlain(clip, "filters", list, &hm);
		Avm1_setMemberName(clip, "filters", any_num(0)); /* no list: none (You Only Live Once's chosen flag stayed grey, 2026-12-23) */
		if (any_to_num(dyn_get(without, "length")) != 0 || any_to_num(dyn_get(dyn_get(seen, "filters"), "length")) != 0) {
			printf("filters = null or 0 does not take them off\n");
			return false;
		}
		Avm1_callMethodArgs(vm, bd, "draw", 2, drawn, &r);
		if (any_to_num(px) != 0x336699 || any_to_num(Avm1_getMemberPlain(m, "tx", &hm)) != 5 || any_to_num(Avm1_getMemberName(p, "y")) != 4 ||
			any_to_num(Avm1_getMemberName(bd, "width")) != 20 || any_to_num(kids) != 1 ||
			any_to_num(dyn_get(Avm1_getMemberPlain(clip, "filters", &hm), "length")) != 0) {
			printf("Flash 8: pixel %x, matrix %g, point %g, width %g, children %g\n", (unsigned)any_to_num(px), any_to_num(Avm1_getMemberName(m, "tx")),
				any_to_num(Avm1_getMemberName(p, "y")), any_to_num(Avm1_getMemberName(bd, "width")), any_to_num(kids));
			return false;
		}
		Any box, sides[] = {any_num(10), any_num(20), any_num(30), any_num(40)}, moves = Avm1_getMemberPlain(clip, "transform", &hm);
		Avm1_newMethodArgs(vm, geom, any_str("Rectangle"), 4, sides, &box);
		Avm1_setMemberPlain(box, "right", any_num(100), &hm);
		Avm1_setMemberPlain(clip, "scrollRect", box, &hm);
		Avm1_setMemberPlain(moves, "matrix", m, &hm); /* translate(5, 6) */
		Number seenX = any_to_num(Avm1_getMemberName(clip, "_x")), wide = any_to_num(Avm1_getMemberName(Avm1_getMemberName(clip, "scrollRect"), "width"));
		if (seenX != 5 || wide != 90 || any_to_num(Avm1_getMemberPlain(Avm1_getMemberName(moves, "matrix"), "ty", &hm)) != 6) {
			printf("transform.matrix put the clip at %g, scrollRect is %g wide\n", seenX, wide);
			return false;
		}
		Any format, name[] = {any_str("Arial"), any_num(14), any_num(0xFF0000)};
		if (!Avm1_newObjectArgs(vm, "TextFormat", 3, name, &format) || any_to_num(Avm1_getMemberName(format, "size")) != 14) {
			printf("no TextFormat\n");
			return false;
		}
		/* startDrag, stopDrag as instructions: no box, no lock, "pic" */
		static const unsigned char start[] = {0x96, 9, 0, 5, 0, 5, 0, 0, 'p', 'i', 'c', 0, 0x27, 0x28, 0};
		vm->scope = root.u.p;
		if (!Avm1_run(vm, start, sizeof start)) {
			printf("StartDrag, EndDrag\n");
			return false;
		}
	}
	/* a mask by the program; a movie that cannot be loaded says so */
	Any a = Avm1Clip_new(vm, root, "a"), b = Avm1Clip_new(vm, root, "b"), loader, ears, onError = Avm1_nativeFunction("onLoadError", host_logged);
	Avm1_callMethodArgs(vm, a, "setMask", 1, &b, &r);
	Any shown = Avm1_displayOf(a), mask = dyn_get(shown, "mask");
	Any off = ANY_NULL;
	Avm1_callMethodArgs(vm, a, "setMask", 1, &off, &r);
	if (mask.tag != ANY_T_OBJ || mask.u.p != Avm1_displayOf(b).u.p || dyn_get(shown, "mask").tag == ANY_T_OBJ) {
		printf("setMask did not set or take away the mask\n");
		return false;
	}
	Avm1_newObjectArgs(vm, "Object", 0, NULL, &ears);
	Avm1_setMemberName(ears, "tag", any_str("L"));
	Avm1_setMemberName(ears, "onLoadError", onError);
	Any call[] = {any_str("http://x/y.swf"), a};
	if (!Avm1_newObjectArgs(vm, "MovieClipLoader", 0, NULL, &loader) || loader.tag != ANY_T_OBJ) {
		printf("no MovieClipLoader\n");
		return false;
	}
	Avm1_callMethodArgs(vm, loader, "addListener", 1, &ears, &r);
	hostLog = "";
	Avm1_callMethodArgs(vm, loader, "loadClip", 2, call, &r);
	Any tell[] = {a};
	Avm1_callMethodArgs(vm, loader, "@fail", 1, tell, &r); /* (what its timer calls) */
	if (strcmp(hostLog, "L3404") != 0) {
		printf("MovieClipLoader told %s\n", hostLog);
		return false;
	}
	return true;
}

/* A clip used as text is its path: trace(clip) wrote "[object Object]" where Flash writes "_level0.front". A plain object
   keeps "[object Object]" (2026-12-24). */
static bool check_avm1_clip_text(void)
{
	static const int32_t first[] = {0, 0, 0}, kidFirst[] = {0, 0};
	static const unsigned char *code[] = {(const unsigned char *)""};
	static const uint32_t length[] = {1};
	static const Avm1Place places[] = {{1, 5, 2, "front", 0, 0, 1, 1}};
	static const Avm1ClipData clips[] = {{0, 2, first, code, length, NULL, places, 1, NULL, NULL, 0}, {2, 1, kidFirst, code, length, NULL, NULL, 0, NULL, NULL, 0}};
	Avm1 *vm = Avm1_new();
	Any root = Avm1Movie_new(vm, clips, 2), made = ANY_UNDEF;
	Any front = Dict_get(root.u.p, any_str("front")), inner[] = {any_str("inner"), any_num(1)};
	As3Dict *plain = Dict_new();
	Dict_set(plain, any_str("__proto__"), any_obj(vm->objectProto));
	uint32_t h = 0;
	Avm1_callMethodPlain(vm, front, "createEmptyMovieClip", 2, inner, &made, &h);
	const struct {
		Any clip;
		const char *text;
	} want[] = {{root, "_level0"}, {front, "_level0.front"}, {made, "_level0.front.inner"}, {any_obj(plain), "[object Object]"}};
	for (size_t i = 0; i < sizeof want / sizeof *want; i++) {
		Any out = ANY_UNDEF;
		h = 0;
		Avm1_callMethodPlain(vm, want[i].clip, "toString", 0, NULL, &out, &h);
		const char *text = any_to_str(out);
		if (text == NULL || strcmp(text, want[i].text) != 0) {
			printf("a clip as text is \"%s\", expected \"%s\"\n", text != NULL ? text : "(null)", want[i].text);
			return false;
		}
	}
	return true;
}

/* @avm1_extra: the target changes during a block. The clip running it must come back afterwards. */
static int loadPictures[8], loadPictureCount;
static Any load_picture(int id)
{
	loadPictures[loadPictureCount++ & 7] = id;
	return ANY_UNDEF;
}

static Any load_heard(Avm1 *vm, char letter)
{
	char one[2] = {letter, 0};
	Any log = Avm1_getMemberName(any_obj(vm->global), "log");
	Avm1_setMemberName(any_obj(vm->global), "log", any_str(as3_strdup(as3_str_add_any(any_to_str(log), any_str(one)))));
	return ANY_UNDEF;
}

static Any load_start(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg, (void)args;
	return load_heard(vm, argc == 1 ? 'S' : '?');
}

static Any load_progress(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	return load_heard(vm, argc == 3 && any_to_num(args[1]) == avm1_loads[0]->bytes && any_to_num(args[2]) == avm1_loads[0]->bytes ? 'P' : '?');
}

static Any load_complete(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	return load_heard(vm, argc == 2 && Avm1_getMemberName(args[0], "own").tag == ANY_T_UNDEF ? 'C' : '?');
}

static Any load_init(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	return load_heard(vm, argc == 1 && any_to_num(Avm1_getMemberName(args[0], "own")) == 5 ? 'I' : '?');
}

static Any load_unload(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg, (void)argc, (void)args;
	return load_heard(vm, 'U');
}

static bool load_log(Avm1 *vm, const char *what, const char *want)
{
	const char *log = any_to_str(Avm1_getMemberName(any_obj(vm->global), "log"));
	bool same = strcmp(log, want) == 0;
	if (!same) {
		printf("%s: %s, not %s\n", what, log, want);
	}
	Avm1_setMemberName(any_obj(vm->global), "log", any_str(""));
	return same;
}

/* loadMovie, unloadMovie and MovieClipLoader.loadClip did nothing: a game made of several SWFs stood still or stayed empty
   (2026-12-24). The SWF is avm1_case.py write_loaded's; the order of the events is that of Shumway's
   test/swfs/avm1/moviecliploader/loader.swf.trace */
static int check_avm1_loads(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	vm->url = "http://a.com/game/main.swf";
	vm->movieBytes = 77;
	vm->picture = load_picture;
	Avm1Movie_setLoads(vm, avm1_loads, avm1_loadCount);
	/* the game's own sprite 7 ("part" is its 8) is empty, and stays the game's after a load */
	static const Avm1Place places[] = {{.frame = 1, .depth = 1, .id = 7, .name = "box", .x = 30, .hasMatrix = true, .sx = 1, .sy = 1}};
	static const int32_t first[] = {0, 0};
	static const unsigned char *const code[] = {NULL};
	static const Avm1ClipData clips[] = {{.id = 0, .frameCount = 1, .frameFirst = first, .code = code, .places = places, .placeCount = 1}, {.id = 7, .frameCount = 1}, {.id = 8, .frameCount = 3}};
	static const Avm1Symbol symbols[] = {{"part", 8}};
	Avm1Movie_setSymbols(vm, symbols, 1);
	Any root = Avm1Movie_new(vm, clips, 3), box = Avm1_getMemberName(root, "box"), loader, r;
	loadPictureCount = 0;
	Avm1_setMemberName(any_obj(vm->global), "log", any_str(""));
	Avm1_setMemberName(box, "old", any_num(1));
	Avm1_setMemberName(box, "_visible", any_bool(false));
	Avm1_setMemberName(box, "_alpha", any_num(50));
	Avm1_newObjectArgs(vm, "MovieClipLoader", 0, NULL, &loader);
	Avm1_setMemberName(loader, "onLoadStart", Avm1_nativeFunction("onLoadStart", load_start));
	Avm1_setMemberName(loader, "onLoadProgress", Avm1_nativeFunction("onLoadProgress", load_progress));
	Avm1_setMemberName(loader, "onLoadComplete", Avm1_nativeFunction("onLoadComplete", load_complete));
	Avm1_setMemberName(loader, "onLoadInit", Avm1_nativeFunction("onLoadInit", load_init));
	Any call[] = {any_str("./parts/loaded.swf?r=12"), box};
	Avm1_callMethodArgs(vm, loader, "loadClip", 2, call, &r);
	if (!any_to_bool(r) || !load_log(vm, "inside loadClip", "")) {
		return 1;
	}
	Avm1Movie_advance(vm, root);
	if (!load_log(vm, "MovieClipLoader", "SPCik1kI")) {
		return 1;
	}
	Any kid = Avm1_getMemberName(box, "att");
	if (loadPictureCount != 2 || loadPictures[0] != 65536 + 3 || loadPictures[1] != 65536 + 3) {
		printf("the loaded SWF's shape 3 is picture 65539: %d of %d\n", loadPictures[0], loadPictureCount);
		return 1;
	}
	if (any_to_num(Avm1_getMemberName(box, "_totalframes")) != 2 || any_to_num(Avm1_getMemberName(box, "_x")) != 30 || Avm1_getMemberName(box, "old").tag != ANY_T_UNDEF ||
		Avm1_getMemberName(root, "box").u.p != box.u.p || strcmp(any_to_str(Avm1_getMemberName(kid, "_url")), "http://a.com/game/parts/loaded.swf") != 0 ||
		strcmp(any_to_str(Avm1_getMemberName(root, "_url")), vm->url) != 0) {
		printf("the clip keeps its place and name and has the loaded timeline and address\n");
		return 1;
	}
	/* a loaded clip shows again, all else of its look stays (Flash Player, asked 2026-12-25: Death in Sakkara hides the clip, loads
	   the episode into it and never shows it itself) */
	if (!any_to_bool(Avm1_getMemberName(box, "_visible")) || any_to_num(Avm1_getMemberName(box, "_alpha")) != 50) {
		printf("a hidden clip is still hidden after a load, or its _alpha is gone\n");
		return 1;
	}
	Any progress, mine, theirs, own[] = {any_str("part"), any_str("mine"), any_num(9)};
	Avm1_callMethodArgs(vm, loader, "getProgress", 1, &box, &progress);
	Avm1_callMethodArgs(vm, box, "getBytesTotal", 0, NULL, &theirs);
	Avm1_callMethodArgs(vm, root, "getBytesTotal", 0, NULL, &r);
	Avm1_callMethodArgs(vm, root, "attachMovie", 3, own, &mine);
	if (any_to_num(Avm1_getMemberName(progress, "bytesTotal")) != avm1_loads[0]->bytes || any_to_num(theirs) != avm1_loads[0]->bytes || any_to_num(r) != 77 ||
		any_to_num(Avm1_getMemberName(mine, "_totalframes")) != 3 || !load_log(vm, "the game's own part", "")) {
		printf("the game's bytes and symbols are its own after a load\n");
		return 1;
	}
	Avm1Movie_advance(vm, root);
	Avm1Movie_advance(vm, root);
	if (!load_log(vm, "the loaded frame 2 (it stops there)", "2")) {
		return 1;
	}
	/* unloadMovie: nothing of it stays, the clip does */
	Avm1_setMemberName(box, "onUnload", Avm1_nativeFunction("onUnload", load_unload));
	Avm1_callMethodArgs(vm, box, "unloadMovie", 0, NULL, &r);
	Avm1Movie_advance(vm, root);
	if (!load_log(vm, "unloadMovie", "U") || Avm1_getMemberName(box, "att").tag != ANY_T_UNDEF || Avm1_getMemberName(box, "own").tag != ANY_T_UNDEF ||
		any_to_num(Avm1_getMemberName(box, "_totalframes")) != 1 || any_to_num(Avm1_getMemberName(box, "_x")) != 30) {
		printf("unloadMovie leaves an empty clip\n");
		return 1;
	}
	/* loadMovie(url, "_root.box") is GetURL2 with 0x40; an address that is not translated changes nothing */
	static const char *const urls[] = {"nowhere.swf", "http://a.com/game/parts/loaded.swf"};
	for (int i = 0; i < 2; i++) {
		static const unsigned char getUrl2[] = {0x9A, 1, 0, 0x40, 0};
		vm->scope = root.u.p;
		List_push(vm->stack, any_str(urls[i]));
		List_push(vm->stack, any_str("_root.box"));
		if (!Avm1_run(vm, getUrl2, sizeof getUrl2)) {
			return 1;
		}
		Avm1Movie_advance(vm, root);
		if (!load_log(vm, urls[i], i == 0 ? "" : "ik1k")) {
			return 1;
		}
	}
	/* a clip taken away before the load is there; loadMovie into the whole movie */
	Avm1_callMethodArgs(vm, mine, "loadMovie", 1, &call[0], &r);
	Avm1_callMethodArgs(vm, mine, "removeMovieClip", 0, NULL, &r);
	Avm1Movie_advance(vm, root);
	if (!load_log(vm, "a load into a removed clip", "2")) {
		return 1;
	}
	Avm1_getURL(vm, "parts/loaded.swf", "_level0");
	Avm1Movie_advance(vm, root);
	if (!load_log(vm, "loadMovieNum(url, 0)", "ik1k") || Avm1_getMemberName(root, "box").tag != ANY_T_UNDEF) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int check_avm1_extra(int argc, char **argv)
{
	(void)argc, (void)argv;
	if (!check_avm1_super()) {
		return 1;
	}
	if (!check_avm1_forin()) {
		return 1;
	}
	if (!check_avm1_button_clip() || !check_avm1_pick() || !check_avm1_hit_area() || !check_avm1_function_clip() || !check_avm1_field_variable() || !check_avm1_depths() || !check_avm1_clip_text() || !check_avm1_host() || !check_avm1_functions() || !check_avm1_listeners() || !check_avm1_save_object() || !check_avm1_properties()) {
		return 1;
	}
	Avm1 *vm = Avm1_new();
	/* function savedArgs() { return arguments; } The callee must still be
	   callable after the activation has returned, including from compiled code. */
	{
		static const unsigned char getArgs[] = {
			0x9b, 14, 0, 's','a','v','e','d','A','r','g','s',0, 0,0, 16,0,
			0x96, 11,0, 0,'a','r','g','u','m','e','n','t','s',0, 0x1c,0x3e,0
		};
		Avm1 *av = Avm1_new();
		Any arg = any_num(8), args, next;
		uint32_t h = 0;
		if (!Avm1_run(av, getArgs, sizeof getArgs) ||
			!Avm1_callFunctionArgs(av, "savedArgs", 1, &arg, &args) || args.tag != ANY_T_OBJ ||
			Avm1_getMemberPlain(args, "callee", &h).u.p != Avm1_getVarName(av, "savedArgs").u.p ||
			!Avm1_callMethodPlain(av, args, "callee", 1, &arg, &next, &h) || next.tag != ANY_T_OBJ ||
			any_to_num(List_get(next.u.p, 0)) != 8 ||
			!Avm1_callMethodArgs(av, args, "callee", 1, &arg, &next) || next.tag != ANY_T_OBJ) {
			printf("AVM1 arguments.callee missing or not callable\n");
			return 1;
		}
		/* a call that never asks for callee makes its list only: no table of properties, no entry in the table of all Arrays */
		size_t before = as3_allocated;
		for (int i = 0; i < 1000; i++) {
			Avm1_callFunctionArgs(av, "savedArgs", 1, &arg, &args);
		}
		size_t each = (as3_allocated - before) / 1000;
		before = as3_allocated;
		for (int i = 0; i < 1000; i++) {
			Avm1_callFunctionArgs(av, "savedArgs", 1, &arg, &args);
			Avm1_getMemberPlain(args, "callee", &h);
		}
		size_t asked = (as3_allocated - before) / 1000;
		printf("a call makes %lu bytes, with callee asked %lu\n", (unsigned long)each, (unsigned long)asked);
		if (each + 48 > asked) {
			printf("every call makes callee a property\n");
			return 1;
		}
	}
	/* Compiled AS2 and interpreted AS2 share the same open local storage. */
	{
		uint32_t hint = 0;
		Any cls = Avm1_getVarPlain(vm, "SharedObject", &hint);
		Any name = any_str("avm1_slot_test"), local, again;
		if (cls.tag != ANY_T_CLASS || !Avm1_callMethodPlain(vm, cls, "getLocal", 1, &name, &local, &hint) ||
			local.tag != ANY_T_OBJ) {
			printf("AVM1 SharedObject.getLocal missing\n");
			return 1;
		}
		Any fields = Avm1_getMemberPlain(local, "data", &hint);
		Avm1_setMemberPlain(fields, "stars", any_num(17), &hint);
		again = dyn_callv(Avm1_getVarName(vm, "SharedObject"), "getLocal", 1, &name);
		if (again.tag != ANY_T_OBJ || again.u.p != local.u.p ||
			any_to_num(dyn_get(dyn_get(again, "data"), "stars")) != 17) {
			printf("AVM1 local data not shared\n");
			return 1;
		}
	}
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
	Any own = any_num(1), none; /* (RemoveSprite leaves a clip of the timeline until swapDepths moves it: check_avm1_depths) */
	uint32_t swapHint = 0;
	List_push(vm->stack, any_str("child"));
	if (!Avm1_run(vm, drop, sizeof drop) || Dict_get(root.u.p, any_str("child")).tag != ANY_T_OBJ) {
		printf("RemoveSprite took a clip of the timeline\n");
		return 1;
	}
	Avm1_callMethodPlain(vm, kid, "swapDepths", 1, &own, &none, &swapHint);
	List_push(vm->stack, any_str("child"));
	if (!Avm1_run(vm, drop, sizeof drop) || Dict_get(root.u.p, any_str("child")).tag != ANY_T_UNDEF) {
		printf("RemoveSprite did not remove a clip\n");
		return 1;
	}

	/* Timeline StartSound (SyncNoMultiple + SyncStop) & PlaceObject3 filters */
	static const Avm1Sound testSnd = {tl_sound_load, test_sound_play, test_sound_stop, test_sound_setVolume, test_sound_setPan, test_sound_finished, test_sound_position};
	static const Avm1SoundEvent sndEvs[] = {{1, 3, 2, 1}, {2, 3, 2, 1}, {2, 3, 1, 1}};
	static const float identityMat[20] = {1,0,0,0,0, 0,1,0,0,0, 0,0,1,0,0, 0,0,0,1,0};
	/* (a gradient bevel: littleFoot's hill was black, the kind was left out, 2026-12-25; its colours, then its numbers) */
	static const float blurOf[] = {4, 6};
	static const float bevelOf[] = {0x0066CC, 1, 0, 0x000033, 0.5f, 255, 6, 208, 34, 5, 0.25f};
	static const float plainOf[] = {0xFFFFFF, 1, 0, 0x112233, 0.5f, 0, 3, 45, 4, 5, 1};
	static const Avm1Filter flts[] = {
		{1, 2, 0, 0, 2, blurOf},
		{6, 0, 0, 0, 20, identityMat},
		{7, 1, 11, 2, 5, bevelOf},
		{3, 1, 2, 2, 5, plainOf}
	};
	static const Avm1Place fltPlaces[] = {
		{1, 1, 7, "glowy", 0, 0, 1, 1, 0, 1, NULL, 0, 0, 0, 0, 0, 1, 0, 0, 1, flts, 4}
	};
	static const int32_t ffirst[] = {0, 0, 0};
	static const unsigned char *fcodes[] = {NULL};
	static const uint32_t flens[] = {0};
	static const Avm1ClipData sndClips[] = {
		{0, 2, ffirst, fcodes, flens, NULL, fltPlaces, 1, NULL, NULL, 0, sndEvs, 3, 0},
		{7, 1, ffirst, fcodes, flens, NULL, NULL, 0, NULL, NULL, 0, NULL, 0, 0}
	};
	soundPlays = 0; soundStops = 0; soundFinishedFlag = false;
	Avm1 *sv = Avm1_new();
	sv->sound = &testSnd;
	Any sroot = Avm1Movie_new(sv, sndClips, 2);
	Any glowy = Dict_get(sroot.u.p, any_str("glowy"));
	Any gdisp = glowy.tag == ANY_T_OBJ ? Dict_gets(glowy.u.p, "@display") : ANY_UNDEF;
	Any gflts = gdisp.tag == ANY_T_OBJ ? dyn_get(gdisp, "filters") : ANY_UNDEF;
	if (gflts.tag != ANY_T_OBJ || ((As3List *)gflts.u.p)->length != 4) {
		printf("PlaceObject3 filters not applied (%d)\n", gflts.tag == ANY_T_OBJ ? (int)((As3List *)gflts.u.p)->length : -1);
		return 1;
	}
	Any gblur = List_get(gflts.u.p, 0), ggrad = List_get(gflts.u.p, 2), gbevel = List_get(gflts.u.p, 3);
	Any gcolors = dyn_get(ggrad, "colors");
	if (any_to_num(dyn_get(gblur, "blurY")) != 6 || any_to_num(dyn_get(gblur, "quality")) != 2 ||
		!any_to_bool(dyn_get(ggrad, "knockout")) || strcmp(any_to_str(dyn_get(ggrad, "type")), "full") != 0 ||
		any_to_num(dyn_get(ggrad, "angle")) != 208 || any_to_num(dyn_get(ggrad, "blurX")) != 34 ||
		gcolors.tag != ANY_T_OBJ || any_to_num(List_get(gcolors.u.p, 1)) != 0x33) {
		printf("a placed gradient bevel is not the file's\n");
		return 1;
	}
	if (!any_to_bool(dyn_get(gbevel, "knockout")) || strcmp(any_to_str(dyn_get(gbevel, "type")), "outer") != 0 ||
		any_to_num(dyn_get(gbevel, "highlightColor")) != 0xFFFFFF || any_to_num(dyn_get(gbevel, "shadowAlpha")) != 0.5) {
		printf("a placed bevel has not its kind, knockout and colours\n");
		return 1;
	}
	Avm1Movie_advance(sv, sroot);
	if (soundPlays != 1 || soundStops != 1) {
		printf("timeline StartSound expected plays=1 stops=1, got plays=%d stops=%d\n", soundPlays, soundStops);
		return 1;
	}
	if (!check_as1_conversions(vm)) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
