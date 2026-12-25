/* @avm1_scale_kept: _xscale and _yscale read back the percent that was set (as3/avm1.c scale_percent): 29 / 100 * 100 is
   28.999999999999996. Flash 32: avm1_xscale_double_readback of SWFRecomp-CC. A scale set another way is that scale. A percent that
   reads back by itself (most do) is not kept a second time: that was one more name looked up at every write of _xscale. */
static int check_avm1_scale_kept(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any clip = Avm1Clip_new(vm, ANY_UNDEF, "test"), display = Dict_gets(clip.u.p, "@display");
	static const char *const names[] = {"_xscale", "_yscale"}, *const fields[] = {"scaleX", "scaleY"};
	static const Number plain[] = {50, 100, -100, 200, 0};
	const uint32_t names0 = ((const As3Dict *)clip.u.p)->length;
	for (unsigned i = 0; i < sizeof plain / sizeof *plain; i++) {
		Avm1_storeMember(clip, any_str("_xscale"), any_num(plain[i]));
		if (any_to_num(Avm1_loadMember(clip, any_str("_xscale"))) != plain[i] || ((const As3Dict *)clip.u.p)->length != names0) {
			printf("_xscale = %.17g: read wrong, or kept a second time\n", plain[i]);
			return 1;
		}
	}
	static const Number set[] = {29, 57, -58, 33.3333333333333, 0, 82.99999999, 100};
	for (int k = 0; k < 2; k++) {
		for (unsigned i = 0; i < sizeof set / sizeof *set; i++) {
			Avm1_storeMember(clip, any_str(names[k]), any_num(set[i]));
			Number now = any_to_num(Avm1_loadMember(clip, any_str(names[k])));
			if (now != set[i]) {
				printf("%s = %.17g reads %.17g\n", names[k], set[i], now);
				return 1;
			}
		}
		dyn_set(display, fields[k], any_num(0.5));
		if (any_to_num(Avm1_loadMember(clip, any_str(names[k]))) != 50) {
			printf("%s does not follow %s\n", names[k], fields[k]);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}
