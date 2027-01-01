/* XML (E4X): the XML section that was in as3rt.c, its own file (2026-12-07) */
#include "as3rt_internal.h"

/* ---- XML ----------------------------------------------------------------------------------------------- */

/* the children of an element without any (most of a map's are so): one list for all, never written (xml_push) */
static As3List xmlNoChildren = {.klass = &As3List_class};

As3Xml *xml_new(const char *name)
{
	As3Xml *x = as3_alloc(sizeof *x);
	x->klass = &As3Xml_class;
	x->name = name;
	x->text = "";
	x->childList = &xmlNoChildren;
	return x;
}

static void xml_push(As3Xml *x, Any child)
{
	if (x->childList == &xmlNoChildren) {
		As3List *own = List_new();
		AS3_STORE_WB(As3List *, x->childList, own);
	}
	List_push(x->childList, child);
}

/* a character reference "&#65;" or "&#x41;" at s (n bytes left): its code point, *len its length with the ';'.
   0: not one (left as it is, as an unknown entity). Flash's XML reads them; they stayed as text here before. */
static uint32_t xml_char_ref(const char *s, size_t n, size_t *len)
{
	if (n < 4 || s[0] != '&' || s[1] != '#') {
		return 0;
	}
	bool hex = s[2] == 'x' || s[2] == 'X';
	size_t i = hex ? 3 : 2, digits = 0;
	uint32_t c = 0;
	for (; i < n && s[i] != ';'; i++, digits++) {
		int d = s[i] >= '0' && s[i] <= '9' ? s[i] - '0'
			: hex && s[i] >= 'a' && s[i] <= 'f' ? s[i] - 'a' + 10
			: hex && s[i] >= 'A' && s[i] <= 'F' ? s[i] - 'A' + 10 : -1;
		if (d < 0 || c > 0x10FFFFu / (hex ? 16u : 10u)) {
			return 0;
		}
		c = c * (hex ? 16u : 10u) + (uint32_t)d;
	}
	if (i >= n || digits == 0 || c == 0 || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) {
		return 0;
	}
	*len = i + 1;
	return c;
}

/* code point c as UTF-8 at q (at most 4 bytes, never more than its reference took: "&#1;" is 4 bytes); the end */
static char *xml_put_utf8(char *q, uint32_t c)
{
	if (c < 0x80) {
		*q++ = (char)c;
	} else if (c < 0x800) {
		*q++ = (char)(0xC0 | (c >> 6)), *q++ = (char)(0x80 | (c & 63));
	} else if (c < 0x10000) {
		*q++ = (char)(0xE0 | (c >> 12)), *q++ = (char)(0x80 | ((c >> 6) & 63)), *q++ = (char)(0x80 | (c & 63));
	} else {
		*q++ = (char)(0xF0 | (c >> 18)), *q++ = (char)(0x80 | ((c >> 12) & 63));
		*q++ = (char)(0x80 | ((c >> 6) & 63)), *q++ = (char)(0x80 | (c & 63));
	}
	return q;
}

/* ---- TEXT NODES (XML_AUDIT X-03) -------------------------------------------------------------------------------------
   Flash: text and CDATA are child nodes of their own, in their place among the elements (Ruffle e4x.rs E4XNodeKind::Text).
   Most elements of a map have text and nothing else, or nothing: they keep it in text as before, no node is made for it until
   children() or text() asks (xml_text_child). An element with a child node holds each of its texts as a node, in order;
   its text field is still all of them together, which toString, equality and AVM1's nodeValue read. */

static As3Xml *xml_text_node(const char *t, As3Xml *parent)
{
	As3Xml *n = xml_new("");
	n->kind = XML_TEXT;
	n->text = t;
	n->parentNode = parent;
	return n;
}

/* the one text child of an element that keeps its text in text alone; NULL: it has none */
static As3Xml *xml_text_child(const As3Xml *x)
{
	if (x == NULL || x->kind != XML_ELEMENT || x->attribute || x->childList->length != 0 || x->text[0] == 0) {
		return NULL;
	}
	return xml_text_node(x->text, (As3Xml *)x);
}

/* x is about to get its first child node: the text it held alone becomes a node in front */
static void xml_open(As3Xml *x)
{
	if (x->childList->length == 0 && x->text[0] != 0) {
		xml_push(x, any_obj(xml_text_node(x->text, x)));
	}
}

/* text put after the last child of x. join: it goes on the text just before it (the reader: a text, then CDATA, then text
   again is one run); else it is a text node of its own, as appendChild("t") makes. An element with nothing in it yet keeps the
   text alone, without a node */
static void xml_add_text(As3Xml *x, const char *t, bool join)
{
	if (t == NULL || t[0] == 0) {
		return;
	}
	if (!join) {
		xml_open(x);
	}
	uint32_t n = x->childList->length;
	if (n > 0) {
		As3Xml *last = LIST_AT(x->childList, n - 1).u.p;
		if (join && last->kind == XML_TEXT) {
			AS3_STORE_WB(const char *, last->text, AS3_CAT(last->text, t));
		} else {
			xml_push(x, any_obj(xml_text_node(t, x)));
		}
	}
	AS3_STORE_WB(const char *, x->text, x->text[0] ? AS3_CAT(x->text, t) : t);
}

/* c leaves its parent: a text node takes its text with it (X-03) */
static void xml_detach(As3Xml *c)
{
	if (c == NULL || c->parentNode == NULL) {
		return;
	}
	As3Xml *p = c->parentNode;
	As3List *siblings = p->childList;
	int32_t at = List_indexOf(siblings, any_obj(c));
	if (at >= 0) {
		List_splice(siblings, at, 1, NULL);
		if (c->kind == XML_TEXT) {
			Xml_retext(p); /* text is its text nodes together (X-03) */
		}
	} else if (c->kind == XML_TEXT && siblings->length == 0) { /* the one text of <s>hi</s> (xml_text_child) */
		AS3_STORE_WB(const char *, p->text, "");
	}
	AS3_STORE_WB(As3Xml *, c->parentNode, NULL);
}

/* a node put after the last child of x (appendChild): it leaves its parent first (xml_detach), a text node too, which keeps
   its identity here; x's text before it becomes a node in front of it */
static void xml_add_node(As3Xml *x, As3Xml *c)
{
	xml_detach(c);
	xml_open(x);
	AS3_STORE_WB(As3Xml *, c->parentNode, x);
	xml_push(x, any_obj(c));
	if (c->kind == XML_TEXT && c->text[0] != 0) {
		AS3_STORE_WB(const char *, x->text, x->text[0] ? AS3_CAT(x->text, c->text) : c->text);
	}
}

void Xml_retext(As3Xml *x)
{
	if (x == NULL) {
		return;
	}
	StrBuf out = {0};
	for (uint32_t i = 0; i < x->childList->length; i++) {
		const As3Xml *c = LIST_AT(x->childList, i).u.p;
		if (c->kind == XML_TEXT) {
			sb_add(&out, c->text);
		}
	}
	AS3_STORE_WB(const char *, x->text, sb_done(&out));
}

const char *Xml_nodeKind(const As3Xml *x)
{
	if (x == NULL) {
		return NULL;
	}
	return x->attribute ? "attribute" : x->kind == XML_TEXT ? "text" : "element";
}

bool Xml_hasSimpleContent(const As3Xml *x)
{
	if (x == NULL) {
		return false;
	}
	for (uint32_t i = 0; i < x->childList->length; i++)
		if (((const As3Xml *)LIST_AT(x->childList, i).u.p)->kind == XML_ELEMENT) {
			return false;
		}
	return true;
}

static const char *xml_unescape(const char *s, size_t n)
{
	if (memchr(s, '&', n) == NULL) {
		return bytes_dup(s, n);
	}
	char *out = as3_alloc_atomic(n + 1), *q = out;
	for (size_t i = 0; i < n; i++) {
		if (s[i] == '&') {
			size_t len = 0;
			uint32_t c = xml_char_ref(s + i, n - i, &len);
			if (c != 0) {
				q = xml_put_utf8(q, c);
				i += len - 1;
				continue;
			}
			static const struct { const char *ent; char ch; } ents[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
			bool done = false;
			for (unsigned k = 0; k < 5 && !done; k++) {
				size_t len = strlen(ents[k].ent);
				if (i + len <= n && strncmp(s + i, ents[k].ent, len) == 0) {
					*q++ = ents[k].ch;
					i += len - 1;
					done = true;
				}
			}
			if (done) {
				continue;
			}
		}
		*q++ = s[i];
	}
	*q = 0;
	return out;
}

/* THE NAMES OF ONE TEXT: a map file has a few dozen element and attribute names, thousands of times each. One string
   for each (a string never changes). On the stack while a text is read: the collector sees them there. */
#define XML_NAMES 128
/* the first fault in a text (XML_AUDIT X-06): Flash's error number and the names its message gives. Recorded while the text is
   read, which goes on as before, so Xml_parse (AVM1's XML, AMF) still gets its lenient tree; Xml_parseStrict throws it */
typedef struct {
	int code;
	const char *a, *b;
} XmlFault;
typedef struct {
	const char *names[XML_NAMES];
	XmlFault fault;
} XmlNames;

static void xml_fault(XmlNames *k, int code, const char *a, const char *b)
{
	if (k->fault.code == 0) {
		k->fault.code = code, k->fault.a = a, k->fault.b = b;
	}
}

static const char *xml_name(XmlNames *t, const char *s, size_t n)
{
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < n; i++)
		h = (h ^ (uint8_t)s[i]) * 16777619u;
	const char **at = &t->names[(h ^ h >> 11) & (XML_NAMES - 1)];
	if (*at == NULL || strncmp(*at, s, n) != 0 || (*at)[n] != 0) {
		*at = bytes_dup(s, n);
	}
	return *at;
}

/* a value: a whole number 0..4095 as it is written ("17", not "007") is the shared string of that number, which also
   gives the number back without being read (small_num_of) */
static const char *xml_value(const char *s, size_t n)
{
	if (n > 0 && n <= 4 && (s[0] != '0' || n == 1)) {
		int v = 0;
		size_t i = 0;
		while (i < n && s[i] >= '0' && s[i] <= '9')
			v = v * 10 + (s[i++] - '0');
		if (i == n && v < SMALL_NUMS) {
			return small_num_str(v);
		}
	}
	if (n == 0) {
		return "";
	}
	return xml_unescape(s, n);
}

static void xml_skip_ws(const char **p)
{
	while (**p == ' ' || **p == '\t' || **p == '\n' || **p == '\r')
		(*p)++;
}

/* Skips a "<!" declaration of the prolog, such as a DOCTYPE, and returns what follows it. Its internal subset ([...]) is skipped
   whole: the first '>' of an <!ENTITY ...> in it ended the DOCTYPE, the rest ("]>") was taken for the root and the document
   came out empty (XML_AUDIT X-09). A '>' or ']' inside a quoted value or a comment of the subset ends nothing. Flash ignores
   the DOCTYPE (Ruffle e4x.rs: Event::DocType(_) => {}), so nothing of it is kept here either. */
static const char *xml_skip_decl(const char *p)
{
	int subset = 0;
	char quote = 0;
	for (p += 2; *p != '\0'; p++) {
		if (quote != 0) {
			if (*p == quote) {
				quote = 0;
			}
		} else if (*p == '"' || *p == '\'') {
			quote = *p;
		} else if (subset > 0 && strncmp(p, "<!--", 4) == 0) {
			const char *e = strstr(p + 4, "-->");
			if (e == NULL) {
				break;
			}
			p = e + 2;
		} else if (subset > 0 && strncmp(p, "<?", 2) == 0) { /* a processing instruction: its quotes are text */
			const char *e = strstr(p + 2, "?>");
			if (e == NULL) {
				break;
			}
			p = e + 1;
		} else if (*p == '[') {
			subset++;
		} else if (*p == ']' && subset > 0) {
			subset--;
		} else if (*p == '>' && subset == 0) {
			return p + 1;
		}
	}
	return p + strlen(p);
}

As3Again *as3_again(void **cell)
{
	return cell != NULL ? AS3_WB(As3Again *, *cell) : NULL;
}

void **as3_again_hold(const char *text, uint32_t bytes, void *made)
{
	char *own = as3_alloc_atomic((size_t)bytes + 1);
	memcpy(own, text, bytes);
	own[bytes] = 0;
	As3Again *a = as3_alloc(sizeof *a);
	AS3_STORE_WB(const char *, a->text, own);
	AS3_STORE_WB(void *, a->made, made);
	void **cell = as3_gc_alloc(sizeof(void *), AS3_GC_WEAK);
	*cell = a;
	return cell;
}

void xml_add_attr(As3Xml *x, const char *name, const char *value)
{
	const char **names = as3_alloc((x->attrCount + 1) * sizeof *names);
	const char **values = as3_alloc((x->attrCount + 1) * sizeof *values);
	if (x->attrCount) {
		memcpy(names, x->attrNames, x->attrCount * sizeof *names);
		memcpy(values, x->attrValues, x->attrCount * sizeof *values);
	}
	names[x->attrCount] = AS3_WB(const char *, name); /* stored after another block was made: the barrier */
	values[x->attrCount] = AS3_WB(const char *, value);
	x->attrNames = names, x->attrValues = values;
	x->attrCount++;
}

/* the first attributes of x: one block, the names and then the values (xml_add_attr makes two of it when one is added) */
static void xml_attrs(As3Xml *x, const char *const *names, const char *const *values, uint32_t n)
{
	const char **t = as3_alloc(2 * n * sizeof *t);
	for (uint32_t i = 0; i < n; i++) {
		t[i] = AS3_WB(const char *, names[i]); /* made before this block: the barrier */
		t[n + i] = AS3_WB(const char *, values[i]);
	}
	x->attrNames = t, x->attrValues = t + n;
	x->attrCount = n;
}

#define XML_ATTRS 24 /* this many are read before their tables are made, once; the rest one by one */
/* ADAPTATION: a depth limit. Flash parses a nesting as deep as memory allows; here the parser is
   recursive and the 3DS stack is small, so a deeper document is cut (the first XML_MAX_DEPTH levels
   stay, the rest is dropped as malformed input would be). AMF has its own limit (AMF_MAX_DEPTH). */
#define XML_MAX_DEPTH 256

static As3Xml *xml_element(const char **pp, XmlNames *known, int depth)
{
	/* the characters that end a name: one look each */
	static const uint8_t ends[256] = {[0] = 3, [' '] = 3, ['\t'] = 1, ['\n'] = 1, ['\r'] = 1, ['>'] = 3, ['/'] = 3, ['='] = 2};
	const char *p = *pp;
	if (depth > XML_MAX_DEPTH) {
		*pp = p + strlen(p); /* nothing deeper is read: the parent ends its element */
		xml_fault(known, -1, NULL, NULL); /* the port's limit, not a fault of the text: nothing is judged */
		return NULL;
	}
	/* skip prolog, comments, doctype */
	for (;;) {
		xml_skip_ws(&p);
		if (p[0] != '<' || (p[1] != '?' && p[1] != '!')) {
			break;
		}
		if (p[1] == '?') {
			const char *e = strstr(p, "?>");
			if (e == NULL) {
				xml_fault(known, strncmp(p, "<?xml", 5) == 0 && (ends[(uint8_t)p[5]] & 1) ? 1092 : 1097, NULL, NULL);
			}
			p = e ? e + 2 : p + strlen(p);
		} else if (strncmp(p, "<!--", 4) == 0) {
			const char *e = strstr(p, "-->");
			if (e == NULL) {
				xml_fault(known, 1094, NULL, NULL);
			}
			p = e ? e + 3 : p + strlen(p);
		} else {
			p = xml_skip_decl(p);
		}
	}
	if (*p != '<') {
		*pp = p;
		return NULL;
	}
	p++;
	const char *n0 = p;
	while ((ends[(uint8_t)*p] & 1) == 0)
		p++;
	if (p == n0) { /* "<>", "< a>" */
		xml_fault(known, 1090, NULL, NULL);
	}
	As3Xml *x = xml_new(xml_name(known, n0, (size_t)(p - n0)));
	const char *names[XML_ATTRS], *values[XML_ATTRS];
	uint32_t attrs = 0;
	for (;;) {
		xml_skip_ws(&p);
		if (*p == 0 || *p == '>' || *p == '/') {
			if (*p == 0) { /* "<a x='1'": the tag never ends */
				xml_fault(known, 1090, NULL, NULL);
			}
			break;
		}
		const char *a0 = p;
		while ((ends[(uint8_t)*p] & 2) == 0)
			p++;
		const char *aname = xml_name(known, a0, (size_t)(p - a0));
		xml_skip_ws(&p);
		const char *value = "";
		bool quoted = false;
		if (*p == '=') {
			p++;
			xml_skip_ws(&p);
			char quote = *p;
			if (quote == '"' || quote == '\'') {
				const char *v0 = ++p;
				while (*p && *p != quote)
					p++;
				value = xml_value(v0, (size_t)(p - v0));
				if (*p) {
					p++;
					quoted = true;
				}
			}
		}
		if (!quoted) { /* "<a b>", "<a b=1>" or a value that never ends */
			xml_fault(known, 1090, NULL, NULL);
		}
		for (uint32_t i = 0; i < attrs; i++)
			if (names[i] == aname || (names[i][0] == aname[0] && strcmp(names[i], aname) == 0)) { /* mostly one string (xml_name) */
				xml_fault(known, 1104, aname, x->name);
			}
		for (uint32_t i = 0; i < x->attrCount; i++)
			if (strcmp(x->attrNames[i], aname) == 0) {
				xml_fault(known, 1104, aname, x->name);
			}
		if (attrs < XML_ATTRS) {
			names[attrs] = aname, values[attrs++] = value;
			continue;
		}
		if (x->attrCount == 0) {
			xml_attrs(x, names, values, attrs);
		}
		xml_add_attr(x, aname, value);
	}
	if (x->attrCount == 0 && attrs > 0) {
		xml_attrs(x, names, values, attrs);
	}
	if (*p == '/') { /* <a ... /> */
		p++;
		if (*p == '>') {
			p++;
		} else {
			xml_fault(known, 1090, NULL, NULL);
		}
		*pp = p;
		return x;
	}
	if (*p == '>') {
		p++;
	}
	for (;;) {
		xml_skip_ws(&p); /* the spaces between two elements are no text: not copied */
		if (*p && *p != '<') {
			const char *t0 = p;
			const char *e = strchr(p, '<');
			p = e ? e : p + strlen(p);
			/* XML.ignoreWhitespace (true by default): a text node loses its leading and trailing white space,
			   so <a>  hi  </a> reads as "hi" (ECMA-357 10.3.1). CDATA keeps its spaces. */
			const char *t1 = p;
			while (t1 > t0 && (t1[-1] == ' ' || t1[-1] == '\t' || t1[-1] == '\n' || t1[-1] == '\r')) {
				t1--;
			}
			xml_add_text(x, xml_unescape(t0, (size_t)(t1 - t0)), true);
		}
		if (*p == 0) { /* "<a>open": the element never ends */
			xml_fault(known, 1085, x->name, NULL);
			break;
		}
		if (p[1] == '/') {
			/* its end tag: "</a>", or "</a >" / "</a/>", which Flash takes too (Ruffle e4x.rs parse). Another name ("<a><b></a>")
			   leaves this one open: #1085 names it */
			const char *n0 = p + 2, *n1 = n0;
			while ((ends[(uint8_t)*n1] & 1) == 0)
				n1++;
			if ((size_t)(n1 - n0) != strlen(x->name) || strncmp(n0, x->name, (size_t)(n1 - n0)) != 0) {
				xml_fault(known, 1085, x->name, NULL);
			}
			const char *e = strchr(p, '>');
			if (e == NULL) {
				xml_fault(known, 1090, NULL, NULL);
			}
			p = e ? e + 1 : p + strlen(p);
			break;
		}
		if (p[1] == '!' && strncmp(p, "<![CDATA[", 9) == 0) {
			const char *e = strstr(p, "]]>");
			if (e == NULL) {
				xml_fault(known, 1091, NULL, NULL);
			}
			size_t n = e ? (size_t)(e - p - 9) : strlen(p + 9);
			xml_add_text(x, bytes_dup(p + 9, (size_t)n), true); /* CDATA is text (nodeKind "text"), one run with the text around it */
			p = e ? e + 3 : p + strlen(p);
			continue;
		}
		/* a comment may be the last thing in its element, or have text after it. Skipped by xml_element, which wants an element
		   next, the closing tag was read as one and the whole rest stood a level too deep (Level Up!: 4 of 39 scenes) */
		bool comment = p[1] == '!' && strncmp(p, "<!--", 4) == 0;
		if (comment || p[1] == '?') {
			const char *e = strstr(p, comment ? "-->" : "?>");
			if (e == NULL) {
				xml_fault(known, comment ? 1094 : 1097, NULL, NULL);
			}
			p = e ? e + (comment ? 3 : 2) : p + strlen(p);
			continue;
		}
		As3Xml *child = xml_element(&p, known, depth + 1);
		if (child == NULL) {
			break;
		}
		xml_open(x); /* "one<b/>two": the text before the first element becomes a node in front of it */
		child->parentNode = x;
		xml_push(x, any_obj(child));
	}
	*pp = p;
	return x;
}

/* what may follow the root: spaces, comments and processing instructions. Another element or text is #1088 (Flash's XML takes
   one element, Ruffle globals/xml.rs init) */
static void xml_after_root(const char *p, XmlNames *known)
{
	for (;;) {
		xml_skip_ws(&p);
		if (*p == 0) {
			return;
		}
		bool comment = strncmp(p, "<!--", 4) == 0;
		if (!comment && strncmp(p, "<?", 2) != 0) {
			xml_fault(known, 1088, NULL, NULL);
			return;
		}
		const char *e = strstr(p, comment ? "-->" : "?>");
		if (e == NULL) {
			xml_fault(known, comment ? 1094 : 1097, NULL, NULL);
			return;
		}
		p = e + (comment ? 3 : 2);
	}
}

static As3Xml *xml_read(const char *text, XmlFault *fault)
{
	const char *p = text;
	XmlNames known = {{NULL}, {0, NULL, NULL}};
	As3Xml *x = xml_element(&p, &known, 0);
	if (x != NULL || strchr(p, '<') != NULL) { /* text alone is no fault ("hello", X-07); text then markup is */
		xml_after_root(p, &known);
	}
	*fault = known.fault;
	if (x != NULL) {
		return x;
	}
	/* no element: Flash's XML is then a text node (new XML("hello") is "hello", new XML("") an empty one; Ruffle
	   globals/xml.rs init). Whitespace around it goes, as with Flash's default ignoreWhitespace. Text with markup after it is
	   the fault #1088 above; read leniently (Xml_parse) it stays an empty element, as before. */
	xml_skip_ws(&p);
	if (strchr(p, '<') != NULL) {
		return xml_new("");
	}
	size_t n = strlen(p);
	while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\n' || p[n - 1] == '\r'))
		n--;
	return xml_text_node(n > 0 ? xml_unescape(p, n) : "", NULL);
}

static As3Xml *xml_parse(const char *text, XmlFault *fault)
{
	if (text == NULL) {
		return xml_new("");
	}
	size_t n = strlen(text);
	if (n < AS3_AGAIN_MIN || n > AS3_AGAIN_MAX) {
		return xml_read(text, fault);
	}
	/* as3rt.h: the same again. A text seen once is only its length and a few of its bytes */
	static struct {
		uint32_t bytes, some;
		void **cell;
	} seen[AS3_AGAIN];
	static unsigned next;
	uint32_t some = 2166136261u;
	for (size_t i = 0; i < n; i += n / 256)
		some = (some ^ (uint8_t)text[i]) * 16777619u;
	unsigned k = 0;
	while (k < AS3_AGAIN && (seen[k].bytes != n || seen[k].some != some))
		k++;
	if (k == AS3_AGAIN) {
		k = next++ % AS3_AGAIN;
		seen[k].bytes = (uint32_t)n, seen[k].some = some;
		seen[k].cell = NULL;
		return xml_read(text, fault);
	}
	As3Again *a = as3_again(seen[k].cell);
	if (a != NULL && memcmp(a->text, text, n) == 0) {
		return Xml_copy(a->made);
	}
	As3Xml *x = xml_read(text, fault);
	if (fault->code == 0) { /* only a text without fault is kept: the copy given later is not judged again */
		seen[k].cell = as3_again_hold(text, (uint32_t)n, Xml_copy(x));
	}
	return x;
}

As3Xml *Xml_parse(const char *text)
{
	XmlFault fault = {0, NULL, NULL};
	return xml_parse(text, &fault);
}

/* new XML(text) / XML(text) in AS3: a text Flash does not take is a TypeError, where the tree read up to the fault came back
   (XML_AUDIT X-06). Messages as Flash's (Ruffle error_messages.rs). AVM1's XML and AMF keep Xml_parse, which never throws. */
static void xml_throw(XmlFault f)
{
	const char *m;
	switch (f.code) {
	case 1085:
		m = AS3_CAT("Error #1085: The element type \"", f.a, "\" must be terminated by the matching end-tag \"</", f.a, ">\".");
		break;
	case 1088:
		m = "Error #1088: The markup in the document following the root element must be well-formed.";
		break;
	case 1091:
		m = "Error #1091: XML parser failure: Unterminated CDATA section.";
		break;
	case 1092:
		m = "Error #1092: XML parser failure: Unterminated XML declaration.";
		break;
	case 1094:
		m = "Error #1094: XML parser failure: Unterminated comment.";
		break;
	case 1097:
		m = "Error #1097: XML parser failure: Unterminated processing instruction.";
		break;
	case 1104:
		m = AS3_CAT("Error #1104: Attribute \"", f.a, "\" was already specified for element \"", f.b, "\".");
		break;
	default:
		m = "Error #1090: XML parser failure: element is malformed.";
		f.code = 1090;
		break;
	}
	as3_throw(as3_make_error("TypeError", m, f.code));
}

As3Xml *Xml_parseStrict(const char *text)
{
	XmlFault f = {0, NULL, NULL};
	As3Xml *x = xml_parse(text, &f);
	if (f.code > 0) {
		xml_throw(f);
	}
	return x;
}

/* SEVERAL ROOTS: XMLList(text) and new XMLList(text) read a text of any number of elements and texts, "<a/><b/>" two
   (ECMA-357 10.4.1 ToXMLList; Ruffle E4XNode::parse gives every top-level node). XMLList(s) was a cast of the String's
   characters to a list: length() read past them (AddressSanitizer global-buffer-overflow), and new XMLList(s) had no
   constructor at all. The items have no parent (10.4.1 step 2.e). Comments and processing instructions between them go,
   a text between them is a text node (the form xml_read gives one: an element without a name), CDATA one too. The faults
   are the ones of XML(text), except #1088: more than one root is the point here. */
static As3List *xml_read_list(const char *text, XmlFault *fault)
{
	const char *p = text != NULL ? text : "";
	XmlNames known = {{NULL}, {0, NULL, NULL}};
	As3List *out = List_new();
	for (;;) {
		xml_skip_ws(&p);
		if (*p == 0) {
			break;
		}
		const char *t0 = p, *t1;
		if (strncmp(p, "<![CDATA[", 9) == 0) { /* xml_element would skip it as a declaration */
			const char *e = strstr(p + 9, "]]>");
			if (e == NULL) {
				xml_fault(&known, 1091, NULL, NULL);
			}
			t0 = p + 9, t1 = e ? e : p + strlen(p);
			p = e ? e + 3 : t1;
			As3Xml *t = xml_new("");
			AS3_STORE_WB(const char *, t->text, bytes_dup(t0, (size_t)(t1 - t0)));
			List_push(out, any_obj(t));
			continue;
		}
		if (*p != '<') { /* a text: up to the next markup, its spaces at the end gone (ignoreWhitespace) */
			const char *e = strchr(p, '<');
			p = t1 = e ? e : p + strlen(p);
			while (t1 > t0 && (t1[-1] == ' ' || t1[-1] == '\t' || t1[-1] == '\n' || t1[-1] == '\r')) {
				t1--;
			}
			As3Xml *t = xml_new("");
			AS3_STORE_WB(const char *, t->text, xml_unescape(t0, (size_t)(t1 - t0)));
			List_push(out, any_obj(t));
			continue;
		}
		As3Xml *x = xml_element(&p, &known, 0); /* comments and processing instructions before it are skipped there */
		if (x != NULL) {
			List_push(out, any_obj(x));
		} else if (p == t0) { /* nothing read: never so, but no endless loop */
			break;
		}
	}
	*fault = known.fault;
	return out;
}

As3List *XmlList_parse(const char *text)
{
	XmlFault f = {0, NULL, NULL};
	As3List *l = xml_read_list(text, &f);
	if (f.code > 0) {
		xml_throw(f);
	}
	return l;
}

/* XMLList(v) (copy false) and new XMLList(v) (copy true): an XMLList is itself or a copy of its list (the nodes are the same,
   E4X 13.5.1 / 13.5.2), an XML a list of it, undefined and null an empty list (Ruffle globals/xml_list.rs), anything else its
   text read as above */
As3List *XmlList_new(Any v, bool copy)
{
	if (v.tag == ANY_T_UNDEF || v.tag == ANY_T_NULL) {
		return List_new();
	}
	if (v.tag == ANY_T_OBJ && v.u.p != NULL) {
		const As3Class *k = ((As3Object *)v.u.p)->klass;
		if (k == &As3Xml_class) {
			return List_of(1, (Any[]){v});
		}
		if (as3_is_list_class(k)) {
			return copy ? List_slice(v.u.p, 0, 0x7fffffff) : v.u.p;
		}
	}
	return XmlList_parse(any_to_str(v));
}

const char *Xml_attr(const As3Xml *x, const char *name)
{
	if (name == NULL) {
		name = "null"; /* attribute(null): the attribute named "null", as String(null) (code scan KS-41) */
	}
	for (uint32_t i = 0; x != NULL && i < x->attrCount; i++)
		if (x->attrNames[i][0] == name[0] && strcmp(x->attrNames[i], name) == 0) {
			return x->attrValues[i];
		}
	return "";
}

/* the URI of an xmlns declaration on x or an ancestor: `xmlns:prefix`, or `xmlns` for prefix NULL; NULL when none */
static const char *xml_declared_ns(const As3Xml *x, const char *prefix)
{
	char key[128];
	snprintf(key, sizeof key, prefix != NULL ? "xmlns:%s" : "xmlns", prefix != NULL ? prefix : "");
	for (; x != NULL; x = x->parentNode) {
		for (uint32_t i = 0; i < x->attrCount; i++)
			if (strcmp(x->attrNames[i], key) == 0) {
				return x->attrValues[i];
			}
	}
	return NULL;
}

const char *Xml_namespace(const As3Xml *x)
{
	if (x == NULL || x->name == NULL) {
		return "";
	}
	const char *colon = strchr(x->name, ':');
	const char *uri;
	if (colon != NULL) {
		char prefix[128];
		size_t n = (size_t)(colon - x->name);
		if (n >= sizeof prefix) {
			n = sizeof prefix - 1;
		}
		memcpy(prefix, x->name, n);
		prefix[n] = 0;
		uri = xml_declared_ns(x, prefix);
	} else {
		uri = xml_declared_ns(x, NULL);
	}
	return uri != NULL ? uri : "";
}

const char *Xml_namespacePrefix(const As3Xml *x, const char *prefix)
{
	return xml_declared_ns(x, prefix);
}

const char *Xml_attrQ(const As3Xml *x, const char *uri, const char *local)
{
	if (x == NULL || local == NULL) {
		return "";
	}
	if (uri != NULL && uri[0] == 0) {
		return Xml_attr(x, local);
	}
	for (uint32_t i = 0; i < x->attrCount; i++) {
		const char *name = x->attrNames[i];
		const char *colon = strchr(name, ':');
		if (colon == NULL || strcmp(colon + 1, local) != 0 || strncmp(name, "xmlns", 5) == 0) {
			continue;
		}
		if (uri == NULL) {
			return x->attrValues[i];
		}
		char prefix[128];
		size_t n = (size_t)(colon - name);
		if (n >= sizeof prefix) {
			continue;
		}
		memcpy(prefix, name, n);
		prefix[n] = 0;
		const char *declared = xml_declared_ns(x, prefix);
		if (declared != NULL && strcmp(declared, uri) == 0) {
			return x->attrValues[i];
		}
	}
	return "";
}

const char *Xml_setAttr(As3Xml *x, const char *name, const char *value)
{
	if (x == NULL) {
		return value;
	}
	if (value == NULL) {
		value = "null";
	}
	if (name == NULL) {
		name = "null";
	}
	for (uint32_t i = 0; i < x->attrCount; i++)
		if (strcmp(x->attrNames[i], name) == 0) {
			AS3_STORE_WB(const char *, x->attrValues[i], value);
			return value;
		}
	xml_add_attr(x, name, value);
	return value;
}

As3List *Xml_children(const As3Xml *x)
{
	As3Xml *t = xml_text_child(x); /* <s>hi</s>: its one text node */
	if (t != NULL) {
		return List_of(1, (Any[]){any_obj(t)});
	}
	/* a copy: AS3 code appends to the node while it loops over its children */
	return x ? List_slice(x->childList, 0, 0x7fffffff) : List_new();
}

As3List *Xml_elements(const As3Xml *x, const char *name)
{
	if (name == NULL || strcmp(name, "*") == 0) { /* the elements only: no text (X-03) */
		As3List *out = List_new();
		for (uint32_t i = 0; x != NULL && i < x->childList->length; i++)
			if (((const As3Xml *)LIST_AT(x->childList, i).u.p)->kind == XML_ELEMENT) {
				List_push(out, LIST_AT(x->childList, i));
			}
		return out;
	}
	return Xml_child(x, name);
}

As3Xml *any_to_xml(Any v)
{
	if (v.tag == ANY_T_STR) {
		return Xml_parseStrict(v.u.s); /* XML(text): a text Flash does not take throws (X-06) */
	}
	if (v.tag != ANY_T_OBJ || v.u.p == NULL) {
		return NULL;
	}
	if (((const As3Object *)v.u.p)->klass == &As3Xml_class) {
		return v.u.p;
	}
	if (as3_is_list_class(((const As3Object *)v.u.p)->klass)) { /* an XMLList of one element */
		return Xml_first(v.u.p);
	}
	as3_warn("not XML where XML is wanted", any_className(v));
	return NULL;
}

/* the children of x called name: how many (*n), and the one at index at (NULL: there is none) */
static As3Xml *xml_find(const As3Xml *x, const char *name, uint32_t at, uint32_t *n)
{
	uint32_t count = x != NULL ? x->childList->length : 0, got = 0;
	As3Xml *found = NULL;
	if (name == NULL) { /* child(null): the name "null" */
		name = "null";
	}
	bool all = name[0] == '*' && name[1] == 0;
	if (all || (name[0] >= '0' && name[0] <= '9')) {
		As3Xml *t = xml_text_child(x); /* <s>hi</s>: its one text node is its one child */
		if (t != NULL) {
			count = 1;
		}
		if (all) { /* xml.* and child("*"): every child node, its text too (X-03) */
			*n = count;
			return at < count ? (t != NULL ? t : LIST_AT(x->childList, at).u.p) : NULL;
		}
		/* child(2): the third one (no element's name begins with a digit; E4X 13.4.4.6) */
		char *end;
		unsigned long k = strtoul(name, &end, 10);
		*n = *end == 0 && k < count;
		return *n != 0 && at == 0 ? (t != NULL ? t : LIST_AT(x->childList, k).u.p) : NULL;
	}
	for (uint32_t i = 0; i < count; i++) {
		As3Xml *c = LIST_AT(x->childList, i).u.p;
		if (c->kind == XML_ELEMENT && (c->name == name || (c->name[0] == name[0] && strcmp(c->name, name) == 0))) {
			if (got++ == at) {
				found = c;
			}
		}
	}
	*n = got;
	return found;
}

As3List *Xml_child(const As3Xml *x, const char *name)
{
	uint32_t n, put = 0;
	As3Xml *one = xml_find(x, name, 0, &n);
	if (n <= 1 || one == NULL || one->kind == XML_TEXT) { /* one, none, or the text node of <s>hi</s> */
		return n == 0 ? List_new() : List_of(1, (Any[]){any_obj(one)});
	}
	As3List *out = list_new_with(n);
	list_reserve_to(out, n, true);
	const char *of = name != NULL ? name : "null";
	bool all = of[0] == '*' && of[1] == 0;
	for (uint32_t i = 0; put < n; i++) {
		As3Xml *c = LIST_AT(x->childList, i).u.p;
		if (all || (c->kind == XML_ELEMENT && (c->name == of || (c->name[0] == of[0] && strcmp(c->name, of) == 0)))) {
			LIST_PUT(out, put, any_obj(c));
			put++;
		}
	}
	out->length = n;
	return out;
}

int32_t Xml_childCount(const As3Xml *x, const char *name)
{
	uint32_t n;
	xml_find(x, name, 0, &n);
	return (int32_t)n;
}

As3Xml *Xml_childAt(const As3Xml *x, const char *name, int32_t i)
{
	uint32_t n;
	return i < 0 ? NULL : xml_find(x, name, (uint32_t)i, &n);
}

/* the element that x.name.child = v writes into: the first child called name, made (empty, at the end) when x has
   none, as E4X resolves an empty list before writing to it (ECMA-357 9.2.1.2, ResolveValue). x.b.c = "deep" on <a/>
   gives <a><b><c>deep</c></b></a>; the write was lost (Xml_setChild on no element) */
As3Xml *Xml_childMade(As3Xml *x, const char *name)
{
	As3Xml *c = Xml_childAt(x, name, 0);
	if (c != NULL || x == NULL || name == NULL || x->kind != XML_ELEMENT || x->attribute || name[0] == '@' || strcmp(name, "*") == 0) {
		return c;
	}
	c = xml_new(name);
	Xml_appendChild(x, any_obj(c));
	return c;
}

static void xml_descend(const As3Xml *x, const char *name, As3List *out)
{
	bool all = strcmp(name, "*") == 0;
	As3Xml *t = all ? xml_text_child(x) : NULL; /* x..*: the text nodes too (X-03) */
	if (t != NULL) {
		List_push(out, any_obj(t));
	}
	for (uint32_t i = 0; x != NULL && i < x->childList->length; i++) {
		As3Xml *c = LIST_AT(x->childList, i).u.p;
		if (all || (c->kind == XML_ELEMENT && strcmp(c->name, name) == 0)) {
			List_push(out, any_obj(c));
		}
		xml_descend(c, name, out);
	}
}

As3List *Xml_descendants(const As3Xml *x, const char *name)
{
	As3List *out = List_new();
	if (name != NULL && strcmp(name, "@") == 0) { /* x..@name (parse.py): the attributes of x itself count too */
		if (x != NULL) {
			List_push(out, any_obj((void *)x));
		}
		name = "*";
	}
	xml_descend(x, name, out);
	return out;
}

As3List *Xml_attributes(const As3Xml *x)
{
	return Xml_attrList(x, "*");
}

/* x.@name as an XMLList: the attribute called name, or every attribute for "*" (an empty list when there is none).
   XML_AUDIT X-01: o["@id"] looked for a child element called "@id". ADAPTATION: the nodes are copies (Flash's are
   the element's own), so setting one does not change the element; their parent() is the element, as in Flash. */
As3List *Xml_attrList(const As3Xml *x, const char *name)
{
	if (name == NULL) {
		name = "null"; /* as Xml_attr */
	}
	bool all = strcmp(name, "*") == 0;
	As3List *out = List_new();
	for (uint32_t i = 0; x != NULL && i < x->attrCount; i++) {
		if (!all && strcmp(x->attrNames[i], name) != 0) {
			continue;
		}
		/* XML nodes: Level Up! takes them with for each (var a:XML ...), and a string was parsed as markup then: "" (T_XmlIndex) */
		As3Xml *a = xml_new(x->attrNames[i]);
		a->text = x->attrValues[i];
		a->attribute = true;
		AS3_STORE_WB(As3Xml *, a->parentNode, (As3Xml *)x);
		List_push(out, any_obj(a));
	}
	return out;
}

/* the text nodes of x, one item each (X-03): <a>one<b/>two</a>.text() has two. They were one String of all of them */
As3List *Xml_text(const As3Xml *x)
{
	As3List *out = List_new();
	As3Xml *t = xml_text_child(x);
	if (t != NULL) {
		List_push(out, any_obj(t));
	}
	for (uint32_t i = 0; x != NULL && i < x->childList->length; i++)
		if (((const As3Xml *)LIST_AT(x->childList, i).u.p)->kind == XML_TEXT) {
			List_push(out, LIST_AT(x->childList, i));
		}
	return out;
}

As3Xml *Xml_first(const As3List *list)
{
	if (list == NULL || list->length == 0) {
		return NULL;
	}
	Any first = LIST_AT(list, 0);
	/* only an XML item: an Array whose first item is an Object, a Point or a BitmapData was given back as
	   XML, and its fields were read as an XML's (audit M2). Like any_to_xml, anything else is not XML here */
	if (first.tag != ANY_T_OBJ || first.u.p == NULL || ((const As3Object *)first.u.p)->klass != &As3Xml_class) {
		if (!any_is_null(first)) {
			as3_warn("not XML where XML is wanted", any_className(first));
		}
		return NULL;
	}
	return first.u.p;
}

/* E4X ToString of a value that becomes text: null is "null" (never a NULL text, which the writer read) */
static const char *xml_value_text(Any v)
{
	const char *t = v.tag == ANY_T_NULL ? "null" : any_to_str(v);
	return t ? t : "";
}


Any Xml_setChild(As3Xml *x, const char *name, Any value)
{
	if (x == NULL || name == NULL || x->kind == XML_TEXT || x->attribute) { /* E4X 9.1.1.2: a text or attribute takes nothing */
		return value;
	}
	if (name[0] == '@') {
		Xml_setAttr(x, name + 1, any_to_str(value));
		return value;
	}
	bool isXml = is_xml(value);
	/* an XMLList puts its elements there; any other value (an Array [1, 2], a number, null) is
	   converted to a String: <b>1,2</b>, <c>null</c>. An Array's items were taken for XML nodes
	   (audit AUD-002, AUD-036, T_AuditXml) */
	bool isList = value.tag == ANY_T_OBJ && value.u.p != NULL && as3_is_list_class(((As3Object *)value.u.p)->klass);
	for (uint32_t i = 0; isList && i < ((const As3List *)value.u.p)->length; i++)
		isList = is_xml(LIST_AT((const As3List *)value.u.p, i));
	As3List *put = List_new();
	if (isXml) {
		List_push(put, value);
	} else if (isList) {
		const As3List *l = value.u.p;
		for (uint32_t i = 0; i < l->length; i++)
			List_push(put, LIST_AT(l, i));
	} else { /* text: an element of that name holding it */
		As3Xml *e = xml_new(name);
		AS3_STORE_WB(const char *, e->text, xml_value_text(value));
		List_push(put, any_obj(e));
	}
	for (uint32_t j = 0; j < put->length; j++) {
		if (is_xml(LIST_AT(put, j))) {
			As3Xml *c = LIST_AT(put, j).u.p;
			if (c->parentNode != NULL && c->parentNode != x) {
				xml_detach(c);
			}
		}
	}
	xml_open(x); /* <s>hi</s>.b = 1: the text stays, as a node in front (X-03) */
	/* the first child of that name keeps its place; the others go */
	int32_t at = -1;
	As3List *kept = List_new();
	for (uint32_t i = 0; i < x->childList->length; i++) {
		As3Xml *c = LIST_AT(x->childList, i).u.p;
		bool inPut = false;
		for (uint32_t j = 0; j < put->length; j++)
			if (is_xml(LIST_AT(put, j)) && LIST_AT(put, j).u.p == (void *)c) {
				inPut = true;
			}
		bool named = c->kind == XML_ELEMENT && strcmp(c->name, name) == 0; /* a text node has no name (X-03) */
		if (named || inPut) {
			if (named) {
				if (at < 0) {
					at = (int32_t)kept->length;
				}
				AS3_STORE_WB(As3Xml *, c->parentNode, NULL);
			}
			continue;
		}
		List_push(kept, LIST_AT(x->childList, i));
	}
	if (at < 0) {
		at = (int32_t)kept->length;
	}
	As3List *out = List_new();
	for (uint32_t i = 0; i < kept->length; i++) {
		if ((int32_t)i == at) {
			for (uint32_t j = 0; j < put->length; j++)
				List_push(out, LIST_AT(put, j));
		}
		List_push(out, LIST_AT(kept, i));
	}
	if (at == (int32_t)kept->length) {
		for (uint32_t j = 0; j < put->length; j++)
			List_push(out, LIST_AT(put, j));
	}
	for (uint32_t j = 0; j < out->length; j++)
		AS3_STORE_WB(As3Xml *, ((As3Xml *)LIST_AT(out, j).u.p)->parentNode, x);
	AS3_STORE_WB(As3List *, x->childList, out);
	Xml_retext(x); /* text is its text nodes together (X-03) */
	return value;
}

As3Xml *Xml_appendChild(As3Xml *x, Any child)
{
	if (x == NULL || x->kind == XML_TEXT || x->attribute) { /* Flash: only an element takes children */
		return x;
	}
	if (child.tag == ANY_T_OBJ && child.u.p != NULL && ((As3Object *)child.u.p)->klass == &As3Xml_class) {
		xml_add_node(x, child.u.p);
	} else if (child.tag == ANY_T_OBJ && child.u.p != NULL && as3_is_list_class(((As3Object *)child.u.p)->klass)) {
		const As3List *l = child.u.p;
		for (uint32_t i = 0; i < l->length; i++)
			Xml_appendChild(x, LIST_AT(l, i));
	} else if (child.tag != ANY_T_UNDEF) { /* a String, number, Boolean or null: a text node (T_AuditXml) */
		xml_add_text(x, xml_value_text(child), false);
	}
	return x;
}

/* new XML(v): an XML is copied, an XMLList of one item gives a copy of that item, anything else is
   read as text. as2c made it Xml_parse(String(v)): String() of an element without children is its text
   (""), so Snailiad's `new XML(<vars/>)` became an element without a name; the save data's <vars> was
   never found again, the snail came back at (0, 0) after dying, died, came back... (2026-11-23,
   T_XmlNew) */
As3Xml *Xml_new(Any v)
{
	if (v.tag == ANY_T_OBJ && v.u.p != NULL) {
		const As3Class *k = ((As3Object *)v.u.p)->klass;
		if (k == &As3Xml_class) {
			return Xml_copy(v.u.p);
		}
		if (as3_is_list_class(k)) {
			const As3List *l = v.u.p;
			if (l->length == 1 && LIST_AT(l, 0).tag == ANY_T_OBJ && LIST_AT(l, 0).u.p != NULL &&
				((As3Object *)LIST_AT(l, 0).u.p)->klass == &As3Xml_class) {
				return Xml_copy(LIST_AT(l, 0).u.p);
			}
		}
	}
	if (v.tag == ANY_T_UNDEF || v.tag == ANY_T_NULL) {
		return Xml_parse("");
	}
	return Xml_parseStrict(any_to_str(v));
}

As3Xml *Xml_convert(Any v)
{
	if (v.tag == ANY_T_OBJ && v.u.p != NULL) {
		const As3Class *k = ((const As3Object *)v.u.p)->klass;
		if (k != &As3Xml_class && !as3_is_list_class(k)) {
			return Xml_parseStrict(any_to_str(v));
		}
	}
	return any_to_xml(v);
}

As3Xml *Xml_copy(const As3Xml *x)
{
	if (x == NULL) {
		return NULL;
	}
	As3Xml *c = xml_new(x->name);
	c->attribute = x->attribute;
	c->text = x->text;
	c->kind = x->kind;
	c->attribute = x->attribute;
	if (x->attrCount > 0) {
		xml_attrs(c, x->attrNames, x->attrValues, x->attrCount);
	}
	for (uint32_t i = 0; i < x->childList->length; i++) {
		As3Xml *k = Xml_copy(LIST_AT(x->childList, i).u.p);
		k->parentNode = c;
		xml_push(c, any_obj(k));
	}
	return c;
}

int32_t Xml_length(const As3Xml *x)
{
	return x ? 1 : 0;
}

int32_t Xml_childIndex(const As3Xml *x)
{
	if (x == NULL || x->parentNode == NULL) {
		return -1;
	}
	if (x->kind == XML_TEXT && x->parentNode->childList->length == 0) { /* the one text of <s>hi</s> (xml_text_child) */
		return 0;
	}
	return List_indexOf(x->parentNode->childList, any_obj(x));
}

bool Xml_hasOwnProperty(const As3Xml *x, const char *name)
{
	if (x == NULL || name == NULL) {
		return false;
	}
	if (name[0] == '@') {
		for (uint32_t i = 0; i < x->attrCount; i++)
			if (strcmp(x->attrNames[i], name + 1) == 0) {
				return true;
			}
		return false;
	}
	return Xml_child(x, name)->length > 0;
}

static void xml_escape_into(StrBuf *out, const char *s, bool attr)
{
	const char *run = s;
	for (const char *p = s;; p++) {
		const char *rep = *p == '<' ? "&lt;" : *p == '>' ? "&gt;" : *p == '&' ? "&amp;" : (*p == '"' && attr) ? "&quot;" : NULL;
		if (rep != NULL || *p == 0) {
			sb_addn(out, run, (size_t)(p - run));
			if (rep != NULL) {
				sb_add(out, rep);
			}
			run = p + 1;
		}
		if (*p == 0) {
			break;
		}
	}
}

static const char *xml_escape(const char *s, bool attr)
{
	StrBuf out = {0};
	xml_escape_into(&out, s, attr);
	return sb_done(&out);
}

/* XML.prettyPrinting and XML.prettyIndent (13.4.3): lines and indents between elements, how many spaces a level */
bool Xml_prettyPrinting = true;
int32_t Xml_prettyIndent = 2;

static void xml_write(StrBuf *s, const As3Xml *x, int depth)
{
	char indent[64];
	int step = Xml_prettyIndent > 0 && Xml_prettyIndent < 63 ? Xml_prettyIndent : 0;
	int n = !Xml_prettyPrinting ? 0 : depth * step < 62 ? depth * step : 62;
	memset(indent, ' ', (size_t)n);
	indent[n] = 0;
	sb_add(s, indent);
	if (x->kind == XML_TEXT) { /* a text node: its text, escaped */
		xml_escape_into(s, x->text, false);
		return;
	}
	sb_add(s, "<");
	sb_add(s, x->name);
	for (uint32_t i = 0; i < x->attrCount; i++) {
		const char *name = x->attrNames[i], *value = x->attrValues[i];
		size_t n = strlen(name), v = strcspn(value, "<>&\"");
		char piece[96];
		if (value[v] == 0 && n + v + 4 <= sizeof piece && (unsigned char)name[0] < 0x80 && (unsigned char)value[0] < 0x80) {
			/* most of them: one piece instead of six */
			piece[0] = ' ';
			memcpy(piece + 1, name, n);
			piece[n + 1] = '=', piece[n + 2] = '"';
			memcpy(piece + n + 3, value, v);
			piece[n + 3 + v] = '"';
			sb_addn(s, piece, n + v + 4);
			continue;
		}
		sb_add(s, " ");
		sb_add(s, name);
		sb_add(s, "=\"");
		xml_escape_into(s, value, true);
		sb_add(s, "\"");
	}
	if (x->childList->length == 0 && x->text[0] == 0) {
		sb_add(s, "/>");
		return;
	}
	sb_add(s, ">");
	uint32_t count = x->childList->length;
	/* E4X 10.2.1: the children go on lines of their own unless there is one and it is text. A text kept alone in text
	   (xml_text_child) is such a one; with child nodes each text is one of them, in its place (X-03) */
	if (count == 0 || (count == 1 && ((const As3Xml *)LIST_AT(x->childList, 0).u.p)->kind == XML_TEXT)) {
		xml_escape_into(s, x->text, false);
	} else {
		for (uint32_t i = 0; i < count; i++) {
			if (Xml_prettyPrinting) {
				sb_add(s, "\n");
			}
			xml_write(s, LIST_AT(x->childList, i).u.p, depth + 1);
		}
		if (Xml_prettyPrinting) {
			sb_add(s, "\n");
		}
		sb_add(s, indent);
	}
	sb_add(s, "</");
	sb_add(s, x->name);
	sb_add(s, ">");
}

static const char *xml_string(const As3Xml *x, int depth)
{
	if (x->attribute) {
		return x->text;
	}
	StrBuf s = {0};
	xml_write(&s, x, depth);
	return sb_done(&s);
}

const char *Xml_toXMLString(const As3Xml *x)
{
	return x ? xml_string(x, 0) : "";
}

const char *Xml_value(Any v, bool attr)
{
	if (!attr && v.tag == ANY_T_OBJ && v.u.p != NULL) {
		const As3Class *k = ((const As3Object *)v.u.p)->klass;
		if (k == &As3Xml_class) { /* an element: put in as markup */
			return Xml_toXMLString(v.u.p);
		}
		if (as3_is_list_class(k)) { /* an XMLList: each of its elements */
			const As3List *l = v.u.p;
			StrBuf out = {0};
			for (uint32_t i = 0; i < l->length; i++) {
				Any e = LIST_AT(l, i);
				if (e.tag == ANY_T_OBJ && e.u.p != NULL && ((const As3Object *)e.u.p)->klass == &As3Xml_class) {
					xml_write(&out, e.u.p, 0);
				} else {
					sb_add(&out, xml_escape(xml_value_text(e), false));
				}
			}
			return sb_done(&out);
		}
	}
	const char *s = any_to_str(v);
	if (s == NULL) {
		s = v.tag == ANY_T_UNDEF ? "undefined" : "null";
	}
	s = xml_escape(s, attr);
	return attr ? AS3_CAT("\"", s, "\"") : s;
}

static const As3Xml *xml_item(const As3List *l, uint32_t i)
{
	Any v = LIST_AT(l, i);
	return v.tag == ANY_T_OBJ && ((As3Object *)v.u.p)->klass == &As3Xml_class ? v.u.p : NULL;
}

const char *XmlList_toXMLString(const As3List *l)
{
	StrBuf out = {0};
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		const As3Xml *x = xml_item(l, i);
		if (x != NULL) {
			if (i != 0) {
				sb_add(&out, "\n");
			}
			xml_write(&out, x, 0);
		} else if (LIST_AT(l, i).tag == ANY_T_STR) { /* a text node (Xml_text) */
			if (i != 0) {
				sb_add(&out, "\n");
			}
			xml_escape_into(&out, LIST_AT(l, i).u.s, false);
		}
	}
	return sb_done(&out);
}

bool XmlList_isAttrs(const As3List *l)
{
	bool attrs = l != NULL && l->length > 0;
	for (uint32_t i = 0; attrs && i < l->length; i++) {
		const As3Xml *x = xml_item(l, i);
		attrs = x != NULL && x->attribute;
	}
	return attrs;
}

const char *XmlList_toString(const As3List *l)
{
	if (l != NULL && l->length == 1 && LIST_AT(l, 0).tag == ANY_T_STR) {
		return LIST_AT(l, 0).u.s; /* x.text() as a String was "" (2026-12-03, T_ArrayEqNum) */
	}
	if (l != NULL && l->length == 1 && xml_item(l, 0) != NULL) {
		return Xml_toString(xml_item(l, 0));
	}
	if (XmlList_isAttrs(l)) { /* E4X 10.1.2: a list of attributes (x.item.@id) is their values one after the other, "12" */
		StrBuf out = {0};
		for (uint32_t i = 0; i < l->length; i++)
			sb_add(&out, xml_item(l, i)->text);
		return sb_done(&out);
	}
	/* E4X 10.1.2: a list without elements (x.text() of <a>one<b/>two</a>) is its texts one after the other, "onetwo" */
	bool simple = true;
	for (uint32_t i = 0; l != NULL && i < l->length && simple; i++) {
		const As3Xml *x = xml_item(l, i);
		simple = x != NULL ? x->kind == XML_TEXT || x->attribute : LIST_AT(l, i).tag == ANY_T_STR;
	}
	if (simple && l != NULL && l->length > 1) {
		StrBuf out = {0};
		for (uint32_t i = 0; i < l->length; i++) {
			const As3Xml *x = xml_item(l, i);
			sb_add(&out, x != NULL ? x->text : LIST_AT(l, i).u.s);
		}
		return sb_done(&out);
	}
	return XmlList_toXMLString(l);
}

/* list.@name, list["@name"]: the attributes called name ("*": all) of every element of an XMLList, in order (ECMA-357 9.2.1.1).
   The translator took the first element's only (x.item.@id gave "1" for two items, length() undefined), and a dynamic
   list["@id"] looked for children called "@id" ("") */
As3List *XmlList_attrList(const As3List *l, const char *name)
{
	As3List *out = List_new();
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		const As3Xml *x = xml_item(l, i);
		if (x == NULL) {
			continue;
		}
		As3List *a = Xml_attrList(x, name);
		for (uint32_t j = 0; j < a->length; j++)
			List_push(out, LIST_AT(a, j));
	}
	return out;
}

const char *XmlList_attribute(const As3List *l, const char *name)
{
	StrBuf out = {0};
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		const As3Xml *x = xml_item(l, i);
		if (x != NULL) {
			sb_add(&out, Xml_attr(x, name));
		}
	}
	return sb_done(&out);
}

/* E4X a + b where both are XML or XMLList (ECMA-357 11.4.1): a new XMLList of a's items, then b's. as2c added
   the two as numbers and cast the sum to a pointer: `list1.item + list2.item` crashed (Ruffle's
   avm2/xml_list_concat). A null side is no XML: the ordinary + then (text or number) */
static bool xml_add_items(As3List *out, Any v)
{
	if (v.tag != ANY_T_OBJ || v.u.p == NULL) {
		return false;
	}
	const As3Class *k = ((const As3Object *)v.u.p)->klass;
	if (k == &As3Xml_class) {
		List_push(out, v);
		return true;
	}
	if (!as3_is_list_class(k)) {
		return false;
	}
	const As3List *l = v.u.p;
	for (uint32_t i = 0; i < l->length; i++)
		List_push(out, LIST_AT(l, i));
	return true;
}

Any as3_xml_add(Any a, Any b)
{
	As3List *out = List_new();
	if (!xml_add_items(out, a) || !xml_add_items(out, b)) {
		return any_add(a, b);
	}
	return any_obj(out);
}

As3List *XmlList_children(const As3List *l)
{
	As3List *out = List_new();
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		const As3Xml *x = xml_item(l, i);
		As3List *c = x != NULL ? Xml_children(x) : NULL;
		for (uint32_t j = 0; c != NULL && j < c->length; j++)
			List_push(out, LIST_AT(c, j));
	}
	return out;
}

As3List *XmlList_child(const As3List *l, const char *name)
{
	As3List *out = List_new();
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		const As3Xml *x = xml_item(l, i);
		As3List *c = x != NULL ? Xml_child(x, name) : NULL;
		for (uint32_t j = 0; c != NULL && j < c->length; j++)
			List_push(out, LIST_AT(c, j));
	}
	return out;
}

/* ---- EDITING (ECMA-357 13.4.4: insertChildAfter, insertChildBefore, prependChild, setChildren, replace, normalize) ---------
   as2c knew none of these: a call did nothing, or gave null (2026-12-24). Written from the standard's steps, with what Flash is
   known to do otherwise. ADAPTATION: a node put into an element leaves the parent it had, as appendChild does here (xml_add_node);
   Flash leaves it in both. */

/* the nodes a value puts into an element: an XML itself, an XMLList its items, anything else a text */
static As3List *xml_nodes(Any v, bool copy)
{
	As3List *out = List_new();
	bool list = v.tag == ANY_T_OBJ && v.u.p != NULL && as3_is_list_class(((const As3Object *)v.u.p)->klass);
	for (uint32_t i = 0; list && i < ((const As3List *)v.u.p)->length; i++) {
		list = is_xml(LIST_AT((const As3List *)v.u.p, i)); /* an Array of anything else is its text, as in Xml_setChild */
	}
	uint32_t n = list ? ((const As3List *)v.u.p)->length : 1;
	for (uint32_t i = 0; i < n; i++) {
		Any one = list ? LIST_AT((const As3List *)v.u.p, i) : v;
		if (is_xml(one) && !((const As3Xml *)one.u.p)->attribute) {
			List_push(out, copy ? any_obj(Xml_copy(one.u.p)) : one);
			continue;
		}
		const char *t = is_xml(one) ? ((const As3Xml *)one.u.p)->text : xml_value_text(one);
		if (t[0] != 0) {
			List_push(out, any_obj(xml_text_node(t, NULL)));
		}
	}
	return out;
}

/* nodes go into x in front of its child `before` (NULL: after the last one) */
static void xml_insert(As3Xml *x, As3List *nodes, As3Xml *before)
{
	for (uint32_t i = 0; i < nodes->length; i++) {
		for (const As3Xml *up = x; up != NULL; up = up->parentNode) {
			if (LIST_AT(nodes, i).u.p == (void *)up) {
				as3_throw(as3_make_error("TypeError", "Error #1118: Illegal cyclical loop between nodes.", 1118));
			}
		}
	}
	xml_open(x);
	int32_t at = before != NULL ? List_indexOf(x->childList, any_obj(before)) : -1;
	while (at >= 0 && at < (int32_t)x->childList->length && List_indexOf(nodes, LIST_AT(x->childList, at)) >= 0) {
		at++; /* the place is one of the nodes that move: the next one that stays */
	}
	before = at >= 0 && at < (int32_t)x->childList->length ? LIST_AT(x->childList, at).u.p : NULL;
	for (uint32_t i = 0; i < nodes->length; i++) {
		As3Xml *c = LIST_AT(nodes, i).u.p;
		xml_detach(c);
		AS3_STORE_WB(As3Xml *, c->parentNode, x);
	}
	if (before == NULL) {
		for (uint32_t i = 0; i < nodes->length; i++) {
			xml_push(x, LIST_AT(nodes, i));
		}
	} else {
		List_splice(x->childList, List_indexOf(x->childList, any_obj(before)), 0, nodes);
	}
	Xml_retext(x);
}

static bool xml_takes_children(const As3Xml *x)
{
	return x != NULL && x->kind == XML_ELEMENT && !x->attribute;
}

/* the child of x that `child` names: an XML, or an XMLList of one item; NULL: none */
static As3Xml *xml_own_child(As3Xml *x, Any child)
{
	if (child.tag == ANY_T_OBJ && child.u.p != NULL && as3_is_list_class(((const As3Object *)child.u.p)->klass)) {
		const As3List *l = child.u.p;
		child = l->length == 1 ? LIST_AT(l, 0) : ANY_NULL;
	}
	if (!is_xml(child) || ((As3Xml *)child.u.p)->parentNode != x || ((As3Xml *)child.u.p)->attribute) {
		return NULL;
	}
	xml_open(x);
	if (List_indexOf(x->childList, child) >= 0) {
		return child.u.p;
	}
	/* the one text of <s>hi</s>, made by an earlier children() (xml_text_child): the node that stands for it now */
	const As3Xml *c = child.u.p;
	As3Xml *first = x->childList->length > 0 ? LIST_AT(x->childList, 0).u.p : NULL;
	return c->kind == XML_TEXT && first != NULL && first->kind == XML_TEXT ? first : NULL;
}

As3Xml *Xml_insertChildAfter(As3Xml *x, Any child1, Any child2)
{
	if (!xml_takes_children(x)) {
		return NULL;
	}
	xml_open(x);
	int32_t at = 0;
	if (child1.tag != ANY_T_NULL && child1.tag != ANY_T_UNDEF) {
		As3Xml *c = xml_own_child(x, child1);
		if (c == NULL) {
			return NULL; /* no child of x: nothing is put, undefined in Flash */
		}
		at = List_indexOf(x->childList, any_obj(c)) + 1;
	}
	xml_insert(x, xml_nodes(child2, false), at < (int32_t)x->childList->length ? LIST_AT(x->childList, at).u.p : NULL);
	return x;
}

As3Xml *Xml_insertChildBefore(As3Xml *x, Any child1, Any child2)
{
	if (!xml_takes_children(x)) {
		return NULL;
	}
	As3Xml *c = NULL;
	if (child1.tag != ANY_T_NULL && child1.tag != ANY_T_UNDEF) {
		c = xml_own_child(x, child1);
		if (c == NULL) {
			return NULL;
		}
	}
	xml_insert(x, xml_nodes(child2, false), c);
	return x;
}

As3Xml *Xml_prependChild(As3Xml *x, Any child)
{
	if (xml_takes_children(x)) {
		Xml_insertChildAfter(x, ANY_NULL, child);
	}
	return x;
}

As3Xml *Xml_setChildren(As3Xml *x, Any value)
{
	if (!xml_takes_children(x)) {
		return x;
	}
	As3List *nodes = xml_nodes(value, false);
	xml_open(x);
	As3List *old = x->childList;
	for (uint32_t i = 0; i < old->length; i++) {
		As3Xml *c = LIST_AT(old, i).u.p;
		if (List_indexOf(nodes, any_obj(c)) < 0) {
			AS3_STORE_WB(As3Xml *, c->parentNode, NULL);
		}
	}
	x->childList = &xmlNoChildren;
	x->text = "";
	for (uint32_t i = 0; i < nodes->length; i++) { /* (x's own children among them have left it already) */
		As3Xml *c = LIST_AT(nodes, i).u.p;
		if (c->parentNode == x) {
			AS3_STORE_WB(As3Xml *, c->parentNode, NULL);
		}
	}
	xml_insert(x, nodes, NULL);
	return x;
}

/* replace(name or index, value): value (a copy of it) takes the place of the first child so called, the others of that name go;
   nothing happens when there is none. An index past the last child puts it at the end. "*": every child */
As3Xml *Xml_replace(As3Xml *x, Any which, Any value)
{
	const char *name = any_to_str(which);
	if (!xml_takes_children(x) || name == NULL || name[0] == '@') {
		return x;
	}
	As3List *nodes = xml_nodes(value, true);
	xml_open(x);
	size_t digits = strspn(name, "0123456789");
	As3List *gone = List_new();
	if (digits > 0 && digits < 10 && name[digits] == 0) {
		uint32_t at = (uint32_t)strtoul(name, NULL, 10);
		if (at < x->childList->length) {
			List_push(gone, LIST_AT(x->childList, at));
		}
	} else {
		for (uint32_t i = 0; i < x->childList->length; i++) {
			const As3Xml *c = LIST_AT(x->childList, i).u.p;
			if (strcmp(name, "*") == 0 || (c->kind == XML_ELEMENT && strcmp(c->name, name) == 0)) {
				List_push(gone, LIST_AT(x->childList, i));
			}
		}
		if (gone->length == 0) {
			return x;
		}
	}
	xml_insert(x, nodes, gone->length > 0 ? LIST_AT(gone, 0).u.p : NULL);
	for (uint32_t i = 0; i < gone->length; i++) {
		xml_detach(LIST_AT(gone, i).u.p);
	}
	return x;
}

static bool xml_blank(const char *s)
{
	return s[strspn(s, " \t\r\n")] == 0;
}

/* texts next to each other become one, and a text of white space alone goes (the standard has only the empty ones go) */
As3Xml *Xml_normalize(As3Xml *x)
{
	if (!xml_takes_children(x)) {
		return x;
	}
	if (x->childList->length == 0) {
		if (xml_blank(x->text)) {
			x->text = "";
		}
		return x;
	}
	for (uint32_t i = 0; i < x->childList->length;) {
		As3Xml *c = LIST_AT(x->childList, i).u.p;
		if (c->kind != XML_TEXT) {
			Xml_normalize(c);
			i++;
			continue;
		}
		while (i + 1 < x->childList->length && ((const As3Xml *)LIST_AT(x->childList, i + 1).u.p)->kind == XML_TEXT) {
			As3Xml *next = LIST_AT(x->childList, i + 1).u.p;
			AS3_STORE_WB(const char *, c->text, AS3_CAT(c->text, next->text));
			xml_detach(next);
		}
		if (xml_blank(c->text)) {
			xml_detach(c);
		} else {
			i++;
		}
	}
	Xml_retext(x);
	return x;
}

/* x.contains(v): x == v (13.4.4.10), of an XMLList: one of its items is v (13.5.4.8) */
bool Xml_contains(const As3Xml *x, Any v)
{
	return x != NULL && is_xml(v) && any_eq(any_obj((void *)x), v);
}

bool XmlList_contains(const As3List *l, Any v)
{
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		if (Xml_contains(xml_item(l, i), v)) {
			return true;
		}
	}
	return false;
}

As3List *XmlList_copy(const As3List *l)
{
	As3List *out = List_new();
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		const As3Xml *x = xml_item(l, i);
		List_push(out, x != NULL ? any_obj(Xml_copy(x)) : LIST_AT(l, i));
	}
	return out;
}

/* 13.5.4.14: one item answers for itself; else simple when no item is an element */
bool XmlList_hasSimpleContent(const As3List *l)
{
	if (l != NULL && l->length == 1 && xml_item(l, 0) != NULL) {
		return Xml_hasSimpleContent(xml_item(l, 0));
	}
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		const As3Xml *x = xml_item(l, i);
		if (x != NULL && x->kind == XML_ELEMENT && !x->attribute) {
			return false;
		}
	}
	return true;
}

As3List *XmlList_normalize(As3List *l)
{
	for (uint32_t i = 0; l != NULL && i < l->length; i++) {
		Xml_normalize((As3Xml *)xml_item(l, i));
	}
	return l;
}

/* list[i] = v where list is target.name (9.2.1.2 [[Put]]). An XML takes the item's place in its parent; any other value becomes
   the item's content, its name and attributes stay. Past the end a new child of that name goes behind the last item. The write
   was lost: it changed the list that target.name had just made. target NULL: a list from elsewhere */
Any XmlList_setItem(As3Xml *target, const char *name, As3List *l, int32_t i, Any v)
{
	if (l == NULL || i < 0) {
		return v;
	}
	bool node = is_xml(v) ? !((const As3Xml *)v.u.p)->attribute
		: v.tag == ANY_T_OBJ && v.u.p != NULL && as3_is_list_class(((const As3Object *)v.u.p)->klass) &&
			((const As3List *)v.u.p)->length > 0 && is_xml(LIST_AT((const As3List *)v.u.p, 0));
	if (i < (int32_t)l->length && is_xml(LIST_AT(l, i))) {
		As3Xml *item = LIST_AT(l, i).u.p;
		if (item->attribute) {
			if (item->parentNode != NULL) {
				Xml_setAttr(item->parentNode, item->name, any_to_str(v));
			}
			AS3_STORE_WB(const char *, item->text, xml_value_text(v));
			return v;
		}
		if (!node && item->kind == XML_ELEMENT) {
			Xml_setChildren(item, v);
			return v;
		}
		As3Xml *parent = item->parentNode, *c = parent != NULL ? xml_own_child(parent, any_obj(item)) : NULL;
		As3List *put = xml_nodes(v, false);
		if (c != NULL && List_indexOf(put, any_obj(c)) < 0) {
			xml_insert(parent, put, c);
			xml_detach(c);
		}
		if (put->length > 0) {
			List_set(l, i, LIST_AT(put, 0));
		}
		return v;
	}
	As3Xml *last = l->length > 0 && is_xml(LIST_AT(l, l->length - 1)) ? LIST_AT(l, l->length - 1).u.p : NULL;
	if (target == NULL && last != NULL) {
		target = last->parentNode;
		name = last->name;
	}
	As3List *put = xml_nodes(v, false);
	if (!node) {
		As3Xml *e = xml_new(name != NULL ? name : "");
		put = List_new();
		List_push(put, any_obj(e));
		Xml_setChildren(e, v);
	}
	if (target != NULL) {
		As3Xml *before = NULL;
		if (last != NULL && last->parentNode == target) {
			int32_t at = List_indexOf(target->childList, any_obj(last)) + 1;
			before = at > 0 && at < (int32_t)target->childList->length ? LIST_AT(target->childList, at).u.p : NULL;
		}
		xml_insert(target, put, before);
	}
	for (uint32_t k = 0; k < put->length; k++) {
		List_push(l, LIST_AT(put, k));
	}
	return v;
}

const char *Xml_toString(const As3Xml *x)
{
	if (x == NULL) {
		return "";
	}
	if (Xml_hasSimpleContent(x)) {
		return x->text; /* simple content: the text (all of its text nodes, when it has some) */
	}
	return xml_string(x, 0);
}
