/* @avm1_numbers: a number as text in an AS1/AS2 movie (as3/avm1_number.inc): 15 digits. The program printed ActionScript 3's
   shortest digits: "0.30000000000000004". The first five are Flash 32's (avm1_xscale_double_readback of SWFRecomp-CC), the
   others what IsaacRecomp's numToString (a port of Ruffle's) gives. */
static int check_avm1_numbers(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const struct { Number n; const char *text; } cases[] = {
		{33.333333333333336, "33.3333333333333"}, {50.123456788999995, "50.123456789"}, {-7.777777777769999, "-7.77777777777"},
		{12.3456789012345, "12.3456789012345"}, {82.99999999, "82.99999999"}, {0.1 + 0.2, "0.3"}, {-2.0 / 3, "-0.666666666666667"},
		{100.0000000000001, "100"}, {1e15, "1e+15"}, {123456789012345680.0, "1.23456789012346e+17"}, {4294967296.0, "4294967296"},
		{-2147483649.0, "-2147483649"}, {0.00001, "0.00001"}, {0.000001, "1e-6"}, {0.0000015, "1.5e-6"}, {9.999999999999999e22, "1e+23"},
		{99999999999999.95, "100000000000000"}, {9.999999999999999e-6, "0.00001"}, {5e-324, "4.94065645841247e-324"},
		{7, "7"}, {-7, "-7"}, {-0.0, "0"}, {NAN, "NaN"}, {-INFINITY, "-Infinity"}
	};
	static const unsigned char joined[] = {0x96, 2, 0, 0, 0, 0x4D, 0x47}; /* push "", swap, + */
	Avm1 *vm = Avm1_new();
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		List_push(vm->stack, any_num(cases[i].n));
		if (!Avm1_run(vm, joined, sizeof joined)) {
			printf("the block did not run\n");
			return 1;
		}
		const char *text = any_to_str(Avm1_top(vm));
		if (strcmp(text, cases[i].text) != 0) {
			printf("%.17g is \"%s\", not \"%s\"\n", cases[i].n, text, cases[i].text);
			return 1;
		}
	}
	if (strcmp(any_to_str(any_num(0.1 + 0.2)), "0.30000000000000004") != 0) {
		printf("ActionScript 3's own numbers changed\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}
