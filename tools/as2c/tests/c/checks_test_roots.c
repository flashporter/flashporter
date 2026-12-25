/* @test_roots (2026-12-25): what every collection of a test reads of the global variables. The stress runs collect at every allocation:
   7 MB of the checks' own pixel arrays and 3 MB of the sanitizer's table were read each time, most of the time of these tests.
   A large array of a check that holds no pointer to a block is `static AS3_PLAIN` (as3/plain.h). */
static int check_test_roots(int argc, char **argv)
{
	(void)argc, (void)argv;
	host_gc_roots();
	const unsigned long kb = (unsigned long)(as3_gc_root_bytes() / 1024);
	if (kb > 4096) {
		printf("%lu KB of global variables are read at every collection, not under 4096\n", kb);
		return 1;
	}
	printf("ok, %lu KB\n", kb);
	return 0;
}
