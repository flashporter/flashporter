#include "avm1.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define AVM1_MAX_STEPS 1000000
#define AVM1_MAX_DEPTH 256

/* The keys that make an AVM1 object a function (a dict like every AVM1 object;
   the names are not AS2 ones, a game has no property of that name). */
#define FN_CODE "@avm1fn"
#define FN_LEN "@avm1len"
#define FN_SCOPE "@avm1scope"
#define FN_REGS "@avm1regs"
#define FN_PARAMS "@avm1params"
#define FN_FLAGS "@avm1flags"
#define FN_REGCOUNT "@avm1regcount"
#define FN_POOL "@avm1pool"
#define FN_NATIVE "@avm1native"
#define CLIP_TIMELINE "@avm1timeline"

typedef Any (*Avm1Native)(Avm1 *vm, Any thisArg, int argc, const Any *args);

/* a movie clip's timeline: its frames' action blocks (C arrays that stay) */
typedef struct Avm1Timeline {
	int count, current;
	bool playing;
	const int32_t *first;            /* frame f runs blocks first[f] .. first[f + 1] */
	const unsigned char *const *code;
	const uint32_t *length;
	const char *const *labels;
	const Avm1Place *places;
	int placeCount;
} Avm1Timeline;

/* the movie clip functions come after run_frame, which places children */
Any Avm1Clip_new(Avm1 *vm, Any parent, const char *name);
void Avm1Clip_setTimeline(Any clip, int frameCount, const int32_t *frameFirst,
	const unsigned char *const *code, const uint32_t *length, const char *const *labels,
	const Avm1Place *places, int placeCount);
void Avm1Clip_gotoAndPlay(Avm1 *vm, Any clip, int frame);
static bool run_block(Avm1 *vm, Any clip, const unsigned char *code, uint32_t length);
static void run_frame(Avm1 *vm, Any clip, Avm1Timeline *t);
#define PROTO "__proto__"
#define WITH "@avm1with"
#define DISPLAY "@display"

static bool is_dict(Any a)
{
	return a.tag == ANY_T_OBJ && ((const As3Object *)a.u.p)->klass == &As3Dict_class;
}

/* the AS2 display property's AS3 name, NULL when it is not one */
static const char *display_property(const char *name)
{
	static const char *const as2[] = {"_x", "_y", "_xscale", "_yscale", "_alpha", "_visible", "_rotation", "_width", "_height"};
	static const char *const as3[] = {"x", "y", "scaleX", "scaleY", "alpha", "visible", "rotation", "width", "height"};
	for (int i = 0; i < 9; i++) {
		if (strcmp(name, as2[i]) == 0) {
			return as3[i];
		}
	}
	return NULL;
}

/* AS2 counts these in percent (0..100), AS3 in 0..1 */
static bool display_percent(const char *name)
{
	return strcmp(name, "_xscale") == 0 || strcmp(name, "_yscale") == 0 || strcmp(name, "_alpha") == 0;
}

static Any display_of(Any clip)
{
	return is_dict(clip) ? Dict_get(clip.u.p, any_str(DISPLAY)) : ANY_UNDEF;
}

/* the AS2 path of a clip: _level0, then ".name" for each child */
static Any obj_get(Any object, const char *name);
static const char *target_path(Any clip)
{
	Any parent = obj_get(clip, "_parent");
	if (parent.tag != ANY_T_OBJ) {
		return as3_strdup("_level0");
	}
	const char *pn = target_path(parent);
	const char *n = any_to_str(obj_get(clip, "_name"));
	return AS3_CAT(pn, ".", n != NULL ? n : "");
}

static uint16_t rd16(const unsigned char *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

/* a NUL-ended string of an action's payload (before end), vm->at moved past it; NULL: it runs past end
   (a broken SWF: DefineFunction read its names with strlen, past the code block) */
static const char *rd_str(Avm1 *vm, uint32_t end)
{
	const char *s = (const char *)vm->code + vm->at;
	const char *nul = vm->at < end ? memchr(s, 0, end - vm->at) : NULL;
	if (nul == NULL) {
		return NULL;
	}
	vm->at += (uint32_t)(nul - s) + 1;
	return s;
}

static Any pop(Avm1 *vm)
{
	return List_pop(vm->stack);
}

static void push(Avm1 *vm, Any v)
{
	List_push(vm->stack, v);
}

static const char *name_of(Any v)
{
	const char *n = any_to_str(v);
	return n != NULL ? n : "null";
}

/* a property of an AVM1 object, up its prototype chain (a guard against a cyclic __proto__) */
static bool text_property_name(const char *name);
/* the AS2 XML DOM properties of a wrapped E4X node (null/undefined: not one) */
static Any xml_dom_property(As3Xml *x, const char *name)
{
	if (strcmp(name, "nodeName") == 0) {
		return any_str(x->name != NULL ? x->name : "");
	}
	if (strcmp(name, "nodeValue") == 0) {
		return x->text != NULL ? any_str(x->text) : ANY_NULL;
	}
	if (strcmp(name, "firstChild") == 0) {
		return x->childList != NULL && x->childList->length > 0 ? LIST_AT(x->childList, 0) : ANY_NULL;
	}
	if (strcmp(name, "lastChild") == 0) {
		return x->childList != NULL && x->childList->length > 0 ? LIST_AT(x->childList, (int32_t)x->childList->length - 1) : ANY_NULL;
	}
	if (strcmp(name, "parentNode") == 0) {
		return x->parentNode != NULL ? any_obj(x->parentNode) : ANY_NULL;
	}
	if (strcmp(name, "childNodes") == 0) {
		return any_obj(x->childList != NULL ? x->childList : List_new());
	}
	if (strcmp(name, "attributes") == 0) {
		As3Dict *d = Dict_new();
		for (uint32_t i = 0; i < x->attrCount; i++) {
			Dict_set(d, any_str(x->attrNames[i]), any_str(x->attrValues[i]));
		}
		Dict_set(d, any_str("@xmlowner"), any_obj(x)); /* a write goes to the node (obj_set) */
		return any_obj(d);
	}
	return ANY_UNDEF;
}

static Any obj_get(Any object, const char *name)
{
	Any disp = display_of(object);
	const char *dp = display_property(name);
	if (disp.tag == ANY_T_OBJ && dp != NULL) { /* _x is the display object's x... */
		Any v = dyn_get(disp, dp);
		return display_percent(name) ? any_num(any_to_num(v) * 100) : v;
	}
	Any tf = is_dict(object) ? Dict_get(object.u.p, any_str("@text")) : ANY_UNDEF;
	if (tf.tag == ANY_T_OBJ && text_property_name(name)) { /* an AS2 TextField property */
		return dyn_get(tf, name);
	}
	if (strcmp(name, "_target") == 0 && is_dict(object) && Dict_has(object.u.p, "_parent")) {
		return any_str(target_path(object)); /* _level0.clip.child */
	}
	if (object.tag == ANY_T_OBJ && ((const As3Object *)object.u.p)->klass == &As3Xml_class) {
		Any v = xml_dom_property(object.u.p, name); /* a node reached from another one */
		if (v.tag != ANY_T_UNDEF) {
			return v;
		}
	}
	if (is_dict(object)) { /* the AS2 XML DOM on a wrapped node */
		Any wrapped = Dict_get(object.u.p, any_str("@xml"));
		if (wrapped.tag == ANY_T_OBJ && ((const As3Object *)wrapped.u.p)->klass == &As3Xml_class) {
			Any v = xml_dom_property(wrapped.u.p, name);
			if (v.tag != ANY_T_UNDEF) {
				return v;
			}
		}
	}
	int guard = 0;
	while (is_dict(object) && guard++ < 1000) {
		As3Dict *d = object.u.p;
		if (Dict_has(d, name)) {
			return Dict_get(d, any_str(name));
		}
		object = Dict_get(d, any_str(PROTO));
	}
	if (object.tag == ANY_T_OBJ) {
		return dyn_get_in(AS3_SCOPE_ALL, object, name); /* an Array, a MovieClip... */
	}
	return ANY_UNDEF;
}

static void obj_set(Any object, const char *name, Any value)
{
	if (name == NULL || name[0] == 0) { /* Flash: an empty property name is a no-op (Ruffle object.rs:250) */
		return;
	}
	Any disp = display_of(object);
	const char *dp = display_property(name);
	if (disp.tag == ANY_T_OBJ && dp != NULL) { /* _x = 10 is x = 10 on the display object */
		dyn_set(disp, dp, display_percent(name) ? any_num(any_to_num(value) / 100) : value);
		return;
	}
	Any tf = is_dict(object) ? Dict_get(object.u.p, any_str("@text")) : ANY_UNDEF;
	if (tf.tag == ANY_T_OBJ && text_property_name(name)) { /* an AS2 TextField property */
		dyn_set(tf, name, value);
		return;
	}
	Any owner = is_dict(object) ? Dict_get(object.u.p, any_str("@xmlowner")) : ANY_UNDEF;
	if (owner.tag == ANY_T_OBJ && ((const As3Object *)owner.u.p)->klass == &As3Xml_class) {
		Xml_setAttr(owner.u.p, name, any_String(value)); /* x.attributes.id = "7" is the node's */
	}
	if (is_dict(object)) {
		Dict_set(object.u.p, any_str(name), value);
	} else if (object.tag == ANY_T_OBJ) {
		dyn_set_in(AS3_SCOPE_ALL, object, name, value);
	}
}

/* one name: the with objects in front of the scope first, then the scopes, then _global */
static Any var_get1(Avm1 *vm, const char *name)
{
	if (strcmp(name, "this") == 0) { /* `this` is not a property: the running frame's object */
		return vm->thisArg;
	}
	if (strcmp(name, "_global") == 0) { /* one object for every clip and function */
		return any_obj(vm->global);
	}
	if (strcmp(name, "_level0") == 0) { /* the first level is the root of the root clip */
		return var_get1(vm, "_root");
	}
	int guard = 0;
	for (Any o = any_obj(vm->scope); is_dict(o) && guard++ < 1000; o = Dict_get(o.u.p, any_str(PROTO))) {
		Any target = Dict_get(o.u.p, any_str(WITH));
		if (target.tag != ANY_T_UNDEF) {
			Any v = obj_get(target, name);
			if (v.tag != ANY_T_UNDEF) {
				return v;
			}
		}
		if (Dict_has(o.u.p, name)) {
			return Dict_get(o.u.p, any_str(name));
		}
	}
	/* the global object ends every scope chain (Sound, Key, Object... are its properties) */
	return obj_get(any_obj(vm->global), name);
}

/* a path: a.b.c, /a/b, ../x (AS2 resolves these in GetVariable/SetVariable and property targets) */
static Any path_get(Avm1 *vm, const char *path)
{
	Any base = ANY_UNDEF;
	const char *p = path;
	if (*p == '/') {
		base = var_get1(vm, "_root");
		while (*p == '/') {
			p++;
		}
	} else if (strncmp(p, "../", 3) == 0) {
		base = var_get1(vm, "_parent");
		p += 3;
	}
	while (*p) {
		const char *end = p;
		while (*end && *end != '.' && *end != '/') {
			end++;
		}
		if (end == p) {
			p++;
			continue;
		}
		char part[256];
		size_t n = (size_t)(end - p);
		if (n >= sizeof part) {
			n = sizeof part - 1;
		}
		memcpy(part, p, n);
		part[n] = 0;
		base = base.tag == ANY_T_UNDEF ? var_get1(vm, part) : obj_get(base, part);
		p = *end ? end + 1 : end;
	}
	return base;
}

static Any var_get(Avm1 *vm, const char *name)
{
	return (strchr(name, '.') != NULL || name[0] == '/' || strncmp(name, "../", 3) == 0)
		? path_get(vm, name) : var_get1(vm, name);
}

/* one name: where it already is (a with object or a scope), else the top scope */
static void var_set1(Avm1 *vm, const char *name, Any value)
{
	int guard = 0;
	for (Any o = any_obj(vm->scope); is_dict(o) && guard++ < 1000; o = Dict_get(o.u.p, any_str(PROTO))) {
		Any target = Dict_get(o.u.p, any_str(WITH));
		if (target.tag != ANY_T_UNDEF && obj_get(target, name).tag != ANY_T_UNDEF) {
			obj_set(target, name, value);
			return;
		}
		if (Dict_has(o.u.p, name)) {
			Dict_set(o.u.p, any_str(name), value);
			return;
		}
	}
	Dict_set(vm->scope, any_str(name), value);
}

static void var_set(Avm1 *vm, const char *name, Any value)
{
	const char *dot = strrchr(name, '.');
	const char *slash = strrchr(name, '/');
	const char *last = dot != NULL && (slash == NULL || dot > slash) ? dot : slash;
	if (last == NULL) {
		var_set1(vm, name, value);
		return;
	}
	char parent[256];
	size_t n = (size_t)(last - name);
	if (n >= sizeof parent) {
		n = sizeof parent - 1;
	}
	memcpy(parent, name, n);
	parent[n] = 0;
	Any object = path_get(vm, parent);
	if (object.tag == ANY_T_OBJ) {
		obj_set(object, last + 1, value);
	}
}

/* an AS2 object whose __proto__ is Object.prototype's */
static Any object_construct(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg, (void)argc, (void)args;
	As3Dict *o = Dict_new();
	Dict_set(o, any_str(PROTO), any_obj(vm->objectProto));
	return any_obj(o);
}

static Any object_toString(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg, (void)argc, (void)args;
	return any_str("[object Object]");
}

static Any object_valueOf(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return thisArg;
}

static Any object_hasOwn(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	const char *n = argc > 0 ? any_to_str(args[0]) : NULL;
	bool has = false;
	if (n != NULL && is_dict(thisArg)) {
		has = Dict_has(thisArg.u.p, n);
	} else if (n != NULL && thisArg.tag == ANY_T_OBJ) {
		has = dyn_has(thisArg, any_str(n));
	}
	return any_bool(has);
}

/* a native (engine) function: a dict with a C function the VM calls */
static Any make_native(const char *name, Avm1Native fn)
{
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(FN_NATIVE), any_raw((void *)fn));
	Dict_set(d, any_str("name"), any_str(name));
	return any_obj(d);
}

/* Key.isDown(code): the platform says whether that key is down */
static Any key_isDown(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	if (argc < 1 || vm->keyDown == NULL) {
		return any_bool(false);
	}
	return any_bool(vm->keyDown((uint32_t)any_to_num(args[0])));
}

static Any mouse_hide(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	if (thisArg.tag == ANY_T_OBJ) {
		Dict_set(thisArg.u.p, any_str("@hidden"), any_bool(true));
	}
	return ANY_UNDEF;
}

static Any mouse_show(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	if (thisArg.tag == ANY_T_OBJ) {
		Dict_set(thisArg.u.p, any_str("@hidden"), any_bool(false));
	}
	return ANY_UNDEF;
}

/* the global functions */
static Any global_parseInt(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return argc > 0 ? any_num(parseInt(any_String(args[0]))) : any_num(NAN);
}

static Any global_isNaN(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	Number n = argc > 0 ? any_to_num(args[0]) : NAN;
	return any_bool(isnan(n));
}

static Any global_trace(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	if (argc > 0) {
		as3_trace(any_String(args[0]));
	}
	return ANY_UNDEF;
}

/* AS2 Sound: its methods over the platform's Avm1Sound hooks (NULL ones are ignored) */
static Any sound_ctor(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	if (thisArg.tag == ANY_T_OBJ) {
		Dict_set(thisArg.u.p, any_str("@soundId"), any_num(-1));
		Dict_set(thisArg.u.p, any_str("@voice"), any_num(-1));
		Dict_set(thisArg.u.p, any_str("@volume"), any_num(100));
		Dict_set(thisArg.u.p, any_str("@pan"), any_num(0));
	}
	return ANY_UNDEF;
}

static Any sound_attach(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || argc < 1 || vm->sound == NULL || vm->sound->load == NULL) {
		return ANY_UNDEF;
	}
	const char *n = any_to_str(args[0]);
	Dict_set(thisArg.u.p, any_str("@soundId"), any_num(n != NULL ? vm->sound->load(n) : -1));
	return ANY_UNDEF;
}

static Any sound_start(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || vm->sound == NULL || vm->sound->play == NULL) {
		return ANY_UNDEF;
	}
	int id = (int)any_to_num(Dict_get(thisArg.u.p, any_str("@soundId")));
	if (id < 0) {
		return ANY_UNDEF;
	}
	Number offset = argc > 0 ? any_to_num(args[0]) : 0;
	int loops = argc > 1 ? (int)any_to_num(args[1]) : 1;
	Number volume = any_to_num(Dict_get(thisArg.u.p, any_str("@volume")));
	Number pan = any_to_num(Dict_get(thisArg.u.p, any_str("@pan")));
	Dict_set(thisArg.u.p, any_str("@voice"), any_num(vm->sound->play(id, offset, loops, volume, pan)));
	return ANY_UNDEF;
}

static Any sound_stop(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	if (thisArg.tag != ANY_T_OBJ || vm->sound == NULL || vm->sound->stop == NULL) {
		return ANY_UNDEF;
	}
	int voice = (int)any_to_num(Dict_get(thisArg.u.p, any_str("@voice")));
	if (voice >= 0) {
		vm->sound->stop(voice);
		Dict_set(thisArg.u.p, any_str("@voice"), any_num(-1));
	}
	return ANY_UNDEF;
}

static Any sound_setVolume(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || argc < 1) {
		return ANY_UNDEF;
	}
	Number v = any_to_num(args[0]);
	v = v < 0 ? 0 : v > 100 ? 100 : v;
	Dict_set(thisArg.u.p, any_str("@volume"), any_num(v));
	int voice = (int)any_to_num(Dict_get(thisArg.u.p, any_str("@voice")));
	if (voice >= 0 && vm->sound != NULL && vm->sound->setVolume != NULL) {
		vm->sound->setVolume(voice, v);
	}
	return ANY_UNDEF;
}

static Any sound_getVolume(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return thisArg.tag == ANY_T_OBJ ? Dict_get(thisArg.u.p, any_str("@volume")) : any_num(0);
}

static Any sound_setPan(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || argc < 1) {
		return ANY_UNDEF;
	}
	Number p = any_to_num(args[0]);
	p = p < -100 ? -100 : p > 100 ? 100 : p;
	Dict_set(thisArg.u.p, any_str("@pan"), any_num(p));
	int voice = (int)any_to_num(Dict_get(thisArg.u.p, any_str("@voice")));
	if (voice >= 0 && vm->sound != NULL && vm->sound->setPan != NULL) {
		vm->sound->setPan(voice, p);
	}
	return ANY_UNDEF;
}

static Any sound_getPan(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return thisArg.tag == ANY_T_OBJ ? Dict_get(thisArg.u.p, any_str("@pan")) : any_num(0);
}

/* AS2 XML: a wrapper of an E4X node (flash E4X in C), with the old DOM properties */
static Any xml_ctor(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	const char *s = argc > 0 ? any_to_str(args[0]) : NULL;
	if (thisArg.tag == ANY_T_OBJ) {
		Dict_set(thisArg.u.p, any_str("@xml"), any_obj(Xml_parse(s != NULL ? s : "")));
	}
	return ANY_UNDEF;
}

static Any xml_parseXML(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	if (thisArg.tag == ANY_T_OBJ && argc > 0) {
		const char *s = any_to_str(args[0]);
		Dict_set(thisArg.u.p, any_str("@xml"), any_obj(Xml_parse(s != NULL ? s : "")));
	}
	return ANY_UNDEF;
}

static Any xml_toString(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	Any wrapped = is_dict(thisArg) ? Dict_get(thisArg.u.p, any_str("@xml")) : ANY_UNDEF;
	if (wrapped.tag != ANY_T_OBJ || ((const As3Object *)wrapped.u.p)->klass != &As3Xml_class) {
		return any_str("");
	}
	return any_str(Xml_toString(wrapped.u.p));
}

/* a node as an AS2 XML wrapper (the same prototype as new XML()) */
static Any wrap_xml(Avm1 *vm, As3Xml *x)
{
	As3Dict *d = Dict_new();
	Dict_set(d, any_str("@xml"), any_obj(x));
	Dict_set(d, any_str(PROTO), any_obj(vm->xmlProto));
	return any_obj(d);
}

static As3Xml *xml_arg(Any v)
{
	Any wrapped = is_dict(v) ? Dict_get(((As3Dict *)v.u.p), any_str("@xml")) : ANY_UNDEF;
	return wrapped.tag == ANY_T_OBJ && ((const As3Object *)wrapped.u.p)->klass == &As3Xml_class ? wrapped.u.p : NULL;
}

static Any xml_createElement(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg;
	const char *name = argc > 0 ? any_to_str(args[0]) : NULL;
	As3Xml *e = Xml_parse("<x/>");
	if (e != NULL && name != NULL) {
		Xml_setName(e, as3_strdup(name));
	}
	return wrap_xml(vm, e);
}

static Any xml_appendChild(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	As3Xml *x = xml_arg(thisArg);
	As3Xml *child = argc > 0 ? xml_arg(args[0]) : NULL;
	if (x == NULL) {
		return ANY_UNDEF;
	}
	if (child == NULL) { /* a text or a string: as its text (the DOM's text node is merged) */
		Dict_set(((As3Dict *)thisArg.u.p), any_str("textNode"), argc > 0 ? args[0] : ANY_UNDEF);
		return thisArg;
	}
	Xml_appendChild(x, any_obj(child));
	return wrap_xml(vm, child);
}

static Any xml_cloneNode(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args; /* shallow or deep: our copy is always deep */
	As3Xml *x = xml_arg(thisArg);
	return x != NULL ? wrap_xml(vm, Xml_copy(x)) : ANY_UNDEF;
}

Avm1 *Avm1_new(void)
{
	Avm1 *vm = as3_alloc(sizeof *vm);
	vm->stack = List_new();
	vm->scope = Dict_new();
	for (int i = 0; i < 4; i++) {
		vm->registers[i] = ANY_UNDEF;
	}
	vm->steps = 0;
	vm->code = NULL;
	vm->at = vm->length = 0;
	vm->thisArg = ANY_UNDEF;
	vm->returnValue = ANY_UNDEF;
	vm->arguments = NULL;
	vm->constantPool = NULL;
	vm->returned = false;
	vm->depth = 0;
	vm->movie = NULL;
	vm->movieCount = 0;
	vm->symbols = NULL;
	vm->symbolCount = 0;
	vm->buttons = NULL;
	vm->buttonCount = 0;
	vm->keyDown = NULL;
	vm->fsCommand = NULL;
	vm->global = Dict_new();
	/* Object.prototype: the root of every AS2 object, and the Object constructor in _global */
	vm->objectProto = Dict_new();
	Dict_set(vm->objectProto, any_str("toString"), make_native("toString", object_toString));
	Dict_set(vm->objectProto, any_str("valueOf"), make_native("valueOf", object_valueOf));
	Dict_set(vm->objectProto, any_str("hasOwnProperty"), make_native("hasOwnProperty", object_hasOwn));
	Any objectCtor = make_native("Object", object_construct);
	Dict_set(vm->objectProto, any_str("constructor"), objectCtor);
	dyn_set(objectCtor, "prototype", any_obj(vm->objectProto));
	Dict_set(vm->global, any_str("Object"), objectCtor);
	/* the AS2 input classes */
	As3Dict *key = Dict_new();
	Dict_set(key, any_str("isDown"), make_native("isDown", key_isDown));
	Dict_set(key, any_str("LEFT"), any_num(37));
	Dict_set(key, any_str("UP"), any_num(38));
	Dict_set(key, any_str("RIGHT"), any_num(39));
	Dict_set(key, any_str("DOWN"), any_num(40));
	Dict_set(key, any_str("SPACE"), any_num(32));
	Dict_set(key, any_str("ENTER"), any_num(13));
	Dict_set(key, any_str("SHIFT"), any_num(16));
	Dict_set(key, any_str("CONTROL"), any_num(17));
	Dict_set(key, any_str("ESCAPE"), any_num(27));
	Dict_set(key, any_str(PROTO), any_obj(vm->objectProto));
	Dict_set(vm->global, any_str("Key"), any_obj(key));
	As3Dict *mouse = Dict_new();
	Dict_set(mouse, any_str("hide"), make_native("hide", mouse_hide));
	Dict_set(mouse, any_str("show"), make_native("show", mouse_show));
	Dict_set(mouse, any_str(PROTO), any_obj(vm->objectProto));
	Dict_set(vm->global, any_str("Mouse"), any_obj(mouse));
	/* AS2 Sound: a constructor whose prototype has the methods */
	vm->sound = NULL;
	vm->soundProto = Dict_new();
	Dict_set(vm->soundProto, any_str("attachSound"), make_native("attachSound", sound_attach));
	Dict_set(vm->soundProto, any_str("start"), make_native("start", sound_start));
	Dict_set(vm->soundProto, any_str("stop"), make_native("stop", sound_stop));
	Dict_set(vm->soundProto, any_str("setVolume"), make_native("setVolume", sound_setVolume));
	Dict_set(vm->soundProto, any_str("getVolume"), make_native("getVolume", sound_getVolume));
	Dict_set(vm->soundProto, any_str("setPan"), make_native("setPan", sound_setPan));
	Dict_set(vm->soundProto, any_str("getPan"), make_native("getPan", sound_getPan));
	Any soundCtor = make_native("Sound", sound_ctor);
	Dict_set(vm->soundProto, any_str("constructor"), soundCtor);
	dyn_set(soundCtor, "prototype", any_obj(vm->soundProto));
	Dict_set(vm->global, any_str("Sound"), soundCtor);
	/* AS2 XML: a constructor over an E4X node */
	As3Dict *xmlProto = Dict_new();
	Dict_set(xmlProto, any_str("parseXML"), make_native("parseXML", xml_parseXML));
	Dict_set(xmlProto, any_str("toString"), make_native("toString", xml_toString));
	Dict_set(xmlProto, any_str("createElement"), make_native("createElement", xml_createElement));
	Dict_set(xmlProto, any_str("appendChild"), make_native("appendChild", xml_appendChild));
	Dict_set(xmlProto, any_str("cloneNode"), make_native("cloneNode", xml_cloneNode));
	vm->xmlProto = xmlProto;
	Any xmlCtor = make_native("XML", xml_ctor);
	Dict_set(xmlProto, any_str("constructor"), xmlCtor);
	dyn_set(xmlCtor, "prototype", any_obj(xmlProto));
	Dict_set(vm->global, any_str("XML"), xmlCtor);
	/* the built-in classes and global functions of the movie */
	{
		static const char *const classes[] = {"Math", "String", "Number", "Boolean", "Array"};
		for (unsigned i = 0; i < sizeof classes / sizeof classes[0]; i++) {
			const As3Class *k = as3_class_named(classes[i]);
			if (k == NULL) {
				k = as3_builtin_class(classes[i]); /* the C runtime's own (String, Array...) */
			}
			if (k != NULL) {
				Dict_set(vm->global, any_str(classes[i]), any_class((void *)k));
			}
		}
	}
	Dict_set(vm->global, any_str("parseInt"), make_native("parseInt", global_parseInt));
	Dict_set(vm->global, any_str("isNaN"), make_native("isNaN", global_isNaN));
	Dict_set(vm->global, any_str("trace"), make_native("trace", global_trace));
	/* the math functions (the translator inlines the calls; as a value they are as3_math_fn)
	   and String.fromCharCode */
	Any math = Dict_get(vm->global, any_str("Math"));
	if (math.tag == ANY_T_CLASS) {
		static const char *const funcs[] = {"abs", "max", "min", "floor", "ceil", "round", "random", "sqrt",
			"pow", "sin", "cos", "tan", "atan2", "exp", "log"};
		for (unsigned i = 0; i < sizeof funcs / sizeof funcs[0]; i++) {
			dyn_set(math, funcs[i], as3_math_fn(funcs[i]));
		}
		dyn_set(math, "PI", any_num(3.141592653589793));
	}
	Any stringClass = Dict_get(vm->global, any_str("String"));
	if (stringClass.tag == ANY_T_CLASS) {
		dyn_set(stringClass, "fromCharCode", as3_fromCharCode_value());
	}
	return vm;
}

Any Avm1_top(Avm1 *vm)
{
	return vm->stack->length > 0 ? List_get(vm->stack, (int32_t)vm->stack->length - 1) : ANY_UNDEF;
}

/* ---- reading the bytecode -------------------------------------------------------------------- */

static const char *const PROPERTY_NAMES[] = {
	"_x", "_y", "_xscale", "_yscale", "_currentframe", "_totalframes", "_alpha", "_visible",
	"_width", "_height", "_rotation", "_target", "_framesloaded", "_name", "_droptarget", "_url",
	"_highquality", "_focusrect", "_quality", "_soundbuftime", "_xmouse", "_ymouse"
};

/* the object a property action names: a path (this slice: a variable) or the object itself */
static Any target_of(Avm1 *vm, Any v)
{
	return v.tag == ANY_T_STR ? var_get(vm, v.u.s) : v;
}

static bool do_push(Avm1 *vm, uint32_t end)
{
	const unsigned char *code = vm->code;
	while (vm->at < end) {
		uint8_t kind = code[vm->at++];
		switch (kind) {
		case 0: { /* a String, NUL ended */
			const char *s = (const char *)code + vm->at;
			const char *nul = memchr(s, 0, end - vm->at);
			if (nul == NULL) {
				return false;
			}
			vm->at = (uint32_t)(nul - (const char *)code) + 1;
			push(vm, any_str(s));
			break;
		}
		case 1: { /* Float, 4 bytes */
			if (vm->at + 4 > end) {
				return false;
			}
			float f;
			memcpy(&f, code + vm->at, 4);
			vm->at += 4;
			push(vm, any_num(f));
			break;
		}
		case 2: push(vm, ANY_NULL); break;
		case 3: push(vm, ANY_UNDEF); break;
		case 4: /* Register */
			if (vm->at >= end) {
				return false;
			}
			if (code[vm->at] >= 4) {
				return false; /* more registers than this slice has */
			}
			push(vm, vm->registers[code[vm->at++]]);
			break;
		case 5: /* Boolean */
			if (vm->at >= end) {
				return false;
			}
			push(vm, any_bool(code[vm->at++] != 0));
			break;
		case 6: { /* Double: two 32-bit words, the high one first */
			if (vm->at + 8 > end) {
				return false;
			}
			uint64_t bits;
			memcpy(&bits, code + vm->at, 8);
			vm->at += 8;
			bits = (bits << 32) | (bits >> 32);
			double d;
			memcpy(&d, &bits, 8);
			push(vm, any_num(d));
			break;
		}
		case 7: { /* Int */
			if (vm->at + 4 > end) {
				return false;
			}
			int32_t v;
			memcpy(&v, code + vm->at, 4);
			vm->at += 4;
			push(vm, any_num(v));
			break;
		}
		case 8: case 9: { /* Constant8 / Constant16: the frame's pool */
			uint32_t index;
			if (kind == 8) {
				if (vm->at >= end) {
					return false;
				}
				index = code[vm->at++];
			} else {
				if (vm->at + 2 > end) {
					return false;
				}
				index = rd16(code + vm->at);
				vm->at += 2;
			}
			push(vm, vm->constantPool != NULL && index < vm->constantPool->length
				? List_get(vm->constantPool, (int32_t)index) : ANY_UNDEF);
			break;
		}
		default:
			return false;
		}
	}
	return true;
}

/* ---- functions ------------------------------------------------------------------------------- */

/* a function object: its code, the scope and registers it captured, its params
   (name, register pairs: register 0 = a local variable) */
static Any make_function(const unsigned char *code, uint32_t length, Any scope, const Any *regs,
	As3List *params, int flags, int regCount, As3List *pool, const char *name)
{
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(FN_CODE), any_raw((void *)code));
	Dict_set(d, any_str(FN_LEN), any_num(length));
	Dict_set(d, any_str(FN_SCOPE), scope);
	As3List *r = List_new();
	for (int i = 0; i < 4; i++) {
		List_push(r, regs[i]);
	}
	Dict_set(d, any_str(FN_REGS), any_obj(r));
	Dict_set(d, any_str(FN_PARAMS), any_obj(params));
	Dict_set(d, any_str(FN_FLAGS), any_num(flags));
	Dict_set(d, any_str(FN_REGCOUNT), any_num(regCount));
	Dict_set(d, any_str(FN_POOL), pool != NULL ? any_obj(pool) : ANY_NULL);
	As3Dict *proto = Dict_new(); /* every function has a prototype object (new C() takes it) */
	Dict_set(d, any_str("prototype"), any_obj(proto));
	Dict_set(proto, any_str("constructor"), any_obj(d));
	if (name != NULL) {
		Dict_set(d, any_str("name"), any_str(name));
	}
	return any_obj(d);
}

static bool is_function(Any v)
{
	if (!is_dict(v)) {
		return false;
	}
	Any code = Dict_get(v.u.p, any_str(FN_CODE));
	return (code.tag == ANY_T_RAW) || (Dict_has(v.u.p, FN_NATIVE) && Dict_get(v.u.p, any_str(FN_NATIVE)).tag == ANY_T_RAW);
}

/* runs the function in a child frame: false when its code could not run (an
   opcode not translated yet); *out is its return value */
static bool call_value(Avm1 *vm, Any fn, Any thisArg, int argc, const Any *args, Any *out)
{
	*out = ANY_UNDEF;
	if (!is_function(fn)) {
		return true; /* not callable: Flash pushes undefined */
	}
	if (vm->depth >= AVM1_MAX_DEPTH) {
		return false;
	}
	As3Dict *fd = fn.u.p;
	Any nat = Dict_get(fd, any_str(FN_NATIVE));
	if (nat.tag == ANY_T_RAW) { /* a native (engine) function: the clip methods... */
		*out = ((Avm1Native)nat.u.p)(vm, thisArg, argc, args);
		return true;
	}
	Any pm = Dict_get(fd, any_str(FN_PARAMS));
	if (pm.tag != ANY_T_OBJ || !as3_is_list_class(((As3Object *)pm.u.p)->klass)) {
		return false;
	}
	As3List *params = pm.u.p;
	/* the caller's frame */
	As3List *savedStack = vm->stack;
	As3Dict *savedScope = vm->scope;
	Any savedThis = vm->thisArg, savedRegs[4];
	memcpy(savedRegs, vm->registers, sizeof savedRegs);
	As3List *savedArgs = vm->arguments, *savedPool = vm->constantPool;
	const unsigned char *savedCode = vm->code;
	uint32_t savedAt = vm->at, savedLength = vm->length;
	Any savedReturn = vm->returnValue;
	bool savedReturned = vm->returned;

	/* the new one: a local scope over the captured one */
	vm->depth++;
	vm->stack = List_new();
	As3Dict *local = Dict_new();
	int flags = (int)any_to_num(Dict_get(fd, any_str(FN_FLAGS)));
	Dict_set(local, any_str(PROTO), Dict_get(fd, any_str(FN_SCOPE)));
	/* the this keyword: the caller's when this/suppress this is asked (Ruffle function.rs:351) */
	Dict_set(local, any_str("this"), (flags & 3) ? savedThis : thisArg);
	vm->scope = local;
	vm->thisArg = thisArg;
	As3List *argument = List_new();
	for (int i = 0; i < argc; i++) {
		List_push(argument, args[i]);
	}
	vm->arguments = argument;
	Any pool = Dict_get(fd, any_str(FN_POOL));
	vm->constantPool = pool.tag == ANY_T_OBJ ? pool.u.p : NULL;
	/* registers: a DefineFunction runs on the caller's (the global set); a DefineFunction2 has
	   its own, undefined, then preloaded in Ruffle's order (function.rs:360-384) */
	int regCount = (int)any_to_num(Dict_get(fd, any_str(FN_REGCOUNT)));
	if (regCount < 0) {
		memcpy(vm->registers, savedRegs, sizeof savedRegs);
	} else {
		for (int i = 0; i < 4; i++) {
			vm->registers[i] = ANY_UNDEF;
		}
	}
	{
		int r = 1;
		if (flags & 1) { /* preload this */
			vm->registers[r++] = (flags & 2) ? ANY_UNDEF : thisArg;
		}
		if (flags & 4) { /* preload arguments */
			vm->registers[r++] = any_obj(argument);
		}
		/* super, _root, _parent, _global: not in this slice */
	}
	/* the parameters last (they can take a preloaded register, as Flash does): a register index
	   of 0 is a named local variable; one past r3 (more registers than this slice has) keeps the
	   value as a local variable of that name */
	for (int i = 0; i < (int)params->length / 2; i++) {
		Any pn = List_get(params, i * 2);
		int reg = (int)any_to_num(List_get(params, i * 2 + 1));
		Any v = i < argc ? args[i] : ANY_UNDEF;
		if (reg > 0 && reg < 4) {
			vm->registers[reg] = v;
		} else if (pn.tag != ANY_T_UNDEF) {
			Dict_set(local, any_str(name_of(pn)), v);
		}
	}
	if ((flags & 4) == 0 && (flags & 8) == 0) {
		Dict_set(local, any_str("arguments"), any_obj(argument));
	}
	vm->code = (const unsigned char *)Dict_get(fd, any_str(FN_CODE)).u.p;
	vm->length = (uint32_t)any_to_num(Dict_get(fd, any_str(FN_LEN)));
	vm->at = 0;
	vm->returned = false;
	vm->returnValue = ANY_UNDEF;
	bool ok = Avm1_run(vm, vm->code, vm->length);
	*out = vm->returnValue;

	/* back to the caller */
	vm->stack = savedStack;
	vm->scope = savedScope;
	vm->thisArg = savedThis;
	memcpy(vm->registers, savedRegs, sizeof savedRegs);
	vm->arguments = savedArgs;
	vm->constantPool = savedPool;
	vm->code = savedCode;
	vm->at = savedAt;
	vm->length = savedLength;
	vm->returnValue = savedReturn;
	vm->returned = savedReturned;
	vm->depth--;
	return ok;
}

/* ---- running --------------------------------------------------------------------------------- */

/* runs this frame's code from vm->at to stop (or the block's end). *returned: a Return or End
   ended the frame. Used for the whole block and for the bodies of With and Try. */
static bool run_to(Avm1 *vm, uint32_t stop, bool *returned)
{
	*returned = false;
	while (vm->at < stop && vm->at < vm->length) {
		if (++vm->steps > AVM1_MAX_STEPS) {
			return false;
		}
		uint8_t op = vm->code[vm->at++];
		uint32_t end = vm->at;
		if (op >= 0x80) {
			if (vm->at + 2 > vm->length) {
				return false;
			}
			end = vm->at + 2 + rd16(vm->code + vm->at);
			vm->at += 2;
			if (end > vm->length) {
				end = vm->length; /* Flash's old lenient reading */
			}
		}
		switch (op) {
		case 0x00: /* End: an implicit return */
			*returned = true;
			return true;
		case 0x3E: /* Return */
			vm->returnValue = pop(vm);
			*returned = true;
			return true;
		case 0x96: /* Push */
			if (!do_push(vm, end)) {
				return false;
			}
			break;
		case 0x88: { /* ConstantPool: the strings a Push's Constant index reads */
			if (vm->at + 2 > end) {
				return false;
			}
			int n = rd16(vm->code + vm->at);
			vm->at += 2;
			As3List *pool = List_new();
			for (int i = 0; i < n; i++) {
				const char *s = (const char *)vm->code + vm->at;
				const char *nul = vm->at < end ? memchr(s, 0, end - vm->at) : NULL;
				if (nul == NULL) {
					return false;
				}
				vm->at = (uint32_t)(nul - (const char *)vm->code) + 1;
				List_push(pool, any_str(s));
			}
			vm->constantPool = pool;
			break;
		}
		case 0x17: /* Pop */
			pop(vm);
			break;
		case 0x0A: case 0x47: { /* Add / Add2 */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_add(a, b));
			break;
		}
		case 0x0B: { /* Subtract */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_num(any_to_num(a) - any_to_num(b)));
			break;
		}
		case 0x0C: { /* Multiply */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_num(any_to_num(a) * any_to_num(b)));
			break;
		}
		case 0x0D: { /* Divide */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_num(any_to_num(a) / any_to_num(b)));
			break;
		}
		case 0x3F: { /* Modulo */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_num(fmod(any_to_num(a), any_to_num(b))));
			break;
		}
		case 0x12: /* Not */
			push(vm, any_bool(!any_to_bool(pop(vm))));
			break;
		case 0x49: { /* Equals2 */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_eq(a, b)));
			break;
		}
		case 0x66: { /* StrictEquals */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_strict_eq(a, b)));
			break;
		}
		case 0x4A: /* ToNumber */
			push(vm, any_num(any_to_num(pop(vm))));
			break;
		case 0x4B: /* ToString */
			push(vm, any_str(any_String(pop(vm))));
			break;
		case 0x50: /* Increment */
			push(vm, any_num(any_to_num(pop(vm)) + 1));
			break;
		case 0x51: /* Decrement */
			push(vm, any_num(any_to_num(pop(vm)) - 1));
			break;
		case 0x1C: { /* GetVariable */
			const char *n = name_of(pop(vm));
			push(vm, var_get(vm, n));
			break;
		}
		case 0x1D: { /* SetVariable: the value, then the name (the scope chain) */
			Any value = pop(vm);
			const char *n = name_of(pop(vm));
			var_set(vm, n, value);
			break;
		}
		case 0x3C: { /* DefineLocal: the value, then the name, on the top scope */
			Any value = pop(vm);
			const char *n = name_of(pop(vm));
			Dict_set(vm->scope, any_str(n), value);
			break;
		}
		case 0x0E: { /* Equals (AS1: as numbers) */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_to_num(a) == any_to_num(b)));
			break;
		}
		case 0x0F: { /* Less */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_to_num(a) < any_to_num(b)));
			break;
		}
		case 0x10: { /* And */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_to_bool(a) && any_to_bool(b)));
			break;
		}
		case 0x11: { /* Or */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_to_bool(a) || any_to_bool(b)));
			break;
		}
		case 0x13: { /* StringEquals */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(strcmp(any_String(a), any_String(b)) == 0));
			break;
		}
		case 0x14: /* StringLength */
			push(vm, any_num(as3_strlen(any_String(pop(vm)))));
			break;
		case 0x15: { /* StringExtract: string, index, count */
			Any count = pop(vm), index = pop(vm), s = pop(vm);
			push(vm, any_str(as3_str_substr(any_String(s), AS3_INT(any_to_num(index)), AS3_INT(any_to_num(count)))));
			break;
		}
		case 0x21: { /* StringAdd */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_str(AS3_CAT(any_String(a), any_String(b))));
			break;
		}
		case 0x29: { /* StringLess */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(as3_str_compare(any_String(a), any_String(b)) < 0));
			break;
		}
		case 0x48: { /* Less2: ECMA relational (string compare for two strings, numbers otherwise) */
			Any b = pop(vm), a = pop(vm);
			bool less = a.tag == ANY_T_STR && b.tag == ANY_T_STR
				? as3_str_compare(a.u.s, b.u.s) < 0 : any_to_num(a) < any_to_num(b);
			push(vm, any_bool(less));
			break;
		}
		case 0x67: { /* Greater */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(any_to_num(a) > any_to_num(b)));
			break;
		}
		case 0x68: { /* StringGreater */
			Any b = pop(vm), a = pop(vm);
			push(vm, any_bool(as3_str_compare(any_String(a), any_String(b)) > 0));
			break;
		}
		case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: { /* the bit operators */
			int32_t b = AS3_INT(any_to_num(pop(vm))), a = AS3_INT(any_to_num(pop(vm)));
			int32_t r;
			if (op == 0x60) {
				r = a & b;
			} else if (op == 0x61) {
				r = a | b;
			} else if (op == 0x62) {
				r = a ^ b;
			} else if (op == 0x63) {
				r = (int32_t)((uint32_t)a << (b & 31));
			} else if (op == 0x64) {
				r = a >> (b & 31);
			} else {
				r = (int32_t)((uint32_t)a >> (b & 31));
			}
			push(vm, any_num(r));
			break;
		}
		case 0x44: { /* TypeOf */
			Any v = pop(vm);
			const char *t;
			switch (v.tag) {
			case ANY_T_NUM: t = "number"; break;
			case ANY_T_BOOL: t = "boolean"; break;
			case ANY_T_STR: t = "string"; break;
			case ANY_T_UNDEF: t = "undefined"; break;
			case ANY_T_OBJ: t = is_function(v) ? "function" : "object"; break;
			default: t = "object"; break; /* null too, as AS2 */
			}
			push(vm, any_str(t));
			break;
		}
		case 0x22: { /* GetProperty: target, index */
			Any index = pop(vm), target = pop(vm);
			int i = (int)any_to_num(index);
			push(vm, i >= 0 && i < (int)(sizeof PROPERTY_NAMES / sizeof PROPERTY_NAMES[0])
				? obj_get(target_of(vm, target), PROPERTY_NAMES[i]) : ANY_UNDEF);
			break;
		}
		case 0x23: { /* SetProperty: target, index, value */
			Any value = pop(vm), index = pop(vm), target = pop(vm);
			int i = (int)any_to_num(index);
			if (i >= 0 && i < (int)(sizeof PROPERTY_NAMES / sizeof PROPERTY_NAMES[0])) {
				obj_set(target_of(vm, target), PROPERTY_NAMES[i], value);
			}
			break;
		}
		case 0x4E: { /* GetMember: object, name */
			const char *n = name_of(pop(vm));
			Any object = pop(vm);
			push(vm, obj_get(object, n));
			break;
		}
		case 0x4F: { /* SetMember: object, name, value */
			Any value = pop(vm);
			const char *n = name_of(pop(vm));
			Any object = pop(vm);
			obj_set(object, n, value);
			break;
		}
		case 0x4D: { /* StackSwap: the top two */
			Any a = pop(vm), b = pop(vm);
			push(vm, a);
			push(vm, b);
			break;
		}
		case 0x43: { /* InitObject: name, value pairs, then the count */
			int n = (int)any_to_num(pop(vm));
			As3Dict *d = Dict_new();
			Dict_set(d, any_str(PROTO), any_obj(vm->objectProto)); /* every object's root */
			for (int i = 0; i < n; i++) {
				Any value = pop(vm);
				const char *key = name_of(pop(vm));
				Dict_set(d, any_str(key), value);
			}
			push(vm, any_obj(d));
			break;
		}
		case 0x42: { /* InitArray: values, then the count (first pop = element 0) */
			int n = (int)any_to_num(pop(vm));
			As3List *l = List_new();
			for (int i = 0; i < n; i++) {
				List_push(l, pop(vm));
			}
			push(vm, any_obj(l));
			break;
		}
		case 0x3D: { /* CallFunction: args, count, function name */
			const char *n = name_of(pop(vm));
			int argc = (int)any_to_num(pop(vm));
			if (argc < 0 || argc > (int)vm->stack->length) {
				return false;
			}
			Any *args = argc > 0 ? as3_alloc(sizeof(Any) * (size_t)argc) : NULL;
			for (int i = 0; i < argc; i++) {
				args[i] = pop(vm); /* the top first: the bytecode pushes the last argument first */
			}
			Any result;
			if (!call_value(vm, var_get(vm, n), any_obj(vm->scope), argc, args, &result)) {
				return false;
			}
			push(vm, result);
			break;
		}
		case 0x52: { /* CallMethod: args, count, object, method name */
			const char *n = name_of(pop(vm));
			Any object = pop(vm);
			int argc = (int)any_to_num(pop(vm));
			if (argc < 0 || argc > (int)vm->stack->length) {
				fprintf(stderr, "avm1: CallMethod %s: argc %d, stack %u\n", n, argc, (unsigned)vm->stack->length);
				return false;
			}
			Any *args = argc > 0 ? as3_alloc(sizeof(Any) * (size_t)argc) : NULL;
			for (int i = 0; i < argc; i++) {
				args[i] = pop(vm); /* the top first (see CallFunction) */
			}
			Any fn = obj_get(object, n);
			Any result;
			Any tf = is_dict(object) ? Dict_get(object.u.p, any_str("@text")) : ANY_UNDEF;
			if (tf.tag == ANY_T_OBJ && dyn_has(tf, any_str(n))) {
				result = dyn_callv(tf, n, argc, args); /* a TextField method (setTextFormat...): this is it */
			} else if (object.tag == ANY_T_NULL || object.tag == ANY_T_UNDEF) {
				result = ANY_UNDEF; /* Flash: the call is skipped */
			} else if (!is_function(fn)) {
				result = dyn_callv(object, n, argc, args); /* an engine method (Array.push...), else undefined */
			} else if (!call_value(vm, fn, object, argc, args, &result)) {
				fprintf(stderr, "avm1: CallMethod %s: the call failed\n", n);
				return false;
			}
			push(vm, result);
			break;
		}
		case 0x9B: { /* DefineFunction: name, params, code length, code */
			const char *n = rd_str(vm, end);
			if (n == NULL || vm->at + 2 > end) {
				return false;
			}
			int np = rd16(vm->code + vm->at);
			vm->at += 2;
			As3List *params = List_new();
			for (int i = 0; i < np; i++) {
				const char *pn = rd_str(vm, end);
				if (pn == NULL) {
					return false;
				}
				List_push(params, any_str(pn));
				List_push(params, any_num(0));
			}
			if (vm->at + 2 > end) {
				return false;
			}
			uint32_t len = rd16(vm->code + vm->at);
			vm->at += 2;
			if (vm->at + len > vm->length) {
				return false; /* the body runs past the code */
			}
			Any fn = make_function(vm->code + vm->at, len, any_obj(vm->scope), vm->registers, params, 0, -1, vm->constantPool, n);
			vm->at += len;
			if (n[0]) {
				obj_set(any_obj(vm->scope), n, fn);
			} else {
				push(vm, fn);
			}
			continue; /* vm->at is past the body: not the end of the declared payload */
		}
		case 0x8E: { /* DefineFunction2: name, params (register, name), registers, flags, code */
			const char *n = rd_str(vm, end);
			if (n == NULL || vm->at + 5 > end) {
				return false;
			}
			int np = rd16(vm->code + vm->at);
			vm->at += 2;
			int regCount = vm->code[vm->at++]; /* register count (the highest preloaded one) */
			int flags = rd16(vm->code + vm->at);
			vm->at += 2;
			As3List *params = List_new();
			for (int i = 0; i < np; i++) {
				if (vm->at >= end) {
					return false;
				}
				int reg = vm->code[vm->at++];
				const char *pn = rd_str(vm, end);
				if (pn == NULL) {
					return false;
				}
				List_push(params, any_str(pn));
				List_push(params, any_num(reg));
			}
			if (vm->at + 2 > end) {
				return false;
			}
			uint32_t len = rd16(vm->code + vm->at);
			vm->at += 2;
			if (vm->at + len > vm->length) {
				return false; /* the body runs past the code */
			}
			Any fn = make_function(vm->code + vm->at, len, any_obj(vm->scope), vm->registers, params, flags, regCount, vm->constantPool, n);
			vm->at += len;
			if (n[0]) {
				obj_set(any_obj(vm->scope), n, fn);
			} else {
				push(vm, fn);
			}
			continue; /* vm->at is past the body */
		}
		case 0x2A: /* Throw */
			as3_throw(pop(vm));
			return true; /* not reached when a try catches it */
		case 0x40: { /* NewObject: args, count, constructor name */
			const char *n = name_of(pop(vm));
			int argc = (int)any_to_num(pop(vm));
			if (argc < 0 || argc > (int)vm->stack->length) {
				return false;
			}
			Any *args = argc > 0 ? as3_alloc(sizeof(Any) * (size_t)argc) : NULL;
			for (int i = 0; i < argc; i++) {
				args[i] = pop(vm); /* the top first (CallFunction) */
			}
			Any ctor = var_get(vm, n);
			if (ctor.tag == ANY_T_CLASS) { /* a built-in class: new Array(...), new String(...) */
				if (as3_is_list_class(ctor.u.p)) { /* new Array(2) is a length, new Array(1, 2) two items */
					As3List *l = List_new();
					if (argc == 1 && args[0].tag == ANY_T_NUM) {
						List_setLength(l, (uint32_t)any_to_num(args[0]), ANY_UNDEF);
					} else {
						for (int i = 0; i < argc; i++) {
							List_push(l, args[i]);
						}
					}
					push(vm, any_obj(l));
					break;
				}
				push(vm, as3_newv(ctor.u.p, argc, args));
				break;
			}
			if (!is_function(ctor)) {
				push(vm, ANY_UNDEF);
				break;
			}
			As3Dict *object = Dict_new();
			Any proto = obj_get(ctor, "prototype");
			if (proto.tag == ANY_T_OBJ) {
				Dict_set(object, any_str(PROTO), proto);
			}
			Any result;
			if (!call_value(vm, ctor, any_obj(object), argc, args, &result)) {
				return false;
			}
			push(vm, any_obj(object)); /* a bytecode constructor's return value is ignored */
			break;
		}
		case 0x94: { /* With: the object first in the scope for its body */
			if (vm->at + 2 > end) {
				return false;
			}
			uint32_t len = rd16(vm->code + vm->at);
			vm->at += 2;
			uint32_t bodyEnd = vm->at + len;
			if (bodyEnd > vm->length) {
				return false;
			}
			Any object = pop(vm);
			if (object.tag == ANY_T_NULL || object.tag == ANY_T_UNDEF) {
				vm->at = bodyEnd; /* Flash: with (null) runs nothing */
				break;
			}
			As3Dict *saved = vm->scope;
			As3Dict *w = Dict_new();
			Dict_set(w, any_str(PROTO), any_obj(saved));
			Dict_set(w, any_str(WITH), object);
			vm->scope = w;
			bool returned = false;
			bool ok = run_to(vm, bodyEnd, &returned);
			vm->scope = saved;
			if (!ok) {
				return false;
			}
			if (returned) {
				return true;
			}
			vm->at = bodyEnd;
			break;
		}
		case 0x8F: { /* Try: flags, sizes, catch variable, then the three bodies */
			if (vm->at + 7 > end) {
				vm->at = end; /* Flash: a short Try is empty */
				break;
			}
			int flags = vm->code[vm->at++];
			uint32_t trySize = rd16(vm->code + vm->at);
			vm->at += 2;
			uint32_t catchSize = rd16(vm->code + vm->at);
			vm->at += 2;
			uint32_t finallySize = rd16(vm->code + vm->at);
			vm->at += 2;
			Any catchVar;
			if (flags & 4) { /* the catch variable is a register */
				if (vm->at >= end) {
					return false;
				}
				catchVar = any_num(vm->code[vm->at++]);
			} else {
				const char *name = (const char *)vm->code + vm->at;
				const char *nul = memchr(name, 0, end - vm->at);
				if (nul == NULL) {
					return false;
				}
				vm->at = (uint32_t)(nul - (const char *)vm->code) + 1;
				catchVar = any_str(name);
			}
			uint32_t tryStart = vm->at, catchStart = tryStart + trySize;
			uint32_t finallyStart = catchStart + catchSize, after = finallyStart + finallySize;
			if (after > vm->length) {
				return false;
			}
			As3Try t;
			bool ok = true, returned = false;
			as3_try_enter(&t);
			if (setjmp(t.jb) == 0) {
				vm->at = tryStart;
				ok = run_to(vm, catchStart, &returned);
				as3_try_leave();
			} else {
				/* the thrown value is t.error; the try has been taken off the stack */
				if ((flags & 1) == 0) { /* no catch block: finally, then the error goes on */
					if (finallySize > 0) {
						bool fret = false;
						vm->at = finallyStart;
						if (!run_to(vm, after, &fret)) {
							return false;
						}
					}
					as3_throw(t.error);
					return true; /* not reached */
				}
				Any e = t.error;
				if (catchVar.tag == ANY_T_NUM) {
					int reg = (int)any_to_num(catchVar);
					if (reg >= 0 && reg < 4) {
						vm->registers[reg] = e;
					}
				} else {
					var_set(vm, name_of(catchVar), e);
				}
				returned = false;
				vm->at = catchStart;
				ok = run_to(vm, finallyStart, &returned);
			}
			if (!ok) {
				return false;
			}
			if (finallySize > 0) {
				bool fret = false;
				vm->at = finallyStart;
				if (!run_to(vm, after, &fret)) {
					return false;
				}
				if (fret) {
					returned = true;
				}
			}
			if (returned) {
				return true;
			}
			vm->at = after;
			break;
		}
		case 0x87: /* StoreRegister: reads the top of the stack, does not pop it (Ruffle pops and pushes back) */
			if (vm->at >= end) {
				return false;
			}
			if (vm->code[vm->at] >= 4) {
				return false; /* more registers than this slice has */
			}
			vm->registers[vm->code[vm->at++]] = Avm1_top(vm);
			break;
		case 0x99: case 0x9D: { /* Jump / If: the offset is from the end of the record */
			if (vm->at + 2 > end) {
				return false;
			}
			int32_t target = (int32_t)end + (int16_t)rd16(vm->code + vm->at);
			if (op == 0x9D && !any_to_bool(pop(vm))) {
				break; /* false: the next action */
			}
			if (target < 0 || (uint32_t)target > vm->length) {
				return true; /* past the block: Flash stops there */
			}
			vm->at = (uint32_t)target;
			continue;
		}
		case 0x9A: { /* GetURL2: url, target (the window, or the argument of an FSCommand) */
			Any target = pop(vm);
			Any url = pop(vm);
			const char *u = any_to_str(url);
			const char *t = any_to_str(target);
			if (u != NULL && strncmp(u, "FSCommand:", 10) == 0) {
				if (vm->fsCommand != NULL) {
					vm->fsCommand(u + 10, t != NULL ? t : "");
				}
			}
			/* another URL: nothing to open on the console */
			break;
		}
		case 0x26: /* Trace */
			as3_trace(any_String(pop(vm)));
			break;
		default:
			fprintf(stderr, "avm1: opcode 0x%02X not translated yet\n", op);
			return false;
		}
		vm->at = end;
	}
	if (vm->at > stop) {
		vm->at = stop; /* a jump out of the body: it ends there */
	}
	return true;
}

bool Avm1_run(Avm1 *vm, const unsigned char *code, uint32_t length)
{
	if (vm->depth == 0) { /* the step budget is for one top-level block, not the VM's life */
		vm->steps = 0;
	}
	vm->code = code;
	vm->length = length;
	vm->at = 0;
	vm->returned = false;
	vm->returnValue = ANY_UNDEF;
	bool returned;
	bool ok = run_to(vm, length, &returned);
	if (!ok) {
		fprintf(stderr, "avm1: stopped at %u of %u\n", vm->at, length);
	}
	vm->returned = returned;
	return ok;
}

/* ---- movie clips and their timelines ------------------------------------------------------------- */

static Avm1Timeline *timeline_of(Any clip)
{
	Any t = is_dict(clip) ? Dict_get(clip.u.p, any_str(CLIP_TIMELINE)) : ANY_UNDEF;
	return t.tag == ANY_T_RAW ? t.u.p : NULL;
}

/* calls the clip's handler of that name (onLoad, onEnterFrame...), when it has one */
static void call_handler(Avm1 *vm, Any clip, const char *name)
{
	Any fn = obj_get(clip, name);
	if (!is_function(fn)) {
		return;
	}
	Any out;
	call_value(vm, fn, clip, 0, NULL, &out);
}

/* a child clip at a depth: made, bound by name, in the display list, its frame 1 run
   (data NULL: an empty clip) */
static Any make_child(Avm1 *vm, Any parent, const char *name, int depth, const Avm1ClipData *data)
{
	Any kid = Avm1Clip_new(vm, parent, name);
	if (data != NULL) {
		Avm1Clip_setTimeline(kid, data->frameCount, data->frameFirst, data->code, data->length,
			data->labels, data->places, data->placeCount);
	}
	Dict_set(kid.u.p, any_str("@depth"), any_num(depth));
	Dict_set(kid.u.p, any_str("@data"), data != NULL ? any_raw((void *)data) : ANY_NULL);
	char depthKey[16];
	snprintf(depthKey, sizeof depthKey, "%d", depth);
	Dict_set(Dict_get(parent.u.p, any_str("@children")).u.p, any_str(as3_strdup(depthKey)), kid);
	Dict_set(parent.u.p, any_str(as3_strdup(name)), kid);
	List_push(Dict_get(parent.u.p, any_str("@childlist")).u.p, kid);
	Any pd = display_of(parent), kd = display_of(kid);
	if (pd.tag == ANY_T_OBJ && kd.tag == ANY_T_OBJ) {
		/* the depth is a z order, not a child index (an approximation until depths are tracked) */
		int index = (int)any_to_num(dyn_get(pd, "numChildren"));
		if (depth < index) {
			index = depth;
		}
		if (index < 0) {
			index = 0;
		}
		Any args[2] = { kd, any_num(index) };
		dyn_callv(pd, "addChildAt", 2, args);
	}
	if (data != NULL) {
		/* DoInitAction first (the clip's onLoad code), then onLoad, then its frame 1 */
		for (int i = 0; i < data->initCount; i++) {
			run_block(vm, kid, data->init[i], data->initLength[i]);
		}
		call_handler(vm, kid, "onLoad");
		Avm1Clip_gotoAndPlay(vm, kid, 1);
	}
	return kid;
}

/* a child clip out of its parent and the display list */
static void remove_child(Avm1 *vm, Any clip)
{
	(void)vm;
	Any parent = obj_get(clip, "_parent");
	if (parent.tag != ANY_T_OBJ) {
		return;
	}
	char depthKey[16];
	snprintf(depthKey, sizeof depthKey, "%d", (int)any_to_num(Dict_get(clip.u.p, any_str("@depth"))));
	Dict_set(Dict_get(parent.u.p, any_str("@children")).u.p, any_str(as3_strdup(depthKey)), ANY_UNDEF);
	const char *nm = any_to_str(Dict_get(clip.u.p, any_str("_name")));
	if (nm != NULL) {
		Dict_set(parent.u.p, any_str(nm), ANY_UNDEF);
	}
	Dict_set(clip.u.p, any_str("@alive"), ANY_UNDEF);
	Any pd = display_of(parent), kd = display_of(clip);
	if (pd.tag == ANY_T_OBJ && kd.tag == ANY_T_OBJ) {
		dyn_callv(pd, "removeChild", 1, &kd);
	}
}

/* the ButtonActionCondition bit of an AS2 handler (SWF19 ButtonActionCondition) */
static uint16_t button_condition(const char *handler)
{
	if (strcmp(handler, "onPress") == 0) {
		return 1 << 2; /* OVER_UP_TO_OVER_DOWN */
	}
	if (strcmp(handler, "onRelease") == 0) {
		return 1 << 3; /* OVER_DOWN_TO_OVER_UP */
	}
	if (strcmp(handler, "onRollOver") == 0) {
		return 1 << 0; /* IDLE_TO_OVER_UP */
	}
	if (strcmp(handler, "onRollOut") == 0) {
		return 1 << 1; /* OVER_UP_TO_IDLE */
	}
	if (strcmp(handler, "onReleaseOutside") == 0) {
		return 1 << 6; /* OUT_DOWN_TO_IDLE */
	}
	return 0;
}

/* The display event -> AS2 handler bridge: the AS3 listener is a function value made
   from a C thunk (any_fn3), with the display object as its self. */
static Any avm1_event_call(void *self, const char *handler)
{
	Any display = self != NULL ? any_obj(self) : ANY_UNDEF;
	Any clip = obj_get(display, "@avm1clip");
	Any vmAny = obj_get(clip, "@vm");
	if (clip.tag != ANY_T_OBJ || vmAny.tag != ANY_T_RAW) {
		return ANY_UNDEF;
	}
	Avm1 *vm2 = (Avm1 *)vmAny.u.p;
	Any btn = Dict_get(clip.u.p, any_str("@button"));
	if (btn.tag == ANY_T_RAW) { /* a button: its action records for this event */
		const Avm1ButtonData *bd = btn.u.p;
		uint16_t cond = button_condition(handler);
		for (int i = 0; i < bd->recordCount; i++) {
			if ((bd->conditions[i] & cond) != 0) {
				run_block(vm2, clip, bd->code[i], bd->length[i]);
			}
		}
	}
	Any fn = obj_get(clip, handler);
	if (!is_function(fn)) {
		return ANY_UNDEF;
	}
	Any out;
	call_value(vm2, fn, clip, 0, NULL, &out);
	return ANY_UNDEF;
}

static Any avm1_on_press(void *self, int argc, const Any *argv)
{
	(void)argc, (void)argv;
	return avm1_event_call(self, "onPress");
}

static Any avm1_on_release(void *self, int argc, const Any *argv)
{
	(void)argc, (void)argv;
	return avm1_event_call(self, "onRelease");
}

static Any avm1_on_roll_over(void *self, int argc, const Any *argv)
{
	(void)argc, (void)argv;
	return avm1_event_call(self, "onRollOver");
}

static Any avm1_on_roll_out(void *self, int argc, const Any *argv)
{
	(void)argc, (void)argv;
	return avm1_event_call(self, "onRollOut");
}

/* the AS2 selection getters: the AS3 TextField's properties */
static Any text_selection(Any thisArg, const char *name)
{
	Any tf = is_dict(thisArg) ? Dict_get(thisArg.u.p, any_str("@text")) : ANY_UNDEF;
	return tf.tag == ANY_T_OBJ ? dyn_get(tf, name) : any_num(0);
}

static Any clip_getBeginIndex(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return text_selection(thisArg, "selectionBeginIndex");
}

static Any clip_getEndIndex(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return text_selection(thisArg, "selectionEndIndex");
}

static Any clip_getCaretIndex(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return text_selection(thisArg, "caretIndex");
}

/* MovieClip.getDepth() */static Any clip_getDepth(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return is_dict(thisArg) ? Dict_get(thisArg.u.p, any_str("@depth")) : any_num(0);
}

/* MovieClip.removeTextField() (of a createTextField clip) */
static Any clip_removeTextField(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	remove_child(vm, thisArg);
	return ANY_UNDEF;
}

/* MovieClip.createEmptyMovieClip(name, depth) */static Any clip_createEmpty(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	const char *n = argc > 0 ? any_to_str(args[0]) : NULL;
	if (n == NULL) {
		return ANY_UNDEF;
	}
	return make_child(vm, thisArg, n, argc > 1 ? (int)any_to_num(args[1]) : 0, NULL);
}

/* MovieClip.removeMovieClip() */static Any clip_remove(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	remove_child(vm, thisArg);
	return ANY_UNDEF;
}

/* MovieClip.duplicateMovieClip(name, depth): a copy of the clip (its timeline data and frame) */
static Any clip_duplicate(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	const char *name = argc > 0 ? any_to_str(args[0]) : NULL;
	if (name == NULL) {
		return ANY_UNDEF;
	}
	int depth = argc > 1 ? (int)any_to_num(args[1]) : 0;
	Any parent = obj_get(thisArg, "_parent");
	if (parent.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any d = is_dict(thisArg) ? Dict_get(thisArg.u.p, any_str("@data")) : ANY_UNDEF;
	const Avm1ClipData *data = d.tag == ANY_T_RAW ? d.u.p : NULL;
	Any kid = make_child(vm, parent, name, depth, data);
	Avm1Timeline *src = timeline_of(thisArg), *dst = timeline_of(kid);
	if (src != NULL && dst != NULL) {
		dst->current = src->current;
		run_frame(vm, kid, dst);
	}
	return kid;
}

/* MovieClip.swapDepths(target): with another clip (or the clip at that depth) of the same parent */
static Any clip_swapDepths(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any parent = obj_get(thisArg, "_parent");
	if (parent.tag != ANY_T_OBJ || argc < 1 || !is_dict(parent)) {
		return ANY_UNDEF;
	}
	As3Dict *kids = Dict_get(parent.u.p, any_str("@children")).u.p;
	Any other = args[0];
	if (other.tag != ANY_T_OBJ) { /* a depth number */
		char key[16];
		snprintf(key, sizeof key, "%d", (int)any_to_num(other));
		other = Dict_get(kids, any_str(key));
	}
	if (other.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any p2 = obj_get(other, "_parent");
	if (p2.tag != ANY_T_OBJ || p2.u.p != parent.u.p) {
		return ANY_UNDEF; /* only siblings */
	}
	int d1 = (int)any_to_num(Dict_get(thisArg.u.p, any_str("@depth")));
	int d2 = (int)any_to_num(Dict_get(other.u.p, any_str("@depth")));
	if (d1 == d2) {
		return ANY_UNDEF;
	}
	char k1[16], k2[16];
	snprintf(k1, sizeof k1, "%d", d1);
	snprintf(k2, sizeof k2, "%d", d2);
	Dict_set(kids, any_str(k1), other);
	Dict_set(kids, any_str(k2), thisArg);
	Dict_set(thisArg.u.p, any_str("@depth"), any_num(d2));
	Dict_set(other.u.p, any_str("@depth"), any_num(d1));
	Any pd = display_of(parent), dd1 = display_of(thisArg), dd2 = display_of(other);
	if (pd.tag == ANY_T_OBJ && dd1.tag == ANY_T_OBJ && dd2.tag == ANY_T_OBJ) {
		Any sw[2] = { dd1, dd2 };
		dyn_callv(pd, "swapChildren", 2, sw);
	}
	return ANY_UNDEF;
}

/* the AS2 TextField properties that are the AS3 TextField's, unchanged */
static bool text_property_name(const char *name)
{
	static const char *const names[] = {"text", "htmlText", "border", "background", "wordWrap", "multiline",
		"autoSize", "selectable", "maxChars", "restrict", "type", "textColor", "embedFonts"};
	for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) {
		if (strcmp(name, names[i]) == 0) {
			return true;
		}
	}
	return false;
}

/* MovieClip.createTextField(name, depth, x, y, width, height) */
static Any clip_createTextField(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (argc < 6 || any_to_str(args[0]) == NULL) {
		return ANY_UNDEF;
	}
	Any kid = make_child(vm, thisArg, any_to_str(args[0]), (int)any_to_num(args[1]), NULL);
	const As3Class *tfClass = as3_class_named("TextField");
	if (tfClass == NULL) {
		return kid;
	}
	Any tf = as3_newv(tfClass, 0, NULL);
	if (tf.tag != ANY_T_OBJ) {
		return kid;
	}
	dyn_set(tf, "x", any_num(any_to_num(args[2])));
	dyn_set(tf, "y", any_num(any_to_num(args[3])));
	dyn_set(tf, "width", any_num(any_to_num(args[4])));
	dyn_set(tf, "height", any_num(any_to_num(args[5])));
	Any kd = display_of(kid);
	if (kd.tag == ANY_T_OBJ) {
		dyn_callv(kd, "addChild", 1, &tf);
	}
	Dict_set(kid.u.p, any_str("@text"), tf); /* the AS2 TextField properties go here */
	return kid;
}

/* MovieClip.attachMovie(linkage, name, depth) */static Any clip_attach(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	const char *link = argc > 0 ? any_to_str(args[0]) : NULL;
	const char *name = argc > 1 ? any_to_str(args[1]) : NULL;
	if (link == NULL || name == NULL) {
		return ANY_UNDEF;
	}
	int depth = argc > 2 ? (int)any_to_num(args[2]) : 0;
	int id = -1;
	for (int i = 0; i < vm->symbolCount; i++) {
		if (strcmp(vm->symbols[i].name, link) == 0) {
			id = vm->symbols[i].id;
			break;
		}
	}
	for (int i = 0; i < vm->movieCount; i++) {
		if (vm->movie[i].id == id) {
			return make_child(vm, thisArg, name, depth, &vm->movie[i]);
		}
	}
	return ANY_UNDEF;
}

/* runs the current frame's scripts with the clip as scope (its own stack) */
static void run_frame(Avm1 *vm, Any clip, Avm1Timeline *t)
{
	if (t->code == NULL || t->current < 1 || t->current > t->count) {
		return;
	}
	Dict_set(clip.u.p, any_str("_currentframe"), any_num(t->current));
	/* the frame's place objects: a sprite is made (its frame 1 runs), a depth is emptied */
	As3Dict *kids = Dict_get(clip.u.p, any_str("@children")).u.p;
	for (int i = 0; i < t->placeCount; i++) {
		const Avm1Place *pl = &t->places[i];
		if (pl->frame != t->current) {
			continue;
		}
		char depthKey[16];
		snprintf(depthKey, sizeof depthKey, "%d", pl->depth);
		Any old = Dict_get(kids, any_str(depthKey));
		if (pl->id == 0) {
			if (old.tag == ANY_T_OBJ) {
				remove_child(vm, old);
			}
			continue;
		}
		if (old.tag == ANY_T_OBJ) {
			continue; /* a changed place: the clip stays */
		}
		const Avm1ClipData *data = NULL;
		for (int k = 0; k < vm->movieCount; k++) {
			if (vm->movie[k].id == pl->id) {
				data = &vm->movie[k];
				break;
			}
		}
		const Avm1ButtonData *button = NULL;
		for (int k = 0; k < vm->buttonCount; k++) {
			if (vm->buttons[k].id == pl->id) {
				button = &vm->buttons[k];
				break;
			}
		}
		if (data == NULL && button == NULL) {
			continue; /* a shape: not a clip (no drawing yet) */
		}
		char name[64];
		snprintf(name, sizeof name, "%s", pl->name != NULL ? pl->name : "");
		if (name[0] == 0) {
			snprintf(name, sizeof name, "depth%d", pl->depth);
		}
		Any kid = make_child(vm, clip, name, pl->depth, data);
		if (button != NULL) {
			Dict_set(kid.u.p, any_str("@button"), any_raw((void *)button));
		}
		/* the place matrix: where and how large the clip starts */
		obj_set(kid, "_x", any_num(pl->x));
		obj_set(kid, "_y", any_num(pl->y));
		obj_set(kid, "_xscale", any_num(pl->sx * 100));
		obj_set(kid, "_yscale", any_num(pl->sy * 100));
	}
	for (int32_t b = t->first[t->current - 1]; b < t->first[t->current]; b++) {
		if (run_block(vm, clip, t->code[b], t->length[b])) {
			break;
		}
	}
}

/* one action block of the clip on its own stack: true when a Return/End ended it */
static bool run_block(Avm1 *vm, Any clip, const unsigned char *code, uint32_t length)
{
	if (code == NULL) {
		return false;
	}
	As3List *savedStack = vm->stack;
	As3Dict *savedScope = vm->scope;
	Any savedThis = vm->thisArg;
	const unsigned char *savedCode = vm->code;
	uint32_t savedAt = vm->at, savedLength = vm->length;
	Any savedReturn = vm->returnValue;
	bool savedReturned = vm->returned;
	vm->stack = List_new();
	vm->scope = clip.u.p;
	vm->thisArg = clip; /* a frame script's this is the clip */
	vm->code = code;
	vm->length = length;
	vm->at = 0;
	if (vm->depth == 0) {
		vm->steps = 0;
	}
	bool returned = false;
	run_to(vm, vm->length, &returned);
	vm->stack = savedStack;
	vm->scope = savedScope;
	vm->thisArg = savedThis;
	vm->code = savedCode;
	vm->at = savedAt;
	vm->length = savedLength;
	vm->returnValue = savedReturn;
	vm->returned = savedReturned;
	return returned;
}

static int frame_of(Avm1Timeline *t, Any v)
{
	if (v.tag == ANY_T_NUM) {
		return (int)v.u.n;
	}
	if (v.tag == ANY_T_STR && t->labels != NULL) {
		for (int i = 0; i < t->count; i++) {
			if (t->labels[i] != NULL && strcmp(t->labels[i], v.u.s) == 0) {
				return i + 1;
			}
		}
	}
	return 1;
}

static Any clip_play(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		t->playing = true;
	}
	return ANY_UNDEF;
}

static Any clip_stop(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		t->playing = false;
	}
	return ANY_UNDEF;
}

static Any clip_gotoAndStop(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		int frame = argc > 0 ? frame_of(t, args[0]) : 1;
		t->current = frame < 1 ? 1 : frame > t->count ? t->count : frame;
		t->playing = false;
		run_frame(vm, thisArg, t);
	}
	return ANY_UNDEF;
}

static Any clip_gotoAndPlay(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		int frame = argc > 0 ? frame_of(t, args[0]) : 1;
		t->current = frame < 1 ? 1 : frame > t->count ? t->count : frame;
		t->playing = true;
		run_frame(vm, thisArg, t);
	}
	return ANY_UNDEF;
}

Any Avm1Clip_new(Avm1 *vm, Any parent, const char *name)
{
	As3Dict *clip = Dict_new();
	As3Dict *proto = Dict_new();
	Dict_set(proto, any_str("play"), make_native("play", clip_play));
	Dict_set(proto, any_str("stop"), make_native("stop", clip_stop));
	Dict_set(proto, any_str("gotoAndStop"), make_native("gotoAndStop", clip_gotoAndStop));
	Dict_set(proto, any_str("gotoAndPlay"), make_native("gotoAndPlay", clip_gotoAndPlay));
	Dict_set(proto, any_str("createEmptyMovieClip"), make_native("createEmptyMovieClip", clip_createEmpty));
	Dict_set(proto, any_str("removeMovieClip"), make_native("removeMovieClip", clip_remove));
	Dict_set(proto, any_str("attachMovie"), make_native("attachMovie", clip_attach));
	Dict_set(proto, any_str("createTextField"), make_native("createTextField", clip_createTextField));
	Dict_set(proto, any_str("removeTextField"), make_native("removeTextField", clip_removeTextField));
	Dict_set(proto, any_str("getDepth"), make_native("getDepth", clip_getDepth));
	Dict_set(proto, any_str("getBeginIndex"), make_native("getBeginIndex", clip_getBeginIndex));
	Dict_set(proto, any_str("getEndIndex"), make_native("getEndIndex", clip_getEndIndex));
	Dict_set(proto, any_str("getCaretIndex"), make_native("getCaretIndex", clip_getCaretIndex));
	Dict_set(proto, any_str("duplicateMovieClip"), make_native("duplicateMovieClip", clip_duplicate));
	Dict_set(proto, any_str("swapDepths"), make_native("swapDepths", clip_swapDepths));
	Dict_set(proto, any_str(PROTO), any_obj(vm->objectProto)); /* Object.prototype at the root */
	Dict_set(clip, any_str(PROTO), any_obj(proto));
	Dict_set(clip, any_str("_name"), any_str(as3_strdup(name))); /* a caller's buffer is not a GC string */
	Dict_set(clip, any_str("_currentframe"), any_num(1));
	Dict_set(clip, any_str("_totalframes"), any_num(0));
	Dict_set(clip, any_str("@children"), any_obj(Dict_new())); /* depth -> clip placed there */
	Dict_set(clip, any_str("@childlist"), any_obj(List_new())); /* the same, in placing order */
	Dict_set(clip, any_str("@alive"), any_bool(true));
	if (parent.tag == ANY_T_OBJ) {
		Dict_set(clip, any_str("_parent"), parent);
		Any root = obj_get(parent, "_root");
		Dict_set(clip, any_str("_root"), root.tag == ANY_T_UNDEF ? parent : root);
	} else {
		Dict_set(clip, any_str("_parent"), ANY_NULL);
		Dict_set(clip, any_str("_root"), any_obj(clip));
	}
	/* the visible side: an AS3 MovieClip, when the program has one (the runtime names no class
	   in its types; it is looked up) */
	const As3Class *mcClass = as3_class_named("MovieClip");
	if (mcClass != NULL) {
		Any d = as3_newv(mcClass, 0, NULL);
		if (d.tag == ANY_T_OBJ) {
			Dict_set(clip, any_str(DISPLAY), d);
			Dict_set(clip, any_str("@vm"), any_raw(vm));
			dyn_set(d, "@avm1clip", any_obj(clip));
			Any args[2] = { any_str("mouseDown"), any_fn3(d.u.p, (void *)avm1_on_press, avm1_on_press) };
			dyn_callv(d, "addEventListener", 2, args);
			args[0] = any_str("mouseUp");
			args[1] = any_fn3(d.u.p, (void *)avm1_on_release, avm1_on_release);
			dyn_callv(d, "addEventListener", 2, args);
			args[0] = any_str("mouseOver");
			args[1] = any_fn3(d.u.p, (void *)avm1_on_roll_over, avm1_on_roll_over);
			dyn_callv(d, "addEventListener", 2, args);
			args[0] = any_str("mouseOut");
			args[1] = any_fn3(d.u.p, (void *)avm1_on_roll_out, avm1_on_roll_out);
			dyn_callv(d, "addEventListener", 2, args);
		}
	}
	return any_obj(clip);
}

void Avm1Clip_setTimeline(Any clip, int frameCount, const int32_t *frameFirst,
	const unsigned char *const *code, const uint32_t *length, const char *const *labels,
	const Avm1Place *places, int placeCount)
{
	if (!is_dict(clip)) {
		return;
	}
	Avm1Timeline *t = as3_alloc(sizeof *t);
	t->count = frameCount;
	t->current = 1;
	t->playing = true;
	t->first = frameFirst;
	t->code = code;
	t->length = length;
	t->labels = labels;
	t->places = places;
	t->placeCount = placeCount;
	Dict_set(clip.u.p, any_str(CLIP_TIMELINE), any_raw(t));
	Dict_set(clip.u.p, any_str("_totalframes"), any_num(frameCount));
}

void Avm1Clip_gotoAndStop(Avm1 *vm, Any clip, int frame)
{
	Avm1Timeline *t = timeline_of(clip);
	if (t == NULL) {
		return;
	}
	t->current = frame < 1 ? 1 : frame > t->count ? t->count : frame;
	t->playing = false;
	run_frame(vm, clip, t);
}

void Avm1Clip_gotoAndPlay(Avm1 *vm, Any clip, int frame)
{
	Avm1Timeline *t = timeline_of(clip);
	if (t == NULL) {
		return;
	}
	t->current = frame < 1 ? 1 : frame > t->count ? t->count : frame;
	t->playing = true;
	run_frame(vm, clip, t);
}

bool Avm1Clip_advance(Avm1 *vm, Any clip)
{
	Avm1Timeline *t = timeline_of(clip);
	if (t == NULL) {
		return false;
	}
	As3List *kidList = Dict_get(clip.u.p, any_str("@childlist")).u.p;
	uint32_t before = kidList->length; /* a child placed now has just run its frame 1: it waits */
	if (t->playing) {
		t->current = t->current < t->count ? t->current + 1 : 1;
		run_frame(vm, clip, t);
	}
	call_handler(vm, clip, "onEnterFrame"); /* every frame, stopped timeline or not */
	for (uint32_t i = 0; i < before; i++) {
		Any kid = List_get(kidList, (int32_t)i);
		if (kid.tag == ANY_T_OBJ && Dict_get(kid.u.p, any_str("@alive")).tag != ANY_T_UNDEF) {
			Avm1Clip_advance(vm, kid);
		}
	}
	return true;
}

/* ---- a movie from the C data avm1c.py writes ---------------------------------------------------- */

Any Avm1Movie_new(Avm1 *vm, const Avm1ClipData *clips, int count)
{
	vm->movie = clips;
	vm->movieCount = count;
	const Avm1ClipData *rootData = NULL;
	for (int i = 0; i < count; i++) {
		if (clips[i].id == 0) {
			rootData = &clips[i];
			break;
		}
	}
	if (rootData == NULL) {
		return ANY_UNDEF;
	}
	Any root = Avm1Clip_new(vm, ANY_UNDEF, "_root");
	Avm1Clip_setTimeline(root, rootData->frameCount, rootData->frameFirst, rootData->code,
		rootData->length, rootData->labels, rootData->places, rootData->placeCount);
	Avm1Clip_gotoAndPlay(vm, root, 1); /* a movie starts playing its frame 1 */
	return root;
}

bool Avm1Movie_advance(Avm1 *vm, Any movie)
{
	return Avm1Clip_advance(vm, movie);
}

void Avm1Movie_setSymbols(Avm1 *vm, const Avm1Symbol *symbols, int count)
{
	vm->symbols = symbols;
	vm->symbolCount = count;
}

void Avm1Movie_setButtons(Avm1 *vm, const Avm1ButtonData *buttons, int count)
{
	vm->buttons = buttons;
	vm->buttonCount = count;
}
