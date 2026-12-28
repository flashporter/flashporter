/* @avm1_frame_blocks: a goto in one DoAction block of a frame does not keep the frame's other blocks from running. Flash runs
   every block of the frame that was entered (the goto's frame is applied at once: _currentframe is the new one). SM63's
   GoldCoins with bounce depend on it: their frame 1 calls bouncefunction() (not made yet; a call of a missing function is
   no error in AS1/AS2 and the block goes on), then GotoFrame, and the next block of that frame is the one that makes
   bouncefunction. Without the block the coin never bounces, hitcoin stays false and the coin cannot be collected. */
static int check_avm1_frame_blocks(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const unsigned char to3[] = {0x81, 0x02, 0x00, 0x02, 0x00, 0x00}; /* GotoFrame: length 2, frame 2 (0 based, = frame 3), End */
	static const unsigned char set_ran[] = {0x96, 0x05, 0x00, 0x00, 0x72, 0x61, 0x6e, 0x00, 0x96, 0x05, 0x00, 0x07, 0x01, 0x00, 0x00, 0x00, 0x1d, 0x00}; /* ran = 1 */
	static const unsigned char empty[] = {0x00};
	static const unsigned char *codes[] = {to3, set_ran, empty, empty};
	static const uint32_t lengths[] = {sizeof to3, sizeof set_ran, sizeof empty, sizeof empty};
	static const int32_t first[] = {0, 2, 3, 4}; /* frame 1: blocks 0 and 1; frames 2 and 3: block 2 */
	Avm1 *vm = Avm1_new();
	Any clip = Avm1Clip_new(vm, ANY_UNDEF, "test");
	Avm1Clip_setTimeline(clip, 3, first, codes, lengths, NULL, NULL, 0);
	Avm1Clip_gotoAndStop(vm, clip, 2); /* frame 2: nothing */
	Avm1Clip_gotoAndStop(vm, clip, 1); /* frame 1: to3 sends it to frame 3; ran = 1 must still run */
	int frame = (int)any_to_num(Dict_get(clip.u.p, any_str("_currentframe")));
	Any ran = Dict_get(clip.u.p, any_str("ran"));
	if (ran.tag != ANY_T_NUM || any_to_num(ran) != 1 || frame != 3) {
		printf("frame %d, ran %s (not frame 3, ran 1)\n", frame, any_to_str(ran));
		return 1;
	}
	/* and the goto's frame 3 ran too: a block there is not lost (its DoActions wait for the end of the calling script: once
	   the frame change is all there is, they are still queued) */
	printf("ok\n");
	return 0;
}
