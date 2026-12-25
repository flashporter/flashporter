/* @avm1_load_event (2026-12-25): onClipEvent(load) that stops its clip or sends it to another frame. The clip was started from frame 1
   again after it: Death in Sakkara's page of paper turned over the story and covered it. Recorded in Flash Player: load runs first, then
   frame 1's script, then the asked frame's; the clip stays on the asked frame, and gotoAndStop(1) stops it. */
static char loadLog[256];

static Any event_heard(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	strcat(loadLog, argc > 0 ? any_to_str(args[0]) : "?");
	return ANY_UNDEF;
}

static int check_avm1_load_event(int argc, char **argv)
{
	(void)argc, (void)argv;
/* heard(letter) */
#define TOLD(letter) 0x96, 15, 0, 0, letter, 0, 7, 1, 0, 0, 0, 0, 'h', 'e', 'a', 'r', 'd', 0, 0x3d, 0x17
/* this.gotoAndStop(frame), this.gotoAndPlay(frame) */
#define GOTO(frame, a, b, c, d) 0x96, 16, 0, 7, frame, 0, 0, 0, 7, 1, 0, 0, 0, 0, 't', 'h', 'i', 's', 0, 0x1c, \
	0x96, 13, 0, 0, 'g', 'o', 't', 'o', 'A', 'n', 'd', a, b, c, d, 0, 0x52, 0x17
	static const unsigned char stay[] = {TOLD('L'), GOTO(1, 'S', 't', 'o', 'p'), 0}, stop3[] = {TOLD('L'), GOTO(3, 'S', 't', 'o', 'p'), 0},
		play3[] = {TOLD('L'), GOTO(3, 'P', 'l', 'a', 'y'), 0}, halt[] = {TOLD('L'), 0x07, 0}, only[] = {TOLD('L'), 0};
	static const unsigned char one[] = {TOLD('1'), 0}, two[] = {TOLD('2'), 0}, three[] = {TOLD('3'), 0}, four[] = {TOLD('4'), 0x07, 0};
	static const unsigned char nothing[] = {0};
	static const unsigned char *const rootCode[] = {nothing}, *const code[] = {one, two, three, four};
	static const uint32_t rootLength[] = {sizeof nothing}, length[] = {sizeof one, sizeof two, sizeof three, sizeof four};
	static const int32_t rootFirst[] = {0, 1}, first[] = {0, 1, 2, 3, 4};
	static const char *const labels[] = {NULL, NULL, NULL, NULL};
	static const struct { const char *name; const unsigned char *load; uint32_t size; const char *placed, *after; int frame; } cases[] = {
		{"load only", only, sizeof only, "L1", "L1234", 4},
		{"gotoAndStop(1)", stay, sizeof stay, "L1", "L1", 1},
		{"stop()", halt, sizeof halt, "L1", "L1", 1},
		{"gotoAndStop(3)", stop3, sizeof stop3, "L13", "L13", 3},
		{"gotoAndPlay(3)", play3, sizeof play3, "L13", "L134", 4}};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		Avm1Event *event = as3_alloc(sizeof *event);
		*event = (Avm1Event){.flags = 1, .code = cases[i].load, .length = cases[i].size};
		Avm1Place *place = as3_alloc(sizeof *place);
		*place = (Avm1Place){.frame = 1, .depth = 1, .id = 4, .name = "kid", .sx = 1, .sy = 1, .hasMatrix = true, .events = event, .eventCount = 1};
		Avm1ClipData *clips = as3_alloc(2 * sizeof *clips);
		clips[0] = (Avm1ClipData){.id = 0, .frameCount = 1, .frameFirst = rootFirst, .code = rootCode, .length = rootLength, .labels = labels,
			.places = place, .placeCount = 1};
		clips[1] = (Avm1ClipData){.id = 4, .frameCount = 4, .frameFirst = first, .code = code, .length = length, .labels = labels};
		Avm1 *vm = Avm1_new();
		Avm1_setMemberName(any_obj(vm->global), "heard", Avm1_nativeFunction("heard", event_heard));
		loadLog[0] = 0;
		Any movie = Avm1Movie_new(vm, clips, 2);
		if (strcmp(loadLog, cases[i].placed) != 0) {
			printf("%s: %s ran when it was placed, not %s\n", cases[i].name, loadLog, cases[i].placed);
			return 1;
		}
		for (int f = 0; f < 6; f++) {
			Avm1Movie_advance(vm, movie);
		}
		int at = (int)any_to_num(Avm1_loadMember(Avm1_loadMember(movie, any_str("kid")), any_str("_currentframe")));
		if (strcmp(loadLog, cases[i].after) != 0 || at != cases[i].frame) {
			printf("%s: %s ran, frame %d; not %s, frame %d\n", cases[i].name, loadLog, at, cases[i].after, cases[i].frame);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
#undef TOLD
#undef GOTO
}
