/* @avm1_attach_kids: a clip attached by a running script (attachMovie) does not start the frame 1 scripts of the children its
   first frame places inside the attachMovie call: they wait until the outermost script is done. Flash lets the attaching
   script go on first. SM63: the room art (8-E1-2-2BackGFX and others) places TippingLogs and FallingLogs whose frame 1
   attaches their collision platform into Course.BPlatforms, which the same script attaches just after the art; inside the
   attachMovie call BPlatforms is not there yet, the logs stayed without their platform and with _rotation undefined, and
   Char.xspeed became NaN (Char froze where it stood). Here a child's frame 1 reads a variable the attaching script sets
   after the attachMovie line: it must be there. */
static int check_avm1_attach_kids(int argc, char **argv)
{
	(void)argc, (void)argv;
	/* _root.attachMovie("cont", "c", 1); after = 1 */
	static const unsigned char attach[] = {0x96, 0x05, 0x00, 0x07, 0x01, 0x00, 0x00, 0x00, 0x96, 0x03, 0x00, 0x00, 0x63, 0x00, 0x96, 0x06, 0x00, 0x00, 0x63, 0x6f, 0x6e, 0x74, 0x00, 0x96, 0x05, 0x00, 0x07, 0x03, 0x00, 0x00, 0x00, 0x96, 0x07, 0x00, 0x00, 0x5f, 0x72, 0x6f, 0x6f, 0x74, 0x00, 0x1c, 0x96, 0x0d, 0x00, 0x00, 0x61, 0x74, 0x74, 0x61, 0x63, 0x68, 0x4d, 0x6f, 0x76, 0x69, 0x65, 0x00, 0x52, 0x17, 0x96, 0x07, 0x00, 0x00, 0x61, 0x66, 0x74, 0x65, 0x72, 0x00, 0x96, 0x05, 0x00, 0x07, 0x01, 0x00, 0x00, 0x00, 0x1d, 0x00};
	/* kid, frame 1: kidseen = _root.after */
	static const unsigned char kidCode[] = {0x96, 0x09, 0x00, 0x00, 0x6b, 0x69, 0x64, 0x73, 0x65, 0x65, 0x6e, 0x00, 0x96, 0x07, 0x00, 0x00, 0x5f, 0x72,
		0x6f, 0x6f, 0x74, 0x00, 0x1c, 0x96, 0x07, 0x00, 0x00, 0x61, 0x66, 0x74, 0x65, 0x72, 0x00, 0x4e, 0x1d, 0x00};
	static const unsigned char empty[] = {0x00};
	static const unsigned char *const contCode[] = {empty};
	static const uint32_t contLens[] = {sizeof empty};
	static const int32_t contFirst[] = {0, 1};
	static const unsigned char *const rootCode[] = {attach, empty};
	static const uint32_t rootLen[] = {sizeof attach, sizeof empty};
	static const int32_t rootFirst[] = {0, 1, 2};
	static const unsigned char *const kidCodes[] = {kidCode};
	static const uint32_t kidLens[] = {sizeof kidCode};
	static const int32_t kidFirst[] = {0, 1};
	static const Avm1Place kidPlace[] = {{.frame = 1, .depth = 1, .id = 6, .name = "kid"}};
	static const Avm1Symbol symbols[] = {{"cont", 5}};
	static const Avm1ClipData clips[] = {
		{.id = 0, .frameCount = 2, .frameFirst = rootFirst, .code = rootCode, .length = rootLen},
		{.id = 5, .frameCount = 1, .frameFirst = contFirst, .code = contCode, .length = contLens, .places = kidPlace, .placeCount = 1},
		{.id = 6, .frameCount = 1, .frameFirst = kidFirst, .code = kidCodes, .length = kidLens}};
	Avm1 *vm = Avm1_new();
	Avm1Movie_setSymbols(vm, symbols, 1);
	Any root = Avm1Movie_new(vm, clips, 3);
	uint32_t h = 0;
	Avm1_setMemberPlain(root, "after", any_num(0), &h); /* (frame 1 ran once making the movie: start from 0 again) */
	Avm1Clip_gotoAndStop(vm, root, 2); /* frame 2: nothing (and the clip is older than frame 1) */
	Avm1Clip_gotoAndStop(vm, root, 1); /* frame 1: attachMovie, then after = 1; the attached clip's child runs after that */
	Any cont = Avm1_getMemberPlain(root, "c", &h);
	Any kid = cont.tag == ANY_T_OBJ ? Avm1_getMemberPlain(cont, "kid", &h) : ANY_UNDEF;
	Any seen = kid.tag == ANY_T_OBJ ? Avm1_getMemberPlain(kid, "kidseen", &h) : ANY_UNDEF;
	Any after = Avm1_getMemberPlain(root, "after", &h);
	if (after.tag != ANY_T_NUM || any_to_num(after) != 1 || seen.tag != ANY_T_NUM || any_to_num(seen) != 1) {
		printf("after %s, kid.kidseen %s (not 1 and 1: the child ran before the attaching script went on)\n", any_String(after), any_String(seen));
		return 1;
	}
	printf("ok\n");
	return 0;
}
