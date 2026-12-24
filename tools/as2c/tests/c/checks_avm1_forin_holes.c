/* @avm1_forin_holes: for (i in a) of an AS1/AS2 Array lists the places something was written to, undefined too, and not those
   that were only jumped over: new Array(5) lists nothing. Found by IsaacRecomp against Ruffle; not run in Flash Player. */
static int check_avm1_forin_holes(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any a = any_obj(List_sized(5));
	const struct { int at; Any value; const char *names; } steps[] = {{-1, ANY_UNDEF, ""}, {3, any_num(1), "3 "}, {0, any_str("x"), "3 0 "},
		{7, any_num(2), "7 3 0 "}, {4, ANY_UNDEF, "7 4 3 0 "}};
	for (unsigned i = 0; i < sizeof steps / sizeof *steps; i++) {
		if (steps[i].at >= 0) {
			Avm1_storeMember(a, any_num(steps[i].at), steps[i].value);
		}
		char names[64] = "";
		Avm1_enumerate2(vm, a);
		while (Avm1_top(vm).tag != ANY_T_NULL) {
			strcat(strcat(names, any_to_str(List_pop(vm->stack))), " ");
		}
		List_pop(vm->stack);
		if (strcmp(names, steps[i].names) != 0) {
			printf("step %u: for-in lists \"%s\", not \"%s\"\n", i, names, steps[i].names);
			return 1;
		}
	}
	if (((As3List *)a.u.p)->length != 8) {
		printf("the length is %u\n", ((As3List *)a.u.p)->length);
		return 1;
	}
	printf("ok\n");
	return 0;
}
