/* @avm1_xml (2026-12-25): ActionScript 2's XML is a document with the root element in it (new XML("<a/>").firstChild is a). It was held
   as an E4X element, so firstChild was a level too deep, the text of <b>hi</b> was no node, blanks between tags vanished without
   ignoreWhite, nextSibling, previousSibling, nodeType, hasChildNodes, createTextNode, insertBefore and removeNode were missing, and
   load never told onLoad that it failed. 26 of 263 Hall of Fame movies use XML. */
static int xmlLoads;
static Any xmlLoadOk;
static Any xml_loaded(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	xmlLoads++;
	xmlLoadOk = argc > 0 ? args[0] : ANY_UNDEF;
	return any_str("mine");
}

static Any xget(Any of, const char *path) /* "firstChild.nodeName" */
{
	char name[64];
	while (*path != 0) {
		size_t n = strcspn(path, ".");
		memcpy(name, path, n);
		name[n] = 0;
		of = Avm1_loadMember(of, any_str(as3_strdup(name)));
		path += n + (path[n] == '.');
	}
	return of;
}

static Any xcall(Avm1 *vm, Any of, const char *name, int argc, Any a, Any b)
{
	Any args[] = {a, b}, out = ANY_UNDEF;
	Avm1_callMethodArgs(vm, of, name, argc, args, &out);
	return out;
}

static Any xnew(Avm1 *vm, const char *name, int argc, Any a, Any b) /* new name(a, b), by its action */
{
	uint32_t before = vm->stack->length;
	if (argc > 1) {
		List_push(vm->stack, b);
	}
	if (argc > 0) {
		List_push(vm->stack, a);
	}
	List_push(vm->stack, any_num(argc));
	List_push(vm->stack, any_str(name));
	static const unsigned char make[] = {0x40, 0};
	if (!Avm1_run(vm, make, sizeof make) || vm->stack->length != before + 1) {
		return ANY_UNDEF;
	}
	return List_pop(vm->stack);
}

static bool xis(Any got, const char *want) /* want NULL: null */
{
	return want == NULL ? got.tag == ANY_T_NULL : got.tag == ANY_T_STR && strcmp(got.u.s, want) == 0;
}

#define XML_CHECK(ok, ...) do { if (!(ok)) { printf(__VA_ARGS__); printf("\n"); return 1; } } while (0)

static int check_avm1_xml(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any u = ANY_UNDEF, root = Avm1Clip_new(vm, ANY_UNDEF, "root");
	vm->scope = root.u.p;
	vm->thisArg = root;
	static const char text[] = "<?xml version=\"1.0\"?><a id=\"1\"><b>hi &amp; bye</b><c/><d k='2'/></a>";
	Any x = xnew(vm, "XML", 1, any_str(text), u), a = xget(x, "firstChild");
	XML_CHECK(xis(xget(x, "nodeName"), NULL) && xis(xget(a, "nodeName"), "a"), "the document's first child is not the root");
	XML_CHECK(xget(x, "childNodes.length").u.n == 1 && xget(a, "childNodes.length").u.n == 3, "childNodes");
	XML_CHECK(xis(xget(a, "attributes.id"), "1") && xget(a, "attributes.none").tag == ANY_T_UNDEF, "attributes");
	XML_CHECK(xget(a, "parentNode").u.p == x.u.p, "the root's parent is not the XML itself");
	XML_CHECK(xget(a, "nodeType").u.n == 1 && xget(a, "firstChild.firstChild.nodeType").u.n == 3, "nodeType");
	XML_CHECK(xis(xget(a, "firstChild.firstChild.nodeValue"), "hi & bye") && xis(xget(a, "firstChild.nodeValue"), NULL), "a text is not a node");
	XML_CHECK(xis(xget(a, "firstChild.nextSibling.nodeName"), "c") && xis(xget(a, "lastChild.previousSibling.nodeName"), "c") &&
		xis(xget(a, "lastChild.nextSibling"), NULL), "siblings");
	XML_CHECK(xis(xget(x, "xmlDecl"), "<?xml version=\"1.0\"?>") && xget(x, "status").u.n == 0, "xmlDecl, status");
	XML_CHECK(any_to_bool(xcall(vm, a, "hasChildNodes", 0, u, u)) && any_to_bool(xcall(vm, x, "hasChildNodes", 0, u, u)) &&
		!any_to_bool(xcall(vm, xget(a, "lastChild"), "hasChildNodes", 0, u, u)), "hasChildNodes");
	XML_CHECK(xget(a, "nobody").tag == ANY_T_UNDEF, "a member that a node does not have");

	/* the way of compiled code (emit_avm1_body.py: these names are plain ones to it), twice for its hint */
	for (int i = 0; i < 2; i++) {
		static uint32_t h1, h2, h3, h4;
		Any first = Avm1_getMemberPlain(x, "firstChild", &h1), b = Avm1_getMemberPlain(first, "firstChild", &h2);
		XML_CHECK(xis(Avm1_getMemberPlain(first, "nodeName", &h3), "a") && xis(xget(Avm1_getMemberPlain(b, "nextSibling", &h4), "nodeName"), "c"),
			"compiled code reads a node");
		XML_CHECK(Avm1_getMemberPlain(first, "parentNode", &h4).u.p == x.u.p, "compiled code reads parentNode");
		Avm1_setMemberPlain(b, "nodeName", any_str(i == 0 ? "q" : "b"), &h3);
		XML_CHECK(xis(xget(b, "nodeName"), i == 0 ? "q" : "b"), "compiled code writes nodeName");
	}

	/* a tree made by hand */
	Any y = xnew(vm, "XML", 0, u, u), e = xcall(vm, y, "createElement", 1, any_str("e"), u);
	xcall(vm, y, "appendChild", 1, e, u);
	Avm1_storeMember(xget(e, "attributes"), any_str("n"), any_str("1<2"));
	Any t = xcall(vm, y, "createTextNode", 1, any_str("x>y"), u), f = xnew(vm, "XMLNode", 2, any_num(1), any_str("f"));
	xcall(vm, e, "appendChild", 1, t, u);
	xcall(vm, e, "insertBefore", 2, f, t);
	XML_CHECK(xis(any_str(any_String(xcall(vm, y, "toString", 0, u, u))), "<e n=\"1&lt;2\"><f />x&gt;y</e>"), "made: %s",
		any_String(xcall(vm, y, "toString", 0, u, u)));
	Any copy = xcall(vm, y, "cloneNode", 1, any_bool(true), u);
	Avm1_storeMember(f, any_str("nodeName"), any_str("g"));
	Avm1_storeMember(t, any_str("nodeValue"), any_str("z"));
	xcall(vm, f, "appendChild", 1, e, u); /* (into what is in it: nothing happens) */
	XML_CHECK(xis(xcall(vm, e, "toString", 0, u, u), "<e n=\"1&lt;2\"><g />z</e>"), "changed: %s", any_String(xcall(vm, e, "toString", 0, u, u)));
	xcall(vm, f, "removeNode", 0, u, u);
	XML_CHECK(xis(xcall(vm, e, "toString", 0, u, u), "<e n=\"1&lt;2\">z</e>") && xis(xget(f, "parentNode"), NULL), "removeNode");
	XML_CHECK(xis(xget(copy, "firstChild.firstChild.nodeName"), "f") && xget(copy, "firstChild.parentNode").u.p == copy.u.p, "cloneNode");
	XML_CHECK(xis(xget(xnew(vm, "XML", 1, e, u), "firstChild.nodeName"), "e"), "new XML(a node)");
	XML_CHECK(xis(xget(xnew(vm, "XML", 1, copy, u), "firstChild.nodeName"), "e"), "new XML(an XML)");

	/* white space, a text that is broken off, the same object read again */
	Any w = xnew(vm, "XML", 1, any_str("<a> <b/> </a>"), u);
	XML_CHECK(xget(w, "firstChild.childNodes.length").u.n == 3, "the blanks between tags are nodes without ignoreWhite");
	Avm1_storeMember(w, any_str("ignoreWhite"), any_bool(true));
	xcall(vm, w, "parseXML", 1, any_str("<a> <b/> </a>"), u);
	XML_CHECK(xget(w, "firstChild.childNodes.length").u.n == 1, "ignoreWhite");
	xcall(vm, w, "parseXML", 1, any_str("<a><b></a>"), u);
	XML_CHECK(xget(w, "status").u.n < 0 && xis(xget(w, "firstChild.nodeName"), "a"), "a broken text: status %g", xget(w, "status").u.n);

	/* a method and a handler of the movie's own; a load fails, as offline */
	Any mine = Avm1_nativeFunction("mine", xml_loaded);
	Avm1_storeMember(xget(Dict_gets(vm->global, "XML"), "prototype"), any_str("makeObj"), mine);
	XML_CHECK(xis(xcall(vm, y, "makeObj", 0, u, u), "mine"), "XML.prototype.makeObj");
	xmlLoads = 0;
	Avm1_storeMember(y, any_str("onLoad"), mine);
	XML_CHECK(any_to_bool(xcall(vm, y, "load", 1, any_str("http://x.invalid/a.xml"), u)), "load");
	xcall(vm, y, "onData", 1, u, u);
	XML_CHECK(xmlLoads == 1 && xmlLoadOk.tag == ANY_T_BOOL && !xmlLoadOk.u.b, "onLoad(false) did not come");
	xcall(vm, y, "onData", 1, any_str("<k/>"), u);
	XML_CHECK(xmlLoads == 2 && any_to_bool(xmlLoadOk) && xis(xget(y, "firstChild.nodeName"), "k") && any_to_bool(xget(y, "loaded")), "what came was not read");

	/* a file that came with the game (port/files) is read, by its name or by the address the game was published at; its mark of
	   UTF-8 is no text. Death in Sakkara has all its texts in _xml/master.xml */
	char path[600];
	snprintf(path, sizeof path, "%s/avm1_xml_check.xml", Embed_root);
	FILE *f1 = fopen(path, "wb");
	XML_CHECK(f1 != NULL, "no file %s", path);
	fputs("\xEF\xBB\xBF<m a=\"1\"/>", f1);
	fclose(f1);
	xmlLoads = 0;
	xcall(vm, y, "load", 1, any_str("avm1_xml_check.xml?nocache=5"), u);
	XML_CHECK(xmlLoads == 0 && !any_to_bool(xget(y, "loaded")), "a load ends at once");
	Dict_set(LIST_AT(vm->timers, vm->timers->length - 1).u.p, any_str("at"), any_num(0));
	Avm1Movie_advance(vm, root);
	remove(path);
	XML_CHECK(xmlLoads == 1 && any_to_bool(xmlLoadOk) && xis(xget(y, "firstChild.nodeName"), "m"), "the game's own file was not read (%d)", xmlLoads);
	XML_CHECK(any_to_num(xcall(vm, y, "getBytesLoaded", 0, u, u)) > 0, "getBytesLoaded");
	printf("ok\n");
	return 0;
}

/* @avm1_uncaught (2026-12-25): an error that no script catches ends that script, as in Flash; it ended the program. A Small Favor's
   Newgrounds code throws a text at frame 1; Death in Sakkara gave a text field null */
static int check_avm1_uncaught(int argc, char **argv)
{
	(void)argc, (void)argv;
	Avm1 *vm = Avm1_new();
	Any u = ANY_UNDEF, root = Avm1Clip_new(vm, ANY_UNDEF, "root");
	vm->scope = root.u.p;
	vm->thisArg = root;
	/* function f() { throw "x"; }  function g() { f(); }  function h() { after = "yes"; } */
	static const unsigned char code[] = {0x9B, 6, 0, 'f', 0, 0, 0, 7, 0, 0x96, 3, 0, 0, 'x', 0, 0x2A,
		0x9B, 6, 0, 'g', 0, 0, 0, 13, 0, 0x96, 8, 0, 7, 0, 0, 0, 0, 0, 'f', 0, 0x3D, 0x17,
		0x9B, 6, 0, 'h', 0, 0, 0, 16, 0, 0x96, 12, 0, 0, 'a', 'f', 't', 'e', 'r', 0, 0, 'y', 'e', 's', 0, 0x1D, 0};
	XML_CHECK(Avm1_run(vm, code, sizeof code), "the program did not run");
	uint32_t stack = vm->stack->length;
	xcall(vm, root, "g", 0, u, u);
	XML_CHECK(vm->depth == 0 && vm->stack->length == stack && vm->scope == root.u.p, "the player is not as it was before the error");
	xcall(vm, root, "h", 0, u, u);
	XML_CHECK(xis(xget(root, "after"), "yes"), "nothing runs after the error");
	/* a text field's text is what String() gives */
	Any made[] = {any_str("t"), any_num(1), any_num(0), any_num(0), any_num(90), any_num(20)}, out;
	Avm1_callMethodArgs(vm, root, "createTextField", 6, made, &out);
	Avm1_storeMember(xget(root, "t"), any_str("text"), ANY_NULL);
	XML_CHECK(xis(xget(root, "t.text"), "null"), "text = null: %s", any_String(xget(root, "t.text")));
	int version = Avm1_swfVersion;
	Avm1_swfVersion = 6;
	Avm1_storeMember(xget(root, "t"), any_str("text"), ANY_UNDEF);
	XML_CHECK(xis(xget(root, "t.text"), ""), "text = undefined in SWF 6");
	Avm1_swfVersion = 8;
	Avm1_storeMember(xget(root, "t"), any_str("text"), ANY_UNDEF);
	XML_CHECK(xis(xget(root, "t.text"), "undefined"), "text = undefined in SWF 8");
	Avm1_swfVersion = version;
	printf("ok\n");
	return 0;
}
#undef XML_CHECK
