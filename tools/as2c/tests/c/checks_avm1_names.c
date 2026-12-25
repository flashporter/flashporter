/* @avm1_names (2026-12-25): names ActionScript 2 gives another word than ActionScript 3, which the player did not know at all: a text
   field's scroll, maxscroll, hscroll, maxhscroll, bottomScroll and its colours, Math's constants. Found by comparing the names with
   those of FlashGamesHub-Data's runtime; of 263 Hall of Fame movies 21 name maxscroll. */
static int check_avm1_names(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), out;
	Any made[] = {any_str("field"), any_num(1), any_num(0), any_num(0), any_num(100), any_num(40)};
	Avm1_callMethodArgs(vm, root, "createTextField", 6, made, &out);
	Any field = Avm1_loadMember(root, any_str("field"));
	Avm1_storeMember(field, any_str("multiline"), any_bool(true));
	Avm1_storeMember(field, any_str("text"), any_str("1\n2\n3\n4\n5\n6\n7\n8\n9\n10"));
	Any tf = Dict_gets(field.u.p, "@text");
	static const char *const names[][2] = {{"scroll", "scrollV"}, {"maxscroll", "maxScrollV"}, {"bottomScroll", "bottomScrollV"},
		{"hscroll", "scrollH"}, {"maxhscroll", "maxScrollH"}, {"backgroundColor", "backgroundColor"}, {"borderColor", "borderColor"}};
	Avm1_storeMember(field, any_str("scroll"), any_num(3));
	Avm1_storeMember(field, any_str("backgroundColor"), any_num(0x123456));
	Avm1_storeMember(field, any_str("borderColor"), any_num(0x654321));
	if (any_to_num(dyn_get(tf, "maxScrollV")) < 3 || any_to_num(dyn_get(tf, "scrollV")) != 3 ||
		any_to_num(dyn_get(tf, "backgroundColor")) != 0x123456 || any_to_num(dyn_get(tf, "borderColor")) != 0x654321) {
		printf("the field did not get them: line %g of %g, colours %g %g\n", any_to_num(dyn_get(tf, "scrollV")), any_to_num(dyn_get(tf, "maxScrollV")),
			any_to_num(dyn_get(tf, "backgroundColor")), any_to_num(dyn_get(tf, "borderColor")));
		return 1;
	}
	for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
		Any got = Avm1_loadMember(field, any_str(names[i][0]));
		if (got.tag == ANY_T_UNDEF || any_to_num(got) != any_to_num(dyn_get(tf, names[i][1]))) {
			printf("%s is %s\n", names[i][0], any_to_str(got) != NULL ? any_to_str(got) : "undefined");
			return 1;
		}
	}
	/* the text's own size and length; they are read only (textHeight was undefined: Death in Sakkara put its button nowhere) */
	static const char *const readOnly[] = {"textWidth", "textHeight", "length"};
	for (unsigned i = 0; i < sizeof readOnly / sizeof *readOnly; i++) {
		Avm1_storeMember(field, any_str(readOnly[i]), any_num(1));
		Any got = Avm1_loadMember(field, any_str(readOnly[i]));
		if (got.tag == ANY_T_UNDEF || !(any_to_num(got) > 1) || any_to_num(got) != any_to_num(dyn_get(tf, readOnly[i]))) {
			printf("%s is %s\n", readOnly[i], any_to_str(got) != NULL ? any_to_str(got) : "undefined");
			return 1;
		}
	}
	/* compiled code reads and writes a member on a way of its own (Avm1_getMemberPlain): the same names there */
	static const char *const compiled[][2] = {{"textHeight", "textHeight"}, {"length", "length"}, {"maxscroll", "maxScrollV"},
		{"textColor", "textColor"}, {"condenseWhite", "condenseWhite"}, {"text", "text"}};
	for (unsigned i = 0; i < sizeof compiled / sizeof *compiled; i++) {
		uint32_t hint = 0, again = 0;
		Avm1_setMemberPlain(field, compiled[i][0], any_num(1234567), &hint);
		Any got = Avm1_getMemberPlain(field, compiled[i][0], &again), is = dyn_get(tf, compiled[i][1]);
		if (got.tag == ANY_T_UNDEF || !any_eq(got, is) || (i >= 3 && any_to_num(got) != (i == 4 ? 1 : 1234567))) {
			printf("compiled code: %s is %s, the field's %s\n", compiled[i][0], any_String(got), any_String(is));
			return 1;
		}
	}
	/* "abc".length was undefined, so every loop over a text's letters ended at once (Death in Sakkara) */
	uint32_t hint = 0;
	if (any_to_num(Avm1_loadMember(any_str("four"), any_str("length"))) != 4 || any_to_num(Avm1_getMemberPlain(any_str(""), "length", &hint)) != 0 ||
		any_to_num(Avm1_getMemberPlain(any_str("t\xc3\xbcrk"), "length", &hint)) != 4 ||
		Avm1_loadMember(any_str("four"), any_str("size")).tag != ANY_T_UNDEF) {
		printf("a string's length is not its number of letters\n");
		return 1;
	}
	static const struct { const char *name; Number value; } constants[] = {{"E", 2.718281828459045}, {"LN10", 2.302585092994046},
		{"LN2", 0.6931471805599453}, {"LOG10E", 0.4342944819032518}, {"LOG2E", 1.4426950408889634}, {"PI", 3.141592653589793},
		{"SQRT1_2", 0.7071067811865476}, {"SQRT2", 1.4142135623730951}};
	for (unsigned i = 0; i < sizeof constants / sizeof *constants; i++) {
		Any got = Avm1_loadMember(Dict_gets(vm->global, "Math"), any_str(constants[i].name));
		if (!(fabs(any_to_num(got) - constants[i].value) < 1e-15)) {
			printf("Math.%s is %g\n", constants[i].name, any_to_num(got));
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

static int movesTold;
static Any mouse_told(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg, (void)argc, (void)args;
	movesTold++;
	return ANY_UNDEF;
}

/* @avm1_mouse_move (2026-12-25): a clip's onMouseMove and the listeners of Mouse are told that the pointer moved: only down and up were
   there. 38 of 263 Hall of Fame movies name it (pointers of their own, aiming). */
static int check_avm1_mouse_move(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), a, b, out;
	Any nameA[] = {any_str("a"), any_num(1)}, nameB[] = {any_str("b"), any_num(1)};
	Avm1_callMethodArgs(vm, root, "createEmptyMovieClip", 2, nameA, &a);
	Avm1_callMethodArgs(vm, a, "createEmptyMovieClip", 2, nameB, &b);
	Any told = Avm1_nativeFunction("told", mouse_told), listener = any_obj(Dict_new());
	Avm1Movie_mouseMove(vm, root);
	/* a prototype that is an object literal: its names are not written one by one */
	Any pair[] = {told, any_str("onMouseMove")};
	Avm1_storeMember(a, any_str("__proto__"), Avm1_initObject(vm, 1, pair));
	Avm1Movie_mouseMove(vm, root);
	if (movesTold != 1) {
		printf("a prototype's onMouseMove was told %d times, not once\n", movesTold);
		return 1;
	}
	Avm1_storeMember(a, any_str("__proto__"), any_obj(vm->clipProto));
	movesTold = 0;
	Avm1_storeMember(b, any_str("onMouseMove"), told);
	Avm1Movie_mouseMove(vm, root);
	if (movesTold != 1) {
		printf("a clip in a clip was told %d times, not once\n", movesTold);
		return 1;
	}
	Avm1_storeMember(listener, any_str("onMouseMove"), told);
	Avm1_callMethodArgs(vm, Dict_gets(vm->global, "Mouse"), "addListener", 1, &listener, &out);
	Avm1Movie_mouseMove(vm, root);
	if (movesTold != 3) {
		printf("the clip and the listener: %d, not 3\n", movesTold);
		return 1;
	}
	Avm1Movie_mouse(vm, root, true);
	if (movesTold != 3) {
		printf("a press was told as a move\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int memberCalls;
static Any memberSaw[4];
static Any member_told(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	memberCalls++;
	for (int i = 0; i < 4; i++) {
		memberSaw[i] = i < argc ? args[i] : ANY_UNDEF;
	}
	return argc == 4 ? any_num(any_to_num(args[2]) * 2) : ANY_UNDEF; /* (a watcher's answer is what is stored) */
}

#define MEMBER(ok, ...) do { if (!(ok)) { printf(__VA_ARGS__); printf("\n"); return 1; } } while (0)

/* @avm1_members (2026-12-25): what Hall of Fame movies ask of the player and did not get, after the same comparison: _lockroot,
   Object.watch, a clip's enabled and useHandCursor when nobody set them, the globals NaN and Infinity, TextFormat.getTextExtent, a
   field's onChanged, onSetFocus and onKillFocus, and an unknown action, which Flash steps over (the rest of the block was lost). */
static int check_avm1_members(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), a, b, c, out;
	Any nameA[] = {any_str("a"), any_num(1)}, nameB[] = {any_str("b"), any_num(1)}, nameC[] = {any_str("c"), any_num(2)};
	Avm1_callMethodArgs(vm, root, "createEmptyMovieClip", 2, nameA, &a);
	Avm1_callMethodArgs(vm, a, "createEmptyMovieClip", 2, nameB, &b);
	Avm1_storeMember(a, any_str("_lockroot"), any_bool(true));
	Avm1_callMethodArgs(vm, a, "createEmptyMovieClip", 2, nameC, &c);
	MEMBER(Avm1_loadMember(b, any_str("_root")).u.p == a.u.p && Avm1_loadMember(c, any_str("_root")).u.p == a.u.p, "_lockroot: _root in it is not the clip");
	Avm1_storeMember(a, any_str("_lockroot"), any_bool(false));
	MEMBER(Avm1_loadMember(b, any_str("_root")).u.p == root.u.p, "_lockroot = false: _root is not the movie's again");

	MEMBER(any_to_bool(Avm1_loadMember(a, any_str("enabled"))) && any_to_bool(Avm1_loadMember(a, any_str("useHandCursor"))), "enabled is not true at first");
	uint32_t before = vm->stack->length;
	Avm1_enumerate2(vm, a);
	while (vm->stack->length > before) {
		const char *n = any_to_str(List_pop(vm->stack));
		MEMBER(n == NULL || (strcmp(n, "enabled") != 0 && strcmp(n, "useHandCursor") != 0), "for (in) lists %s", n);
	}

	Any told = Avm1_nativeFunction("told", member_told), o = any_obj(Dict_new());
	Avm1_storeMember(o, any_str("__proto__"), any_obj(vm->objectProto));
	Avm1_storeMember(o, any_str("n"), any_num(1));
	Any w[] = {any_str("n"), told, any_num(7)};
	Avm1_callMethodArgs(vm, o, "watch", 3, w, &out);
	MEMBER(any_to_bool(out) && any_to_num(Avm1_loadMember(o, any_str("n"))) == 1, "watch() lost the value");
	uint32_t hint = 0;
	Avm1_setMemberPlain(o, "n", any_num(5), &hint);
	MEMBER(memberCalls == 1 && any_to_num(memberSaw[1]) == 1 && any_to_num(memberSaw[2]) == 5 && any_to_num(memberSaw[3]) == 7, "the watcher was not told");
	MEMBER(any_to_num(Avm1_loadMember(o, any_str("n"))) == 10, "what the watcher gave back was not stored");
	Avm1_callMethodArgs(vm, o, "unwatch", 1, w, &out);
	Avm1_storeMember(o, any_str("n"), any_num(3));
	MEMBER(memberCalls == 1 && any_to_num(Avm1_loadMember(o, any_str("n"))) == 3, "unwatch() did not end it");

	Any nan = Avm1_getVarName(vm, "NaN"), inf = Avm1_getVarName(vm, "Infinity");
	MEMBER(nan.tag == ANY_T_NUM && nan.u.n != nan.u.n && inf.tag == ANY_T_NUM && inf.u.n > 1e308, "no NaN or Infinity");

	Any made[] = {any_str("field"), any_num(3), any_num(0), any_num(0), any_num(100), any_num(40)};
	Avm1_callMethodArgs(vm, root, "createTextField", 6, made, &out);
	Any field = Avm1_loadMember(root, any_str("field")), tf = Dict_gets(field.u.p, "@text");
	static const struct { const char *handler, *event; } heard[] = {{"onChanged", "change"}, {"onSetFocus", "focusIn"}, {"onKillFocus", "focusOut"}};
	for (unsigned i = 0; i < sizeof heard / sizeof *heard; i++) {
		Avm1_storeMember(field, any_str(heard[i].handler), told);
		Avm1_storeMember(field, any_str(heard[i].handler), told); /* (written twice, told once) */
		memberCalls = 0;
		Any type = any_str(heard[i].event), event = as3_newv(as3_class_named("Event"), 1, &type);
		dyn_callv(tf, "dispatchEvent", 1, &event);
		MEMBER(memberCalls == 1, "%s was called %d times", heard[i].handler, memberCalls);
	}
	/* true is "left", what is no such word is "none" (Gateway writes "middle"): ActionScript 3's error ended the program */
	const struct { Any value; const char *is; } sizes[] = {{any_bool(true), "left"}, {any_str("middle"), "none"}, {any_str("CENTER"), "center"},
		{any_bool(false), "none"}, {any_str("right"), "right"}, {ANY_NULL, "none"}};
	for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; i++) {
		Avm1_storeMember(field, any_str("autoSize"), sizes[i].value);
		const char *is = any_to_str(Avm1_loadMember(field, any_str("autoSize")));
		MEMBER(is != NULL && strcmp(is, sizes[i].is) == 0, "autoSize %u is %s, not %s", i, is != NULL ? is : "?", sizes[i].is);
	}
	Any format = ANY_UNDEF, size[] = {ANY_NULL, any_num(20)}, text = any_str("four words of text");
	format = as3_newv(as3_class_named("TextFormat"), 2, size);
	Avm1_callMethodArgs(vm, format, "getTextExtent", 1, &text, &out);
	Number width = any_to_num(Avm1_loadMember(out, any_str("width"))), high = any_to_num(Avm1_loadMember(out, any_str("height")));
	MEMBER(width > 40 && high > 10 && any_to_num(Avm1_loadMember(out, any_str("textFieldWidth"))) == width + 4 &&
		any_to_num(Avm1_loadMember(out, any_str("textFieldHeight"))) == high + 4, "getTextExtent: %g x %g", width, high);

	/* StrictMode (0x89) and Flash Lite's FSCommand2 (0x2D), then x = 6: Push "x", 6; SetVariable */
	static const unsigned char code[] = {0x89, 1, 0, 1, 0x2D, 0x96, 8, 0, 0, 'x', 0, 7, 6, 0, 0, 0, 0x1D, 0};
	vm->scope = root.u.p;
	MEMBER(Avm1_run(vm, code, sizeof code) && any_to_num(Avm1_loadMember(root, any_str("x"))) == 6, "an unknown action ended the block");
	printf("ok\n");
	return 0;
}
#undef MEMBER

static Any ext_twice(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	const char *s = any_String(thisArg);
	return any_str(AS3_CAT(AS3_CAT(s, argc > 0 ? any_String(args[0]) : "-"), s));
}

static Any ext_down(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return any_num(argc > 1 ? any_to_num(args[1]) - any_to_num(args[0]) : 0);
}

/* @avm1_added_methods (2026-12-25): a method the movie puts on String.prototype, Number.prototype or Array.prototype, and the function it
   gives to Array.sort, are functions of the player, which the runtime below it could not call: "call of a value that is not a function".
   Death in Sakkara's captions (text.Trim()) were empty boxes, and sort(byScore) sorted nothing. */
static int added_methods(Avm1 *vm)
{
	Any out = ANY_UNDEF, dot = any_str(".");
	static const char *const kinds[] = {"String", "Number", "Array"};
	for (unsigned i = 0; i < 3; i++) {
		Any proto = Avm1_loadMember(Dict_gets(vm->global, kinds[i]), any_str("prototype"));
		Avm1_storeMember(proto, any_str("twice"), Avm1_nativeFunction("twice", ext_twice));
	}
	Any list[] = {any_num(3), any_num(10), any_num(7)}, l = any_obj(List_of(3, list));
	const struct { Any on; const char *is; } cases[] = {{any_str("ab"), "ab.ab"}, {any_num(5), "5.5"}, {l, "3,10,7.3,10,7"}};
	for (unsigned i = 0; i < 3; i++) {
		uint32_t hint = 0;
		for (int compiled = 0; compiled < 2; compiled++) {
			out = ANY_UNDEF;
			if (compiled) {
				Avm1_callMethodPlain(vm, cases[i].on, "twice", 1, &dot, &out, &hint);
			} else {
				Avm1_callMethodArgs(vm, cases[i].on, "twice", 1, &dot, &out);
			}
			if (out.tag != ANY_T_STR || strcmp(out.u.s, cases[i].is) != 0) {
				printf("%s.prototype.twice%s gives %s, not %s\n", kinds[i], compiled ? " in compiled code" : "", any_String(out), cases[i].is);
				return 1;
			}
		}
	}
	Any down = Avm1_nativeFunction("down", ext_down);
	Avm1_callMethodArgs(vm, l, "sort", 1, &down, &out);
	if (strcmp(any_String(l), "10,7,3") != 0) {
		printf("sort(down) gives %s\n", any_String(l));
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int addedResult = 1;
static Any added_go(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg, (void)argc, (void)args;
	addedResult = added_methods(vm);
	return ANY_UNDEF;
}

static int check_avm1_added_methods(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), out;
	vm->scope = root.u.p;
	Avm1_setMemberName(root, "go", Avm1_nativeFunction("go", added_go)); /* (inside a script of the movie, as in a game) */
	Avm1_callMethodArgs(vm, root, "go", 0, NULL, &out);
	return addedResult;
}

/* @avm1_clip_forin (2026-12-25): for-in over a movie clip gives its children and variables, not _parent, _root, _name... Death in Sakkara
   starts every child of a paused panel again so, and started the whole game: _root was on its last frame and went back to the first. */
static int check_avm1_clip_forin(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), out, clip;
	Any make[] = {any_str("clip"), any_num(1)}, kid[] = {any_str("kid"), any_num(1)};
	Avm1_callMethodArgs(vm, root, "createEmptyMovieClip", 2, make, &clip);
	Avm1_callMethodArgs(vm, clip, "createEmptyMovieClip", 2, kid, &out);
	Avm1_storeMember(clip, any_str("_own"), any_num(1));
	Avm1_storeMember(clip, any_str("_x"), any_num(5));
	Avm1_storeMember(clip, any_str("n"), any_num(2));
	uint32_t before = vm->stack->length;
	Avm1_enumerate2(vm, clip);
	char seen[256] = "";
	for (uint32_t i = before + 1; i < vm->stack->length; i++) {
		strcat(strcat(seen, any_String(List_get(vm->stack, (int32_t)i))), " ");
	}
	if (strcmp(seen, "kid _own n ") != 0) {
		printf("for-in gives: %s\n", seen);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @avm1_mouse_order (2026-12-25): a press is told to every clip's onMouseDown first, then to the pressed clip's onPress, and each once.
   Death in Sakkara's star map gives a line up in onMouseDown and begins one in onPress: no line could be drawn. */
static char mouseOrder[16];

static Any mouse_order_all(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg, (void)argc, (void)args;
	strcat(mouseOrder, "a");
	return ANY_UNDEF;
}

static Any mouse_order_one(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg, (void)argc, (void)args;
	strcat(mouseOrder, "1");
	return ANY_UNDEF;
}

static int check_avm1_mouse_order(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const unsigned char stop[] = {0x07, 0};
	static const unsigned char *code[] = {stop};
	static const uint32_t length[] = {sizeof stop};
	static const int32_t first[] = {0, 1};
	static const Avm1Place places[] = {{1, 1, 5, "a", 0, 0, 1, 1}, {1, 2, 5, "b", 0, 0, 1, 1}};
	static const Avm1ClipData clips[] = {
		{0, 1, first, code, length, NULL, places, 2, NULL, NULL, 0}, {5, 1, first, code, length, NULL, NULL, 0, NULL, NULL, 0}};
	Avm1 *vm = Avm1_new();
	Any root = Avm1Movie_new(vm, clips, 2);
	Any a = Avm1_loadMember(root, any_str("a")), b = Avm1_loadMember(root, any_str("b"));
	Any all = Avm1_nativeFunction("all", mouse_order_all), one = Avm1_nativeFunction("one", mouse_order_one);
	Avm1_storeMember(b, any_str("onMouseDown"), all);
	Avm1_storeMember(b, any_str("onMouseUp"), all);
	Avm1_storeMember(a, any_str("onPress"), one);
	Avm1_storeMember(a, any_str("onRelease"), one);
	mouseOrder[0] = 0;
	for (int up = 0; up < 2; up++) {
		Any type = any_str(up ? "mouseUp" : "mouseDown"), ev = as3_newv(as3_class_named("MouseEvent"), 1, &type);
		dyn_callv(Dict_gets(a.u.p, "@display"), "dispatchEvent", 1, &ev);
		Avm1Movie_mouse(vm, root, !up); /* the platform tells of the press too */
	}
	Avm1Movie_mouse(vm, root, true); /* a press beside every clip */
	/* a press on a clip of this movie says nothing of another movie's */
	Any type = any_str("mouseDown"), ev = as3_newv(as3_class_named("MouseEvent"), 1, &type);
	dyn_callv(Dict_gets(a.u.p, "@display"), "dispatchEvent", 1, &ev);
	Avm1 *other = Avm1_new();
	Any root2 = Avm1Movie_new(other, clips, 2);
	Avm1_storeMember(Avm1_loadMember(root2, any_str("b")), any_str("onMouseDown"), all);
	Avm1Movie_mouse(other, root2, true);
	if (strcmp(mouseOrder, "a1a1aa1a") != 0) {
		printf("%s, not a1a1aa1a\n", mouseOrder);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @avm1_long_script (2026-12-25): a script of 1.5 million steps runs to its end. Death in Sakkara's star map was cut off: no telescope. */
static int check_avm1_long_script(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const unsigned char code[] = {
		0x96, 5, 0, 7, 0x90, 0xD0, 3, 0, /* 250000 */
		0x96, 5, 0, 7, 1, 0, 0, 0, 0x0B, 0x4C, 0x12, 0x12, 0x9D, 2, 0, 0xEF, 0xFF, /* one less, again while it is not 0 */
		0
	};
	Avm1 *vm = Avm1_new();
	if (!Avm1_run(vm, code, sizeof code)) {
		printf("stopped after %u steps\n", vm->steps);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @avm1_class_member (2026-12-25): what a movie writes on a built-in class stays there. The safe of Death in Sakkara turns its dial with a
   Math.snap of its own: the function was gone, and no number could be dialled. */
static Any class_member_seven(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return any_num(argc > 0 ? any_to_num(args[0]) + 7 : 7);
}

static int check_avm1_class_member(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any math = Dict_gets(vm->global, "Math"), one = any_num(1), out[3];
	uint32_t h = 0;
	Avm1_storeMember(math, any_str("snap"), Avm1_nativeFunction("snap", class_member_seven));
	Avm1_setMemberPlain(math, "snapped", any_num(3), &h); /* compiled code */
	Avm1_callMethodArgs(vm, math, "snap", 1, &one, &out[0]);
	h = 0;
	Avm1_callMethodPlain(vm, math, "snap", 1, &one, &out[1], &h);
	out[2] = Avm1_loadMember(math, any_str("snapped"));
	static const Number want[] = {8, 8, 3};
	for (int i = 0; i < 3; i++) {
		if (out[i].tag != ANY_T_NUM || out[i].u.n != want[i]) {
			printf("%d: %s\n", i, any_String(out[i]));
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @avm1_rename (2026-12-25): a clip is found under the _name a movie gives it, and no longer under the old one. The map of Death in Sakkara's
   chase moves the tiles that leave on one side to the other one and names them anew: from the second move on they were not found. */
static int check_avm1_rename(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), a, b;
	Any first[] = {any_str("t_1"), any_num(1)}, second[] = {any_str("t_2"), any_num(2)};
	Avm1_callMethodArgs(vm, root, "createEmptyMovieClip", 2, first, &a);
	Avm1_callMethodArgs(vm, root, "createEmptyMovieClip", 2, second, &b);
	Avm1_storeMember(a, any_str("_name"), any_str("t_3"));
	Any found = Avm1_loadMember(root, any_str("t_3")), old = Avm1_loadMember(root, any_str("t_1"));
	if (found.tag != ANY_T_OBJ || found.u.p != a.u.p || old.tag != ANY_T_UNDEF) {
		printf("t_3 is %s, t_1 is %s\n", any_String(found), any_String(old));
		return 1;
	}
	Avm1_storeMember(a, any_str("_name"), any_str("t_2")); /* two of one name: when one goes, the other is there */
	Any out;
	Avm1_callMethodArgs(vm, a, "removeMovieClip", 0, NULL, &out);
	found = Avm1_loadMember(root, any_str("t_2"));
	if (found.tag != ANY_T_OBJ || found.u.p != b.u.p) {
		printf("t_2 is %s after the other t_2 went\n", any_String(found));
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @avm1_spelling (2026-12-25): in a movie of SWF 6 or older a name is the same in any letter case. Death in Sakkara's chase writes
   tileWidth and reads tilewidth: every tile of its map lay at 0, 0, and the map was not there. */
static int check_avm1_spelling(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const Avm1Spelling rows[] = {
		{"onEnterFrame", "onenterframe", true, false}, {"onenterframe", "onEnterFrame", false, true},
		{"tileWidth", "tilewidth", false, false}, {"tilewidth", "tileWidth", false, false}
	};
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root");
	vm->scope = root.u.p;
	vm->thisArg = root;
	int bad = 0;
	for (int old = 0; old < 2; old++) { /* 0: a newer movie, two names */
		Avm1_spellings = old ? rows : NULL;
		Avm1_spellingCount = old ? 4 : 0;
		Avm1_anyCase = old != 0;
		Any o = any_obj(Dict_new());
		uint32_t h = 0;
		Avm1_storeMember(o, any_str("tileWidth"), any_num(32));
		Any read[7];
		read[0] = Avm1_loadMember(o, any_str("tilewidth"));
		read[1] = Avm1_getMemberPlain(o, "tilewidth", &h); /* compiled code */
		h = 0;
		Avm1_setMemberPlain(o, "tilewidth", any_num(40), &h); /* the same member again */
		read[2] = Avm1_loadMember(o, any_str("tileWidth"));
		Avm1_setVarName(vm, old ? "tilewidth" : "tileWidth", any_num(7));
		read[3] = Avm1_getVarName(vm, old ? "tileWidth" : "tilewidth");
		Avm1_storeMember(o, any_str("onenterframe"), any_num(1)); /* the player's own spelling is kept */
		read[4] = Dict_gets(o.u.p, "onEnterFrame");
		Avm1_storeMember(o, any_str("bubble_charles"), any_num(3)); /* no row: the movie puts the other one together, "bubble_" + who */
		read[5] = Avm1_loadMember(o, any_str("bubble_Charles"));
		Avm1_storeMember(o, any_str("Bubble_Charles"), any_num(4));
		read[6] = Dict_gets(o.u.p, "bubble_charles");
		static const Number want[2][7] = {{NAN, NAN, 32, NAN, NAN, NAN, 3}, {32, 32, 40, 7, 1, 3, 4}};
		for (int i = 0; i < 7; i++) {
			bool none = isnan(want[old][i]);
			if (none ? read[i].tag != ANY_T_UNDEF : read[i].tag != ANY_T_NUM || read[i].u.n != want[old][i]) {
				printf("%s movie, %d: %s\n", old ? "an old" : "a new", i, any_String(read[i]));
				bad = 1;
			}
		}
	}
	Avm1_spellings = NULL;
	Avm1_spellingCount = 0;
	Avm1_anyCase = false;
	if (!bad) {
		printf("ok\n");
	}
	return bad;
}

/* @avm1_text_size (2026-12-25): _width of a text field is the width of its box. It scaled the clip the text is in: Death in
   Sakkara's caption "BACK AT THE HOTEL", 300 wide and then made as wide as its words, was drawn at 39 % of its width. And
   _x, _y of a field made by a script were 0. */
static int check_avm1_text_size(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), out;
	Any made[] = {any_str("field"), any_num(1), any_num(10), any_num(20), any_num(300), any_num(30)};
	Avm1_callMethodArgs(vm, root, "createTextField", 6, made, &out);
	Any field = Avm1_loadMember(root, any_str("field"));
	Avm1_storeMember(field, any_str("_width"), any_num(120));
	Avm1_setMemberName(field, "_height", any_num(60)); /* compiled code's way for names with _ */
	static const struct { const char *name; Number set, want; } rows[] = {
		{"_x", -1, 10}, {"_y", -1, 20}, {"_width", -1, 120}, {"_height", -1, 60}, {"_xscale", -1, 100}, {"_yscale", -1, 100},
		{"_xscale", 200, 200}, {"_width", -1, 240}, {"_width", 100, 100}, {"_xscale", -1, 200}
	};
	int bad = 0;
	for (unsigned i = 0; i < sizeof rows / sizeof rows[0]; i++) {
		if (rows[i].set >= 0) {
			Avm1_storeMember(field, any_str(rows[i].name), any_num(rows[i].set));
		}
		Number is = any_to_num(Avm1_loadMember(field, any_str(rows[i].name)));
		if (fabs(is - rows[i].want) > 0.01) {
			printf("%u: %s is %g, not %g\n", i, rows[i].name, is, rows[i].want);
			bad = 1;
		}
	}
	if (!bad) {
		printf("ok\n");
	}
	return bad;
}

/* @avm1_text_class (2026-12-25): the movie's own methods on TextField.prototype. The player had no TextField: Death in Sakkara's
   getPageSize was lost, and its speech bubbles stayed two lines high under six lines of text. Button likewise. */
static Any text_class_method(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return Avm1_loadMember(thisArg, any_str("text"));
}

static int check_avm1_text_class(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "root"), out;
	Any made[] = {any_str("field"), any_num(1), any_num(0), any_num(0), any_num(100), any_num(40)};
	Avm1_callMethodArgs(vm, root, "createTextField", 6, made, &out);
	Any field = Avm1_loadMember(root, any_str("field"));
	Avm1_storeMember(field, any_str("text"), any_str("hello"));
	static const char *const names[] = {"TextField", "Button"};
	for (int i = 0; i < 2; i++) {
		Any proto = Avm1_loadMember(Dict_gets(vm->global, names[i]), any_str("prototype"));
		if (proto.tag != ANY_T_OBJ) {
			printf("no %s.prototype\n", names[i]);
			return 1;
		}
		Avm1_storeMember(proto, any_str("added"), Avm1_nativeFunction("added", text_class_method));
	}
	out = ANY_UNDEF;
	Avm1_callMethodArgs(vm, field, "added", 0, NULL, &out);
	if (out.tag != ANY_T_STR || strcmp(any_String(out), "hello") != 0) {
		printf("field.added() gives %s\n", any_String(out));
		return 1;
	}
	if (Avm1_loadMember(root, any_str("added")).tag != ANY_T_UNDEF) {
		printf("a clip has the text field's method\n");
		return 1;
	}
	Avm1_callMethodArgs(vm, field, "removeTextField", 0, NULL, &out); /* its own methods are still there */
	if (Avm1_loadMember(root, any_str("field")).tag != ANY_T_UNDEF) {
		printf("removeTextField did nothing\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}
