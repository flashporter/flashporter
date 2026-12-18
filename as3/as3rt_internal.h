/* What as3rt.c and its own files (as3xml.c) share: internal, not the translated code's API (as3rt.h). */
#ifndef AS3RT_INTERNAL_H
#define AS3RT_INTERNAL_H
#include "as3rt.h"

/* the shared number strings "0".."4095" (as3rt.c: one string each, made when first asked) */
enum { SMALL_NUMS = 4096, SMALL_NUM_SIZE = 5 };
const char *small_num_str(int v);

/* a growing string (as3rt.c): a collector block, the finished string itself */
typedef struct StrBuf {
	char *p;
	size_t len, cap;
} StrBuf;
void sb_addn(StrBuf *b, const char *s, size_t k);
void sb_add(StrBuf *b, const char *s);
const char *sb_done(const StrBuf *b);

/* as3rt.c, used by as3xml.c too */
const char *bytes_dup(const char *p, size_t n);
As3List *list_new_with(uint32_t n);
void list_reserve_to(As3List *l, uint32_t n, bool exact);
bool is_xml(Any v);

/* as3xml.c, used by as3rt.c too */
As3Xml *xml_new(const char *name);
/* after a child node of x went: its text is its text nodes' again (XML_AUDIT X-03) */
void Xml_retext(As3Xml *x);
void xml_add_attr(As3Xml *x, const char *name, const char *value);

#endif
