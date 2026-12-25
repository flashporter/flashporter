/* ActionScript 2's XML and XMLNode (included by avm1.c), over the library's flash.xml.XMLDocument, which is that same class in ActionScript
   3 (@avm1_xml). A node of the tree is the library's XMLNode itself. The XML a movie makes stays an object of the player, for its onLoad
   and all else a movie writes on it; "@xml" holds its document (flash.xml.Avm1Document), whose `owner` is that object: a node's
   parentNode gives it back. */

static const As3Class *xml_node_class(void)
{
	static const As3Class *k;
	if (k == NULL) {
		k = as3_class_named("XMLNode");
	}
	return k;
}

/* a node as the library has it (never an XML of the movie: that is a Dict) */
static bool is_xml_node(Any v)
{
	return avm1_everXml && is_as3(v) && xml_node_class() != NULL && as3_is(v.u.p, xml_node_class());
}

/* the library's node of a node or of an XML; undefined: neither */
static Any xml_of(Any v)
{
	Any doc = is_dict(v) ? Dict_gets(v.u.p, "@xml") : ANY_UNDEF;
	return doc.tag == ANY_T_OBJ ? doc : is_xml_node(v) ? v : ANY_UNDEF;
}

/* what a movie gets for a value of the library: its own object for a document */
static Any xml_shown(Any v)
{
	static const As3Class *document;
	if (document == NULL) {
		document = as3_class_named("Avm1Document");
	}
	return is_xml_node(v) && document != NULL && as3_is(v.u.p, document) ? dyn_get(v, "owner") : v;
}

static bool xml_member(const char *name)
{
	static const char *const names[] = {"nodeType", "nodeName", "nodeValue", "attributes", "childNodes", "firstChild", "lastChild", "parentNode",
		"nextSibling", "previousSibling", "prefix", "localName", "namespaceURI"};
	for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
		if (name[0] == names[i][0] && strcmp(name, names[i]) == 0) {
			return true;
		}
	}
	return false;
}

/* ADAPTATION: a member of the movie's own on a node (node.mark = 1) is not kept, only on an XML or in a node's attributes */
static Any xml_node_get(Any node, const char *name)
{
	return xml_member(name) ? xml_shown(dyn_get(node, name)) : ANY_UNDEF;
}

static void xml_node_set(Any node, const char *name, Any value)
{
	if (strcmp(name, "nodeName") == 0 || strcmp(name, "nodeValue") == 0) {
		dyn_set(node, name, value.tag == ANY_T_UNDEF || value.tag == ANY_T_NULL ? ANY_NULL : any_str(any_String(value)));
	} else if (strcmp(name, "attributes") == 0 && is_dict(value)) {
		dyn_set(node, name, value);
	} /* (the others are read only) */
}

/* the methods a node and an XML share; false: not one of them */
static bool xml_method(Any node, const char *name, int argc, const Any *args, Any *out)
{
	*out = ANY_UNDEF;
	if (strcmp(name, "appendChild") == 0 || strcmp(name, "insertBefore") == 0) {
		Any a[] = {argc > 0 ? xml_of(args[0]) : ANY_UNDEF, argc > 1 ? xml_of(args[1]) : ANY_NULL};
		bool before = name[0] == 'i';
		if (a[0].tag == ANY_T_OBJ && (!before || a[1].tag == ANY_T_OBJ)) {
			dyn_callv(node, name, before ? 2 : 1, a);
		}
		return true;
	}
	if (strcmp(name, "cloneNode") == 0) {
		Any deep = any_bool(argc > 0 && any_to_bool(args[0]));
		*out = dyn_callv(node, name, 1, &deep);
		return true;
	}
	if (strcmp(name, "removeNode") == 0 || strcmp(name, "hasChildNodes") == 0 || strcmp(name, "toString") == 0) {
		*out = dyn_callv(node, name, 0, NULL);
		return true;
	}
	if (strcmp(name, "getNamespaceForPrefix") == 0 || strcmp(name, "getPrefixForNamespace") == 0) {
		Any a = any_str(argc > 0 ? any_String(args[0]) : "");
		*out = dyn_callv(node, name, 1, &a);
		return true;
	}
	return false;
}

/* the document of an XML; a class that extends XML and never called super() gets it here */
static Any xml_doc(Any self)
{
	if (!is_dict(self)) {
		return ANY_UNDEF;
	}
	Any doc = Dict_gets(self.u.p, "@xml");
	if (doc.tag != ANY_T_OBJ) {
		doc = flash_call("xmlDocument", 0, NULL);
		if (doc.tag == ANY_T_OBJ) {
			dyn_set(doc, "owner", self);
			Dict_set(self.u.p, any_str("@xml"), doc);
			avm1_everXml = avm1_everProperty = true;
		}
	}
	return doc;
}

static Any xml_parseXML(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any doc = xml_doc(thisArg), from = argc > 0 ? xml_of(args[0]) : ANY_UNDEF;
	if (doc.tag == ANY_T_OBJ && argc > 0 && args[0].tag != ANY_T_UNDEF && args[0].tag != ANY_T_NULL) {
		Any a[] = {from.tag == ANY_T_OBJ ? dyn_callv(from, "toString", 0, NULL) : any_str(any_String(args[0])),
			any_bool(any_to_bool(obj_get(thisArg, "ignoreWhite")))};
		dyn_callv(doc, "read", 2, a);
	}
	return ANY_UNDEF;
}

static Any xml_ctor(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	xml_doc(thisArg);
	return xml_parseXML(vm, thisArg, argc, args);
}

static Any xml_makeNode(int type, Any text)
{
	Any a[] = {any_num(type), any_str(any_String(text))};
	avm1_everXml = true;
	return flash_call("xmlNode", 2, a);
}

static Any xml_createElement(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return argc > 0 ? xml_makeNode(1, args[0]) : ANY_UNDEF;
}

static Any xml_createTextNode(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return argc > 0 ? xml_makeNode(3, args[0]) : ANY_UNDEF;
}

static Any xmlnode_ctor(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm, (void)thisArg;
	return argc > 1 ? xml_makeNode((int)any_to_num(args[0]), args[1]) : ANY_UNDEF;
}

static Any xml_cloneNode(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	(void)vm;
	Any copy, doc = xml_doc(thisArg);
	if (doc.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	xml_method(doc, "cloneNode", argc, args, &copy);
	As3Dict *d = Dict_new();
	Dict_set(d, any_str(PROTO), Dict_gets(thisArg.u.p, PROTO));
	Dict_set(d, any_str("@xml"), copy);
	dyn_set(copy, "owner", any_obj(d));
	return any_obj(d);
}

/* what a load brought: undefined, nothing (a movie may have its own onData in this one's place) */
static Any xml_onData(Avm1 *vm, Any thisArg, int argc, const Any *args)
{
	Any ok = any_bool(argc > 0 && args[0].tag == ANY_T_STR), out;
	if (thisArg.tag != ANY_T_OBJ) {
		return ANY_UNDEF;
	}
	if (ok.u.b) {
		xml_parseXML(vm, thisArg, argc, args);
	}
	obj_set(thisArg, "loaded", ok);
	Any fn = obj_get(thisArg, "onLoad");
	if (is_function(fn)) {
		call_value(vm, fn, thisArg, 1, &ok, &out);
	}
	return ANY_UNDEF;
}

#define XML_METHOD(name) static Any xml_do_##name(Avm1 *vm, Any thisArg, int argc, const Any *args) \
{ \
	(void)vm; \
	Any out = ANY_UNDEF, doc = xml_doc(thisArg); \
	if (doc.tag == ANY_T_OBJ) { \
		xml_method(doc, #name, argc, args, &out); \
	} \
	return out; \
}
XML_METHOD(appendChild)
XML_METHOD(insertBefore)
XML_METHOD(removeNode)
XML_METHOD(hasChildNodes)
XML_METHOD(toString)
XML_METHOD(getNamespaceForPrefix)
XML_METHOD(getPrefixForNamespace)

/* members of an XML that are its document's */
#define XML_GET(name) static Any xml_get_##name(Avm1 *vm, Any thisArg, int argc, const Any *args) \
{ \
	(void)vm, (void)argc, (void)args; \
	Any doc = xml_of(thisArg), v = doc.tag == ANY_T_OBJ ? xml_shown(dyn_get(doc, #name)) : ANY_UNDEF; \
	return v; \
}
#define XML_SET(name) static Any xml_set_##name(Avm1 *vm, Any thisArg, int argc, const Any *args) \
{ \
	(void)vm; \
	Any doc = xml_of(thisArg); \
	if (doc.tag == ANY_T_OBJ && argc > 0) { \
		dyn_set(doc, #name, args[0]); \
	} \
	return ANY_UNDEF; \
}
XML_GET(nodeType)
XML_GET(nodeName)
XML_GET(nodeValue)
XML_GET(attributes)
XML_GET(childNodes)
XML_GET(firstChild)
XML_GET(lastChild)
XML_GET(parentNode)
XML_GET(nextSibling)
XML_GET(previousSibling)
XML_GET(idMap)
XML_GET(status)
XML_SET(status)
XML_GET(xmlDecl)
XML_SET(xmlDecl)
XML_GET(docTypeDecl)
XML_SET(docTypeDecl)

static void xml_globals(Avm1 *vm)
{
	static const struct { const char *name; Avm1Native fn; } methods[] = {{"parseXML", xml_parseXML}, {"createElement", xml_createElement},
		{"createTextNode", xml_createTextNode}, {"appendChild", xml_do_appendChild}, {"insertBefore", xml_do_insertBefore}, {"removeNode", xml_do_removeNode},
		{"hasChildNodes", xml_do_hasChildNodes}, {"toString", xml_do_toString}, {"cloneNode", xml_cloneNode},
		{"getNamespaceForPrefix", xml_do_getNamespaceForPrefix}, {"getPrefixForNamespace", xml_do_getPrefixForNamespace},
		{"onData", xml_onData}, {"load", host_load}, {"getBytesLoaded", host_bytes}, {"getBytesTotal", host_bytes},
		{"sendAndLoad", host_sendAndLoad}, {"send", host_false}, {"addRequestHeader", host_nothing}};
	static const struct { const char *name; Avm1Native get, set; } members[] = {{"nodeType", xml_get_nodeType}, {"nodeName", xml_get_nodeName},
		{"nodeValue", xml_get_nodeValue}, {"attributes", xml_get_attributes}, {"childNodes", xml_get_childNodes}, {"firstChild", xml_get_firstChild},
		{"lastChild", xml_get_lastChild}, {"parentNode", xml_get_parentNode}, {"nextSibling", xml_get_nextSibling},
		{"previousSibling", xml_get_previousSibling}, {"idMap", xml_get_idMap}, {"status", xml_get_status, xml_set_status},
		{"xmlDecl", xml_get_xmlDecl, xml_set_xmlDecl}, {"docTypeDecl", xml_get_docTypeDecl, xml_set_docTypeDecl}};
	Any ctor = make_native("XML", xml_ctor), proto = any_obj(Dict_new());
	Dict_set(proto.u.p, any_str("constructor"), ctor);
	Dict_set(proto.u.p, any_str(PROTO), any_obj(vm->objectProto));
	for (unsigned i = 0; i < sizeof methods / sizeof *methods; i++) {
		Dict_set(proto.u.p, any_str(methods[i].name), make_native(methods[i].name, methods[i].fn));
	}
	bool ever = avm1_everProperty;
	for (unsigned i = 0; i < sizeof members / sizeof *members; i++) {
		Any a[] = {any_str(members[i].name), make_native(members[i].name, members[i].get),
			members[i].set != NULL ? make_native(members[i].name, members[i].set) : ANY_NULL};
		object_addProperty(vm, proto, 3, a);
	}
	avm1_everProperty = ever; /* (from the first XML on: xml_doc) */
	dyn_set(ctor, "prototype", proto);
	Dict_set(vm->global, any_str("XML"), ctor);
	Dict_set(vm->global, any_str("XMLNode"), make_native("XMLNode", xmlnode_ctor));
}
