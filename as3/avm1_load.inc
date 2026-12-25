/* A SWF loaded by an AS2 game (included by avm1.c): loadMovie, unloadMovie, loadMovieNum(url, 0) and MovieClipLoader.loadClip put
   another movie's timeline into a clip that is there. ADAPTATION: a console has no network and reads no SWF while it runs, so the
   SWFs a game can load are translated with it (port.json "translated": {"movies"}, Avm1Load); any other address fails, as offline.
   The order of a load is the one Shumway's test/swfs/avm1/moviecliploader records: onLoadStart, onLoadComplete, the actions of the
   loaded frame 1, onLoadInit. */

/* what the ids and names of one SWF mean: its own fields of Avm1 */
static void set_store(Avm1Set *to, const Avm1 *vm)
{
	to->movie = vm->movie;
	to->movieCount = vm->movieCount;
	to->symbols = vm->symbols;
	to->symbolCount = vm->symbolCount;
	to->buttons = vm->buttons;
	to->buttonCount = vm->buttonCount;
	to->textVars = vm->textVars;
	to->textVarCount = vm->textVarCount;
	to->movieBytes = vm->movieBytes;
	to->librarySize = vm->librarySize;
	AS3_STORE_WB(const Avm1ClipData **, to->library, vm->library);
	AS3_STORE_WB(As3Dict *, to->classes, vm->classes);
	to->initDone = vm->initDone;
}

static void set_use(Avm1 *vm, const Avm1Set *from)
{
	vm->movie = from->movie;
	vm->movieCount = from->movieCount;
	vm->symbols = from->symbols;
	vm->symbolCount = from->symbolCount;
	vm->buttons = from->buttons;
	vm->buttonCount = from->buttonCount;
	vm->textVars = from->textVars;
	vm->textVarCount = from->textVarCount;
	vm->movieBytes = from->movieBytes;
	vm->librarySize = from->librarySize;
	AS3_STORE_WB(const Avm1ClipData **, vm->library, from->library);
	AS3_STORE_WB(As3Dict *, vm->classes, from->classes);
	vm->initDone = from->initDone;
}

/* one load: loading the same SWF twice runs its DoInitActions twice */
struct Avm1Loaded {
	const Avm1Load *load;
	const char *url; /* the _url of its clips */
	Avm1Set set;
	uint8_t initDone[65536 / 8];
};

/* the SWF whose clips run now (NULL: the game's own) -> the one before, to go back to */
static Avm1Loaded *movie_enter(Avm1 *vm, Avm1Loaded *to)
{
	Avm1Loaded *before = vm->from;
	if (to != before) {
		set_store(before != NULL ? &before->set : &vm->own, vm);
		set_use(vm, to != NULL ? &to->set : &vm->own);
		AS3_STORE_WB(Avm1Loaded *, vm->from, to);
	}
	return before;
}

/* a clip made while a loaded SWF runs has that SWF's address */
static void clip_tell_url(const Avm1 *vm, Any clip)
{
	if (vm->from != NULL) {
		Dict_set(clip.u.p, any_str("_url"), any_str(vm->from->url));
	}
}

/* the picture of a character of the SWF that runs (SwfTimeline.MOVIE: movie * 65536 + its id) */
static Any picture_of(Avm1 *vm, int id)
{
	return vm->picture((vm->from != NULL ? vm->from->load->number << 16 : 0) + id);
}

/* the platform's name for a sound: one of a loaded SWF is a file in its folder. name NULL: the character `id` */
static int sound_of(Avm1 *vm, const char *name, int id)
{
	char number[24];
	if (vm->from == NULL) {
		if (name == NULL) {
			fmt_prefix_int(number, sizeof number, "sound", id);
			name = number;
		}
		return vm->sound->load(name);
	}
	for (int i = 0; name != NULL && i < vm->symbolCount; i++) {
		if (strcmp(vm->symbols[i].name, name) == 0) {
			id = vm->symbols[i].id;
			name = NULL;
		}
	}
	bool stream = name != NULL && strncmp(name, "stream_", 7) == 0; /* (a timeline's own: stream_<its id>) */
	if (name != NULL && !stream) {
		return -1;
	}
	fmt_prefix_int(number, sizeof number, stream ? "soundstream_" : "sound", stream ? atoi(name + 7) : id);
	return vm->sound->load(as3_str_add_any(vm->from->load->folder, any_str(number)));
}

static Avm1Loaded *loaded_new(Avm1 *vm, const Avm1Load *load)
{
	Avm1Loaded *l = as3_alloc(sizeof *l);
	memset(l, 0, sizeof *l);
	l->load = load;
	const char *slash = vm->url != NULL ? strrchr(vm->url, '/') : NULL;
	AS3_STORE_WB(const char *, l->url, slash == NULL || strstr(load->url, "://") != NULL ? load->url
		: as3_str_add_any(as3_str_substr(vm->url, 0, (int32_t)(slash + 1 - vm->url)), any_str(load->url)));
	l->set.movie = load->clips;
	l->set.movieCount = load->clipCount;
	l->set.symbols = load->symbols;
	l->set.symbolCount = load->symbolCount;
	l->set.buttons = load->buttons;
	l->set.buttonCount = load->buttonCount;
	l->set.textVars = load->textVars;
	l->set.textVarCount = load->textVarCount;
	l->set.movieBytes = load->bytes;
	l->set.initDone = l->initDone;
	AS3_STORE_WB(const Avm1ClipData **, l->set.library, library_of(load->clips, load->clipCount, &l->set.librarySize));
	return l;
}

/* an address without "./" and without the folder of the game's own address (loadMovie("a.swf") asks for the file beside it) */
static const char *address_of(const Avm1 *vm, const char *url)
{
	const char *slash = vm->url != NULL ? strrchr(vm->url, '/') : NULL;
	if (slash != NULL && strncmp(url, vm->url, (size_t)(slash + 1 - vm->url)) == 0) {
		url += slash + 1 - vm->url;
	}
	while (url[0] == '.' && url[1] == '/') {
		url += 2;
	}
	return url;
}

/* the load of an address, or -1. What follows a '?' or '#' does not count: games add a number so that a browser does not take
   its cached copy */
static int load_at(const Avm1 *vm, const char *url)
{
	if (url == NULL) {
		return -1;
	}
	url = address_of(vm, url);
	size_t n = strcspn(url, "?#");
	for (int i = 0; i < vm->loadCount; i++) {
		const char *has = address_of(vm, vm->loads[i]->url);
		if (strlen(has) == n && strncmp(has, url, n) == 0) {
			return i;
		}
	}
	return -1;
}

/* a clip becomes the one frame of nothing that Flash leaves after unloadMovie. Its place, name, depth, size and the events its
   parent placed on it stay; its children, drawing and members go */
static void clip_empty(Avm1 *vm, Any clip)
{
	call_handler(vm, clip, "onUnload");
	Avm1Timeline *t = timeline_of(clip);
	if (t != NULL && t->streamVoice >= 0 && vm->sound != NULL && vm->sound->stop != NULL) {
		vm->sound->stop(t->streamVoice);
	}
	As3Dict *d = clip.u.p;
	As3List *kids = Dict_gets(d, "@childlist").u.p;
	for (uint32_t i = kids != NULL ? kids->length : 0; i > 0; i--) {
		if (i <= kids->length) {
			remove_child(vm, List_get(kids, (int32_t)i - 1));
		}
	}
	clip_clear(vm, clip, 0, NULL);
	As3List *names = List_new();
	for (uint32_t i = 0; i < d->length; i++) {
		const char *key = d->keys[i];
		if (key != NULL && key[0] != '@' && key[0] != '_') { /* (_x, _name...: a member the game named _a stays too) */
			List_push(names, any_str(key));
		}
	}
	for (uint32_t i = 0; i < names->length; i++) {
		Dict_delete(d, LIST_AT(names, i).u.s);
	}
	Dict_set(d, any_str(PROTO), any_obj(vm->clipProto));
	Dict_delete(d, "_url");
	Dict_set(d, any_str("@data"), ANY_NULL); /* (duplicateMovieClip does not copy what was loaded) */
	Avm1Clip_setTimeline(clip, 1, NULL, NULL, NULL, NULL, NULL, 0);
	timeline_of(clip)->removedChildren = true;
}

static bool clip_lives(Any clip)
{
	return is_dict(clip) && timeline_of(clip) != NULL && Dict_gets(clip.u.p, "@alive").tag != ANY_T_UNDEF;
}

/* the SWF into the clip, its frame 1 run */
static void clip_fill(Avm1 *vm, Any clip, const Avm1Load *load)
{
	clip_empty(vm, clip);
	const Avm1ClipData *data = NULL;
	for (int i = 0; i < load->clipCount && data == NULL; i++) {
		data = load->clips[i].id == 0 ? &load->clips[i] : NULL;
	}
	if (data == NULL) {
		return;
	}
	clip_timeline_of(clip, data);
	Avm1Timeline *t = timeline_of(clip);
	t->removedChildren = true;
	Avm1Loaded *from = loaded_new(vm, load);
	AS3_STORE_WB(Avm1Loaded *, t->from, from);
	Dict_set(clip.u.p, any_str("_url"), any_str(from->url));
	obj_set(clip, "_visible", any_bool(true)); /* Flash does this; _x, _alpha, _xscale stay as they were (@avm1_loads) */
	Avm1Clip_gotoAndPlay(vm, clip, 1);
}

/* what a timer calls: (@load: the number of the load in vm->loads, or -1 to unload; the MovieClipLoader that asked, if one did) */
static Any clip_loadNow(Avm1 *vm, Any clip, int argc, const Any *args)
{
	int at = argc > 0 ? (int)any_to_num(args[0]) : -1;
	Any loader = argc > 1 ? args[1] : ANY_UNDEF;
	if (!clip_lives(clip)) {
		return ANY_UNDEF; /* it was removed meanwhile */
	}
	if (at < 0 || at >= vm->loadCount) {
		clip_empty(vm, clip);
		return ANY_UNDEF;
	}
	const Avm1Load *load = vm->loads[at];
	bool tells = loader.tag == ANY_T_OBJ;
	Any told[] = {clip, any_num(load->bytes), any_num(load->bytes)}, done[] = {clip, any_num(0)}; /* (0: no HTTP status) */
	if (tells) {
		loader_tell(vm, loader, "onLoadStart", 1, told);
		loader_tell(vm, loader, "onLoadProgress", 3, told);
		loader_tell(vm, loader, "onLoadComplete", 2, done);
		if (!clip_lives(clip)) {
			return ANY_UNDEF;
		}
	}
	clip_fill(vm, clip, load);
	if (tells) {
		loader_tell(vm, loader, "onLoadInit", 1, told);
	}
	return ANY_UNDEF;
}

/* a load is never done inside the call: the actions after it still see the old clip. It is there after the next frame */
static void load_later(Avm1 *vm, Any clip, int at, Any loader)
{
	Any later[] = {clip, any_str("@load"), any_num(1), any_num(at), loader};
	timer_add(vm, 5, later, true);
	Dict_set(LIST_AT(vm->timers, vm->timers->length - 1).u.p, any_str("at"), any_num(0));
}

/* a clip, its path, or a level: ADAPTATION: there is one level, _level0 */
static Any load_target(Avm1 *vm, Any target)
{
	if (target.tag == ANY_T_NUM) {
		target = target.u.n == 0 ? any_str("_level0") : ANY_UNDEF;
	}
	if (target.tag == ANY_T_STR && target.u.s != NULL) {
		target = target.u.s[0] ? var_get(vm, target.u.s) : ANY_UNDEF;
	}
	return clip_lives(target) ? target : ANY_UNDEF;
}

static void load_into(Avm1 *vm, Any clip, const char *url)
{
	int at = load_at(vm, url);
	if (at >= 0) {
		load_later(vm, clip, at, ANY_UNDEF);
	} else if (url == NULL || !url[0]) {
		load_later(vm, clip, -1, ANY_UNDEF); /* unloadMovie(target) is loadMovie("", target) */
	}
}

/* MovieClip.loadMovie(url), MovieClip.unloadMovie() */
static Any clip_loadMovie(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (clip_lives(thisArg) && argc > 0) {
		load_into(vm, thisArg, any_to_str(args[0]));
	}
	return ANY_UNDEF;
}

static Any clip_unloadMovie(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	if (clip_lives(thisArg)) {
		load_later(vm, thisArg, -1, ANY_UNDEF);
	}
	return ANY_UNDEF;
}

/* GetURL2: 0x80 loadVariables, 0x40 the target is a clip, else a window or a level */
void Avm1_getURL2(Avm1 *vm, Any url, Any target, int flags)
{
	const char *u = any_to_str(url);
	if ((flags & 0x80) != 0) {
		return;
	}
	const char *t = target.tag == ANY_T_STR ? target.u.s : NULL;
	if ((flags & 0x40) != 0 || (t != NULL && strncmp(t, "_level", 6) == 0)) {
		Any clip = load_target(vm, target);
		if (clip.tag == ANY_T_OBJ) {
			load_into(vm, clip, u);
		}
	} else if (u != NULL && strncmp(u, "FSCommand:", 10) == 0) {
		Avm1_getURL(vm, u, any_to_str(target));
	}
}

/* MovieClipLoader.loadClip(url, target), unloadClip(target), getProgress(target) */
static Any loader_loadClip(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	int at = argc > 1 ? load_at(vm, any_to_str(args[0])) : -1;
	Any clip = argc > 1 ? load_target(vm, args[1]) : ANY_UNDEF;
	if (at >= 0 && clip.tag == ANY_T_OBJ) {
		load_later(vm, clip, at, thisArg);
		return any_bool(true);
	}
	Any later[] = {thisArg, any_str("@fail"), any_num(100), argc > 1 ? args[1] : ANY_UNDEF};
	timer_add(vm, 4, later, true);
	return any_bool(true);
}

static Any loader_unloadClip(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	Any clip = argc > 0 ? load_target(vm, args[0]) : ANY_UNDEF;
	if (clip.tag == ANY_T_OBJ) {
		load_later(vm, clip, -1, ANY_UNDEF);
	}
	return any_bool(clip.tag == ANY_T_OBJ);
}

static Any loader_getProgress(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	Any clip = argc > 0 ? load_target(vm, args[0]) : ANY_UNDEF;
	Avm1Timeline *t = timeline_of(clip);
	if (t == NULL) {
		return ANY_UNDEF;
	}
	Any bytes = any_num(t->from != NULL ? t->from->load->bytes : 0), made;
	if (!Avm1_newObjectArgs(vm, "Object", 0, NULL, &made) || !is_dict(made)) {
		return ANY_UNDEF;
	}
	Dict_set(made.u.p, any_str("bytesLoaded"), bytes);
	Dict_set(made.u.p, any_str("bytesTotal"), bytes);
	return made;
}

void Avm1Movie_setLoads(Avm1 *vm, const Avm1Load *const *loads, int count)
{
	vm->loads = loads;
	vm->loadCount = count;
}
