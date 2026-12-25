/* AVM1's global functions and classes that talk to the world outside the movie (included by avm1.c): setInterval, escape,
   Key, Mouse, Stage, System, LoadVars, LocalConnection. ADAPTATION: a console has no network, so every load fails as it does in a browser that is
   offline: onData(undefined), then onLoad(false), some frames later; a file that came with the game (port/files) is read. */

/* ---- timers ---------------------------------------------------------------------------------- */

/* one timer: a dictionary in vm->timers. setInterval(function, ms, args...) or setInterval(object, "name", ms, args...) */
static Any timer_add(Avm1 *vm, int argc, const Any *args, bool once)
{
	if (argc < 2) {
		return ANY_UNDEF;
	}
	bool plain = is_function(args[0]);
	const char *name = plain ? NULL : any_to_str(args[1]);
	int first = plain ? 2 : 3;
	if (!plain && (args[0].tag != ANY_T_OBJ || name == NULL || argc < 3)) {
		return ANY_UNDEF;
	}
	Number ms = any_to_num(args[first - 1]);
	ms = ms >= 1 ? ms : 1;
	As3List *rest = List_new();
	for (int i = first; i < argc; i++) {
		List_push(rest, args[i]);
	}
	As3Dict *t = Dict_new();
	Dict_set(t, any_str("id"), any_num(++vm->timerId));
	Dict_set(t, any_str(plain ? "fn" : "on"), args[0]);
	if (!plain) {
		Dict_set(t, any_str("name"), any_str(name));
	}
	Dict_set(t, any_str("ms"), any_num(once ? 0 : ms));
	Dict_set(t, any_str("at"), any_num(as3_getTimer() + ms));
	Dict_set(t, any_str("args"), any_obj(rest));
	List_push(vm->timers, any_obj(t));
	return any_num(vm->timerId);
}

static Any global_setInterval(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	return timer_add(vm, argc, args, false);
}

static Any global_setTimeout(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	return timer_add(vm, argc, args, true);
}

static Any global_clearInterval(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	Number id = argc > 0 ? any_to_num(args[0]) : NAN;
	for (uint32_t i = 0; i < vm->timers->length; i++) {
		Any t = LIST_AT(vm->timers, i);
		if (is_dict(t) && any_to_num(Dict_gets(t.u.p, "id")) == id) {
			List_set(vm->timers, (int32_t)i, ANY_NULL); /* (run_timers takes the empty places out) */
		}
	}
	return ANY_UNDEF;
}

/* those that are due, once each: Flash runs them between frames, however many times they are late */
static void run_timers(Avm1 *vm)
{
	uint32_t n = vm->timers->length, kept = 0;
	if (n == 0) {
		return;
	}
	Number now = as3_getTimer();
	for (uint32_t i = 0; i < n; i++) {
		Any t = LIST_AT(vm->timers, i);
		if (!is_dict(t) || any_to_num(Dict_gets(t.u.p, "at")) > now) {
			continue;
		}
		Number ms = any_to_num(Dict_gets(t.u.p, "ms"));
		if (ms > 0) {
			Dict_set(t.u.p, any_str("at"), any_num(now + ms));
		} else {
			List_set(vm->timers, (int32_t)i, ANY_NULL);
		}
		Any on = Dict_gets(t.u.p, "on"), fn = Dict_gets(t.u.p, "fn"), out;
		if (on.tag == ANY_T_OBJ) {
			fn = obj_get(on, any_to_str(Dict_gets(t.u.p, "name")));
		}
		if (!is_function(fn)) {
			continue;
		}
		Any args[8];
		As3List *rest = Dict_gets(t.u.p, "args").u.p;
		int argc = rest->length < 8 ? (int)rest->length : 8;
		for (int k = 0; k < argc; k++) {
			args[k] = LIST_AT(rest, (uint32_t)k);
		}
		vm->steps = 0;
		Avm1 *savedVm = activeVm;
		activeVm = vm;
		call_value(vm, fn, on, argc, args, &out);
		activeVm = savedVm;
	}
	for (uint32_t i = 0; i < vm->timers->length; i++) { /* (with those a timer has added) */
		Any t = LIST_AT(vm->timers, i);
		if (is_dict(t)) {
			List_set(vm->timers, (int32_t)kept++, t);
		}
	}
	List_setLength(vm->timers, kept, ANY_UNDEF);
}

/* ---- escape ---------------------------------------------------------------------------------- */

/* AS2 escape: every byte (UTF-8) but letters and digits is %XX */
static const char *escaped(const char *s)
{
	static const char HEX[] = "0123456789ABCDEF";
	size_t n = strlen(s), o = 0;
	char *out = as3_alloc_atomic(n * 3 + 1);
	for (size_t i = 0; i < n; i++) {
		unsigned char c = (unsigned char)s[i];
		if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
			out[o++] = (char)c;
		} else {
			out[o++] = '%';
			out[o++] = HEX[c >> 4];
			out[o++] = HEX[c & 15];
		}
	}
	out[o] = 0;
	return out;
}

static int hex_of(char c)
{
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	c |= 32;
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* n bytes of s with %XX as bytes and + as a space */
static const char *unescaped(const char *s, size_t n)
{
	char *out = as3_alloc_atomic(n + 1);
	size_t o = 0;
	for (size_t i = 0; i < n; i++) {
		if (s[i] == '%' && i + 2 < n && hex_of(s[i + 1]) >= 0 && hex_of(s[i + 2]) >= 0) {
			char c = (char)(hex_of(s[i + 1]) << 4 | hex_of(s[i + 2]));
			if (c != 0) {
				out[o++] = c;
			}
			i += 2;
		} else {
			out[o++] = s[i] == '+' ? ' ' : s[i];
		}
	}
	out[o] = 0;
	return out;
}

static Any global_escape(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return argc > 0 ? any_str(escaped(any_String(args[0]))) : ANY_UNDEF;
}

static Any global_unescape(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	if (argc < 1) {
		return ANY_UNDEF;
	}
	const char *s = any_String(args[0]);
	return any_str(unescaped(s, strlen(s)));
}

static Any global_parseFloat(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return any_num(argc > 0 ? as3_parseFloat(any_String(args[0])) : NAN);
}

static Any global_isFinite(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return any_bool(argc > 0 && isfinite(any_to_num(args[0])));
}

/* ---- LoadVars -------------------------------------------------------------------------------- */

static Any host_nothing(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg, (void)argc, (void)args;
	return ANY_UNDEF;
}

/* "a=1&b=two" into the object's members (Bloons reads its levels so) */
static Any loadvars_decode(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	const char *s = argc > 0 && thisArg.tag == ANY_T_OBJ ? any_to_str(args[0]) : NULL;
	while (s != NULL && *s != 0) {
		const char *end = strchr(s, '&');
		size_t n = end != NULL ? (size_t)(end - s) : strlen(s);
		const char *eq = memchr(s, '=', n);
		size_t name = eq != NULL ? (size_t)(eq - s) : n;
		if (name > 0) {
			obj_set(thisArg, unescaped(s, name), any_str(eq != NULL ? unescaped(eq + 1, n - name - 1) : ""));
		}
		s = end != NULL ? end + 1 : NULL;
	}
	return ANY_UNDEF;
}

static Any loadvars_toString(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	const char *out = "";
	As3Dict *d = is_dict(thisArg) ? thisArg.u.p : NULL;
	for (uint32_t i = 0; d != NULL && i < d->length; i++) {
		const char *key = d->keys[i];
		if (key == NULL || key[0] == '@' || strcmp(key, PROTO) == 0) {
			continue;
		}
		Any v = Dict_gets(d, key);
		if (v.tag == ANY_T_UNDEF || is_function(v)) {
			continue;
		}
		out = as3_str_add_any(out, any_str(out[0] != 0 ? "&" : ""));
		out = as3_str_add_any(as3_str_add_any(out, any_str(escaped(key))), any_str("="));
		out = as3_str_add_any(out, any_str(escaped(any_String(v))));
	}
	return any_str(out);
}

/* what came: undefined, nothing. A movie may have its own onData in the object's place of this one */
static Any host_onData(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Any ok = any_bool(argc > 0 && args[0].tag == ANY_T_STR), out;
	if (thisArg.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	if (ok.u.b) {
		loadvars_decode(vm, thisArg, argc, args);
	}
	obj_set(thisArg, "loaded", ok);
	Any fn = obj_get(thisArg, "onLoad");
	if (is_function(fn)) {
		call_value(vm, fn, thisArg, 1, &ok, &out);
	}
	return ANY_UNDEF;
}

static Any host_load_fails(Avm1 *vm, Any target)
{
	if (target.tag == ANY_T_OBJ) {
		obj_set(target, "loaded", any_bool(false));
		Any later[] = {target, any_str("onData"), any_num(100), ANY_UNDEF};
		timer_add(vm, 4, later, true);
	}
	return any_bool(target.tag == ANY_T_OBJ);
}

/* XML.load, LoadVars.load */
static Any host_load(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Any url = any_str(argc > 0 ? any_String(args[0]) : ""), text = flash_call("gameText", 1, &url);
	if (text.tag != ANY_T_STR || text.u.s == NULL || !is_dict(thisArg)) {
		return host_load_fails(vm, thisArg);
	}
	obj_set(thisArg, "loaded", any_bool(false));
	Dict_set(thisArg.u.p, any_str("@bytes"), any_num((Number)strlen(text.u.s)));
	Any later[] = {thisArg, any_str("onData"), any_num(100), text};
	timer_add(vm, 4, later, true);
	return any_bool(true);
}

static Any host_bytes(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@bytes") : ANY_UNDEF;
}

static Any host_sendAndLoad(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	return host_load_fails(vm, argc > 1 ? args[1] : ANY_UNDEF);
}

static Any host_false(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg, (void)argc, (void)args;
	return any_bool(false);
}

/* ---- Key, Mouse, Stage: who listens ------------------------------------------------------------ */

static As3List *listeners_of(Any of, bool make)
{
	Any list = is_dict(of) ? Dict_gets(of.u.p, "@listeners") : ANY_UNDEF;
	if (list.tag != ANY_T_OBJ && make && is_dict(of)) {
		list = any_obj(List_new());
		Dict_set(of.u.p, any_str("@listeners"), list);
	}
	return list.tag == ANY_T_OBJ ? list.u.p : NULL;
}

static Any host_removeListener(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	As3List *old = listeners_of(thisArg, false);
	if (old == NULL || argc < 1) {
		return any_bool(false);
	}
	As3List *left = List_new(); /* (a new one: a listener may take itself out while they are told) */
	for (uint32_t i = 0; i < old->length; i++) {
		Any one = LIST_AT(old, i);
		if (!any_strict_eq(one, args[0])) {
			List_push(left, one);
		}
	}
	Dict_set(thisArg.u.p, any_str("@listeners"), any_obj(left));
	return any_bool(left->length != old->length);
}

static Any host_addListener(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	host_removeListener(vm, thisArg, argc, args); /* (one that listens already comes last now) */
	As3List *list = listeners_of(thisArg, true);
	if (list != NULL && argc > 0 && args[0].tag == ANY_T_OBJ) {
		List_push(list, args[0]);
	}
	return any_bool(true);
}

static void host_tell(Avm1 *vm, const char *who, const char *handler)
{
	As3List *list = listeners_of(Dict_gets(vm->global, who), false);
	for (uint32_t i = 0; list != NULL && i < list->length; i++) {
		call_handler(vm, LIST_AT(list, i), handler);
	}
}

static Any key_getCode(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg, (void)argc, (void)args;
	return any_num(vm->lastKey);
}

static Any key_getAscii(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg, (void)argc, (void)args;
	return any_num(vm->lastChar);
}

static As3Dict *host_object(Avm1 *vm, As3Dict *in, const char *name)
{
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(PROTO), any_obj(vm->objectProto));
	Dict_set(in, any_str(name), any_obj(d));
	return d;
}

static void host_listened(As3Dict *d)
{
	Dict_set(d, any_str("addListener"), make_native("addListener", host_addListener));
	Dict_set(d, any_str("removeListener"), make_native("removeListener", host_removeListener));
}

void Avm1_setStage(Avm1 *vm, int width, int height)
{
	As3Dict *s = Dict_gets(vm->global, "Stage").u.p;
	Dict_set(s, any_str("width"), any_num(width));
	Dict_set(s, any_str("height"), any_num(height));
	As3Dict *c = Dict_gets(Dict_gets(vm->global, "System").u.p, "capabilities").u.p;
	Dict_set(c, any_str("screenResolutionX"), any_num(width));
	Dict_set(c, any_str("screenResolutionY"), any_num(height));
}

static void host_objects(Avm1 *vm)
{
	As3Dict *key = Dict_gets(vm->global, "Key").u.p, *mouse = Dict_gets(vm->global, "Mouse").u.p;
	host_listened(key);
	host_listened(mouse);
	Dict_set(key, any_str("getCode"), make_native("getCode", key_getCode));
	Dict_set(key, any_str("getAscii"), make_native("getAscii", key_getAscii));
	Dict_set(key, any_str("isToggled"), make_native("isToggled", host_false));
	static const struct { const char *name; int code; } codes[] = {{"BACKSPACE", 8}, {"TAB", 9}, {"CAPSLOCK", 20}, {"PGUP", 33},
		{"PGDN", 34}, {"END", 35}, {"HOME", 36}, {"INSERT", 45}, {"DELETEKEY", 46}};
	for (unsigned i = 0; i < sizeof codes / sizeof *codes; i++) {
		Dict_set(key, any_str(codes[i].name), any_num(codes[i].code));
	}
	vm->lastKey = vm->lastChar = 0;
	As3Dict *stage = host_object(vm, vm->global, "Stage");
	host_listened(stage);
	Dict_set(stage, any_str("scaleMode"), any_str("showAll"));
	Dict_set(stage, any_str("align"), any_str(""));
	Dict_set(stage, any_str("showMenu"), any_bool(true));
	As3Dict *system = host_object(vm, vm->global, "System"), *security = host_object(vm, system, "security");
	Dict_set(system, any_str("showSettings"), make_native("showSettings", host_nothing));
	Dict_set(system, any_str("setClipboard"), make_native("setClipboard", host_nothing));
	Dict_set(security, any_str("allowDomain"), make_native("allowDomain", host_nothing));
	Dict_set(security, any_str("allowInsecureDomain"), make_native("allowInsecureDomain", host_nothing));
	Dict_set(security, any_str("loadPolicyFile"), make_native("loadPolicyFile", host_nothing));
	Dict_set(security, any_str("sandboxType"), any_str("remote"));
	As3Dict *can = host_object(vm, system, "capabilities");
	Dict_set(can, any_str("version"), any_str("WIN 9,0,124,0"));
	Dict_set(can, any_str("playerType"), any_str("PlugIn"));
	Dict_set(can, any_str("os"), any_str("Windows XP"));
	Dict_set(can, any_str("language"), any_str("en"));
	Dict_set(can, any_str("hasAudio"), any_bool(true));
	Dict_set(can, any_str("hasMP3"), any_bool(true));
	Avm1_setStage(vm, 550, 400);
}

/* MovieClipLoader: the listeners hear how a load went (a movie that waits for the answer goes on) */
static void loader_tell(Avm1 *vm, Any loader, const char *event, int argc, const Any *told)
{
	Any out;
	As3List *list = listeners_of(loader, false);
	uint32_t n = list != NULL ? list->length : 0;
	for (uint32_t i = 0; i <= n; i++) { /* (itself first: a new MovieClipLoader listens to itself) */
		Any who = i == 0 ? loader : i - 1 < list->length ? LIST_AT(list, i - 1) : ANY_NULL;
		Any fn = who.tag == ANY_T_OBJ ? obj_get(who, event) : ANY_UNDEF;
		if (is_function(fn)) {
			call_value(vm, fn, who, argc, told, &out);
		}
	}
}

/* the address is not one of a SWF translated with the game (avm1_load.inc loader_loadClip) */
static Any loader_fail(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Any told[] = {argc > 0 ? args[0] : ANY_UNDEF, any_str("URLNotFound"), any_num(404)};
	loader_tell(vm, thisArg, "onLoadError", 3, told);
	return ANY_UNDEF;
}

static void host_class(Avm1 *vm, const char *name, As3Dict *proto)
{
	Any ctor = make_native(name, host_nothing);
	Dict_set(proto, any_str("constructor"), ctor);
	Dict_set(proto, any_str(PROTO), any_obj(vm->objectProto));
	dyn_set(ctor, "prototype", any_obj(proto));
	Dict_set(vm->global, any_str(name), ctor);
}

static void host_globals(Avm1 *vm)
{
	static const struct { const char *name; Avm1Native fn; } functions[] = {{"setInterval", global_setInterval}, {"setTimeout", global_setTimeout},
		{"clearInterval", global_clearInterval}, {"clearTimeout", global_clearInterval}, {"escape", global_escape},
		{"unescape", global_unescape}, {"parseFloat", global_parseFloat}, {"isFinite", global_isFinite},
		{"updateAfterEvent", host_nothing}};
	for (unsigned i = 0; i < sizeof functions / sizeof *functions; i++) {
		Dict_set(vm->global, any_str(functions[i].name), make_native(functions[i].name, functions[i].fn));
	}
	AS3_STORE_WB(As3List *, vm->timers, List_new());
	vm->timerId = 0;
	As3Dict *vars = Dict_new();
	Dict_set(vars, any_str("decode"), make_native("decode", loadvars_decode));
	Dict_set(vars, any_str("toString"), make_native("toString", loadvars_toString));
	Dict_set(vars, any_str("onData"), make_native("onData", host_onData));
	Dict_set(vars, any_str("load"), make_native("load", host_load));
	Dict_set(vars, any_str("getBytesLoaded"), make_native("getBytesLoaded", host_bytes));
	Dict_set(vars, any_str("getBytesTotal"), make_native("getBytesTotal", host_bytes));
	Dict_set(vars, any_str("sendAndLoad"), make_native("sendAndLoad", host_sendAndLoad));
	Dict_set(vars, any_str("send"), make_native("send", host_false));
	Dict_set(vars, any_str("addRequestHeader"), make_native("addRequestHeader", host_nothing));
	host_class(vm, "LoadVars", vars);
	As3Dict *loader = Dict_new();
	Dict_set(loader, any_str("loadClip"), make_native("loadClip", loader_loadClip));
	Dict_set(loader, any_str("unloadClip"), make_native("unloadClip", loader_unloadClip));
	Dict_set(loader, any_str("getProgress"), make_native("getProgress", loader_getProgress));
	Dict_set(loader, any_str("@fail"), make_native("@fail", loader_fail));
	Dict_set(loader, any_str("addListener"), make_native("addListener", host_addListener));
	Dict_set(loader, any_str("removeListener"), make_native("removeListener", host_removeListener));
	host_class(vm, "MovieClipLoader", loader);
	As3Dict *local = Dict_new(); /* two movies on one computer: here nobody listens */
	Dict_set(local, any_str("connect"), make_native("connect", host_false));
	Dict_set(local, any_str("send"), make_native("send", host_false));
	Dict_set(local, any_str("close"), make_native("close", host_nothing));
	Dict_set(local, any_str("domain"), make_native("domain", host_nothing));
	host_class(vm, "LocalConnection", local);
}
