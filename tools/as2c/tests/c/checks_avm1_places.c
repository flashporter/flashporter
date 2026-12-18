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
		any_to_num(Dict_gets(child.u.p, "start")) != any_to_num(Dict_gets(kid.u.p, "start")) ||
		any_to_num(Dict_gets(root.u.p, "aotSum")) != 15 ||
		any_to_num(Dict_gets(root.u.p, "aotClosure")) != 77 ||
		any_to_num(Dict_gets(root.u.p, "aotBits")) != 4 ||
		!any_to_bool(Dict_gets(root.u.p, "aotInst")) ||
		strcmp(any_to_str(Dict_gets(root.u.p, "aotType")), "object") != 0 ||
		/* a clip and the root are "movieclip", a plain object stays "object" */
		strcmp(any_to_str(Avm1_typeOf(plain)), "movieclip") != 0 ||
		strcmp(any_to_str(Avm1_typeOf(child)), "movieclip") != 0 ||
		any_to_num(Dict_gets(root.u.p, "aotSum")) != any_to_num(Dict_gets(plain.u.p, "aotSum")) ||
		any_to_num(Dict_gets(root.u.p, "aotClosure")) != any_to_num(Dict_gets(plain.u.p, "aotClosure")) ||
		any_to_num(Dict_gets(root.u.p, "aotBits")) != any_to_num(Dict_gets(plain.u.p, "aotBits"))) {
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

/* @avm1_extra: the target changes during a block. The clip running it must come back afterwards. */
static int check_avm1_extra(int argc, char **argv)
{
	(void)argc, (void)argv;
	if (!check_avm1_super()) {
		return 1;
	}
	if (!check_avm1_forin()) {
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
	List_push(vm->stack, any_str("child"));
	if (!Avm1_run(vm, drop, sizeof drop) || Dict_get(root.u.p, any_str("child")).tag != ANY_T_UNDEF) {
		return 1;
	}

	/* Timeline StartSound (SyncNoMultiple + SyncStop) & PlaceObject3 filters */
	static const Avm1Sound testSnd = {tl_sound_load, test_sound_play, test_sound_stop, test_sound_setVolume, test_sound_setPan, test_sound_finished, test_sound_position};
	static const Avm1SoundEvent sndEvs[] = {{1, 3, 2, 1}, {2, 3, 2, 1}, {2, 3, 1, 1}};
	static const float identityMat[20] = {1,0,0,0,0, 0,1,0,0,0, 0,0,1,0,0, 0,0,0,1,0};
	static const Avm1Filter flts[] = {
		{1, 0, 0, {4.0f, 6.0f, 2.0f, 0, 0, 0, 0, 0}, NULL, 16},
		{6, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}, identityMat, 0}
	};
	static const Avm1Place fltPlaces[] = {
		{1, 1, 7, "glowy", 0, 0, 1, 1, 0, 1, NULL, 0, 0, 0, 0, 0, 1, 0, 0, 1, flts, 2}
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
	if (gflts.tag != ANY_T_OBJ || ((As3List *)gflts.u.p)->length != 2) {
		printf("PlaceObject3 filters not applied (%d)\n", gflts.tag == ANY_T_OBJ ? (int)((As3List *)gflts.u.p)->length : -1);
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
