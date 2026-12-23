/* the program's start: the collector's modes (argv[2]), the runtime's settings, then the @ check or the
   translated test case (run_case, made by write_main) named by argv[1] */
int main(int argc, char **argv)
{
	volatile char stackBase = 0;
	testStackBase = &stackBase;
	if (argc < 2) { return 2; }
	NativeSocket_allowed = true; /* (T_Socket talks to itself) */
	if (argc > 2 && strcmp(argv[2], "gc") == 0) { /* collector stress: collect at EVERY allocation */
		as3_gc_set_stack_base((const char *)&stackBase + 256);
		host_gc_roots();
		as3_gc_enabled = true;
		as3_gc_stress = 1;
	}
	if (argc > 2 && strcmp(argv[2], "inc") == 0) { /* incremental collections (as3.h): a marking step at EVERY
		   allocation, each one checked against a full marking (a missing write barrier stops the test) */
		as3_gc_set_stack_base((const char *)&stackBase + 256);
		host_gc_roots();
		as3_gc_enabled = true;
		as3_gc_incremental = true;
		as3_gc_verify = true;
		as3_gc_stress = 1;
	}
	if (argc > 2 && strcmp(argv[2], "nur") == 0) { /* the nursery (as3gc.c): a minor collection at every 41st allocation (at every one,
		   only the block made last would be young, and the stack keeps it); each one checked against a full marking (a store not noted stops the test). One more after the test
		   (write_main): one that makes fewer than 41 objects (T_Numbers: 16) had none; before the split from flixel-3ds
		   (2026-11-27) the C Flixel's start-up made them. Every 7th: T_BlockSizes 214 s with the sanitizer */
		as3_gc_set_stack_base((const char *)&stackBase + 256);
		host_gc_roots();
		as3_gc_enabled = true;
		as3_gc_incremental = true;
		as3_gc_verify = true;
		as3_gc_nursery = as3_gc_remembering = true;
		as3_gc_minorStress = 41;
	}
	if (argc > 2 && strcmp(argv[2], "nurm") == 0) { /* the same with a step of a major (incremental) marking at every
		   97th allocation: minor collections while a marking goes on (its barrier marks what is stored, so a store
		   not noted shows in [nursery] only) */
		as3_gc_set_stack_base((const char *)&stackBase + 256);
		host_gc_roots();
		as3_gc_enabled = true;
		as3_gc_incremental = true;
		as3_gc_verify = true;
		as3_gc_nursery = as3_gc_remembering = true;
		as3_gc_minorStress = 41;
		as3_gc_stress = 97;
	}
	As3_traceOn = true;
	BitmapData_lazyPixels = true; /* as in a translated game (platform/flash): pixels made when first used */
	BitmapData_packing = true; /* as in a translated game: palette images loaded packed (port.py) */
	Embed_root = TEST_FILES; /* embedded files: build/files (embed_files) */
	{ /* SharedObject and File files (data_dir): the run's own folder (run_host_test), else the shared one */
		extern const char *As3_dataRoot;
		const char *data = getenv("AS3_TEST_DATA");
		As3_dataRoot = data != NULL && data[0] != 0 ? data : TEST_DATA;
	}
	{ extern const char *TextField_fontRoot; TextField_fontRoot = TEST_FILES "/fonts"; }
	/* cases/T_Lang: the tests' port/lang in French (run_tests.py embed_files), as flash_port.c PortHooks_startLanguage */
	NativeText_useLanguage("fr");
	NativeText_setTable(0, NativeFile_read("lang/en.txt"));
	NativeText_setTable(1, NativeFile_read("lang/fr.txt"));
	As3_gameTablesInit();
	FlxTestSetUp_static_init();
	FlxTestSetUp_setUp(); /* FlxG.init without a FlxGame (cases/FlxTestSetUp.as) */
	for (size_t i = 0; i < sizeof testChecks / sizeof testChecks[0]; i++) {
		if (strcmp(argv[1], testChecks[i].name) == 0) {
			return testChecks[i].run(argc, argv);
		}
	}
	if (argc <= 2) { /* no collection by itself, but a case may ask for one (NativeGc.markBegin): it needs the roots */
		as3_gc_set_stack_base((const char *)&stackBase + 256);
		host_gc_roots();
	}
	return run_case(argc, argv);
}
