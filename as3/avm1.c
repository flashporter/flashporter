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
	int count, current, displayed;
	bool playing, removedChildren;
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
static Avm1Timeline *timeline_of(Any clip);
static int frame_of(Avm1Timeline *t, Any v);
static void remove_child(Avm1 *vm, Any clip);
static void run_block(Avm1 *vm, Any clip, const unsigned char *code, uint32_t length);
static void run_frame(Avm1 *vm, Any clip, Avm1Timeline *t);
#define PROTO "__proto__"
#define WITH "@avm1with"
#define DISPLAY "@display"

static bool is_dict(Any a)
{
	return a.tag == ANY_T_OBJ && ((const As3Object *)a.u.p)->klass == &As3Dict_class;
}

/* AS2 aliases use the same monomorphic field sites as generated AS3.
   Getters and setters have separate cache entries. */
typedef struct ClipProperty {
	const char *key, *field;
	bool percent;
	As3DynSite read, write;
} ClipProperty;

static ClipProperty *display_property(const char *name)
{
	if (name[0] != '_') {
		return NULL;
	}
	static ClipProperty fields[] = {
		{"_x", "x", false}, {"_y", "y", false},
		{"_xscale", "scaleX", true}, {"_yscale", "scaleY", true},
		{"_alpha", "alpha", true}, {"_visible", "visible", false},
		{"_rotation", "rotation", false}, {"_width", "width", false}, {"_height", "height", false}
	};
	for (unsigned i = 0; i < sizeof fields / sizeof fields[0]; i++) {
		if (name[1] == fields[i].key[1] && strcmp(name, fields[i].key) == 0) {
			return &fields[i];
		}
	}
	return NULL;
}

static Any display_of(Any clip)
{
	return is_dict(clip) ? Dict_gets(clip.u.p, DISPLAY) : ANY_UNDEF;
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
	/* The operand stack is a plain, private Array with no backing buffer. */
	As3List *stack = vm->stack;
	if (stack->length == 0) {
		return ANY_UNDEF;
	}
	uint32_t at = --stack->length;
	Any value = LIST_AT(stack, at);
	LIST_PUT(stack, at, ANY_UNDEF);
	return value;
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

/* Repeated reads of the same constant on clips with the same layout.
   The hint never retains a GC pointer. Validate against the current keys
   after deletion, reinsertion or a change of receiver. */
static bool own_member(const As3Dict *d, const char *name, Any *out)
{
	static uint32_t hints[2048];
	uintptr_t id = (uintptr_t)name;
	uint32_t *hint = &hints[(id ^ (id >> 11)) & 2047];
	uint32_t i = *hint;
	if (!d->weakKeys && i < d->length && d->keys[i] != NULL &&
		(d->keys[i] == name || strcmp(d->keys[i], name) == 0)) {
		*out = d->values[i];
		return true;
	}
	return Dict_tryGet(d, name, out, hint);
}

static Any obj_get(Any object, const char *name)
{
	Any disp = name[0] == '_' ? display_of(object) : ANY_UNDEF;
	if (disp.tag == ANY_T_OBJ && (!strcmp(name, "_xmouse") || !strcmp(name, "_ymouse"))) {
		return dyn_get(disp, name[1] == 'x' ? "mouseX" : "mouseY");
	}
	ClipProperty *dp = display_property(name);
	if (disp.tag == ANY_T_OBJ && dp != NULL) { /* _x is the display object's x... */
		Any v = dyn_get_site(&dp->read, AS3_SCOPE_ALL, disp, dp->field);
		return dp->percent ? any_num(any_to_num(v) * 100) : v;
	}
	Any tf = is_dict(object) && text_property_name(name) ? Dict_gets(object.u.p, "@text") : ANY_UNDEF;
	if (tf.tag == ANY_T_OBJ) { /* an AS2 TextField property */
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
	if (is_dict(object) && strchr("nflpca", name[0])) { /* initials of xml_dom_property names */
		Any wrapped = Dict_gets(object.u.p, "@xml");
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
		Any own;
		if (own_member(d, name, &own)) {
			return own;
		}
		object = Dict_gets(d, PROTO);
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
	Any disp = name[0] == '_' ? display_of(object) : ANY_UNDEF;
	ClipProperty *dp = display_property(name);
	if (disp.tag == ANY_T_OBJ && dp != NULL) { /* _x = 10 is x = 10 on the display object */
		dyn_set_site(&dp->write, AS3_SCOPE_ALL, disp, dp->field, dp->percent ? any_num(any_to_num(value) / 100) : value);
		return;
	}
	Any tf = is_dict(object) && text_property_name(name) ? Dict_gets(object.u.p, "@text") : ANY_UNDEF;
	if (tf.tag == ANY_T_OBJ) { /* an AS2 TextField property */
		dyn_set(tf, name, value);
		return;
	}
	Any owner = is_dict(object) ? Dict_gets(object.u.p, "@xmlowner") : ANY_UNDEF;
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
	for (Any o = any_obj(vm->scope); is_dict(o) && guard++ < 1000; o = Dict_gets(o.u.p, PROTO)) {
		Any target = Dict_gets(o.u.p, WITH);
		if (target.tag != ANY_T_UNDEF) {
			Any v = obj_get(target, name);
			if (v.tag != ANY_T_UNDEF) {
				return v;
			}
		}
		if (display_property(name) && Dict_has(o.u.p, DISPLAY)) {
			return obj_get(o, name);
		}
		Any own;
		if (own_member(o.u.p, name, &own)) {
			return own;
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
	for (Any o = any_obj(vm->scope); is_dict(o) && guard++ < 1000; o = Dict_gets(o.u.p, PROTO)) {
		Any target = Dict_gets(o.u.p, WITH);
		if (target.tag != ANY_T_UNDEF && obj_get(target, name).tag != ANY_T_UNDEF) {
			obj_set(target, name, value);
			return;
		}
		/* SetVariable creates unqualified names on the enclosing target.
		   DefineLocal still writes into the current activation. */
		if (Dict_has(o.u.p, "@childlist")) {
			obj_set(o, name, value);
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
	int id = (int)any_to_num(Dict_gets(thisArg.u.p, "@soundId"));
	if (id < 0) {
		return ANY_UNDEF;
	}
	Number offset = argc > 0 ? any_to_num(args[0]) : 0;
	int loops = argc > 1 ? (int)any_to_num(args[1]) : 1;
	Number volume = any_to_num(Dict_gets(thisArg.u.p, "@volume"));
	Number pan = any_to_num(Dict_gets(thisArg.u.p, "@pan"));
	Dict_set(thisArg.u.p, any_str("@voice"), any_num(vm->sound->play(id, offset, loops, volume, pan)));
	return ANY_UNDEF;
}

static Any sound_stop(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)argc, (void)args;
	if (thisArg.tag != ANY_T_OBJ || vm->sound == NULL || vm->sound->stop == NULL) {
		return ANY_UNDEF;
	}
	int voice = (int)any_to_num(Dict_gets(thisArg.u.p, "@voice"));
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
	int voice = (int)any_to_num(Dict_gets(thisArg.u.p, "@voice"));
	if (voice >= 0 && vm->sound != NULL && vm->sound->setVolume != NULL) {
		vm->sound->setVolume(voice, v);
	}
	return ANY_UNDEF;
}

static Any sound_getVolume(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return thisArg.tag == ANY_T_OBJ ? Dict_gets(thisArg.u.p, "@volume") : any_num(0);
}

static Any sound_setPan(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	if (thisArg.tag != ANY_T_OBJ || argc < 1) {
		return ANY_UNDEF;
	}
	Number p = any_to_num(args[0]);
	p = p < -100 ? -100 : p > 100 ? 100 : p;
	Dict_set(thisArg.u.p, any_str("@pan"), any_num(p));
	int voice = (int)any_to_num(Dict_gets(thisArg.u.p, "@voice"));
	if (voice >= 0 && vm->sound != NULL && vm->sound->setPan != NULL) {
		vm->sound->setPan(voice, p);
	}
	return ANY_UNDEF;
}

static Any sound_getPan(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	return thisArg.tag == ANY_T_OBJ ? Dict_gets(thisArg.u.p, "@pan") : any_num(0);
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
	Any wrapped = is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@xml") : ANY_UNDEF;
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
	vm->registerCount = 4;
	vm->registers = as3_alloc(sizeof(Any) * 4);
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
	vm->program = NULL;
	vm->compiledSteps = 0;
	vm->library = NULL;
	vm->librarySize = 0;
	vm->symbols = NULL;
	vm->symbolCount = 0;
	vm->buttons = NULL;
	vm->buttonCount = 0;
	vm->keyDown = NULL;
	vm->picture = NULL;
	vm->movieBytes = 1; /* a complete in-memory fixture without a file */
	vm->fsCommand = NULL;
	vm->global = Dict_new();
	/* Object.prototype: the root of every AS2 object, and the Object constructor in _global */
	vm->objectProto = Dict_new();
	vm->clipProto = NULL;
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
	Any math = Dict_gets(vm->global, "Math");
	if (math.tag == ANY_T_CLASS) {
		static const char *const funcs[] = {"abs", "max", "min", "floor", "ceil", "round", "random", "sqrt",
			"pow", "sin", "cos", "tan", "atan2", "exp", "log"};
		for (unsigned i = 0; i < sizeof funcs / sizeof funcs[0]; i++) {
			dyn_set(math, funcs[i], as3_math_fn(funcs[i]));
		}
		dyn_set(math, "PI", any_num(3.141592653589793));
	}
	Any stringClass = Dict_gets(vm->global, "String");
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
static Any target_of(Avm1 *vm, Any v, Any current)
{
	if (v.tag == ANY_T_STR && v.u.s && !v.u.s[0]) {
		return current;
	}
	return v.tag == ANY_T_STR ? var_get(vm, v.u.s) : v;
}

Any Avm1_loadProperty(Avm1 *vm, Any current, Any target, Any index)
{
	int i = AS3_INT(any_to_num(index));
	return i >= 0 && i < (int)(sizeof PROPERTY_NAMES / sizeof PROPERTY_NAMES[0])
		? obj_get(target_of(vm, target, current), PROPERTY_NAMES[i]) : ANY_UNDEF;
}

void Avm1_storeProperty(Avm1 *vm, Any current, Any target, Any index, Any value)
{
	int i = AS3_INT(any_to_num(index));
	if (i >= 0 && i < (int)(sizeof PROPERTY_NAMES / sizeof PROPERTY_NAMES[0])) {
		obj_set(target_of(vm, target, current), PROPERTY_NAMES[i], value);
	}
}

Any Avm1_less(Any a, Any b)
{
	return any_bool(a.tag == ANY_T_STR && b.tag == ANY_T_STR
		? as3_str_compare(a.u.s, b.u.s) < 0 : any_to_num(a) < any_to_num(b));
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
			push(vm, Avm1_pushNumber(code + vm->at, false));
			vm->at += 4;
			break;
		}
		case 2: push(vm, ANY_NULL); break;
		case 3: push(vm, ANY_UNDEF); break;
		case 4: /* Register */
			if (vm->at >= end) {
				return false;
			}
			if (code[vm->at] >= vm->registerCount) {
				return false; /* outside this activation */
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
			push(vm, Avm1_pushNumber(code + vm->at, true));
			vm->at += 8;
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
	Any code = Dict_gets(v.u.p, FN_CODE);
	return (code.tag == ANY_T_RAW) || Dict_gets(v.u.p, FN_NATIVE).tag == ANY_T_RAW;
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
	Any nat = Dict_gets(fd, FN_NATIVE);
	if (nat.tag == ANY_T_RAW) { /* a native (engine) function: the clip methods... */
		*out = ((Avm1Native)nat.u.p)(vm, thisArg, argc, args);
		return true;
	}
	Any pm = Dict_gets(fd, FN_PARAMS);
	if (pm.tag != ANY_T_OBJ || !as3_is_list_class(((As3Object *)pm.u.p)->klass)) {
		return false;
	}
	As3List *params = pm.u.p;
	/* the caller's frame */
	As3List *savedStack = vm->stack;
	As3Dict *savedScope = vm->scope;
	Any savedThis = vm->thisArg, *savedRegs = vm->registers;
	int savedCount = vm->registerCount;
	As3List *savedArgs = vm->arguments, *savedPool = vm->constantPool;
	const unsigned char *savedCode = vm->code;
	uint32_t savedAt = vm->at, savedLength = vm->length;
	Any savedReturn = vm->returnValue;
	bool savedReturned = vm->returned;

	/* the new one: a local scope over the captured one */
	vm->depth++;
	vm->stack = List_new();
	As3Dict *local = Dict_new();
	int flags = (int)any_to_num(Dict_gets(fd, FN_FLAGS));
	Dict_set(local, any_str(PROTO), Dict_gets(fd, FN_SCOPE));
	/* the this keyword: the caller's when this/suppress this is asked (Ruffle function.rs:351) */
	Dict_set(local, any_str("this"), (flags & 3) ? savedThis : thisArg);
	vm->scope = local;
	vm->thisArg = thisArg;
	As3List *argument = NULL;
	if ((flags & 8) == 0 || (flags & 4)) {
		argument = List_new();
		for (int i = 0; i < argc; i++) {
			List_push(argument, args[i]);
		}
	}
	vm->arguments = argument;
	Any pool = Dict_gets(fd, FN_POOL);
	vm->constantPool = pool.tag == ANY_T_OBJ ? pool.u.p : NULL;
	/* registers: a DefineFunction runs on the caller's (the global set); a DefineFunction2 has
	   its own, undefined, then preloaded in Ruffle's order (function.rs:360-384) */
	int regCount = (int)any_to_num(Dict_gets(fd, FN_REGCOUNT));
	/* Register zero is separate from the numbered locals. Keep the four
	   baseline registers for the packed function metadata. */
	vm->registerCount = regCount < 0 ? savedCount : regCount < 4 ? 4 : regCount + 1;
	vm->registers = as3_alloc(sizeof(Any) * (size_t)vm->registerCount);
	for (int i = 0; i < vm->registerCount; i++) {
		vm->registers[i] = regCount < 0 ? savedRegs[i] : ANY_UNDEF;
	}
	Any owner = (flags & (64 | 128)) ? Dict_gets(fd, FN_SCOPE) : ANY_UNDEF;
	for (int i = 0; i < 64 && is_dict(owner) && !Dict_has(owner.u.p, "_root"); i++) {
		owner = Dict_gets(owner.u.p, PROTO);
	}
	int r = 1;
	if (flags & 1) {
		vm->registers[r++] = thisArg;
	}
	if (flags & 4) {
		vm->registers[r++] = any_obj(argument);
	}
	if (flags & 16) {
		r++; /* super is not implemented, but still has a slot */
	}
	if ((flags & 64) && r < vm->registerCount) {
		vm->registers[r++] = obj_get(owner, "_root");
	}
	if ((flags & 128) && r < vm->registerCount) {
		vm->registers[r++] = obj_get(owner, "_parent");
	}
	if ((flags & 256) && r < vm->registerCount) {
		vm->registers[r] = any_obj(vm->global);
	}
	/* Named parameters use register zero. */
	for (int i = 0; i < (int)params->length / 2; i++) {
		Any pn = List_get(params, i * 2);
		int reg = (int)any_to_num(List_get(params, i * 2 + 1));
		Any v = i < argc ? args[i] : ANY_UNDEF;
		if (reg > 0 && reg < vm->registerCount) {
			vm->registers[reg] = v;
		} else if (pn.tag != ANY_T_UNDEF) {
			Dict_set(local, any_str(name_of(pn)), v);
		}
	}
	if ((flags & 4) == 0 && (flags & 8) == 0) {
		Dict_set(local, any_str("arguments"), any_obj(argument));
	}
	vm->code = (const unsigned char *)Dict_gets(fd, FN_CODE).u.p;
	vm->length = (uint32_t)any_to_num(Dict_gets(fd, FN_LEN));
	vm->at = 0;
	vm->returned = false;
	vm->returnValue = ANY_UNDEF;
	bool ok = Avm1_run(vm, vm->code, vm->length);
	*out = vm->returnValue;

	/* back to the caller */
	vm->stack = savedStack;
	vm->scope = savedScope;
	vm->thisArg = savedThis;
	vm->registers = savedRegs;
	vm->registerCount = savedCount;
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

Any Avm1_pushNumber(const unsigned char *p, bool wide)
{
	if (!wide) {
		float value;
		memcpy(&value, p, sizeof value);
		return any_num(value);
	}
	uint64_t bits;
	memcpy(&bits, p, sizeof bits);
	bits = (bits << 32) | (bits >> 32);
	double value;
	memcpy(&value, &bits, sizeof value);
	return any_num(value);
}

bool Avm1_callFunction(Avm1 *vm)
{
	const char *n = name_of(pop(vm));
	int argc = (int)any_to_num(pop(vm));
	if (argc < 0 || argc > (int)vm->stack->length) {
		return false;
	}
	Any small[4];
	Any *args = argc > 4 ? as3_alloc(sizeof(Any) * (size_t)argc) : argc ? small : NULL;
	for (int i = 0; i < argc; i++) {
		args[i] = pop(vm); /* the top first: the bytecode pushes the last argument first */
	}
	Any result;
	/* A method invoked by name must receive the target clip, not
	   the activation dictionary of the enclosing function. */
	Any receiver = any_obj(vm->scope);
	for (int i = 0; i < 64 && is_dict(receiver) && !Dict_has(receiver.u.p, "@childlist"); i++) {
		receiver = Dict_gets(receiver.u.p, PROTO);
	}
	if (!is_dict(receiver)) {
		receiver = any_obj(vm->scope);
	}
	if (!call_value(vm, var_get(vm, n), receiver, argc, args, &result)) {
		return false;
	}
	push(vm, result);
	return true;
}

bool Avm1_callMethod(Avm1 *vm)
{
	const char *n = name_of(pop(vm));
	Any object = pop(vm);
	int argc = (int)any_to_num(pop(vm));
	if (argc < 0 || argc > (int)vm->stack->length) {
		fprintf(stderr, "avm1: CallMethod %s: argc %d, stack %u\n", n, argc, (unsigned)vm->stack->length);
		return false;
	}
	Any small[4];
	Any *args = argc > 4 ? as3_alloc(sizeof(Any) * (size_t)argc) : argc ? small : NULL;
	for (int i = 0; i < argc; i++) {
		args[i] = pop(vm); /* the top first (see CallFunction) */
	}
	Any fn = obj_get(object, n);
	Any result;
	Any tf = is_dict(object) ? Dict_gets(object.u.p, "@text") : ANY_UNDEF;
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
	return true;
}

/* Preserve AVM1 scope and prototype rules at the AS2C boundary. */
Any Avm1_takeOperand(Avm1 *vm)
{
	return pop(vm);
}

Any Avm1_loadMember(Any object, Any key)
{
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)object.u.p)->klass)) {
		return dyn_index_in(AS3_SCOPE_ALL, object, key);
	}
	return obj_get(object, name_of(key));
}

Any Avm1_loadVariable(Avm1 *vm, Any key)
{
	return var_get(vm, name_of(key));
}

void Avm1_storeMember(Any object, Any key, Any value)
{
	if (object.tag == ANY_T_OBJ && as3_is_list_class(((As3Object *)object.u.p)->klass)) {
		dyn_index_set_in(AS3_SCOPE_ALL, object, key, value);
		return;
	}
	obj_set(object, name_of(key), value);
}

void Avm1_storeVariable(Avm1 *vm, Any key, Any value)
{
	var_set(vm, name_of(key), value);
}

/* runs this frame's code from vm->at to stop (or the block's end). *returned: a Return or End
   ended the frame. Used for the whole block and for the bodies of With and Try. */
static bool run_to(Avm1 *vm, uint32_t stop, bool *returned)
{
	As3Dict *baseScope = vm->scope;
	Any targetClip = vm->thisArg;
	*returned = false;
	const Avm1Program *program = vm->program;
	const unsigned char *sites = NULL;
	if (program != NULL) {
		uintptr_t offset = (uintptr_t)vm->code - (uintptr_t)program->source;
		if (offset < program->length && vm->length <= program->length - offset) {
			sites = program->sites + offset;
		}
	}
	while (vm->at < stop && vm->at < vm->length) {
		if (sites && sites[vm->at] && vm->steps < AVM1_MAX_STEPS) {
			uint32_t before = vm->compiledSteps;
			uint32_t room = (stop < vm->length ? stop : vm->length) - vm->at;
			if (program->sequences[sites[vm->at]](vm, vm->code + vm->at, room, AVM1_MAX_STEPS - vm->steps, &targetClip)) {
				continue;
			}
			/* A native call that consumed a step has already run. Never
			   retry its side effects via the interpreter on failure. */
			if (vm->compiledSteps != before) {
				return false;
			}
		}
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
		case 0x20: case 0x8B: { /* SetTarget2 / SetTarget: tellTarget changes the scope, not this. */
			Any target;
			if (op == 0x8B) {
				const char *s = rd_str(vm, end);
				if (!s) {
					return false;
				}
				target = any_str(s);
			} else {
				target = pop(vm);
			}
			vm->scope = baseScope;
			if (target.tag == ANY_T_STR && !target.u.s[0]) {
				targetClip = vm->thisArg;
			} else {
				targetClip = target_of(vm, target, targetClip);
				if (is_dict(targetClip) && Dict_has(targetClip.u.p, "@children")) {
					vm->scope = targetClip.u.p;
				} else {
					targetClip = ANY_UNDEF;
				}
			}
			break;
		}
		case 0x25: { /* RemoveSprite */
			Any clip = target_of(vm, pop(vm), targetClip);
			if (is_dict(clip) && Dict_gets(clip.u.p, "@alive").tag == ANY_T_BOOL) {
				remove_child(vm, clip);
			}
			break;
		}
		case 0x33: /* AsciiToChar */
			push(vm, any_str(as3_fromCharCode(AS3_INT(any_to_num(pop(vm))) & 65535)));
			break;
		case 0x41: { /* DefineLocal2: leave an existing binding unchanged. */
			const char *name = name_of(pop(vm));
			if (!Dict_has(vm->scope, name)) {
				Dict_set(vm->scope, any_str(name), ANY_UNDEF);
			}
			break;
		}
		case 0x3B: { /* Delete2 */
			const char *name = name_of(pop(vm));
			bool deleted = false;
			Any scope = any_obj(vm->scope);
			for (int i = 0; i < 1000 && is_dict(scope); i++) {
				if (Dict_has(scope.u.p, name)) {
					deleted = Dict_delete(scope.u.p, name);
					break;
				}
				scope = Dict_gets(scope.u.p, PROTO);
			}
			push(vm, any_bool(deleted));
			break;
		}
		case 0x54: { /* InstanceOf: built-in classes and AS2 constructor prototypes. */
			Any ctor = pop(vm), object = pop(vm);
			bool match = false;
			if (ctor.tag == ANY_T_CLASS && object.tag == ANY_T_OBJ) {
				match = as3_is(object.u.p, ctor.u.p);
			} else if (is_function(ctor)) {
				Any proto = obj_get(ctor, "prototype");
				for (int i = 0; i < 1000 && proto.tag == ANY_T_OBJ && is_dict(object); i++) {
					object = Dict_gets(object.u.p, PROTO);
					if (object.tag == ANY_T_OBJ && object.u.p == proto.u.p) {
						match = true;
						break;
					}
				}
			}
			push(vm, any_bool(match));
			break;
		}
		case 0x55: { /* Enumerate2: the loop pops names down to a null sentinel. */
			Any object = pop(vm);
			push(vm, ANY_NULL);
			/* ADAPTATION: own keys only. The VM has no enumeration flags for inherited properties. */
			if (is_dict(object)) {
				As3Dict *d = object.u.p;
				for (uint32_t i = 0; i < d->length; i++) {
					const char *key = d->keys[i];
					if (key != NULL && key[0] != '@' && strcmp(key, PROTO) != 0) {
						push(vm, any_str(key));
					}
				}
			} else if (object.tag == ANY_T_OBJ && as3_is(object.u.p, &As3List_class)) {
				As3List *list = object.u.p;
				for (uint32_t i = 0; i < list->length; i++) {
					push(vm, any_str(any_String(any_num(i))));
				}
			}
			break;
		}
		case 0x04: case 0x05: case 0x81: case 0x8C: case 0x9F: {
			/* NextFrame, PreviousFrame, GotoFrame, GotoLabel and GotoFrame2. */
			Avm1Timeline *t = timeline_of(targetClip);
			int frame = 0;
			bool play = false;
			if (op == 0x81) {
				if (end - vm->at < 2) {
					return false;
				}
				frame = 1 + rd16(vm->code + vm->at);
			} else if (op == 0x8C) {
				const char *label = rd_str(vm, end);
				if (label == NULL) {
					return false;
				}
				frame = t ? frame_of(t, any_str(label)) : 0;
			} else if (op == 0x9F) {
				if (vm->at >= end) {
					return false;
				}
				unsigned flags = vm->code[vm->at++];
				play = (flags & 1) != 0;
				Any arg = pop(vm);
				frame = t ? frame_of(t, arg) : 0;
				if ((flags & 2) != 0) {
					if (end - vm->at < 2) {
						return false;
					}
					if (frame > 0 && frame <= 65535) {
						frame += rd16(vm->code + vm->at);
					}
				}
			} else if (t != NULL) {
				frame = t->current + (op == 4 ? 1 : -1);
				if (frame < 1) {
					frame = 1;
				}
			}
			if (t != NULL && frame > 0 && t->count > 0) {
				frame = frame > t->count ? t->count : frame;
				t->playing = play;
				if (frame != t->current) {
					t->current = frame;
					run_frame(vm, targetClip, t);
				}
			}
			break;
		}
		case 0x30: { /* RandomNumber */
			Number max = any_to_num(pop(vm));
			int limit = max >= 2147483647 ? 2147483647 : max > 0 ? (int)max : 0;
			push(vm, any_num(limit > 0 ? as3_floor(Math_random() * limit) : 0));
			break;
		}
		case 0x34: /* GetTime */
			push(vm, any_num(as3_getTimer()));
			break;
		case 0x06: case 0x07: { /* Play / Stop */
			Avm1Timeline *t = timeline_of(targetClip);
			if (t != NULL) {
				t->playing = op == 0x06;
			}
			break;
		}
		case 0x4C: /* PushDuplicate */
			push(vm, Avm1_top(vm));
			break;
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
			push(vm, Avm1_less(a, b));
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
			push(vm, Avm1_loadProperty(vm, targetClip, target, index));
			break;
		}
		case 0x23: { /* SetProperty: target, index, value */
			Any value = pop(vm), index = pop(vm), target = pop(vm);
			Avm1_storeProperty(vm, targetClip, target, index, value);
			break;
		}
		case 0x4E: { /* GetMember: object, name */
			Any key = pop(vm);
			Any object = pop(vm);
			push(vm, Avm1_loadMember(object, key));
			break;
		}
		case 0x4F: { /* SetMember: object, name, value */
			Any value = pop(vm);
			Any key = pop(vm);
			Any object = pop(vm);
			Avm1_storeMember(object, key, value);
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
			if (!Avm1_callFunction(vm)) {
				return false;
			}
			break;
		}
		case 0x52: { /* CallMethod: args, count, object, method name */
			if (!Avm1_callMethod(vm)) {
				return false;
			}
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
		case 0x40: case 0x53: { /* NewObject / NewMethod */
			Any method = pop(vm);
			const char *n = name_of(method);
			Any receiver = op == 0x53 ? pop(vm) : ANY_UNDEF;
			int argc = (int)any_to_num(pop(vm));
			if (argc < 0 || argc > (int)vm->stack->length) {
				return false;
			}
			Any *args = argc > 0 ? as3_alloc(sizeof(Any) * (size_t)argc) : NULL;
			for (int i = 0; i < argc; i++) {
				args[i] = pop(vm); /* the top first (CallFunction) */
			}
			Any ctor = op == 0x40 ? var_get(vm, n) :
				method.tag == ANY_T_UNDEF || n[0] == 0 ? receiver : obj_get(receiver, n);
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
					if (reg >= 0 && reg < vm->registerCount) {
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
			if (vm->code[vm->at] >= vm->registerCount) {
				return false; /* outside this activation */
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
		case 0x83: case 0x9A: { /* GetURL / GetURL2 */
			const char *u, *t;
			if (op == 0x83) {
				u = rd_str(vm, end);
				t = rd_str(vm, end);
				if (u == NULL || t == NULL) {
					return false;
				}
			} else {
				t = any_to_str(pop(vm));
				u = any_to_str(pop(vm));
			}
			if (u != NULL && strncmp(u, "FSCommand:", 10) == 0) {
				if (vm->fsCommand != NULL) {
					vm->fsCommand(u + 10, t != NULL ? t : "");
				}
			}
			/* ADAPTATION: no external navigation on the console. */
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
	As3Dict *baseScope = vm->scope;
	bool ok = run_to(vm, length, &returned);
	vm->scope = baseScope;
	if (!ok) {
		fprintf(stderr, "avm1: stopped at %u of %u\n", vm->at, length);
	}
	vm->returned = returned;
	return ok;
}

/* ---- movie clips and their timelines ------------------------------------------------------------- */

static Avm1Timeline *timeline_of(Any clip)
{
	Any t = is_dict(clip) ? Dict_gets(clip.u.p, CLIP_TIMELINE) : ANY_UNDEF;
	return t.tag == ANY_T_RAW ? t.u.p : NULL;
}

/* PlaceObject actions belong to the instance, not to its library symbol. */
static void clip_event(Avm1 *vm, Any clip, uint32_t flags)
{
	Any value = Dict_gets(clip.u.p, "@events");
	if (value.tag != ANY_T_RAW) {
		return;
	}
	const Avm1Place *place = value.u.p;
	for (int i = 0; i < place->eventCount; i++) {
		const Avm1Event *event = &place->events[i];
		if (event->flags & flags) {
			run_block(vm, clip, event->code, event->length);
		}
	}
}

static void apply_place(Any kid, const Avm1Place *place)
{
	if (place->events != NULL) {
		Dict_set(kid.u.p, any_str("@events"), any_raw((void *)place));
	}
	if (place->alphaPlusOne) {
		obj_set(kid, "_alpha", any_num((place->alphaPlusOne - 1) * (100.0 / 256)));
	}
	if (place->hasMatrix || place->id > 0) {
		obj_set(kid, "_x", any_num(place->x));
		obj_set(kid, "_y", any_num(place->y));
		obj_set(kid, "_xscale", any_num(place->sx * 100));
		obj_set(kid, "_yscale", any_num(place->sy * 100));
		obj_set(kid, "_rotation", any_num(place->rotation));
	}
}

/* calls the clip's handler of that name (onLoad, onEnterFrame...), when it has one */
static void call_handler(Avm1 *vm, Any clip, const char *name)
{
	Any fn = obj_get(clip, name);
	if (!is_function(fn)) {
		return;
	}
	Any out;
	/* A new event gets its own instruction budget. Nested script calls
	   still share the caller's limit. */
	if (vm->depth == 0) {
		vm->steps = 0;
	}
	call_value(vm, fn, clip, 0, NULL, &out);
}

/* a child clip at a depth: made, bound by name, in the display list, its frame 1 run
   (data NULL: an empty clip) */
static Any make_child(Avm1 *vm, Any parent, const char *name, int depth, const Avm1ClipData *data, const Avm1Place *place, Any init)
{
	if (!is_dict(parent) || !is_dict(Dict_gets(parent.u.p, "@children"))) {
		return ANY_UNDEF;
	}
	Any kid = Avm1Clip_new(vm, parent, name);
	if (!data && !place) {
		/* An empty dynamic clip can still have EnterFrame and children. */
		Avm1Clip_setTimeline(kid, 1, NULL, NULL, NULL, NULL, NULL, 0);
	}
	if (data != NULL) {
		Avm1Clip_setTimeline(kid, data->frameCount, data->frameFirst, data->code, data->length,
			data->labels, data->places, data->placeCount);
	}
	Dict_set(kid.u.p, any_str("@depth"), any_num(depth));
	Dict_set(kid.u.p, any_str("@data"), data != NULL ? any_raw((void *)data) : ANY_NULL);
	char depthKey[16];
	snprintf(depthKey, sizeof depthKey, "%d", depth);
	Dict_set(Dict_gets(parent.u.p, "@children").u.p, any_str(as3_strdup(depthKey)), kid);
	Dict_set(parent.u.p, any_str(as3_strdup(name)), kid);
	List_push(Dict_gets(parent.u.p, "@childlist").u.p, kid);
	Any pd = display_of(parent), kd = display_of(kid);
	if (pd.tag == ANY_T_OBJ && kd.tag == ANY_T_OBJ) {
		/* SWF depths may be sparse. Count live siblings below this one,
		   keeping the separate execution list in placement order. */
		As3List *siblings = Dict_gets(parent.u.p, "@childlist").u.p;
		int index = 0;
		for (uint32_t i = 0; i + 1 < siblings->length; i++) {
			Any other = LIST_AT(siblings, i);
			if (is_dict(other) && Dict_has(other.u.p, DISPLAY) &&
				Dict_gets(other.u.p, "@alive").tag != ANY_T_UNDEF &&
				any_to_num(Dict_gets(other.u.p, "@depth")) < depth) {
				index++;
			}
		}
		Any args[2] = { kd, any_num(index) };
		dyn_callv(pd, "addChildAt", 2, args);
	}
	if (place != NULL) {
		Dict_set(kid.u.p, any_str("@placement"), any_raw((void *)place));
		apply_place(kid, place);
	}
	if (data != NULL) {
		if (is_dict(init)) {
			As3Dict *d = init.u.p;
			for (uint32_t i = 0; i < d->length; i++) {
				const char *key = d->keys[i];
				if (key && key[0] != '@' && strcmp(key, PROTO)) {
					obj_set(kid, key, Dict_gets(d, key));
				}
			}
		}
		/* DoInitAction first (the clip's onLoad code), then onLoad, then its frame 1 */
		for (int i = 0; i < data->initCount; i++) {
			run_block(vm, kid, data->init[i], data->initLength[i]);
		}
		clip_event(vm, kid, 1); /* Load */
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
	snprintf(depthKey, sizeof depthKey, "%d", (int)any_to_num(Dict_gets(clip.u.p, "@depth")));
	Dict_set(Dict_gets(parent.u.p, "@children").u.p, any_str(as3_strdup(depthKey)), ANY_UNDEF);
	const char *nm = any_to_str(Dict_gets(clip.u.p, "_name"));
	if (nm != NULL) {
		Dict_set(parent.u.p, any_str(nm), ANY_UNDEF);
	}
	Dict_set(clip.u.p, any_str("@alive"), ANY_UNDEF);
	Avm1Timeline *t = timeline_of(parent);
	if (t != NULL) {
		t->removedChildren = true;
	}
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
	Any btn = Dict_gets(clip.u.p, "@button");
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
	Any tf = is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@text") : ANY_UNDEF;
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
	return is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@depth") : any_num(0);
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
	return make_child(vm, thisArg, n, argc > 1 ? (int)any_to_num(args[1]) : 0, NULL, NULL, ANY_UNDEF);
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
	Any d = is_dict(thisArg) ? Dict_gets(thisArg.u.p, "@data") : ANY_UNDEF;
	const Avm1ClipData *data = d.tag == ANY_T_RAW ? d.u.p : NULL;
	Any kid = make_child(vm, parent, name, depth, data, NULL, ANY_UNDEF);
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
	As3Dict *kids = Dict_gets(parent.u.p, "@children").u.p;
	Any other = args[0];
	if (other.tag != ANY_T_OBJ) { /* a depth number */
		char key[16];
		snprintf(key, sizeof key, "%d", (int)any_to_num(other));
		other = Dict_gets(kids, key);
	}
	if (other.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any p2 = obj_get(other, "_parent");
	if (p2.tag != ANY_T_OBJ || p2.u.p != parent.u.p) {
		return ANY_UNDEF; /* only siblings */
	}
	int d1 = (int)any_to_num(Dict_gets(thisArg.u.p, "@depth"));
	int d2 = (int)any_to_num(Dict_gets(other.u.p, "@depth"));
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
		if (name[0] == names[i][0] && strcmp(name, names[i]) == 0) {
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
	Any kid = make_child(vm, thisArg, any_to_str(args[0]), (int)any_to_num(args[1]), NULL, NULL, ANY_UNDEF);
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
			return make_child(vm, thisArg, name, depth, &vm->movie[i], NULL, argc > 3 ? args[3] : ANY_UNDEF);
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
	As3Dict *kids = Dict_gets(clip.u.p, "@children").u.p;
	/* A seek applies the surviving display changes but skips intermediate scripts. */
	int target = t->current, from = t->displayed;
	t->displayed = target;
	bool rewind = target < from;
	bool seek = rewind || target > from + 1;
	int start = rewind ? 1 : seek ? from + 1 : target;
	int lo = 0, hi = t->placeCount;
	while (lo < hi) {
		int mid = lo + (hi - lo) / 2;
		if (t->places[mid].frame < start) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	int end = lo;
	int maxDepth = 0;
	while (end < t->placeCount && t->places[end].frame <= target) {
		if (t->places[end].depth > maxDepth) {
			maxDepth = t->places[end].depth;
		}
		end++;
	}
	int *last = NULL;
	if (seek && end > lo && maxDepth <= 65535) {
		/* Depths in the SWF are unsigned 16-bit values. Zero denotes no replacement. */
		size_t bytes = ((size_t)maxDepth + 1) * sizeof(int);
		last = as3_alloc(bytes);
		memset(last, 0, bytes);
		for (int i = lo; i < end; i++) {
			if (t->places[i].id >= 0 && t->places[i].depth >= 0) {
				last[t->places[i].depth] = i + 1;
			}
		}
	}
	if (rewind) {
		As3List *list = Dict_gets(clip.u.p, "@childlist").u.p;
		for (uint32_t i = 0; i < list->length; i++) {
			Any child = List_get(list, (int32_t)i);
			if (!is_dict(child) || Dict_gets(child.u.p, "@alive").tag == ANY_T_UNDEF) {
				continue;
			}
			Any placed = Dict_gets(child.u.p, "@placement");
			if (placed.tag == ANY_T_RAW && ((const Avm1Place *)placed.u.p)->frame > target) {
				remove_child(vm, child);
			}
		}
	}
	for (int i = lo; i < end; i++) {
		const Avm1Place *pl = &t->places[i];
		if (t->current != target) {
			return;
		}
		if (last && pl->depth >= 0 && last[pl->depth] > i + 1) {
			continue;
		}
		char depthKey[16];
		snprintf(depthKey, sizeof depthKey, "%d", pl->depth);
		Any old = Dict_gets(kids, depthKey);
		if (pl->id == -1) {
			if (old.tag == ANY_T_OBJ) {
				apply_place(old, pl);
			}
			continue;
		}
		if (pl->id == 0) {
			if (old.tag == ANY_T_OBJ) {
				remove_child(vm, old);
			}
			continue;
		}
		if (old.tag == ANY_T_OBJ) {
			Any previous = Dict_gets(old.u.p, "@placement");
			if (previous.tag == ANY_T_RAW && previous.u.p == pl) {
				if (rewind) {
					Dict_set(old.u.p, any_str("@events"), ANY_UNDEF);
					apply_place(old, pl);
				}
				continue; /* looping back over the same placement */
			}
			remove_child(vm, old);
		}
		const Avm1ClipData *data = NULL;
		/* The packer emits clips in character order. Hand-built tables can
		   use arbitrary order, so build the index once when the movie opens. */
		if (pl->id >= 0 && pl->id < vm->librarySize) {
			data = vm->library[pl->id];
		}
		const Avm1ButtonData *button = NULL;
		for (int k = 0; k < vm->buttonCount; k++) {
			if (vm->buttons[k].id == pl->id) {
				button = &vm->buttons[k];
				break;
			}
		}
		Any picture = ANY_UNDEF;
		if (data == NULL && vm->picture != NULL) {
			picture = vm->picture(pl->id);
		}
		if (data == NULL && button == NULL && picture.tag != ANY_T_OBJ) {
			continue;
		}
		char name[64];
		snprintf(name, sizeof name, "%s", pl->name != NULL ? pl->name : "");
		if (name[0] == 0) {
			snprintf(name, sizeof name, "depth%d", pl->depth);
		}
		Any kid = make_child(vm, clip, name, pl->depth, data, pl, ANY_UNDEF);
		if (picture.tag == ANY_T_OBJ) {
			Any container = display_of(kid);
			if (container.tag == ANY_T_OBJ) {
				dyn_callv(container, "addChild", 1, &picture);
			}
		}
		if (button != NULL) {
			Dict_set(kid.u.p, any_str("@button"), any_raw((void *)button));
		}
	}
	int frame = target;
	for (int32_t b = t->first[frame - 1]; b < t->first[frame] && frame == t->current; b++) {
		/* End terminates this DoAction, not the other blocks on its frame. */
		run_block(vm, clip, t->code[b], t->length[b]);
	}
}

/* one action block of the clip on its own stack */
static void run_block(Avm1 *vm, Any clip, const unsigned char *code, uint32_t length)
{
	if (code == NULL || vm->depth >= AVM1_MAX_DEPTH) {
		return;
	}
	As3List *savedPool = vm->constantPool;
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
	vm->depth++;
	run_to(vm, vm->length, &returned);
	vm->depth--;
	vm->constantPool = savedPool;
	vm->stack = savedStack;
	vm->scope = savedScope;
	vm->thisArg = savedThis;
	vm->code = savedCode;
	vm->at = savedAt;
	vm->length = savedLength;
	vm->returnValue = savedReturn;
	vm->returned = savedReturned;
}

static int frame_of(Avm1Timeline *t, Any v)
{
	if (v.tag == ANY_T_NUM) {
		return AS3_INT(v.u.n);
	}
	if (v.tag == ANY_T_STR && t->labels != NULL) {
		for (int i = 0; i < t->count; i++) {
			if (t->labels[i] != NULL && strcmp(t->labels[i], v.u.s) == 0) {
				return i + 1;
			}
		}
	}
	/* Concatenating a prefix and an animation index can leave a decimal
	   string. Preserve explicit labels and reject partially numeric names. */
	if (v.tag == ANY_T_STR && v.u.s != NULL) {
		int frame = 0;
		for (const char *c = v.u.s; *c; c++) {
			if (*c < '0' || *c > '9') {
				return 0;
			}
			if (frame < 65536) {
				frame = frame * 10 + (*c - '0');
			}
		}
		return frame;
	}
	return 0;
}

/* A packaged movie has finished loading before its first frame. */
static Any clip_bytes(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)thisArg, (void)argc, (void)args;
	return any_num(vm->movieBytes);
}

static Any step_clip(Avm1 *vm, Any clip, int delta)
{
	Avm1Timeline *t = timeline_of(clip);
	if (t != NULL) {
		t->playing = false;
		int target = t->current + delta;
		if (target >= 1 && target <= t->count) {
			Avm1Clip_gotoAndStop(vm, clip, target);
		}
	}
	return ANY_UNDEF;
}

static Any clip_next(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)argc, (void)args;
	return step_clip(vm, clip, 1);
}

static Any clip_prev(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)argc, (void)args;
	return step_clip(vm, clip, -1);
}

/* MovieClip.getBounds returns edges in the requested clip's coordinate space. */
static Any clip_bounds(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	Any d = display_of(clip);
	if (d.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	Any space = argc > 0 ? display_of(args[0]) : d;
	if (space.tag != ANY_T_OBJ) {
		space = d;
	}
	Any rect = dyn_callv(d, "getBounds", 1, &space);
	if (rect.tag != ANY_T_OBJ && rect.tag != ANY_T_RECT) {
		return ANY_UNDEF;
	}
	Any x = dyn_get(rect, "x"), y = dyn_get(rect, "y");
	return any_obj(Dict_of(4, "xMin", x, "yMin", y,
		"xMax", any_num(any_to_num(x) + any_to_num(dyn_get(rect, "width"))),
		"yMax", any_num(any_to_num(y) + any_to_num(dyn_get(rect, "height")))));
}

static Any clip_hit(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	Any d = display_of(clip);
	if (d.tag != ANY_T_OBJ || argc < 1) {
		return any_bool(false);
	}
	if (argc == 1) {
		Any other = display_of(args[0]);
		return other.tag == ANY_T_OBJ ? dyn_callv(d, "hitTestObject", 1, &other) : any_bool(false);
	}
	static As3DynSite pointTest;
	return dyn_callv_site(&pointTest, AS3_SCOPE_ALL, d, "hitTestPoint", argc > 3 ? 3 : argc, args);
}

static Any clip_next_depth(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm, (void)argc, (void)args;
	As3List *kids = Dict_gets(clip.u.p, "@childlist").u.p;
	int next = 0;
	for (uint32_t i = 0; kids && i < kids->length; i++) {
		Any child = List_get(kids, (int32_t)i);
		if (is_dict(child) && Dict_gets(child.u.p, "@alive").tag != ANY_T_UNDEF) {
			int depth = AS3_INT(any_to_num(Dict_gets(child.u.p, "@depth")));
			if (depth >= next && depth < INT32_MAX) {
				next = depth + 1;
			}
		}
	}
	return any_num(next);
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
		if (frame == 0) {
			return ANY_UNDEF;
		}
		frame = frame < 1 ? 1 : frame > t->count ? t->count : frame;
		t->playing = false;
		if (frame != t->current) {
			t->current = frame;
			run_frame(vm, thisArg, t);
		}
	}
	return ANY_UNDEF;
}

static Any clip_gotoAndPlay(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Avm1Timeline *t = timeline_of(thisArg);
	if (t != NULL) {
		int frame = argc > 0 ? frame_of(t, args[0]) : 1;
		if (frame == 0) {
			return ANY_UNDEF;
		}
		frame = frame < 1 ? 1 : frame > t->count ? t->count : frame;
		t->playing = true;
		if (frame != t->current) {
			t->current = frame;
			run_frame(vm, thisArg, t);
		}
	}
	return ANY_UNDEF;
}

/* AVM1 draws on MovieClip itself. Reuse the Sprite's AS3 Graphics object,
   converting AS2 opacity percentages at the boundary. */
static Any clip_draw(Any clip, const char *method, int argc, const Any *args, int minimum, int alpha)
{
	Any display = display_of(clip);
	if (display.tag != ANY_T_OBJ || argc < minimum) {
		return ANY_UNDEF;
	}
	Any graphics = dyn_get(display, "graphics");
	if (graphics.tag == ANY_T_OBJ) {
		Any converted[8];
		if (argc > 8) {
			argc = 8;
		}
		if (alpha >= 0 && argc > alpha) {
			memcpy(converted, args, (size_t)argc * sizeof(Any));
			converted[alpha] = any_num(any_to_num(args[alpha]) / 100);
			args = converted;
		}
		dyn_callv(graphics, method, argc, args);
	}
	return ANY_UNDEF;
}

static Any clip_clear(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "clear", argc, args, 0, -1);
}

static Any clip_beginFill(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "beginFill", argc, args, 1, 1);
}

static Any clip_endFill(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "endFill", argc, args, 0, -1);
}

static Any clip_moveTo(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "moveTo", argc, args, 2, -1);
}

static Any clip_lineTo(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "lineTo", argc, args, 2, -1);
}

static Any clip_curveTo(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "curveTo", argc, args, 4, -1);
}

static Any clip_lineStyle(Avm1 *vm, Any clip, int argc, const Any *args)
{
	(void)vm;
	return clip_draw(clip, "lineStyle", argc, args, 0, 2);
}

static Any clip_construct(Avm1 *vm, Any receiver, int argc, const Any *args)
{
	(void)receiver, (void)argc, (void)args;
	return Avm1Clip_new(vm, ANY_UNDEF, "");
}

Any Avm1Clip_new(Avm1 *vm, Any parent, const char *name)
{
	As3Dict *clip = Dict_new();
	As3Dict *proto = vm->clipProto;
	if (proto == NULL) {
		proto = Dict_new();
		Dict_set(proto, any_str("getBytesLoaded"), make_native("getBytesLoaded", clip_bytes));
		Dict_set(proto, any_str("getBytesTotal"), make_native("getBytesTotal", clip_bytes));
		Dict_set(proto, any_str("getBounds"), make_native("getBounds", clip_bounds));
		Dict_set(proto, any_str("hitTest"), make_native("hitTest", clip_hit));
		Dict_set(proto, any_str("getNextHighestDepth"), make_native("getNextHighestDepth", clip_next_depth));
		Dict_set(proto, any_str("nextFrame"), make_native("nextFrame", clip_next));
		Dict_set(proto, any_str("prevFrame"), make_native("prevFrame", clip_prev));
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
		Dict_set(proto, any_str("clear"), make_native("clear", clip_clear));
		Dict_set(proto, any_str("beginFill"), make_native("beginFill", clip_beginFill));
		Dict_set(proto, any_str("endFill"), make_native("endFill", clip_endFill));
		Dict_set(proto, any_str("moveTo"), make_native("moveTo", clip_moveTo));
		Dict_set(proto, any_str("lineTo"), make_native("lineTo", clip_lineTo));
		Dict_set(proto, any_str("curveTo"), make_native("curveTo", clip_curveTo));
		Dict_set(proto, any_str("lineStyle"), make_native("lineStyle", clip_lineStyle));
		vm->clipProto = proto;
		Any ctor = make_native("MovieClip", clip_construct);
		Dict_set(proto, any_str("constructor"), ctor);
		dyn_set(ctor, "prototype", any_obj(proto));
		Dict_set(vm->global, any_str("MovieClip"), ctor);
	}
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
	t->displayed = 0;
	t->current = 1;
	t->playing = true;
	t->removedChildren = false;
	t->first = frameFirst;
	t->code = code;
	t->length = length;
	t->labels = labels;
	t->places = places;
	t->placeCount = placeCount;
	Dict_set(clip.u.p, any_str(CLIP_TIMELINE), any_raw(t));
	Dict_set(clip.u.p, any_str("_framesloaded"), any_num(frameCount));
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
	As3List *kidList = Dict_gets(clip.u.p, "@childlist").u.p;
	uint32_t before = kidList->length; /* a child placed now has just run its frame 1: it waits */
	if (t->playing && t->count > 1) {
		t->current = t->current < t->count ? t->current + 1 : 1;
		run_frame(vm, clip, t);
	}
	clip_event(vm, clip, 2); /* EnterFrame */
	call_handler(vm, clip, "onEnterFrame"); /* every frame, stopped timeline or not */
	for (uint32_t i = 0; i < before; i++) {
		Any kid = List_get(kidList, (int32_t)i);
		if (kid.tag == ANY_T_OBJ && Dict_gets(kid.u.p, "@alive").tag != ANY_T_UNDEF) {
			Avm1Clip_advance(vm, kid);
		}
	}
	/* Removals can happen inside a sibling's frame script. Keep the traversal stable until
	   all old children have had their turn, then release the dead clips, including new ones. */
	if (t->removedChildren) {
		uint32_t kept = 0;
		for (uint32_t i = 0; i < kidList->length; i++) {
			Any kid = List_get(kidList, (int32_t)i);
			if (kid.tag == ANY_T_OBJ && Dict_gets(kid.u.p, "@alive").tag != ANY_T_UNDEF) {
				if (kept != i) {
					List_set(kidList, (int32_t)kept, kid);
				}
				kept++;
			}
		}
		List_setLength(kidList, kept, ANY_UNDEF);
		t->removedChildren = false;
	}
	return true;
}

/* ---- a movie from the C data avm1c.py writes ---------------------------------------------------- */

Any Avm1Movie_new(Avm1 *vm, const Avm1ClipData *clips, int count)
{
	vm->movie = clips;
	vm->movieCount = count;
	vm->librarySize = 0;
	for (int i = 0; i < count; i++) {
		if (clips[i].id >= vm->librarySize && clips[i].id <= 65535) {
			vm->librarySize = clips[i].id + 1;
		}
	}
	if (vm->librarySize > 0) {
		size_t bytes = (size_t)vm->librarySize * sizeof *vm->library;
		vm->library = as3_alloc(bytes);
		memset(vm->library, 0, bytes);
		for (int i = 0; i < count; i++) {
			if (clips[i].id >= 0 && clips[i].id < vm->librarySize) {
				vm->library[clips[i].id] = &clips[i];
			}
		}
	}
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

void Avm1Movie_mouse(Avm1 *vm, Any clip, bool down)
{
	if (!is_dict(clip) || Dict_gets(clip.u.p, "@alive").tag == ANY_T_UNDEF) {
		return;
	}
	As3List *kids = Dict_gets(clip.u.p, "@childlist").u.p;
	uint32_t count = kids ? kids->length : 0;
	clip_event(vm, clip, down ? 8 : 4);
	call_handler(vm, clip, down ? "onMouseDown" : "onMouseUp");
	for (uint32_t i = 0; i < count; i++) {
		Avm1Movie_mouse(vm, List_get(kids, (int32_t)i), down);
	}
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
