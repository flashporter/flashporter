"""ActionScript 3 -> syntax tree. Part of as2c (see as2c/README.md).

Only the syntax: no types, no meaning. The tree is made of Node objects:
    Node(kind, line, **fields)
Every kind and its fields are listed next to the function that creates it.
"""
import os
import re


class ParseError(Exception):
    pass


class Node:
    def __init__(self, kind, line, **kw):
        self.kind = kind
        self.line = line
        self.__dict__.update(kw)

    def __repr__(self):
        d = {k: v for k, v in self.__dict__.items() if k not in ("kind", "line")}
        return "%s@%d%r" % (self.kind, self.line, d)


# ---------------------------------------------------------------- tokens

KEYWORDS = {
    "as", "break", "case", "catch", "class", "const", "continue", "default", "delete", "do", "else",
    "extends", "false", "finally", "for", "function", "if", "implements", "import", "in", "instanceof",
    "interface", "internal", "is", "new", "null", "package", "private", "protected", "public", "return",
    "super", "switch", "this", "throw", "true", "try", "typeof", "use", "var", "void", "while", "with",
}
PUNCT = sorted([
    ">>>=", "...", "===", "!==", ">>>", "<<=", ">>=", "&&=", "||=", "==", "!=", "<=", ">=", "&&", "||", "++", "--",
    "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", "::", "..", ".<",
    "{", "}", "(", ")", "[", "]", ";", ",", ".", "<", ">", "+", "-", "*", "/", "%", "&", "|", "^", "!", "~", "?", ":", "=", "@",
], key=len, reverse=True)
# one match for the punctuation, longest first as PUNCT is: a loop over PUNCT's 55 strings, each tried with
# startswith, took about 40% of tokenize (the 634 .as files of tools/: 0.51 s, 0.30 s with this pattern)
PUNCT_RE = re.compile("|".join(re.escape(p) for p in PUNCT))
# FFDec's §§name, matched in place (re.match on src[i:] copied the rest of the file each time)
FFDEC_RE = re.compile(r"§§([A-Za-z_]\w*)")
TOKEN_RE = re.compile(r"""
    (?P<ws>[ \t\r\f\v﻿　\x00-\x08]+)
  | (?P<nl>\n)
  | (?P<lc>//[^\n]*)
  | (?P<bc>/\*.*?\*/)
  | (?P<num>0[xX][0-9a-fA-F]+|(?:\d+\.?\d*(?:[eE][+-]?\d+)?|\.\d+(?:[eE][+-]?\d+)?))
  | (?P<str>"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')
  | (?P<id>[A-Za-z_$][A-Za-z0-9_$]*)
""", re.S | re.X)


# an XML literal's comment, CDATA section and processing instruction: their text as it is
XML_RAW = (("<!--", "-->"), ("<![CDATA[", "]]>"), ("<?", "?>"))
# what an XML literal can begin with (`<{name}>`, `<>` too)
XML_START_RE = re.compile(r"<\s*[^\W\d]|<[{>]")


class Tok:
    # t: id kw num str punct regex xmlraw xml xmlpart xmlattr eof (xmlpart, xmlattr: the text of an XML literal up to an
    # {expression}, which is an attribute's value or not; xml: up to its end); nl: a newline came before it; src: (file, line) in an
    # `include`d file, whose tokens take the line of the include itself (Parser.with_includes)
    __slots__ = ("t", "v", "line", "nl", "src")

    def __init__(self, t, v, line, nl):
        self.t, self.v, self.line, self.nl = t, v, line, nl
        self.src = None

    def __repr__(self):
        return "%s:%r@%d" % (self.t, self.v, self.line)


# the namespaces the program declares (`public namespace mx_internal = "http://..."`): name -> URI
NAMESPACES = {}


def section_name(inner):
    """FFDec's §name§: the name as the program keeps it. The characters an AS3 identifier cannot
    have become '_' and a name that starts with a digit gets a leading '_' (0A_png$... is no C
    identifier: the class would not compile). as2c.py's keep_linked uses the same rule to find
    the classes named this way."""
    name = re.sub(r"[^A-Za-z0-9_$]", "_", inner) or "_"
    return "_" + name if name[0].isdigit() else name


def scan_xml(src, i, state):
    """the text of an XML literal from src[i] up to its next {expression} or its end, as it is written: its quotes, `//`, `#`
    and letters are not AS3's. state: [open elements, "" | "open" | "close" (the tag that i is in), -, gaps], changed; gaps: the
    (from, to) of the spaces behind a `<` or `</`, which the Flash compiler drops (Anodyne: `< Root x = "0" />`).
    -> the index behind the text, or -1: not a literal, or one without an end"""
    n = len(src)
    while i < n:
        c = src[i]
        if c == "{":
            return i
        if state[1]:
            if c in "\"'":
                i = src.find(c, i + 1)
                if i < 0:
                    return -1
            elif c == ">":
                if state[1] == "close":
                    state[0] -= 1
                elif src[i - 1] != "/":
                    state[0] += 1
                state[1] = ""
                if state[0] <= 0:
                    return i + 1
            elif c == "<":
                return -1
        elif c == "<":
            for opener, closer in XML_RAW:
                if src.startswith(opener, i):
                    end = src.find(closer, i + len(opener))
                    if end < 0:
                        return -1
                    i = end + len(closer) - 1
                    break
            else:
                state[1] = "close" if src.startswith("</", i) else "open"
                i = name = i + len("</" if state[1] == "close" else "<")
                while i < n and src[i].isspace():
                    i += 1
                if i > name:
                    state[3].append((name, i))
                continue
        i += 1
    return -1


def value_ends(tok):
    """can a value end with this token? `/` and `<` behind it are operators, else they begin a regular expression, an XML literal.
    `++` / `--` too: a postfix one ends a value (`i++ / 2`: code scan KS-26), and a regular expression cannot follow a prefix one"""
    return tok is not None and (tok.t in ("id", "num", "str", "regex", "xml") or
                                tok.v in (")", "]", "}", "this", "super", "true", "false", "null", "++", "--"))


def tokenize(src, filename="?"):
    """-> (tokens, comments). comments: list of (line, text, own_line)"""
    # a non-breaking space in a decompiled source is a space (Away3D's Sound3D.as:52, AwayStats.as:639)
    src = src.replace("\xa0", " ")
    toks, comments = [], []
    i, line, nl, n = 0, 1, True, len(src)
    literals = []  # the XML literals that i is in an {expression} of: [open elements, tag, open braces, gaps]
    while i < n:
        if literals and src[i] in "{}":
            literals[-1][2] += 1 if src[i] == "{" else -1
        at_xml = literals and src[i] == "}" and literals[-1][2] == 0
        if at_xml or (src[i] == "<" and XML_START_RE.match(src, i) and not value_ends(toks[-1] if toks else None)
                      and not (toks and toks[-1].v in ("new", ">", ">>", ">>>"))):  # (new <int>[1, 2] is a Vector)
            if at_xml:
                toks.append(Tok("punct", "}", line, nl))
                i += 1
                state = literals.pop()
            else:
                state = [0, "", 0, []]
            end = scan_xml(src, i, state)
            if end >= 0:
                goes_on = state[0] > 0 or state[1]
                text, begin = "", i
                for a, b in state[3]:
                    text, begin = text + src[begin:a], b
                text += src[begin:end]
                state[3] = []
                kind = "xml" if not goes_on else "xmlattr" if state[1] and text.rstrip().endswith("=") else "xmlpart"
                toks.append(Tok(kind, text, line, nl))
                nl = False
                line += src.count("\n", i, end)
                i = end
                if goes_on:
                    literals.append(state)
                continue
            if at_xml:
                raise ParseError("%s:%d: unterminated XML literal" % (filename, line))
        if src.startswith("§§", i):
            # FFDec's own operations where it could not write AS3: §§push(x) / §§pop() (the AVM2 operand
            # stack across statements), §§newclass(C, Base) (a script's class definition): one name
            m = FFDEC_RE.match(src, i)
            if m:
                toks.append(Tok("id", "§§" + m.group(1), line, nl))
                nl = False
                i = m.end()
                continue
        if src[i] == "§":
            # FFDec writes a name that is not an AS3 identifier between section signs: one identifier
            end = src.find("§", i + 1)
            if end > i:
                toks.append(Tok("id", section_name(src[i + 1:end]), line, nl))
                nl = False
                i = end + 1
                continue
        if src[i] == "." and nl and src.startswith(".trace(", i):
            # FFDec lost the object of a call and wrote a statement as `.trace(x)`; trace is a
            # global function, so the dot is dropped (nothing is valid in front of a statement's dot)
            i += 1
            continue
        raw_end = -1
        for opener, closer in XML_RAW:
            if src.startswith(opener, i):
                raw_end = src.find(closer, i + len(opener))
                raw_end = n if raw_end < 0 else raw_end + len(closer)  # unterminated: the rest (the literal fails)
                break
        if raw_end > i:
            # an XML comment, CDATA section or processing instruction inside an XML literal: its text as it is,
            # one token (its quotes, `<` and `&` are not AS3; Big Pixel Racing's texts are CDATA sections with
            # "I've got ... <it> ..." and line breaks). None of the three is AS3 code (`a <!--b` would be, and is not
            # written). Before, the literal stopped at `!` or `?` with a parse error
            text = src[i:raw_end]
            toks.append(Tok("xmlraw", text, line, nl)); nl = False
            line += text.count("\n")
            i = raw_end
            continue
        m = TOKEN_RE.match(src, i)
        if m:
            k = m.lastgroup
            text = m.group()
            if k == "ws":
                pass
            elif k == "nl":
                line += 1
                nl = True
            elif k in ("lc", "bc"):
                comments.append((line, text, nl))
                if "\n" in text:
                    # a comment over two lines is a line break for the rule that ends a statement there
                    # (ECMA-262 7.4): `return /* ... \n ... */ 1;` returns nothing (T_BlockCommentLine)
                    nl = True
                line += text.count("\n")
            elif k == "num":
                toks.append(Tok("num", text, line, nl)); nl = False
            elif k == "str":
                toks.append(Tok("str", text, line, nl)); nl = False
                line += text.count("\n")
            else:
                toks.append(Tok("kw" if text in KEYWORDS else "id", text, line, nl)); nl = False
            i = m.end()
            continue
        if src[i] == "/":
            # a regular expression literal, if a value cannot end here
            if not value_ends(toks[-1] if toks else None):
                j = i + 1
                in_class = False
                while j < n and (src[j] != "/" or in_class) and src[j] != "\n":
                    if src[j] == "\\":
                        j += 1
                    elif src[j] == "[":
                        in_class = True
                    elif src[j] == "]":
                        in_class = False
                    j += 1
                if j < n and src[j] == "/":
                    j += 1
                    while j < n and src[j].isalpha():
                        j += 1
                    toks.append(Tok("regex", src[i:j], line, nl)); nl = False
                    i = j
                    continue
        m = PUNCT_RE.match(src, i)
        if m is None:
            # with the file's name, as Parser.fail: as2c finds the file of an error by it (error_stem), and
            # without it a file that did not tokenize was dropped as "not linked", even with --strict (audit
            # CODE_REVIEW_TOOLS_B 2026-12-08, parse.py:168)
            raise ParseError("%s:%d: unexpected character %r" % (filename, line, src[i]))
        toks.append(Tok("punct", m.group(), line, nl)); nl = False
        i = m.end()
    toks.append(Tok("eof", "", line, True))
    return toks, comments


# ---------------------------------------------------------------- parser

ASSIGN_OPS = {"=", "+=", "-=", "*=", "/=", "%=", "<<=", ">>=", ">>>=", "&=", "|=", "^=", "&&=", "||="}
BINARY = [  # lowest first
    {"||"}, {"&&"}, {"|"}, {"^"}, {"&"}, {"==", "!=", "===", "!=="},
    {"<", ">", "<=", ">=", "is", "as", "in", "instanceof"}, {"<<", ">>", ">>>"}, {"+", "-"}, {"*", "/", "%"},
]
MODIFIERS = {"public", "private", "protected", "internal", "static", "override", "final", "native", "dynamic", "virtual"}


def uses_name(x, name):
    """does the code x have the name `name` in it (not as a member of something)?"""
    if isinstance(x, Node):
        return (x.kind == "Name" and x.name == name) or any(uses_name(v, name) for v in x.__dict__.values())
    return isinstance(x, (list, tuple)) and any(uses_name(v, name) for v in x)


class Parser:
    def __init__(self, src, filename="?"):
        self.filename = filename
        self.toks, self.comments = tokenize(src, filename)
        self.included = []  # files whose text an `include "file"` put here: no sources of their own (model.py)
        self.toks = self.with_includes(self.toks, filename, ())
        self.p = 0
        self.no_in = False
        self.configs = []  # the CONFIG:: names that the declaration being read stands under (config_items)

    def with_includes(self, toks, filename, outer):
        """`include "file"`: the Flash compiler reads the file's text in its place. The path counts from the file
        the directive is in. toks of `filename` -> the tokens with every included file's in them"""
        if not any(t.v == "include" and t.t in ("id", "kw") for t in toks):
            return toks
        out, k = [], 0
        while k < len(toks):
            t = toks[k]
            before = toks[k - 1] if k else None
            if t.v == "include" and t.t in ("id", "kw") and toks[k + 1].t == "str" \
                    and (t.nl or before is None or before.v in (";", "{", "}", "]")):
                path = os.path.normpath(os.path.join(os.path.dirname(filename), self.string_value(toks[k + 1].v)))
                if path in outer or len(outer) > 64:
                    raise ParseError("%s:%d: include of itself: %s" % (filename, t.line, path))
                try:
                    with open(path, encoding="utf-8-sig", errors="replace") as f:
                        src = f.read()
                except OSError as e:
                    raise ParseError("%s:%d: include: %s" % (filename, t.line, e))
                self.included.append(path)
                try:
                    inner, comments = tokenize(src, path)
                except ParseError as e:
                    # the error goes under the including file, whose class --roots links (error_stem), as
                    # the include's own error above
                    raise ParseError("%s:%d: include: %s" % (filename, t.line, e))
                inner = self.with_includes(inner, path, outer + (path,))
                if inner and inner[-1].t == "eof":
                    inner = inner[:-1]
                # the included text counts as the include's line of this file: its own lines (from 1) put the
                # program's places (the report, errors, where this file's comments go in the C) at lines of
                # this file they are not on (audit CODE_REVIEW_TOOLS_B 2026-12-08, parse.py:218-229)
                for it in inner:
                    if it.src is None:
                        it.src = (path, it.line)
                    it.line = t.line
                if inner:
                    inner[0].nl = True
                out += inner
                k += 2
                if toks[k].v == ";" and toks[k].t == "punct":
                    k += 1
                toks[k].nl = True
                continue
            out.append(t)
            k += 1
        return out

    # -- token helpers
    @property
    def tok(self):
        return self.toks[self.p]

    def peek(self, k=1):
        return self.toks[min(self.p + k, len(self.toks) - 1)]

    def at(self, v):
        t = self.tok
        return t.v == v and t.t in ("punct", "kw", "id")

    def accept(self, v):
        if self.at(v):
            self.p += 1
            return True
        return False

    def expect(self, v):
        if not self.accept(v):
            self.fail("expected %r, found %r" % (v, self.tok.v))

    def close_angle(self):
        """the `>` that closes Vector.<T>: in Vector.<Vector.<int>> the tokenizer read `>>` (or `>>>`) as one
        token; take one `>` of it and leave the rest for the outer Vector"""
        t = self.tok
        if t.t == "punct" and t.v in (">>", ">>>", ">=", ">>=") :
            self.toks[self.p] = Tok("punct", t.v[1:], t.line, False)
            self.toks[self.p].src = t.src
            return
        self.expect(">")

    def static_statement(self, c, body):
        """statements in a class body (outside any function) run once when the class is set up, in source
        order: all of them go into ONE "$static" function (static_init calls it)"""
        for name in reversed(self.configs):
            body = Node("Block", body.line, body=[Node("ConfigBlock", body.line, name=name, body=body)], end_line=body.end_line)
        for m in c.members:
            if m.kind == "Function" and m.name == "$static":
                m.body.body.extend(body.body)
                return
        c.members.append(Node("Function", body.line, name="$static", params=[], rtype="void", body=body, mods={"static"}, meta=[], accessor=None))

    def fail(self, msg):
        # in included text: the including file and the include's line first (--roots links that file's class
        # by the name at the start: error_stem), then where in the included file
        where = " (%s:%d)" % self.tok.src if self.tok.src else ""
        raise ParseError("%s:%d: %s%s" % (self.filename, self.tok.line, msg, where))

    def ident(self):
        t = self.tok
        # keywords that AS3 allows as names in member position are handled by the caller
        if t.t != "id":
            self.fail("expected a name, found %r" % t.v)
        self.p += 1
        return t.v

    def name_any(self):
        t = self.tok
        if t.t not in ("id", "kw"):
            self.fail("expected a name, found %r" % t.v)
        self.p += 1
        return t.v

    def end_statement(self):
        if self.accept(";"):
            return
        if self.tok.nl or self.at("}") or self.tok.t == "eof":
            return
        self.fail("expected ';', found %r" % self.tok.v)

    # -- file level
    def parse_file(self):
        """File(package, imports[], classes[Class], functions[Function], vars[], script[], filename,
        comments, included)"""
        f = Node("File", 1, package="", imports=[], classes=[], functions=[], vars=[], script=[], filename=self.filename)
        self._cur_file = f
        while self.tok.t != "eof":
            if self.accept("package"):
                name = []
                while self.tok.t == "id":
                    name.append(self.ident())
                    if not self.accept("."):
                        break
                f.package = ".".join(name)
                self.expect("{")
                self.block_items(f)
                self.expect("}")
            else:
                before = self.p
                self.block_items(f, top=True)
                if self.p == before:
                    # a `}` with no block open: block_items stops at it, and this loop called it again
                    # forever (as2c hung on the file; audit CODE_REVIEW_TOOLS_B 2026-12-08, parse.py:332-336)
                    self.fail("unexpected %r" % self.tok.v)
        f.comments = self.comments
        f.included = self.included
        return f

    def at_config(self):
        return self.tok.t == "id" and self.tok.v == "CONFIG" and self.peek().v == "::"

    def config_items(self, node, lists, items):
        """`CONFIG::name { ... }` or `CONFIG::name` before one declaration, outside a function: items(once) reads what it holds
        into node, and each class, function and variable of it gets `config`, the names it stands under (model.py drop_unset)"""
        self.p += 2
        name = self.name_any()
        self.configs.append(name)
        had = {k: len(getattr(node, k)) for k in lists}
        if self.accept("{"):
            items(False)
            self.expect("}")
        else:
            items(True)
        self.configs.pop()
        for k, count in had.items():
            for x in getattr(node, k)[count:]:
                if x.name != "$static":  # (its statements stand in ConfigBlocks: static_statement)
                    x.config = (name,) + getattr(x, "config", ())

    def block_items(self, f, top=False, once=False):
        begin = self.p
        while not self.at("}") and self.tok.t != "eof" and not (once and self.p > begin):
            if top and self.at("package"):
                return
            # (behind a class at the top of a file a block may hold the script's statements: a declaration is told by its word)
            if self.at_config() and (not (top and f.classes) or self.peek(4 if self.peek(3).v == "{" else 3).v in
                                     MODIFIERS | {"class", "interface", "import"}):
                self.config_items(f, ("classes", "functions", "vars"), lambda one: self.block_items(f, top, one))
                continue
            if self.accept("import"):
                name = [self.name_any()]
                while self.accept("."):
                    name.append("*" if self.accept("*") else self.name_any())
                f.imports.append(".".join(name))
                self.end_statement()
                continue
            if self.at("use"):
                self.skip_use()
                continue
            if self.accept(";"):
                continue
            if self.at("{"):  # { class Helper {} } behind the package (Starling 1.x: AGALMiniAssembler)
                self.p += 1
                self.block_items(f, top)
                self.expect("}")
                continue
            meta = self.metadata()
            if self.at("use"):  # use namespace ns; after a [Meta] (Away3D's Clipping.as:43)
                self.skip_use()
                continue
            mods = self.modifiers()
            if self.tok.v == "namespace":
                self.skip_namespace_decl()
            elif self.at("class") or self.at("interface"):
                f.classes.append(self.klass(mods, meta))
            elif self.at("function"):
                f.functions.append(self.function(mods, meta))
            elif (self.at("var") or self.at("const")) and not (top and f.classes):
                f.vars.extend(self.member_vars(mods, meta))  # package-level variables: names.py makes them static fields
            elif top and f.classes:
                # code after the package block: the script's initialiser (AVM2 runs it when the script's
                # class is first used; FFDec writes a Haxe class's registration there:
                # `(global.Void = §§newclass(Void, Object)).__constructs__ = [];`): the class's static code
                stmt = self.statement()
                self.static_statement(f.classes[0], Node("Block", stmt.line, body=[stmt], end_line=stmt.line))
            elif top:  # the same in a file without a class (names.py: the class of its variable or function)
                f.script.append(self.statement())
            else:
                self.fail("unexpected %r at file level" % self.tok.v)

    def metadata(self):
        """[Embed(source="x")] -> list of Node Meta(name, args{key:value}, text)"""
        out = []
        while self.at("[") and self.peek().t == "id" and self.peek(2).v in ("(", "]"):
            line = self.tok.line
            self.p += 1
            name = self.ident()
            args = {}
            if self.accept("("):
                while not self.at(")"):
                    if self.tok.t in ("str", "num"):
                        args.setdefault("", self.string_value(self.tok.v) if self.tok.t == "str" else self.tok.v)
                        self.p += 1
                    else:
                        k = self.name_any()
                        if self.accept("="):
                            t = self.tok
                            self.p += 1
                            args[k] = self.string_value(t.v) if t.t == "str" else t.v
                        else:
                            args[k] = True
                    self.accept(",")
                self.expect(")")
            self.expect("]")
            self.accept(";")
            out.append(Node("Meta", line, name=name, args=args))
        return out

    @staticmethod
    def string_value(lit):
        """the text of a string literal: AS3's escapes (\\n \\t \\r \\b \\f \\v \\0, \\xHH, \\uHHHH, a
        backslash before a line end). \\uHHHH gives UTF-16 units: a high and a low surrogate become one
        character; a lone one stays (emit.py cstr writes it as WTF-8). Before 2026-11-22 only \\n \\t \\r
        \\0 were known: "\\u00E7" was the text "u00E7"."""
        body = lit[1:-1]
        simple = {"n": "\n", "t": "\t", "r": "\r", "b": "\b", "f": "\f", "v": "\v", "0": "\0", "\n": "", "\r": ""}

        def one(m):
            e = m.group(1)
            if e[0] == "x" and len(e) == 3:
                return chr(int(e[1:], 16))
            if e[0] == "u" and len(e) == 5:
                return chr(int(e[1:], 16))
            return simple.get(e, e)
        s = re.sub(r"\\(x[0-9A-Fa-f]{2}|u[0-9A-Fa-f]{4}|.|\n)", one, body, flags=re.S)
        # UTF-16 surrogate pairs written as two escapes: one character
        return re.sub("[\ud800-\udbff][\udc00-\udfff]",
                      lambda m: chr(0x10000 + ((ord(m.group(0)[0]) - 0xD800) << 10) + (ord(m.group(0)[1]) - 0xDC00)), s)

    DECL_WORDS = {"var", "const", "function", "class", "interface", "namespace"}

    def modifiers(self):
        mods = set()
        while True:
            if self.tok.v in MODIFIERS and self.tok.t in ("kw", "id"):
                # `static`, `override`, `final`, `dynamic`, `native`, `virtual` are plain identifiers in AS3
                mods.add(self.tok.v)
                self.p += 1
            elif self.tok.t == "id" and (self.peek().v in MODIFIERS or self.peek().v in self.DECL_WORDS) and self.peek().t in ("kw", "id"):
                # a user namespace (mx_internal static const ...): as2c takes namespaced members as public
                mods.add("public")
                mods.add("ns:" + self.tok.v)
                self.p += 1
            else:
                return mods

    def skip_use(self):
        """`use namespace ns;` (file, package or class level): nothing to keep, `ns::name` drops the namespace.
        It ends at its `;` or, with no `;` (ASI), at the end of its line. Skipping to the next `;` took the
        class header and the code up to the first `;` with it; skip_namespace_decl stored "namespace" as a
        namespace name (audit CODE_REVIEW_TOOLS_B 2026-12-08, parse.py:332-336 and 434-445)"""
        self.p += 1
        while self.tok.t != "eof" and not self.at(";") and not self.at("}") and not self.tok.nl:
            self.p += 1
        self.end_statement()

    def skip_namespace_decl(self):
        """`namespace ns = "uri";` (file or class level): the name stands for its URI in expressions
        (new QName(mx_internal, "x")): NAMESPACES; `ns::name` and `use namespace` drop it"""
        start = self.p
        while not self.at(";") and not self.at("}") and self.tok.t != "eof":
            if self.p > start + 1 and self.tok.nl and self.toks[self.p - 1].v != "=":
                break  # no `;` (ASI): the declaration ends with its line; the next statement was skipped with it
            self.p += 1
        toks = self.toks[start:self.p]
        if len(toks) >= 4 and toks[1].t == "id" and toks[2].v == "=" and toks[3].t == "str":
            NAMESPACES[toks[1].v] = self.string_value(toks[3].v)
        elif len(toks) >= 2 and toks[1].t == "id":
            NAMESPACES.setdefault(toks[1].v, "")
        self.accept(";")

    def klass(self, mods, meta):
        """Class(name, extends, implements[], interface, members[Var|Function], mods, meta)"""
        line = self.tok.line
        interface = self.tok.v == "interface"
        self.p += 1
        c = Node("Class", line, name=self.ident(), extends=None, implements=[], interface=interface, members=[], mods=mods, meta=meta)
        while True:
            if self.accept("extends"):
                c.extends = self.type_name()
                while self.accept(","):
                    c.implements.append(self.type_name())  # interface A extends B, C
            elif self.accept("implements"):
                c.implements.append(self.type_name())
                while self.accept(","):
                    c.implements.append(self.type_name())
            else:
                break
        self.expect("{")
        self.class_items(c)
        self.expect("}")
        c.end_line = self.toks[self.p - 1].line
        return c

    def class_items(self, c, once=False):
        begin = self.p
        while not self.at("}") and not (once and self.p > begin):
            if self.at_config():
                self.config_items(c, ("members",), lambda one: self.class_items(c, one))
                continue
            if self.accept(";"):
                continue
            if self.accept("import"):  # import inside a class body (AS3 allows it; Away3D FP11 SegmentSet.as, OBJParser.as)
                name = [self.name_any()]
                while self.accept("."):
                    name.append("*" if self.accept("*") else self.name_any())
                self._cur_file.imports.append(".".join(name))
                self.end_statement()
                continue
            meta = self.metadata()
            if self.at("use"):  # use namespace ns;
                self.skip_use()
                continue
            mods = self.modifiers()
            if self.tok.v == "namespace":
                self.skip_namespace_decl()
            elif self.at("var") or self.at("const"):
                c.members.extend(self.member_vars(mods, meta))
            elif self.at("function"):
                c.members.append(self.function(mods, meta))
            elif self.at("{"):  # static initialiser block
                self.static_statement(c, self.block())
            elif meta and not mods:
                continue  # metadata on its own line (e.g. before a comment)
            elif not mods and not meta and self.tok.t in ("id", "punct", "kw") and not self.at("}"):
                # a statement in the class body (Kingdom's PlayState: `Reed;Castle;...;`)
                line = self.tok.line
                st = self.statement()
                self.static_statement(c, Node("Block", line, body=[st], end_line=self.tok.line))
            else:
                self.fail("unexpected %r in class %s" % (self.tok.v, c.name))

    def type_name(self):
        if self.accept("*"):
            return "*"
        if self.at("*="):  # `var a:*= 1`: the tokenizer read "*=" as one token
            self.toks[self.p] = Tok("punct", "=", self.tok.line, False)
            return "*"
        if self.accept("void"):
            return "void"
        name = [self.name_any()]
        while self.at(".") and self.peek().t in ("id", "kw"):
            self.p += 1
            name.append(self.name_any())
        t = ".".join(name)  # a written full name: names.py resolves it (classes by full name)
        if self.accept(".<"):
            inner = self.type_name()
            self.close_angle()
            t = "Vector.<%s>" % inner
        return t

    def member_vars(self, mods, meta):
        """Var(name, type, init, const, mods, meta)"""
        const = self.tok.v == "const"
        self.p += 1
        out = []
        while True:
            line = self.tok.line
            name = self.ident()
            typ = self.type_name() if self.accept(":") else "*"
            init = self.assign() if self.accept("=") else None
            out.append(Node("Var", line, name=name, type=typ, init=init, const=const, mods=mods, meta=meta))
            if not self.accept(","):
                break
        self.end_statement()
        return out

    def function(self, mods, meta, expression=False):
        """Function(name, params[Param(name,type,default,rest)], rtype, body|None, mods, meta, accessor 'get'|'set'|None)"""
        line = self.tok.line
        saved_no_in = self.no_in
        self.no_in = False
        try:
            self.expect("function")
            accessor = None
            if self.tok.v in ("get", "set") and self.tok.t == "id" and self.peek().t in ("id", "kw"):
                accessor = self.tok.v
                self.p += 1
            name = None
            if not self.at("("):
                name = self.name_any()
            params = self.params()
            rtype = self.type_name() if self.accept(":") else "*"
            body = None
            if self.at("{"):
                body = self.block()
            else:
                self.end_statement()  # interface method or native
            return Node("Function", line, name=name, params=params, rtype=rtype, body=body, mods=mods, meta=meta, accessor=accessor,
                        end_line=self.toks[self.p - 1].line)
        finally:
            self.no_in = saved_no_in

    def params(self):
        self.expect("(")
        params = []
        while not self.at(")"):
            line = self.tok.line
            rest = self.accept("...")
            name = self.ident()
            typ = self.type_name() if self.accept(":") else "*"
            default = self.assign() if self.accept("=") else None
            params.append(Node("Param", line, name=name, type=typ, default=default, rest=rest))
            if not self.accept(","):
                break
        self.expect(")")
        return params

    # -- statements
    def block(self):
        """Block(body[])"""
        line = self.tok.line
        self.expect("{")
        body = []
        while not self.at("}"):
            if self.tok.t == "eof":
                self.fail("missing '}'")
            body.append(self.statement())
        b = Node("Block", line, body=body, end_line=self.tok.line)
        self.expect("}")
        return b

    def statement(self):
        t = self.tok
        line = t.line
        v = t.v if t.t in ("kw", "punct") else None
        if t.t in ("id", "kw") and t.v == "CONFIG" and self.peek().v == "::":
            self.p += 2  # CONFIG ::
            name = self.name_any()
            if self.at("{"):
                return Node("ConfigBlock", line, name=name, body=self.block())
            if self.accept(";"):
                return Node("Empty", line)
            st = self.statement()  # CONFIG::debug trace(1);
            return Node("ConfigBlock", line, name=name, body=Node("Block", line, body=[st], end_line=st.line))
        if v == "{":
            return self.block()
        if v == ";":
            self.p += 1
            return Node("Empty", line)
        if t.v == "default" and self.peek().v == "xml" and self.peek(2).v == "namespace":
            # `default xml namespace = expr;` (E4X): it only changes how XML names resolve, which
            # as2c's XML runtime does itself; the expression is evaluated and dropped
            self.p += 3
            self.expect("=")
            e = self.expression()
            self.end_statement()
            return Node("Expr", line, expr=e)
        if t.t in ("id", "kw") and t.v == "namespace" and self.peek().t == "id" and not self.peek().nl \
                and (self.peek(2).v in ("=", ";", "}") or self.peek(2).nl):
            # `namespace ns = "uri";` in a function body, as at file or class level (Ruffle's avm2 tests declare
            # one in the code they run): the name stands for its URI; it stopped the parse ("expected ';'")
            self.skip_namespace_decl()
            return Node("Empty", line)
        if t.t in ("id", "kw") and t.v == "use" and self.peek().v == "namespace":
            self.skip_use()  # `use namespace ns;` in a function body: `ns::name` drops the namespace anyway
            return Node("Empty", line)
        if v in ("var", "const"):
            s = self.var_statement()
            self.end_statement()
            return s
        if v == "if":
            self.p += 1
            self.expect("(")
            cond = self.expression()
            self.expect(")")
            then = self.statement()
            other = self.statement() if self.accept("else") else None
            return Node("If", line, cond=cond, then=then, other=other)
        if v == "for":
            return self.for_statement()
        if v == "while":
            self.p += 1
            self.expect("(")
            cond = self.expression()
            self.expect(")")
            return Node("While", line, cond=cond, body=self.statement())
        if v == "with":
            self.p += 1
            self.expect("(")
            obj = self.expression()
            self.expect(")")
            return Node("With", line, object=obj, body=self.statement())
        if v == "do":
            self.p += 1
            body = self.statement()
            self.expect("while")
            self.expect("(")
            cond = self.expression()
            self.expect(")")
            self.end_statement()
            return Node("DoWhile", line, cond=cond, body=body)
        if v == "switch":
            return self.switch_statement()
        if v == "return":
            self.p += 1
            value = None
            if not (self.at(";") or self.at("}") or self.tok.nl):
                value = self.expression()
            self.end_statement()
            return Node("Return", line, value=value)
        if v in ("break", "continue"):
            self.p += 1
            label = None
            if self.tok.t == "id" and not self.tok.nl:
                label = self.ident()
            self.end_statement()
            return Node("Break" if v == "break" else "Continue", line, label=label)
        if v == "throw":
            self.p += 1
            value = self.expression()
            self.end_statement()
            return Node("Throw", line, value=value)
        if v == "try":
            self.p += 1
            body = self.block()
            catches, final = [], None
            while self.accept("catch"):
                self.expect("(")
                name = self.ident()
                typ = self.type_name() if self.accept(":") else "*"
                self.expect(")")
                catches.append((name, typ, self.block()))
            if self.accept("finally"):
                final = self.block()
            return Node("Try", line, body=body, catches=catches, final=final)
        if v == "function" and self.peek().t == "id":
            return Node("LocalFunction", line, function=self.function(set(), []))
        if t.t == "id" and self.peek().v == ":" and self.peek().t == "punct" and self.peek(2).v in ("for", "while", "do"):
            label = self.ident()
            self.p += 1
            s = self.statement()
            s.label = label
            return s
        if t.t == "id" and self.peek().v == ":" and self.peek().t == "punct":  # label: { ... break label; ... }
            label = self.ident()
            self.p += 1
            return Node("Labelled", line, label=label, body=self.statement())
        e = self.expression()
        self.end_statement()
        return Node("Expr", line, expr=e)

    def var_statement(self):
        """VarDecl(decls[(name, type, init)], const)"""
        line = self.tok.line
        const = self.tok.v == "const"
        self.p += 1
        decls = []
        while True:
            name = self.ident()
            typ = self.type_name() if self.accept(":") else "*"
            init = self.assign() if self.accept("=") else None
            decls.append((name, typ, init))
            if not self.accept(","):
                break
        return Node("VarDecl", line, decls=decls, const=const)

    def for_statement(self):
        """For(init, cond, step, body) | ForIn(each, decl VarDecl|None, target expr|None, object, body)"""
        line = self.tok.line
        self.p += 1
        each = False
        if self.tok.v == "each" and self.tok.t == "id":
            each = True
            self.p += 1
        self.expect("(")
        init = None
        if not self.at(";"):
            saved_no_in = self.no_in
            self.no_in = True
            try:
                if self.at("var") or self.at("const"):
                    init = self.var_statement()
                else:
                    init = self.expression()
            finally:
                self.no_in = saved_no_in
            if self.accept("in"):
                obj = self.expression()
                self.expect(")")
                body = self.statement()
                if init.kind == "VarDecl":
                    return Node("ForIn", line, each=each, decl=init, target=None, object=obj, body=body)
                return Node("ForIn", line, each=each, decl=None, target=init, object=obj, body=body)
        self.expect(";")
        cond = None if self.at(";") else self.expression()
        self.expect(";")
        step = None if self.at(")") else self.expression()
        self.expect(")")
        return Node("For", line, init=init, cond=cond, step=step, body=self.statement())

    def switch_statement(self):
        """Switch(value, cases[(expr|None, body[])])"""
        line = self.tok.line
        self.p += 1
        self.expect("(")
        value = self.expression()
        self.expect(")")
        self.expect("{")
        cases = []
        while not self.accept("}"):
            if self.accept("case"):
                e = self.expression()
            else:
                self.expect("default")
                e = None
            self.expect(":")
            body = []
            while not (self.at("case") or self.at("default") or self.at("}")):
                body.append(self.statement())
            cases.append((e, body))
        return Node("Switch", line, value=value, cases=cases)

    # -- expressions
    def expression(self):
        e = self.assign()
        if self.at(","):
            items = [e]
            while self.accept(","):
                items.append(self.assign())
            return Node("Comma", e.line, items=items)
        return e

    def assign(self):
        left = self.ternary()
        if self.tok.t == "punct" and self.tok.v in ASSIGN_OPS:
            op = self.tok.v
            self.p += 1
            return Node("Assign", left.line, op=op, target=left, value=self.assign())
        return left

    def ternary(self):
        cond = self.binary(0)
        if self.accept("?"):
            a = self.assign()
            self.expect(":")
            b = self.assign()
            return Node("Cond", cond.line, cond=cond, a=a, b=b)
        return cond

    def binary(self, level):
        if level == len(BINARY):
            return self.unary()
        left = self.binary(level + 1)
        ops = BINARY[level]
        while self.tok.v in ops and self.tok.t in ("punct", "kw") and not (self.tok.v == "in" and self.no_in):
            op = self.tok.v
            self.p += 1
            if op in ("is", "as", "instanceof"):
                right = self.binary(level + 1)
                left = Node("TypeOp", left.line, op=op, value=left, type=right)
            else:
                left = Node("Binary", left.line, op=op, a=left, b=self.binary(level + 1))
        return left

    def unary(self):
        t = self.tok
        if t.t == "punct" and t.v in ("!", "~", "-", "+", "++", "--"):
            self.p += 1
            return Node("Unary", t.line, op=t.v, value=self.unary())
        if t.t == "kw" and t.v in ("typeof", "delete", "void"):
            self.p += 1
            return Node("Unary", t.line, op=t.v, value=self.unary())
        return self.postfix()

    def postfix(self):
        e = self.call_member(self.primary())
        if self.tok.t == "punct" and self.tok.v in ("++", "--") and not self.tok.nl:
            op = self.tok.v
            self.p += 1
            return Node("Postfix", e.line, op=op, value=e)
        return e

    def args(self):
        self.expect("(")
        saved_no_in = self.no_in
        self.no_in = False
        out = []
        try:
            while not self.at(")"):
                out.append(self.assign())
                if not self.accept(","):
                    break
            self.expect(")")
        finally:
            self.no_in = saved_no_in
        return out

    def call_member(self, e):
        """Member(object, name) Index(object, index) Call(callee, args) Attr(object, name|expr) Descend(object, name) Filter(object, cond)"""
        while True:
            t = self.tok
            if t.t != "punct":
                return e
            if t.v == ".":
                self.p += 1
                if self.accept("@"):
                    e = Node("Attr", t.line, object=e, name=self.e4x_name(attribute=True))
                elif self.at("("):
                    self.p += 1
                    cond = self.expression()
                    self.expect(")")
                    e = Node("Filter", t.line, object=e, cond=cond)
                else:
                    nm = self.e4x_name()
                    # obj.ns::[expr]: the namespace dropped, as for ns::name; it stopped the parse
                    e = Node("Index", t.line, object=e, index=nm) if isinstance(nm, Node) else Node("Member", t.line, object=e, name=nm)
            elif t.v == "..":
                self.p += 1
                if self.accept("@"):  # x..@name: the attribute of x and of every descendant ("@": x too)
                    e = Node("Attr", t.line, object=Node("Descend", t.line, object=e, name="@"),
                             name=self.e4x_name(attribute=True))
                else:  # x..name, x..* (every descendant), x..ns::name
                    nm = self.e4x_name()
                    if isinstance(nm, Node):  # x..ns::[expr]: no such descendant name here
                        self.fail("x..ns::[expression]: a descendant name from an expression is not supported")
                    e = Node("Descend", t.line, object=e, name=nm)
            elif t.v == "[" :
                self.p += 1
                index = self.expression()
                self.expect("]")
                e = Node("Index", t.line, object=e, index=index)
            elif t.v == "(":
                e = Node("Call", t.line, callee=e, args=self.args())
            else:
                return e

    def e4x_name(self, attribute=False):
        """the name after `.`, `..`, `.@` or `..@`: a name, `*`, `[expression]` (an attribute's only, or after
        `ns::`), or any of these after a namespace `ns::` or `*::`, which is dropped as as2c drops namespaces
        (`x..ns::name`, `x.@*::id`, `o.ns::[key]`, `x..@[q]` stopped the parse). An expression comes back as
        its Node, a name as a string"""
        def one(qualified):
            if self.accept("*"):
                return "*"
            if self.at("[") and (attribute or qualified):
                self.p += 1
                name = self.expression()
                self.expect("]")
                return name
            return self.name_any()
        name = one(False)
        if name == "*" or isinstance(name, str):
            if self.accept("::"):
                name = one(True)
            elif name != "*":
                # FFDec's x..this.ns::name (Big Pixel Racing's SVGParser): a dotted namespace before `::`
                save = self.p
                while self.at(".") and self.peek().t in ("id", "kw"):
                    self.p += 2
                if self.accept("::"):
                    name = one(True)
                else:
                    self.p = save
        return name

    def primary(self):
        """Num(text) Str(value) Regex(text) Name(name) This Super Null True False Undefined
           Array(items) Object(items[(key, value)]) FunctionExpr(function) New(type expr, args) Paren(value)
           VectorLit(type, items)"""
        t = self.tok
        line = t.line
        if t.t == "num":
            self.p += 1
            return Node("Num", line, text=t.v)
        if t.t == "str":
            self.p += 1
            return Node("Str", line, value=self.string_value(t.v), raw=t.v)
        if t.t == "regex":
            self.p += 1
            return Node("Regex", line, text=t.v)
        if t.t == "id":
            self.p += 1
            if t.v == "undefined":
                return Node("Undefined", line)
            if t.v == "Vector" and self.at(".<"):
                self.p += 1
                inner = self.type_name()
                self.close_angle()
                return Node("Name", line, name="Vector.<%s>" % inner)
            if self.at("::") and self.peek().t in ("id", "kw"):  # ns::name
                self.p += 1
                if t.v == "CONFIG":  # CONFIG::name: a compile-time constant (mxmlc)
                    return Node("Config", line, name=self.name_any())
                return Node("Name", line, name=self.name_any())
            return Node("Name", line, name=t.v)
        if t.t == "kw":
            if t.v in ("public", "private", "protected", "internal") and self.peek().v == "::":
                # public::setStyle(...) (LevelUp's mx/styles/CSSStyleDeclaration.as:169): a name in an access
                # namespace, the namespace dropped as for ns::name (audit CODE_REVIEW_TOOLS 2026-12-08, O2)
                self.p += 2
                return Node("Name", line, name=self.name_any())
            if t.v in ("this", "super", "null", "true", "false"):
                self.p += 1
                return Node(t.v.capitalize(), line)
            if t.v == "new":
                self.p += 1
                if self.accept("<"):
                    inner = self.type_name()
                    self.close_angle()
                    self.expect("[")
                    items = self.list_until("]")
                    return Node("VectorLit", line, type=inner, items=items)
                # the constructor expression: names, dots, indexes, but not the call
                c = self.primary()
                while True:
                    if self.at(".") :
                        self.p += 1
                        c = Node("Member", line, object=c, name=self.name_any())
                    elif self.at(".<"):
                        self.p += 1
                        inner = self.type_name()
                        self.close_angle()
                        c = Node("Name", line, name="Vector.<%s>" % inner)
                    elif self.at("["):
                        self.p += 1
                        index = self.expression()
                        self.expect("]")
                        c = Node("Index", line, object=c, index=index)
                    else:
                        break
                args = self.args() if self.at("(") else []
                return Node("New", line, type=c, args=args)
            if t.v == "function":
                fn = self.function(set(), [], expression=True)
                if fn.name and fn.body is not None and fn.name not in [p.name for p in fn.params] and uses_name(fn.body, fn.name):
                    # var f = function g(n) { ... g(n - 1) ... }: g is known inside it only, as a variable of it
                    fn.body.body.insert(0, Node("VarDecl", line, decls=[(fn.name, "Function", Node("SelfFunction", line))], const=True))
                return Node("FunctionExpr", line, function=fn)
        if t.t in ("xml", "xmlpart", "xmlattr"):
            return self.xml_literal()
        if t.t == "xmlraw":
            after = self.p
            while self.toks[after].t == "xmlraw":
                after += 1
            if self.toks[after].t.startswith("xml"):
                # an XML literal that starts with a processing instruction or a comment: <?xml version="1.0"?><a/>
                return self.xml_literal()
            # a literal that is one comment, CDATA section or processing instruction (an XML object of that kind)
            self.p += 1
            return Node("XmlLit", t.line, text=t.v)
        if t.t == "punct":
            if t.v == "(":
                self.p += 1
                saved, self.no_in = self.no_in, False
                e = self.expression()
                self.no_in = saved
                self.expect(")")
                return Node("Paren", line, value=e)
            if t.v == "[":
                self.p += 1
                return Node("Array", line, items=self.list_until("]"))
            if t.v == "{":
                self.p += 1
                items = []
                saved_no_in = self.no_in
                self.no_in = False
                try:
                    while not self.at("}"):
                        kt = self.tok
                        self.p += 1
                        if kt.t != "str" and kt.v == "(":
                            # a key made at run time, as FFDec writes the bytecode's newobject (T_ComputedKey)
                            saved, self.no_in = self.no_in, False
                            key = self.expression()
                            self.no_in = saved
                            self.expect(")")
                        else:
                            key = self.string_value(kt.v) if kt.t == "str" else kt.v
                        self.expect(":")
                        items.append((key, self.assign()))
                        if not self.accept(","):
                            break
                    self.expect("}")
                finally:
                    self.no_in = saved_no_in
                return Node("Object", line, items=items)
            if t.v == "<" and XML_START_RE.match(t.v + self.peek().v):
                self.fail("unterminated XML literal")
            if t.v == "@":  # @attr inside a filter: .(@name == "x")
                self.p += 1
                return Node("Attr", line, object=None, name=self.name_any())
        self.fail("unexpected %r in an expression" % t.v)

    def list_until(self, close):
        saved, self.no_in = self.no_in, False
        items = []
        while not self.at(close):
            if self.at(","):  # hole
                self.p += 1
                items.append(Node("Undefined", self.tok.line))
                continue
            items.append(self.assign())
            if not self.accept(","):
                break
        self.expect(close)
        self.no_in = saved
        return items

    def xml_literal(self):
        """XmlLit(text) or, with {expressions}, XmlLit(pieces[[text, expression, is an attribute's value]], tail). The text is as
        the source has it (scan_xml): made of tokens, it lost its line breaks, stopped the parse at an apostrophe, `#` or `é`,
        and was cut at `//` (T_XmlLiteralText)"""
        line = self.tok.line
        text, pieces = "", []
        while self.tok.t == "xmlraw":  # what stands before the element: <?xml version="1.0"?>, <!-- ... -->
            text += self.tok.v
            self.p += 1
        while self.tok.t != "xml":
            # E4X: {expression} in an element's content or as an attribute value, its value put in when the literal is made
            # (Snailiad's save: <savex>{param1}</savex>; it was kept as text)
            is_attr = self.tok.t == "xmlattr"
            text += self.tok.v
            self.p += 1
            self.expect("{")
            saved, self.no_in = self.no_in, False
            value = self.expression()
            self.no_in = saved
            self.expect("}")
            pieces.append([text, value, is_attr])  # a list: names.py rewrites a Name in place
            text = ""
        text += self.tok.v
        self.p += 1
        if pieces:
            return Node("XmlLit", line, text=None, pieces=pieces, tail=text)
        return Node("XmlLit", line, text=text)


def parse_file(path):
    with open(path, encoding="utf-8-sig", errors="replace") as f:
        src = f.read()
    return Parser(src, str(path)).parse_file()


if __name__ == "__main__":
    import sys, pathlib
    ok = bad = 0
    for root in sys.argv[1:]:
        p = pathlib.Path(root)
        for f in ([p] if p.is_file() else sorted(p.rglob("*.as"))):
            try:
                parse_file(f)
                ok += 1
            except (ParseError, RecursionError) as e:
                bad += 1
                print("FAIL", e)
    print("parsed %d files, %d failed" % (ok, bad))
