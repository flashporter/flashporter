/* @ checks: the runtime's data: arrays, bytes, files, saves, XML (as3/). Each is `run_tests.py @name`; its return value is the program's exit code. */

/* @inflate: as3_inflate_into against Python's zlib */
static int check_inflate(int argc, char **argv)
{
	(void)argc, (void)argv;
	if (!(argc > 2)) {
		return 3;
	}
	return inflate_check(argv[2]);
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @weak_enum: List_push may collect another weak key after the initial purge (Growcube, #117).
   A cleared cell must disappear, not turn into the dictionary's internal address string. */
static int check_weak_enum(int argc, char **argv)
{
	(void)argc, (void)argv;
	As3Dict *dict = Dict_newWeak(true);
	As3Dict *key = Dict_new();
	Dict_set(dict, any_obj(key), any_bool(true));
	/* Model a cell cleared after the purge, without depending on a particular collection schedule. */
	*(void **)dict->keyObjects[0].u.p = NULL;
	As3List *keys = any_keys(any_obj(dict));
	if (keys->length != 0) {
		printf("a cleared weak key was enumerated\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @str_positions: String.length, charCodeAt, charAt and substring against a count character by character: every start in
   memory, ASCII texts with another character at every place, texts around the 64 bytes from which a text's facts are kept
   (as3rt.c ascii_run, str_info) */
static int str_units(const char *s, uint16_t *out)
{
	int n = 0;
	for (const unsigned char *p = (const unsigned char *)s; *p != 0;) {
		uint32_t c = *p++;
		int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
		c &= more == 3 ? 7 : more == 2 ? 15 : more == 1 ? 31 : 127;
		while (more-- > 0)
			c = c << 6 | (*p++ & 63);
		if (c > 0xFFFF) {
			out[n++] = (uint16_t)(0xD800 + ((c - 0x10000) >> 10));
			c = 0xDC00 + ((c - 0x10000) & 0x3FF);
		}
		out[n++] = (uint16_t)c;
	}
	return n;
}

/* @char_shared: String.fromCharCode of an ASCII letter gives the shared one-letter text, as charAt does: no block for each */
static int check_char_shared(int argc, char **argv)
{
	(void)argc, (void)argv;
	size_t before = as3_allocated;
	for (int c = 1; c < 128; c++) {
		const char *s = as3_fromCharCode(c);
		if (s[0] != (char)c || s[1] != 0 || as3_strlen(s) != 1) {
			printf("the letter of code %d is wrong\n", c);
			return 1;
		}
	}
	if (as3_allocated != before) {
		printf("%lu bytes taken for 127 letters\n", (unsigned long)(as3_allocated - before));
		return 1;
	}
	/* the codes around them as before: U+0000, two and three bytes, a code past 16 bits cut to them */
	if (strcmp(as3_fromCharCode(0), "\xC0\x80") != 0 || strcmp(as3_fromCharCode(0x80), "\xC2\x80") != 0 ||
		strcmp(as3_fromCharCode(0x20AC), "\xE2\x82\xAC") != 0 || strcmp(as3_fromCharCode(0x10041), "A") != 0) {
		printf("a code outside ASCII is wrong\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

static int check_str_positions(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const char *const extra[] = {"", "\xC3\xA9", "\xE2\x82\xAC", "\xF0\x9F\x98\x80"}; /* none, 2, 3 and 4 bytes */
	uint16_t units[256];
	for (int length = 0; length < 140; length += length < 70 ? 1 : 23) {
		for (int kind = 0; kind < 4; kind++) {
			for (int at = 0; at <= (kind == 0 ? 0 : length); at += length < 20 ? 1 : 5) {
				for (int shift = 0; shift < 4; shift++) {
					char *block = as3_alloc_atomic(shift + (size_t)length + strlen(extra[kind]) + 1), *s = block + shift;
					for (int i = 0; i < length; i++)
						s[i + (i >= at ? (int)strlen(extra[kind]) : 0)] = (char)(32 + (i * 7 + length) % 95);
					memcpy(s + at, extra[kind], strlen(extra[kind]));
					s[length + (int)strlen(extra[kind])] = 0;
					as3_str_epoch++; /* (blocks are used again here) */
					int n = str_units(s, units);
					bool ok = as3_strlen(s) == n && isnan(as3_str_charCodeAt(s, n)) && isnan(as3_str_charCodeAt(s, -1)) &&
						isnan(as3_str_charCodeAt(s, n + 1));
					for (int i = 0; ok && i < n; i++) {
						uint16_t one[4];
						ok = as3_str_charCodeAt(s, i) == units[i];
						if (units[i] < 0xD800 || units[i] > 0xDFFF) {
							ok = ok && str_units(as3_str_charAt(s, i), one) == 1 && one[0] == units[i];
						}
					}
					if (ok && n > 2 && kind < 3) {
						uint16_t part[256];
						int k = str_units(as3_str_substring(s, 1, n - 1), part);
						ok = k == n - 2 && memcmp(part, units + 1, (size_t)k * 2) == 0;
					}
					if (!ok) {
						printf("length %d, character kind %d at %d, start %d: wrong\n", length, kind, at, shift);
						return 1;
					}
				}
			}
		}
	}
	printf("ok\n");
	return 0;
}

/* @short_piece: the same short piece asked again is the same String, no new one (Hack Slash Crawl's fight made thousands a
   frame, 2026-12-24); right for every length and character, when more are asked than are remembered, and after collections */
static int check_short_piece(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	const char *mob = as3_str_substr("mob_goblin", 0, 3);
	int fails = strcmp(mob, "mob") != 0;
	for (int i = 0; i < 1000; i++) {
		fails += as3_str_substr("mob_goblin", 0, 3) != mob || as3_str_slice("the mob", 4, 7) != mob;
	}
	printf("the same one: %s\n", fails == 0 ? "ok" : "WRONG");
	for (int round = 0; round < 3; round++) {
		for (int i = 0; i < 3000; i++) {
			char text[32], want[32];
			snprintf(text, sizeof(text), "%dx\xC3\xA9%d_tail", i, i * 7);
			const int from = i % 3, n = 1 + i % 7;
			const char *got = as3_str_substr(text, from, n);
			/* the same by characters, two bytes for the one that has two */
			int b = 0, seen = 0, k = 0;
			for (; text[b] != 0 && seen < from + n; seen++) {
				const int size = (unsigned char)text[b] >= 0xC0 ? 2 : 1;
				if (seen >= from) {
					memcpy(want + k, text + b, (size_t)size);
					k += size;
				}
				b += size;
			}
			want[k] = 0;
			as3_str_epoch++; /* (text is used again) */
			if (strcmp(got, want) != 0) {
				if (fails++ < 5) {
					printf("piece %d of %d: %s, not %s\n", i, n, got, want);
				}
			}
		}
		as3_gc_collect();
	}
	fails += strcmp(as3_str_substr("mob_goblin", 0, 3), "mob") != 0;
	printf("pieces: %s\n", fails == 0 ? "ok" : "WRONG");
	return fails != 0;
}

/* @embed_many: every [Embed] path is a Class value however many there are (the table held 256, the next path came
   back as a String), and the same path the same class, after a collection too */
static int check_embed_many(int argc, char **argv)
{
	(void)argc, (void)argv;
	static char paths[600][24];
	static const void *first[600];
	for (int i = 0; i < 600; i++) {
		snprintf(paths[i], sizeof paths[i], "/assets/many/%d.png", i);
		Any c = any_embed_class(paths[i]);
		if (c.tag != ANY_T_CLASS || any_to_classref(c) != (const void *)paths[i]) {
			printf("path %d is not a class value\n", i);
			return 1;
		}
		first[i] = any_to_obj(c);
	}
	as3_gc_collect();
	for (int i = 0; i < 600; i++) {
		char again[24];
		snprintf(again, sizeof again, "/assets/many/%d.png", i);
		if (any_to_obj(any_embed_class(again)) != first[i]) {
			printf("path %d is another class the second time\n", i);
			return 1;
		}
	}
	printf("ok\n");
	return 0;
}

/* @list_tail: pop / shift / splice / length = 0 empty the slots */
static int check_list_tail(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0;
	for (int way = 0; way < 4; way++) {
		As3List *l = List_new();
		for (int i = 0; i < 8; i++) List_push(l, any_obj(List_new()));
		if (way == 0) { while (l->length) List_pop(l); }
		if (way == 1) { while (l->length) List_shift(l); }
		if (way == 2) { List_splice(l, 0, 8, NULL); }
		if (way == 3) { List_setLength(l, 0, ANY_UNDEF); }
		for (uint32_t i = 0; i < l->capacity; i++)
			if (l->items[i].v != 0) { /* all zero bits: undefined */ printf("way %d: slot %u still holds a value\n", way, (unsigned)i); bad++; break; }
	}
	if (!bad) { printf("ok\n"); }
	return bad != 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @array_grow */
static int check_array_grow(int argc, char **argv)
{
	(void)argc, (void)argv;
	size_t n = 0;
	int bad = !as3_size_mul(16, 4, &n) || n != 64;
	bad += as3_size_mul(SIZE_MAX / 2 + 1, 2, &n); /* must overflow */
	bad += !as3_size_mul(SIZE_MAX / 4, 4, &n);
	bad += !as3_size_mul(0, SIZE_MAX, &n) || n != 0;
	if (sizeof(void *) == 4) { bad += as3_size_mul(0x40000000u, sizeof(void *), &n); } /* the 3DS: it must overflow */
	As3Array a = {0};
	As3Array_set_length(&a, 1000); /* over the first doubling: a capacity that holds it */
	bad += a.length != 1000 || a.capacity < 1000;
	As3Array_set_length(&a, 10); /* shrinking */
	bad += a.length != 10;
	as3_free(a.items);
	if (bad) { printf("array grow: %d checks failed\n", bad); } else { printf("ok\n"); }
	return bad != 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @missing_api */
static int check_missing_api(int argc, char **argv)
{
	(void)argc, (void)argv;
	Any a = AS2C_MISSING_API("Test.member", "unsupported");
	if (a.tag != ANY_T_UNDEF) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @save_old: as3rt.c NativeFile_writeData keeps the last good save (DS-01) */
static int check_save_old(int argc, char **argv)
{
	(void)argc, (void)argv;
	const char *before = NativeFile_readData("as2c_ds01");
	bool wrote = NativeFile_writeData("as2c_ds01", "new");
	const char *after = NativeFile_readData("as2c_ds01");
	printf("before %s, write %d, after %s\n", before ? before : "(none)", (int)wrote, after ? after : "(none)");
	if (before == NULL || strcmp(before, "kept") != 0 || wrote || after == NULL || strcmp(after, "kept") != 0) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @save_queue: as3rt.c NativeFile_writeData, NativeFile_writeWaiting */
/* @save_memory: a save that was written or read in this run is read from memory: the read waits for no write and opens no file, and a file that the folder has not
   is known not to be there. The game waited for its own writes and opened up to three files for each SharedObject.getLocal: 1.0 s in one frame of Snailiad, 0.5 s where LevelUp's level
   begins (Azahar, 2026-12-31) */
static int check_save_memory(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0;
	#define IS(c) do { if (!(c)) { printf("%d: %s (%u files opened)\n", __LINE__, #c, (unsigned)NativeFile_opened); bad++; } } while (0)
	As3_dataRoot = ".";
	remove("./as2c_mem.sol"), remove("./as2c_mem2.sol");
	{ FILE *f = fopen("./as2c_mem2.sol", "wb"); if (f) { fputs("two", f); fclose(f); } }
	NativeFile_wake = save_wake;
	IS(NativeFile_writeData("as2c_mem", "first"));
	NativeFile_opened = 0;
	const char *r = NativeFile_readData("as2c_mem");
	IS(r != NULL && strcmp(r, "first") == 0 && NativeFile_unsaved() && NativeFile_opened == 0); /* (its write still waits) */
	IS(NativeFile_dataSize("as2c_mem") == 5 && NativeFile_unsaved() && NativeFile_opened == 0);
	As3Bytes *b = NativeFile_readDataBytes("as2c_mem");
	IS(b != NULL && b->length == 5 && As3Bytes_get(b, 4) == 't' && NativeFile_opened == 0);
	while (NativeFile_writeWaiting()) {}
	r = NativeFile_readData("as2c_mem2");
	IS(r != NULL && strcmp(r, "two") == 0 && NativeFile_opened > 0);
	NativeFile_opened = 0;
	r = NativeFile_readData("as2c_mem2");
	IS(r != NULL && strcmp(r, "two") == 0 && NativeFile_opened == 0);
	IS(NativeFile_deleteData("as2c_mem2"));
	NativeFile_opened = 0;
	IS(NativeFile_readData("as2c_mem2") == NULL && NativeFile_dataSize("as2c_mem2") == -1 && NativeFile_opened == 0);
	/* bytes that are no text are not given as one */
	b = As3Bytes_new();
	As3Bytes_set_length(b, 3);
	As3Bytes_set(b, 0, 'a'), As3Bytes_set(b, 1, 0), As3Bytes_set(b, 2, 255);
	IS(NativeFile_writeDataBytes("as2c_mem", b));
	b = NativeFile_readDataBytes("as2c_mem");
	IS(b != NULL && b->length == 3 && As3Bytes_get(b, 2) == 255);
	while (NativeFile_writeWaiting()) {}
	/* the folder is looked through once: what it has not is not looked for, whatever the case of its name (the card's file system does not tell them apart) */
	{ FILE *f = fopen("./as2c_Case.sol", "wb"); if (f) { fputs("case", f); fclose(f); } }
	NativeFile_scan();
	NativeFile_opened = 0;
	IS(NativeFile_readData("as2c_never") == NULL && NativeFile_readDataLegacy("as2c/never") == NULL && NativeFile_dataSize("as2c_never2") == -1 && NativeFile_opened == 0);
	r = NativeFile_readData("as2c_Case");
	IS(r != NULL && strcmp(r, "case") == 0 && NativeFile_opened > 0);
	NativeFile_opened = 0;
	(void)NativeFile_readData("as2c_case");
	IS(NativeFile_opened > 0); /* (the file system decides) */
	IS(NativeFile_writeData("as2c_never", "now"));
	r = NativeFile_readData("as2c_never");
	IS(r != NULL && strcmp(r, "now") == 0);
	/* a write that failed is not told as if it had been made */
	while (NativeFile_writeWaiting()) {}
	IS(system("mkdir as2c_never.sol.new") == 0);
	IS(NativeFile_writeData("as2c_never", "lost"));
	while (NativeFile_writeWaiting()) {}
	r = NativeFile_readData("as2c_never");
	IS(r != NULL && strcmp(r, "now") == 0);
	IS(system("rmdir as2c_never.sol.new") == 0);
	NativeFile_deleteData("as2c_never"), NativeFile_deleteData("as2c_mem"), NativeFile_deleteData("as2c_Case");
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
}

static int check_save_queue(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0, n = 0;
	As3_dataRoot = ".";
	#define SAVED(want) do { FILE *f = fopen("./as2c_queue.sol", "rb"); char b[40] = ""; if (f) { b[fread(b, 1, 39, f)] = 0; fclose(f); } \
		if (strcmp(b, want) != 0) { printf("%d: the file has '%s' instead of '%s'\n", __LINE__, b, want); bad++; } } while (0)
	#define OK(c) do { if (!(c)) { printf("%d: %s\n", __LINE__, #c); bad++; } } while (0)
	OK(NativeFile_writeData("as2c_queue", "a")); SAVED("a");
	OK(NativeFile_writeData("as2c_queue", "b")); SAVED("b"); /* no thread: at once */
	NativeFile_wake = save_wake;
	OK(NativeFile_writeData("as2c_queue", "c")); SAVED("b"); /* the first of a file waits too (2026-12-18: the card is there) */
	OK(saveWakes == 1 && NativeFile_unsaved());
	OK(NativeFile_writeData("as2c_queue", "d")); OK(NativeFile_writeData("as2c_queue", "e")); OK(NativeFile_writeData("as2c_queue", "f"));
	SAVED("b"); OK(saveWakes == 4 && NativeFile_unsaved());
	while (NativeFile_writeWaiting()) n++;
	OK(n == 1); SAVED("f"); OK(!NativeFile_unsaved());
	OK(NativeFile_writeData("as2c_queue", "g"));
	const char *r = NativeFile_readData("as2c_queue"); OK(r != NULL && strcmp(r, "g") == 0); /* read after write */
	OK(NativeFile_writeData("as2c_queue", "h")); OK(NativeFile_deleteData("as2c_queue"));
	OK(!NativeFile_writeWaiting()); OK(NativeFile_readData("as2c_queue") == NULL);
	OK(NativeFile_writeData("as2c_queue", "i")); while (NativeFile_writeWaiting()) {} SAVED("i");
	/* a write in the background that failed: the next one is at once and tells it (Error #2130) */
	OK(system("mkdir as2c_queue.sol.new") == 0);
	OK(NativeFile_writeData("as2c_queue", "j")); while (NativeFile_writeWaiting()) {} SAVED("i");
	OK(!NativeFile_writeData("as2c_queue", "k")); OK(!NativeFile_writeData("as2c_queue", "l"));
	OK(system("rmdir as2c_queue.sol.new") == 0);
	OK(NativeFile_writeData("as2c_queue", "m")); SAVED("m");
	OK(NativeFile_writeData("as2c_queue", "n")); SAVED("m"); NativeFile_settle(); SAVED("n");
	/* a save read whole in this run (the card is there): its first write goes to the background too (Microputt's high
	   score: eight file operations in the frame of the score card, ~150 ms in Azahar, 2026-12-18) */
	{ FILE *f = fopen("./as2c_known.sol", "wb"); if (f) { fputs("old", f); fclose(f); } }
	r = NativeFile_readData("as2c_known"); OK(r != NULL && strcmp(r, "old") == 0);
	OK(NativeFile_writeData("as2c_known", "new")); OK(NativeFile_unsaved());
	r = NativeFile_readData("as2c_known"); OK(r != NULL && strcmp(r, "new") == 0); /* (a read settles the writes first) */
	NativeFile_deleteData("as2c_known");
	/* more files than places: those are written at once */
	for (int k = 0; k < 40; k++) { char name[40], v[8]; snprintf(name, sizeof name, "as2c_queue%d", k); snprintf(v, sizeof v, "v%d", k);
		OK(NativeFile_writeData(name, "x")); OK(NativeFile_writeData(name, v)); }
	for (int k = 0; k < 40; k++) { char name[40], v[8]; snprintf(name, sizeof name, "as2c_queue%d", k); snprintf(v, sizeof v, "v%d", k);
		r = NativeFile_readData(name); OK(r != NULL && strcmp(r, v) == 0); NativeFile_deleteData(name); }
	NativeFile_deleteData("as2c_queue");
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @bytes_self: bytes.c As3Bytes_readBytes into itself (code scan KS-44) */
static int check_bytes_self(int argc, char **argv)
{
	(void)argc, (void)argv;
	As3Bytes *b = As3Bytes_new();
	As3Bytes_writeUTFBytes(b, "abcd");
	b->position = 0;
	As3Bytes_readBytes(b, b, 3, 4); /* overlapping ranges, and the block grows */
	if (b->length != 7 || memcmp(b->data, "abcabcd", 7) != 0) { printf("got %.*s\n", (int)b->length, (const char *)b->data); return 1; }
	As3Bytes *c = As3Bytes_new();
	for (int i = 0; i < 1000; i++) As3Bytes_writeUTFBytes(c, i % 2 ? "y" : "x");
	c->position = 0;
	As3Bytes_readBytes(c, c, 100000, 1000); /* a growth that moves the block: the source read after it */
	if (c->length != 101000 || c->data[100000] != 'x' || c->data[100999] != 'y') { printf("the moved copy is wrong\n"); return 1; }
	c->position = 0;
	As3Bytes_readBytes(c, c, 200000, 1000); /* and one that puts the array in pages (128 KB and more) */
	if (c->length != 201000 || As3Bytes_get(c, 200000) != 'x' || As3Bytes_get(c, 200999) != 'y' || As3Bytes_get(c, 150000) != 0) { printf("the copy into pages is wrong\n"); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @list_source: as3rt.c List_setLength on a view of an engine array (code scan KS-37) */
static int check_list_source(int argc, char **argv)
{
	(void)argc, (void)argv;
	As3Array a = {0};
	As3Array_push(&a, List_new());
	As3Array_push(&a, List_new());
	As3List *l = List_fromArray(&a);
	List_setLength(l, 1, ANY_UNDEF);
	if (a.length != 1) { printf("shortened: the engine array has %u items\n", (unsigned)a.length); return 1; }
	List_setLength(l, 0, ANY_UNDEF);
	if (a.length != 0) { printf("emptied: the engine array has %u items\n", (unsigned)a.length); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @xml_same */
static int check_xml_same(int argc, char **argv)
{
	(void)argc, (void)argv;
	char *text = malloc(200000), *q = text;
	q += sprintf(q, "<?xml version='1.0'?><!-- c --><!DOCTYPE m>\n<map w = \"12\" h='007' e=\"a&lt;b&amp;&bad;&quot;\" e=\"2\" flag >\n\t ");
	uint32_t seed = 3;
	for (int i = 0; i < 900; i++) {
		seed = seed * 1103515245u + 12345u;
		uint32_t r = seed >> 9;
		q += sprintf(q, "<%s%u x=\"%u\" y='%u.%u' n%u=\"-%u\" z=''", i % 3 ? "obj" : "t", r % 130, r % 5000, r % 90, r % 10, r % 200, r % 77);
		if (i == 400) { for (int k = 0; k < 40; k++) q += sprintf(q, " a%d=\"%d\"", k, k * k); }
		if (r % 4 == 0) { q += sprintf(q, "/>%s", r % 8 ? "\n  " : ""); }
		else if (r % 4 == 1) { q += sprintf(q, "> some &gt; text %u <in k=\"1\"/> \t tail &#x; </e>", r % 100); }
		else if (r % 4 == 2) { q += sprintf(q, "><![CDATA[ <raw> & %u ]]> \n</e>\n", r % 100); }
		else { q += sprintf(q, ">  \n <in/>&amp;<in2 a='b'>0042</in2></e>"); }
	}
	q += sprintf(q, "</map>");
	As3Xml *x = Xml_parse(text);
	uint32_t sum = xml_sum(x, 2166136261u);
	bool tail = Xml_parse("<a b='1' ") != NULL && Xml_parse("<") != NULL && Xml_parse("") != NULL && strcmp(Xml_attr(Xml_parse("<a b='1"), "b"), "1") == 0;
	Xml_setAttr(x, "w", "99"); Xml_setAttr(x, "new", "1"); /* the tables grow afterwards as before */
	sum = xml_sum(x, sum);
	int texts = xml_texts_join(x);
	printf("sum of the tree %08x, cut off texts %d, text nodes %d\n", (unsigned)sum, tail, texts);
	if (sum != 0xce13f0afu || !tail || texts <= 0) { return 1; } /* 2026-12-16: text nodes trimmed (XML.ignoreWhitespace) */
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @floor_same */
static int check_floor_same(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const double at[] = {0.0, -0.0, 0.5, -0.5, 1, -1, 1e-300, -1e-300, 2147483646.5, 2147483647.0, 2147483647.5, 2147483648.0, -2147483647.5, -2147483648.0, -2147483648.5, 1e300, -1e300, INFINITY, -INFINITY, NAN};
	int bad = 0; uint32_t r = 1;
	for (int i = 0; i < 2000000; i++) {
		double x;
		r = r * 1664525u + 1013904223u;
		if (i < (int)(sizeof at / sizeof at[0])) { x = at[i]; } else { x = ((double)r - 2147483648.0) / (double)(1u << (i % 31)); }
		double a = floor(x), b = (floor)(x);
		if (memcmp(&a, &b, sizeof a) != 0 && !(a != a && b != b)) { bad++; }
	}
	printf("%d different\n", bad);
	if (bad) { return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @xml_deep: as3xml.c xml_element: a depth limit, not the stack's end */
static int check_xml_deep(int argc, char **argv)
{
	(void)argc, (void)argv;
	enum { N = 100000 };
	char *deep = malloc((size_t)N * 7 + 1), *q = deep;
	for (int i = 0; i < N; i++) { memcpy(q, "<a>", 3); q += 3; }
	for (int i = 0; i < N; i++) { memcpy(q, "</a>", 4); q += 4; }
	*q = 0;
	As3Xml *x = Xml_parse(deep);
	int depth = 0;
	for (const As3Xml *e = x; e != NULL && e->childList->length > 0; e = LIST_AT(e->childList, 0).u.p) depth++;
	free(deep);
	printf("depth %d\n", depth);
	if (x == NULL || depth <= 0 || depth > 1000) { printf("the depth limit did not hold\n"); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @xml_null_list: as3xml.c Xml_value: a null item of an XMLList is "null" (any_to_str gave NULL, which the escaper read) */
static int check_xml_null_list(int argc, char **argv)
{
	(void)argc, (void)argv;
	As3List *l = List_new();
	List_push(l, ANY_NULL);
	List_push(l, any_str("t"));
	const char *s = Xml_value(any_obj(l), false);
	printf("[%s]\n", s);
	if (strcmp(s, "nullt") != 0) { printf("the null item was not written as null\n"); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @file_bytes: as3rt.c NativeFile_readBytes: a NUL byte and every byte, not UTF-8 text */
static int check_file_bytes(int argc, char **argv)
{
	(void)argc, (void)argv;
	const char *dir = argc > 2 ? argv[2] : ".";
	char path[600];
	snprintf(path, sizeof path, "%s/bin.dat", dir);
	FILE *f = fopen(path, "wb");
	if (f == NULL) { printf("cannot write %s\n", path); return 1; }
	fputc(0, f); fputc(1, f); fputc(0x80, f); fputc(0xFF, f);
	fclose(f);
	Embed_root = dir;
	As3Bytes *b = NativeFile_readBytes("bin.dat");
	remove(path);
	if (b == NULL || b->length != 4 || As3Bytes_get(b, 0) != 0 || As3Bytes_get(b, 1) != 1 || As3Bytes_get(b, 2) != 0x80 || As3Bytes_get(b, 3) != 0xFF) { printf("the binary file was not read whole\n"); return 1; }
	printf("ok\n");
	return 0;
	return 3; /* not ended above: as before the split, as an unknown name */
}

/* @statics_again (2026-12-10, the language chosen on the lower screen starts the game again in the same program):
   as3rt.c as3_statics_restore puts every static back as it was kept, the classes' "initialised" guards too, so a
   class's static initialiser runs again at its next use (cases/StaticsB: runs counts its runs) */
static int check_statics_again(int argc, char **argv)
{
	(void)argc, (void)argv;
	if (!as3_statics_keep()) { printf("the statics were not kept\n"); return 1; }
	T_Statics_run();
	int32_t first = StaticsB_runs;
	StaticsB_b = 7;
	if (!as3_statics_restore()) { printf("the statics were not put back\n"); return 1; }
	if (StaticsB_inited || StaticsB_runs != 0) { printf("not as before the first line: inited %d, runs %d\n", (int)StaticsB_inited, (int)StaticsB_runs); return 1; }
	T_Statics_run();
	if (StaticsB_runs != first || StaticsB_b != 40) { printf("the second start differs: runs %d (first %d), b %d\n", (int)StaticsB_runs, (int)first, (int)StaticsB_b); return 1; }
	printf("ok\n");
	return 0;
}

/* @bytes_string: String(byteArray) is ba.toString() (no UTF-8 byte order mark) and stays as it was: bytes.c
   As3Bytes_text gave the array's own block, and a later writeByte / ba[i] = / length = changed the String */
static int check_bytes_string(int argc, char **argv)
{
	(void)argc, (void)argv;
	As3Bytes *b = As3Bytes_new();
	As3Bytes_writeUTFBytes(b, "hello");
	const char *s = as3_obj_str(b);
	b->position = 0;
	As3Bytes_writeUTFBytes(b, "J");
	if (strcmp(s, "hello") != 0) { printf("a write changed the String: %s\n", s); return 1; }
	As3Bytes_set(b, 1, 'u');
	if (strcmp(s, "hello") != 0) { printf("ba[1] = changed the String: %s\n", s); return 1; }
	As3Bytes_set_length(b, 2);
	if (strcmp(s, "hello") != 0) { printf("length = 2 changed the String: %s\n", s); return 1; }
	As3Bytes_clear(b);
	if (strcmp(s, "hello") != 0) { printf("clear() changed the String: %s\n", s); return 1; }
	if (strcmp(as3_obj_str(b), "") != 0) { printf("the cleared array is not empty\n"); return 1; }
	As3Bytes *c = As3Bytes_new();
	static const unsigned char bom[] = {0xEF, 0xBB, 0xBF, 'a', 'b'};
	for (unsigned i = 0; i < sizeof bom; i++) As3Bytes_writeByte(c, bom[i]);
	const char *t = as3_obj_str(c);
	if (strcmp(t, "ab") != 0 || strcmp(t, As3Bytes_toString(c)) != 0) { printf("String(ba) is not ba.toString(): %s\n", t); return 1; }
	As3Bytes_writeByte(c, 'c');
	if (strcmp(t, "ab") != 0 || strcmp(as3_obj_str(c), "abc") != 0) { printf("after a write: %s, %s\n", t, as3_obj_str(c)); return 1; }
	printf("ok\n");
	return 0;
}

/* @xml_text: as3xml.c: character references (&#65; &#x41;) are read as the character; they stayed in the text */
static int check_xml_text(int argc, char **argv)
{
	(void)argc, (void)argv;
	As3Xml *x = Xml_parse("<a v=\"&#65;&#x42;&amp;&#0;&#xZ;\">hi &#169; &#x1F600;</a>");
	if (strcmp(Xml_attr(x, "v"), "AB&&#0;&#xZ;") != 0) { printf("attribute: %s\n", Xml_attr(x, "v")); return 1; }
	if (strcmp(Xml_toString(x), "hi \xC2\xA9 \xF0\x9F\x98\x80") != 0) { printf("text: [%s]\n", Xml_toString(x)); return 1; }
	printf("ok\n");
	return 0;
}

/* @tofixed_zero: as3rt.c as3_num_toFixed: (-0).toFixed(2) is "0.00", as Flash; printf wrote "-0.00" */
static int check_tofixed_zero(int argc, char **argv)
{
	(void)argc, (void)argv;
	if (strcmp(as3_num_toFixed(-0.0, 2), "0.00") != 0) { printf("(-0).toFixed(2): %s\n", as3_num_toFixed(-0.0, 2)); return 1; }
	if (strcmp(as3_num_toFixed(-0.001, 2), "-0.00") != 0) { printf("(-0.001).toFixed(2): %s\n", as3_num_toFixed(-0.001, 2)); return 1; }
	printf("ok\n");
	return 0;
}

/* @list_widen_room: as3rt.c list_widen, list_widen_num: a long list of compact items that gets one that does not fit
   (a text after whole numbers, 0.1 after exact floats) was made again with room for exactly the items it had, and the
   push that asked for it wrote the new one past the end of the block (review of 2026-12-21) */
static int check_list_widen_room(int argc, char **argv)
{
	(void)argc, (void)argv;
	for (int kind = 0; kind < 5; kind++) {
		As3List *l = kind == 0 || kind == 4 ? List_new() : kind == 1 ? List_newNums() : kind == 2 ? List_newInts() : List_newUints();
		for (int i = 0; i < 1500; i++) {
			List_push(l, any_num(i));
		}
		if (l->capacity <= l->length + 16) { printf("kind %d: no room to lose, the check says nothing\n", kind); return 1; }
		List_push(l, kind == 4 ? any_str("x") : any_num(0.1));
		if (l->length != 1501 || l->capacity < l->length) {
			printf("kind %d: %u items in a block for %u\n", kind, (unsigned)l->length, (unsigned)l->capacity);
			return 1;
		}
		Any last = List_get(l, 1500);
		if (any_to_num(List_get(l, 1499)) != 1499 || (kind == 4 ? last.tag != ANY_T_STR : any_to_num(last) != 0.1)) { printf("kind %d: wrong items\n", kind); return 1; }
	}
	printf("ok\n");
	return 0;
}

/* @font_fine: text.c: format 3 keeps the 256ths of a pixel of a letter's width, and a text's width is the sum of the exact
   ones, rounded once ("Lvl.MAX" was 4 of 45 pixels too wide and broke into two lines: GROW CUBE) */
static int check_font_fine(int argc, char **argv)
{
	extern const char *TextField_fontRoot;
	const char *before = TextField_fontRoot;
	const char *dir = argc > 2 ? argv[2] : ".";
	char path[600];
	snprintf(path, sizeof path, "%s/a_fine_font_8.font", dir);
	FILE *f = fopen(path, "wb");
	if (f == NULL) { printf("cannot write %s\n", path); return 1; }
	uint32_t header[6] = {0x544E4F46, 3, 5, 2, 9, 1}, code = 'A';
	fwrite(header, sizeof header, 1, f);
	static const unsigned char glyph[7] = {6, 102, 1, 1, 0, 0xFB, 0xFF}; /* 6.4 wide, one full pixel on the first row */
	fwrite(&code, sizeof code, 1, f);
	fwrite(glyph, sizeof glyph, 1, f);
	fclose(f);
	TextField_fontRoot = dir;
	int32_t one = TextRender_advanceText("a_fine_font", 8, "A"), five = TextRender_advanceText("a_fine_font", 8, "AAAAA");
	int32_t ascent = TextRender_ascent("a_fine_font", 8);
	remove(path);
	TextField_fontRoot = before;
	if (one != 6 || five != 32 || ascent != 5) { printf("one %d (6), five %d (32), ascent %d (5)\n", one, five, ascent); return 1; }
	printf("ok\n");
	return 0;
}

/* @font_small: text.c: size 4 of a font whose smallest file is 8 is half of it: its widths and its glyphs. It was size 8 itself:
   the pages of How to Raise a Dragon (size 4 on a sprite of scale 2) ran out of the screen (2026-12-23) */
static int check_font_small(int argc, char **argv)
{
	extern const char *TextField_fontRoot;
	const char *before = TextField_fontRoot;
	const char *dir = argc > 2 ? argv[2] : ".";
	char path[600];
	snprintf(path, sizeof path, "%s/a_small_font_8.font", dir);
	FILE *f = fopen(path, "wb");
	if (f == NULL) { printf("cannot write %s\n", path); return 1; }
	uint32_t header[6] = {0x544E4F46, 2, 6, 2, 11, 1}, code = 'A';
	fwrite(header, sizeof header, 1, f);
	static const unsigned char glyph[4 + 1 + 4] = {6, 4, 2, 0, 0xFE, 0xFF, 0, 0xFF, 0}; /* 6 wide; 4x2 pixels above the baseline, every other one full */
	fwrite(&code, sizeof code, 1, f);
	fwrite(glyph, 5, 1, f);
	static const unsigned char pixels[8] = {0xFF, 0, 0xFF, 0, 0xFF, 0, 0xFF, 0};
	fwrite(pixels, sizeof pixels, 1, f);
	fclose(f);
	TextField_fontRoot = dir;
	int32_t wide = TextRender_advanceText("a_small_font", 4, "AAAA");
	double high = (double)TextRender_lineHeight("a_small_font", 4);
	int32_t ascent = TextRender_ascent("a_small_font", 4), same = TextRender_advanceText("a_small_font", 8, "AAAA"), near = TextRender_advanceText("a_small_font", 9, "AAAA");
	/* on a sprite of scale 2 its pixels are the file's own */
	BitmapData *b = BitmapData_new(16, 16, true, 0);
	TextRender_drawText(b, "a_small_font", 4, "AA", 0, 0, 0xFF0000, 2, 0, 0, 2, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0);
	/* turned text: turned and scaled, each pixel of the target shows the glyph's pixel under its centre */
	BitmapData *plain = BitmapData_new(16, 16, true, 0);
	TextRender_drawText(plain, "a_small_font", 8, "A", 0, 0, 0xFF0000, 1, 0, 0, 1, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0);
	int turnedBad = 0, turnedSeen = 0;
	for (int k = 0; k < 40; k++) {
		const double turn = 0.13 + k * 0.41, size = 0.73 + k % 7 * 0.81, A = cos(turn) * size, B = sin(turn) * size, C = -sin(turn) * size * 1.17, D = cos(turn) * size * 1.17;
		BitmapData *t = BitmapData_new(60, 60, true, 0);
		TextRender_drawText(t, "a_small_font", 8, "A", 0, 0, 0xFF0000, A, B, C, D, 30.21, 29.37, 1, 1, 1, 1, 0, 0, 0, 0);
		for (int y = 0; y < 60; y++) {
			for (int x = 0; x < 60; x++) {
				const double ox = x + 0.5 - 30.21, oy = y + 0.5 - 29.37, det = A * D - B * C;
				const int gx = (int)floor((D * ox - C * oy) / det), gy = (int)floor((A * oy - B * ox) / det);
				const uint32_t want = gx >= 0 && gy >= 0 && gx < 16 && gy < 16 ? BitmapData_getPixel32(plain, gx, gy) : 0;
				turnedBad += BitmapData_getPixel32(t, x, y) != want;
				turnedSeen += want != 0;
			}
		}
	}
	if (turnedBad != 0 || turnedSeen < 200) {
		printf("turned text: %d pixels wrong, %d shown\n", turnedBad, turnedSeen);
		return 1;
	}
	remove(path);
	TextField_fontRoot = before;
	char row[17] = {0};
	for (int x = 0; x < 16; x++) row[x] = BitmapData_getPixel32(b, x, 5) != 0 ? '#' : '.';
	int rows = 0;
	for (int y = 0; y < 16; y++) rows += BitmapData_getPixel32(b, 0, y) != 0;
	if (wide != 12 || high != 5.5 || ascent != 3 || same != 24 || near != 24 || strcmp(row, "#.#...#.#.......") != 0 || rows != 2) {
		printf("wide %d (12), high %g (5.5), ascent %d (3), size 8 %d (24), size 9 %d (24), row %s, %d rows (2)\n", wide, high, ascent, same, near, row, rows);
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @font_pixels: text.c: a glyph's pixels keep no block alive, whatever address they look like. The collector read them as pointers:
   with the 70 font files of Hack Slash Crawl dead pictures stayed in memory until it ran out (Azahar, 64 MB, 2026-12-23) */
static bool fontBlockDied;
static void font_block_died(void *p)
{
	(void)p;
	fontBlockDied = true;
}
static TEST_NOINLINE bool font_with_address(const char *path)
{
	FILE *f = fopen(path, "wb");
	if (f == NULL) {
		return false;
	}
	void *block = as3_gc_alloc(100000, AS3_GC_ATOMIC);
	uintptr_t row[8];
	for (int i = 0; i < 8; i++) {
		row[i] = (uintptr_t)block;
	}
	as3_gc_set_finalizer(block, font_block_died);
	uint32_t header[6] = {0x544E4F46, 2, 6, 2, 11, 1}, code = 'A';
	const unsigned char glyph[5] = {6, (unsigned char)sizeof(uintptr_t), 8, 0, 0xFE};
	fwrite(header, sizeof header, 1, f);
	fwrite(&code, sizeof code, 1, f);
	fwrite(glyph, sizeof glyph, 1, f);
	fwrite(row, sizeof row, 1, f);
	fclose(f);
	memset(row, 0, sizeof row);
	return TextRender_advanceText("a_pixel_font", 8, "A") == 6;
}
static TEST_NOINLINE void font_scrub(void)
{
	volatile char room[8192];
	for (size_t i = 0; i < sizeof room; i++) {
		room[i] = 0;
	}
}
static int check_font_pixels(int argc, char **argv)
{
	extern const char *TextField_fontRoot;
	const char *before = TextField_fontRoot;
	const char *dir = argc > 2 ? argv[2] : ".";
	char path[600];
	snprintf(path, sizeof path, "%s/a_pixel_font_8.font", dir);
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	as3_gc_enabled = true;
	TextField_fontRoot = dir;
	bool read = font_with_address(path);
	remove(path);
	TextField_fontRoot = before;
	font_scrub();
	as3_gc_collect();
	for (int i = 0; i < 40; i++) {
		as3_gc_safe_point();
	}
	if (!read || !fontBlockDied) {
		printf(read ? "a glyph's pixels keep a block alive\n" : "the font was not read\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @font_long_name: text.c: a font whose name is 32 characters or more is found again (Font.name was a [32] copy,
   compared with the whole name: never found, its file read again at every use) */
static int check_font_long_name(int argc, char **argv)
{
	(void)argc, (void)argv;
	extern const char *TextField_fontRoot;
	const char *before = TextField_fontRoot;
	const char *dir = argc > 2 ? argv[2] : "."; /* the test build's folder (run_tests.py FILES), as @file_bytes */
	static const char name[] = "a_font_with_a_name_longer_than_thirty_two";
	char path[600];
	snprintf(path, sizeof path, "%s/%s_8.font", dir, name);
	FILE *f = fopen(path, "wb");
	if (f == NULL) { printf("cannot write %s\n", path); return 1; }
	int32_t header[3] = {5, 2, 9}; /* format 1: ascent, descent, line height, then 95 empty glyphs */
	fwrite(header, sizeof header, 1, f);
	static const unsigned char glyph[5] = {4, 0, 0, 0, 0};
	for (int i = 0; i < 95; i++) fwrite(glyph, sizeof glyph, 1, f);
	fclose(f);
	TextField_fontRoot = dir;
	int32_t first = TextRender_ascent(name, 8);
	remove(path); /* read once: from now on only the loaded font can answer */
	(void)TextRender_ascent("system", 8); /* another font asked in between */
	int32_t again = TextRender_ascent(name, 8);
	TextField_fontRoot = before;
	if (first != 5 || again != 5) { printf("ascent %d, then %d (not 5: the font was not found again)\n", first, again); return 1; }
	printf("ok\n");
	return 0;
}

/* @wait_loop: a loop that only asks for the time ends after a few questions and says how long it waited (as3rt.c as3_getTimerPolled); a
   program that does something between two questions gets the time of its frame; time never goes back */
static int check_wait_loop(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int32_t saved = As3_fixedClockMs;
	int bad = 0;
	uint32_t steps = 5;
	int32_t old = 1000, clock = 1000;
	(void)as3_waitedTake();
	for (int frame = 0; frame < 50; frame++) {
		As3_fixedClockMs = clock += 20;
		int asked = 1;
		int32_t now = as3_getTimerPolled(steps += 500);
		while (now - old < 31) {
			const int32_t next = as3_getTimerPolled(steps += 19);
			bad += next < now;
			now = next, asked++;
		}
		old = as3_getTimerPolled(steps += 12);
		const int32_t waited = as3_waitedTake();
		if (old != now || as3_getTimer() != now || waited != now - clock || asked > 100) {
			if (bad++ < 5) { printf("frame %d: ended at %d, then %d, waited %d, asked %d times\n", frame, now, old, waited, asked); }
		}
		clock += waited;
	}
	if (clock < 1000 + 50 * 31 || clock > 1000 + 50 * 33 + 20) { bad++; printf("50 frames took %d ms\n", clock - 1000); }
	As3_fixedClockMs = clock += 20;
	for (int i = 0; i < 200; i++) { bad += as3_getTimerPolled(steps += 100) != clock; }
	bad += as3_waitedTake() != 0;
	As3_fixedClockMs = saved;
	printf("wrong: %d\n%s\n", bad, bad != 0 ? "wrong" : "ok");
	return bad != 0;
}
