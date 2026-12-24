/* @avm1_init_size: what stands on a clip's first frame, and in the clips on it, is there before the init object of attachMovie and
   onClipEvent(load) run; the scripts run in the same order as before: init, load, the children's, its own. Flash Player 32 reads
   200 x 50 for {_width: 200, _height: 50}; here the clip was still empty, so its scale became 0: You Only Live Once measured its
   level by such a clip, and the level stood below the screen (2026-12-24) */
static char sizeLog[256];

static Any size_heard(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	const char *letter = argc > 1 ? any_to_str(args[0]) : NULL;
	if (letter == NULL) {
		return ANY_UNDEF;
	}
	if (letter[0] == 'L') {
		Avm1_storeMember(args[1], any_str("_width"), any_num(200));
	}
	size_t n = strlen(sizeLog);
	snprintf(sizeLog + n, sizeof sizeLog - n, "%s%g", letter, any_to_num(Avm1_loadMember(args[1], any_str("_width"))));
	if (letter[0] == 'C') {
		Any speed = Avm1_loadMember(Avm1_loadMember(args[1], any_str("_parent")), any_str("speed"));
		n = strlen(sizeLog);
		snprintf(sizeLog + n, sizeof sizeLog - n, ":%s", any_String(speed));
	}
	strcat(sizeLog, " ");
	return ANY_UNDEF;
}

static Any size_picture(int id)
{
	(void)id;
	Any shape = as3_newv(as3_class_named("Shape"), 0, NULL), g = dyn_get(shape, "graphics");
	Any fill = any_num(255), box[] = {any_num(0), any_num(0), any_num(100), any_num(100)};
	dyn_callv(g, "beginFill", 1, &fill);
	dyn_callv(g, "drawRect", 4, box);
	dyn_callv(g, "endFill", 0, NULL);
	return shape;
}

static int check_avm1_init_size(int argc, char **argv)
{
	(void)argc, (void)argv;
/* heard(letter, this) */
#define HEARD(letter) {0x96, 6, 0, 0, 't', 'h', 'i', 's', 0, 0x1c, 0x96, 15, 0, 0, letter, 0, 7, 2, 0, 0, 0, 0, 'h', 'e', 'a', 'r', 'd', 0, 0x3d, 0x17, 0}
	static const unsigned char load[] = HEARD('L'), kid[] = HEARD('C'), own[] = HEARD('F'), nothing[] = {0};
	static const unsigned char *const rootCode[] = {nothing}, *const kidCode[] = {kid}, *const ownCode[] = {own};
	static const uint32_t rootLength[] = {sizeof nothing}, kidLength[] = {sizeof kid}, ownLength[] = {sizeof own};
	static const int32_t first[] = {0, 1};
	static const char *const labels[] = {NULL};
	static const Avm1Event events[] = {{.flags = 1, .code = load, .length = sizeof load}};
	static const Avm1Place rootPlaces[] = {{.frame = 1, .depth = 1, .id = 4, .name = "loaded", .sx = 1, .sy = 1, .hasMatrix = true, .events = events, .eventCount = 1}};
	static const Avm1Place ownPlaces[] = {{.frame = 1, .depth = 1, .id = 3, .name = "b", .sx = 1, .sy = 1, .hasMatrix = true}};
	static const Avm1Place kidPlaces[] = {{.frame = 1, .depth = 1, .id = 9, .sx = 1, .sy = 1, .hasMatrix = true}};
	static const Avm1ClipData clips[] = {
		{.id = 0, .frameCount = 1, .frameFirst = first, .code = rootCode, .length = rootLength, .labels = labels, .places = rootPlaces, .placeCount = 1},
		{.id = 3, .frameCount = 1, .frameFirst = first, .code = kidCode, .length = kidLength, .labels = labels, .places = kidPlaces, .placeCount = 1},
		{.id = 4, .frameCount = 1, .frameFirst = first, .code = ownCode, .length = ownLength, .labels = labels, .places = ownPlaces, .placeCount = 1}};
	static const Avm1Symbol symbols[] = {{"border", 4}};
	Avm1 *vm = Avm1_new();
	vm->picture = size_picture;
	Avm1_setMemberName(any_obj(vm->global), "heard", Avm1_nativeFunction("heard", size_heard));
	Avm1Movie_setSymbols(vm, symbols, 1);
	sizeLog[0] = 0;
	Any root = Avm1Movie_new(vm, clips, 3), made, init;
	if (strcmp(sizeLog, "L200 C100:undefined F200 ") != 0) {
		printf("placed with onClipEvent(load): %s\n", sizeLog);
		return 1;
	}
	uint32_t h = 0;
	Avm1_newObjectArgs(vm, "Object", 0, NULL, &init);
	Avm1_setMemberPlain(init, "_width", any_num(200), &h);
	Avm1_setMemberPlain(init, "_height", any_num(50), &h);
	Avm1_setMemberPlain(init, "speed", any_num(7), &h);
	for (int k = 0; k < 2; k++) {
		Any attach[] = {any_str("border"), any_str(k == 0 ? "one" : "two"), any_num(5 + k), init};
		sizeLog[0] = 0;
		if (k == 0) {
			Avm1_callMethodArgs(vm, root, "attachMovie", 4, attach, &made);
		} else { /* duplicateMovieClip takes one too */
			Avm1_callMethodArgs(vm, Avm1_loadMember(root, any_str("one")), "duplicateMovieClip", 3, attach + 1, &made);
		}
		Number w = any_to_num(Avm1_loadMember(made, any_str("_xscale"))), y = any_to_num(Avm1_loadMember(made, any_str("_yscale")));
		if (strncmp(sizeLog, "C100:7 F200 ", 12) != 0 || w != 200 || y != 50) {
			printf("%s with an init object: %s, scales %g and %g\n", k == 0 ? "attachMovie" : "duplicateMovieClip", sizeLog, w, y);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}
