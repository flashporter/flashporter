"""Per-game C function overrides after translation (port.py).

as2c writes the game's C (generated/game/gen/X.c) and nobody edits it. A game may replace single
functions of it for one platform, in its own folder:

    port/common/X.c   for every target build (3DS and PC)
    port/3ds/X.c      the 3DS build only
    port/pc/X.c       the PC build (port.py host / run / debug) only

A file is matched to the generated file of the SAME NAME. Each function it defines replaces the function
of that name in the generated file (the whole definition: the signature must be the generated one).
Everything else of the generated file stays as as2c wrote it. A function in both port/common and
port/<platform> is taken from the platform file.

Besides replacements an override file may have
    #include lines                        (put after the generated file's own includes)
    static functions, prototypes, variables  that are not in the generated file (helpers: put before the
                                          generated file's first function)
    shared variables                      not static: one override file defines it ("BitmapData *KG_deep;"),
                                          another declares it ("extern BitmapData *KG_deep;"). Its name must
                                          not be one of the generated program's (that would be a second,
                                          different thing of that name). A global is a root of the memory
                                          collector, so an object it points to stays alive.
and comments. Anything else is an error, as is a file without a generated file of its name, a function
that is not in the generated file (and not static), a signature that differs, or a function defined twice.

A replacement that calls <name>__base wraps the generated function: that one is kept under the name
<name>__base (static, just before the replacement), so a few lines around it need no copy of its body:

    /* as2c-base: 0123456789ab */
    void FlxSprite_draw(FlxSprite *self)
    { void *s = Stereo_enter(self, 0.5f); FlxSprite_draw__base(self); Stereo_leave(s); }

Every replaced function carries the hash of the generated function it was written against:

    /* as2c-base: 0123456789ab */
    void MenuState_update(MenuState *self)
    { ... }

When as2c later writes that function differently (a translator fix, a changed game), the hash no longer
matches and the build stops: the override must be looked at again (it would bring back the old code).
`port.py override-accept` writes the current hashes once that is done; a missing hash is an error that
names the one to write.

The merged files go to build/translated/port/<platform>/X.c; translated/ and the AS3 sources are never
changed. The translator tests and `port.py check` build the plain generated C.
"""

import hashlib
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from braces import check_text  # noqa: E402

PLATFORMS = ("3ds", "pc")
HASH_RE = re.compile(r"as2c-base:\s*([0-9a-fA-F]+)")


class OverrideError(Exception):
    """one or more problems of the port/ files (each line one problem)"""


# ---------------------------------------------------------------- a C file's top level

class Item:
    """one top-level piece of a C file: kind 'func' (a definition), 'pp' (a preprocessor line) or 'decl'
    (anything that ends with ';' at the top level: a prototype, a variable, a typedef)"""

    def __init__(self, kind, text, start, end, gap):
        self.kind = kind
        self.text = text      # head_start .. end
        self.start = start    # offset of its first character (after the comments before it)
        self.end = end
        self.gap = gap        # the comments and blank space before it
        self.name = None
        self.sig = None       # functions: the text before the body's '{'

    def __repr__(self):
        return "%s(%s)" % (self.kind, self.name or self.text[:30])


def _skip_literal(t, i):
    q = t[i]
    i += 1
    while i < len(t) and t[i] != q:
        i += 2 if t[i] == "\\" else 1
    return i + 1


def _strip_comments(s):
    out, i = [], 0
    while i < len(s):
        if s.startswith("/*", i):
            j = s.find("*/", i + 2)
            i = len(s) if j < 0 else j + 2
            out.append(" ")
        elif s.startswith("//", i):
            j = s.find("\n", i)
            i = len(s) if j < 0 else j
        elif s[i] in "\"'":
            j = _skip_literal(s, i)
            out.append(s[i:j])
            i = j
        else:
            out.append(s[i])
            i += 1
    return "".join(out)


def scan(text, where="?"):
    """the top-level items of C source text, in order"""
    items = []
    t, n = text, len(text)
    i = 0
    prev_end = 0
    head = None        # start of the current item (first significant character)
    depth = 0
    func_brace = None  # the body's '{' of the current item, if it is a function
    at_line_start = True
    while i < n:
        c = t[i]
        if t.startswith("/*", i):
            j = t.find("*/", i + 2)
            if j < 0:
                raise OverrideError("%s: a comment that does not end" % where)
            i = j + 2
            continue
        if t.startswith("//", i):
            j = t.find("\n", i)
            i = n if j < 0 else j
            continue
        if c == "\n":
            at_line_start = True
            i += 1
            continue
        if c in " \t\r\f\v":
            i += 1
            continue
        if c == "#" and at_line_start and depth == 0 and head is None:
            j = i
            while True:
                k = t.find("\n", j)
                if k < 0:
                    k = n
                    break
                if t[k - 1] == "\\" or (t[k - 1] == "\r" and t[k - 2] == "\\"):
                    j = k + 1
                    continue
                break
            it = Item("pp", t[i:k].rstrip("\r"), i, k, t[prev_end:i])
            items.append(it)
            prev_end = i = k
            continue
        at_line_start = False
        if head is None:
            head = i
        if c in "\"'":
            i = _skip_literal(t, i)
            continue
        if c == "{":
            if depth == 0:
                before = _strip_comments(t[head:i]).strip()
                paren = 0
                top_eq = False
                for ch in before:
                    paren += ch == "("
                    paren -= ch == ")"
                    top_eq = top_eq or (ch == "=" and paren == 0)
                if before.endswith(")") and not top_eq:
                    func_brace = i
            depth += 1
            i += 1
            continue
        if c == "}":
            depth -= 1
            if depth < 0:
                raise OverrideError("%s: a '}' without its '{'" % where)
            i += 1
            if depth == 0 and func_brace is not None:
                it = Item("func", t[head:i], head, i, t[prev_end:head])
                it.sig = t[head:func_brace]
                m = re.search(r"([A-Za-z_]\w*)\s*\(", _strip_comments(it.sig))
                if m is None:
                    raise OverrideError("%s: a function without a name: %s" % (where, it.sig.strip()[:80]))
                it.name = m.group(1)
                items.append(it)
                prev_end, head, func_brace = i, None, None
            continue
        if c == ";" and depth == 0:
            i += 1
            items.append(Item("decl", t[head:i], head, i, t[prev_end:head]))
            prev_end, head = i, None
            continue
        i += 1
    if depth != 0 or head is not None:
        raise OverrideError("%s: the file ends inside a definition" % where)
    return items, t[prev_end:]


def norm_sig(sig):
    s = re.sub(r"\s+", " ", _strip_comments(sig)).strip()
    return re.sub(r"\s*([(),*\[\]])\s*", r"\1", s)


# the faster forms of tools/as2c/emit_opt.py (untyped_reads, hoist_texts) -> what they stand for
FAST_READS = {
    "dyn_index_n": "dyn_index_in({0}, {1}, any_num({2}))",
    "dyn_index_num": "any_to_num(dyn_index_in({0}, {1}, any_num({2})))",
    "dyn_length": "dyn_get_site({0}, {1}, {2}, \"length\")",
    "dyn_length_num": "any_to_num(dyn_get_site({0}, {1}, {2}, \"length\"))",
    "dyn_num_site": "any_to_num(dyn_get_site({0}, {1}, {2}, {3}))",
}
FAST_TEXTS = {"Text_length": "as3_strlen", "Text_code": "as3_str_charCodeAt", "Text_at": "as3_str_charAt"}


def _arguments(s, i):
    """(the arguments of the call whose "(" is before s[i], the place behind its ")")"""
    args, depth, quote, start = [], 0, None, i
    while i < len(s):
        ch = s[i]
        if quote:
            if ch == "\\":
                i += 1
            elif ch == quote:
                quote = None
        elif ch in "\"'":
            quote = ch
        elif ch in "([{":
            depth += 1
        elif ch in ")]}":
            if depth == 0:
                return args + [s[start:i].strip()], i + 1
            depth -= 1
        elif ch == "," and depth == 0:
            args.append(s[start:i].strip())
            start = i + 1
        i += 1
    return args, i


def plain_form(s):
    """a generated function as the translator wrote it before its faster forms: they say the same, so an override written against the
    plain one still replaces the same function"""
    s = re.sub(r"\s+", " ", s).strip()
    while True:
        m = re.search(r"\{ ((?:As3Text _tx\d+ = \{\w+, -1, false, 0, 0, 0\}; )+)", s)
        if m is None:
            break
        _, end = _arguments(s, m.start() + 1)
        inner = s[m.end():end - 1].strip()
        for view, text in re.findall(r"As3Text (_tx\d+) = \{(\w+),", m.group(1)):
            inner = re.sub(r"\b(Text_length|Text_code|Text_at)(NN)?\(&%s\b" % view, lambda a, text=text: "%s(%s" % (
                FAST_TEXTS[a.group(1)], "AS3_NN(const char *, %s)" % text if a.group(2) else text), inner)
        s = s[:m.start()] + inner + s[end:]
    while True:
        m = re.search(r"\b(%s)\(" % "|".join(FAST_READS), s)
        if m is None:
            return s
        args, end = _arguments(s, m.end())
        s = s[:m.start()] + FAST_READS[m.group(1)].format(*args) + s[end:]


def base_hash(item):
    """the hash of a generated function (its text without the differences of white space and of the faster forms)"""
    return hashlib.sha1(plain_form(item.text).encode("utf-8")).hexdigest()[:12]


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


# ---------------------------------------------------------------- the port/ folder

# the other folders of port/: not C
OTHER_FOLDERS = {"depth": "depth maps (port.py depth_file)",
                 "assets": "files in the place of the source files (port.py own_asset)",
                 "files": "files the published game had next to its SWF, not in its sources (port.py port_files)",
                 "lang": "a translation of the game's own, its texts and the scripts that make them"}


def _port_files(port_dir, gen_dir, problems):
    """{stem: {"common": path, "3ds": path, "pc": path}}; unknown folders and files without a generated
    file are problems"""
    files = {}
    if not port_dir.exists():
        return files
    for d in sorted(port_dir.iterdir()):
        if not d.is_dir():
            continue
        if d.name in OTHER_FOLDERS:
            continue
        if d.name not in ("common",) + PLATFORMS:
            problems.append("%s: unknown folder (port/common, port/3ds and port/pc are read; %s)"
                            % (d, "; ".join("port/%s: %s" % kv for kv in OTHER_FOLDERS.items())))
            continue
        for f in sorted(d.glob("*.c")):
            if not (gen_dir / f.name).exists():
                problems.append("%s: there is no generated %s (generated/game/gen) to change" % (f, f.name))
                continue
            files.setdefault(f.stem, {})[d.name] = f
    return files


def _read(path):
    return path.read_text(encoding="utf-8", errors="replace")


def _decl_names(text):
    """the names a top-level declaration declares ("extern BitmapData *a, b[4] = {0};" -> a, b; a prototype
    "int f(int);" -> f)"""
    s = _strip_comments(text).strip().rstrip(";")
    parts, depth, cur = [], 0, ""
    for ch in s:  # declarators: split at the commas outside (), [] and {}
        depth += ch in "([{"
        depth -= ch in ")]}"
        if ch == "," and depth == 0:
            parts.append(cur)
            cur = ""
        else:
            cur += ch
    parts.append(cur)
    names = []
    for p in parts:
        p = p.split("=", 1)[0]
        p = p.split("(", 1)[0] if "(" in p else re.sub(r"\[[^\]]*\]", "", p)
        m = re.search(r"([A-Za-z_]\w*)\s*$", p)
        if m:
            names.append(m.group(1))
    return names


def _gen_names(gen_dir):
    """every identifier of the generated program (its .c and .h files, and game.h beside them)"""
    names = set()
    gen_dir = Path(gen_dir)
    for f in list(gen_dir.glob("*.c")) + list(gen_dir.glob("*.h")) + list(gen_dir.parent.glob("*.h")):
        names.update(re.findall(r"[A-Za-z_]\w*", _read(f)))
    return names


def _check_override(path, base_funcs, problems, gen_names=frozenset(), hashed=True):
    """the items of one override file, checked against the generated file's functions.
    -> (includes, helpers, replacements {name: item})"""
    text = _read(path)
    problems += check_text(text, str(path))  # AGENTS.md rule 11
    try:
        items, _tail = scan(text, str(path))
    except OverrideError as e:
        problems.append(str(e))
        return [], [], {}
    includes, helpers, repl, seen = [], [], {}, set()
    for it in items:
        ln = line_of(text, it.start)
        if it.kind == "pp":
            if re.match(r"#\s*include\b", it.text):
                includes.append(it)
            else:
                problems.append("%s:%d: only #include lines are allowed here, not %s" % (path, ln, it.text.split()[0]))
            continue
        static = re.match(r"\s*static\b", _strip_comments(it.text)) is not None
        if it.kind == "decl":
            if static:
                helpers.append(it)
                continue
            # shared between override files (one defines it, another declares it extern): a name of its own
            names = _decl_names(it.text)
            clash = [n for n in names if n in gen_names]
            if not names:
                problems.append("%s:%d: a declaration that is not static and names nothing this tool can read: %s"
                                % (path, ln, re.sub(r"\s+", " ", it.text)[:80]))
            elif clash:
                problems.append("%s:%d: %s is a name of the generated program: a variable shared between override "
                                "files needs a name of its own (or make it static)" % (path, ln, ", ".join(clash)))
            else:
                helpers.append(it)
            continue
        if it.name in seen:
            problems.append("%s:%d: %s is defined twice in this file" % (path, ln, it.name))
            continue
        seen.add(it.name)
        b = base_funcs.get(it.name)
        if b is None:
            if static:
                helpers.append(it)
            else:
                problems.append("%s:%d: %s is not a function of the generated %s (a new helper must be static)"
                                % (path, ln, it.name, path.name))
            continue
        if norm_sig(it.sig) != norm_sig(b.sig):
            problems.append("%s:%d: the signature of %s differs from the generated one\n    port:      %s\n    generated: %s"
                            % (path, ln, it.name, norm_sig(it.sig), norm_sig(b.sig)))
            continue
        if not hashed:  # the engine's own wrappers (port.json "layers"): they only wrap, whatever the body is
            repl[it.name] = it
            continue
        want = base_hash(b)
        m = HASH_RE.search(it.gap)
        if m is None:
            problems.append("%s:%d: %s has no /* as2c-base: %s */ above it (the generated function it was written "
                            "against; port.py override-accept writes it)" % (path, ln, it.name, want))
            continue
        if m.group(1).lower() != want:
            problems.append("%s:%d: the generated %s changed since this override was written (as2c-base %s, now %s): "
                            "look at the new generated function, update the override, then port.py override-accept"
                            % (path, ln, it.name, m.group(1), want))
            continue
        repl[it.name] = it
    return includes, helpers, repl


def _abs_include(line, src_dir):
    """#include "x" of a file that is compiled from another folder: x made absolute when it is there"""
    m = re.match(r'(\s*#\s*include\s*)"([^"]+)"(.*)', line)
    if m is None:
        return line
    p = (src_dir / m.group(2)).resolve()
    if not p.exists():
        return line
    return '%s"%s"%s' % (m.group(1), p.as_posix(), m.group(3))


def _line(path, n):
    return '#line %d "%s"\n' % (n, Path(path).resolve().as_posix())


def _as_base(item):
    """a generated function renamed <name>__base and made static (an override that calls it wraps it)"""
    m = re.search(r"\b%s(\s*\()" % re.escape(item.name), item.sig)
    text = item.text[:m.start()] + item.name + "__base" + item.text[m.start() + len(item.name):]
    return text if re.match(r"\s*static\b", text) else "static " + text


def _merge_one(gen_path, layers, problems):
    """the merged text of one generated file; layers: [(port path, includes, helpers, replacements)],
    common first. None when nothing applies."""
    gtext = _read(gen_path)
    gitems, gtail = scan(gtext, str(gen_path))
    repl = {}       # name -> (path, item): the platform's wins
    for path, _inc, _hel, r in layers:
        for name, it in r.items():
            repl[name] = (path, it)
    includes = [(p, it) for p, inc, _h, _r in layers for it in inc]
    helpers = [(p, it) for p, _i, hel, _r in layers for it in hel]
    names = {}
    for p, it in helpers:
        if it.kind == "func":
            if it.name in names:
                problems.append("%s: the helper %s is also in %s (both are put into the same file)" % (p, it.name, names[it.name]))
            names[it.name] = p
    if not repl and not includes and not helpers:
        return None
    out = []
    first_func = next((k for k, it in enumerate(gitems) if it.kind == "func"), len(gitems))
    last_pp = max([k for k, it in enumerate(gitems[:first_func]) if it.kind == "pp"], default=-1)

    def base_piece(text_piece, offset):
        out.append(_line(gen_path, line_of(gtext, offset)))
        out.append(text_piece if text_piece.endswith("\n") else text_piece + "\n")

    def port_piece(p, it):
        ptext = _read(p)
        out.append(_line(p, line_of(ptext, it.start)))
        body = it.text
        if it.kind == "pp":
            body = _abs_include(body, Path(p).parent)
        out.append(body + "\n")

    for k, it in enumerate(gitems):
        if k == first_func and helpers:
            for p, h in helpers:
                port_piece(p, h)
        piece = it.gap + (_abs_include(it.text, gen_path.parent) if it.kind == "pp" else it.text)
        if it.kind == "func" and it.name in repl:
            if it.gap.strip():
                base_piece(it.gap, it.start - len(it.gap))
            if re.search(r"\b%s__base\s*\(" % re.escape(it.name), _strip_comments(repl[it.name][1].text)):
                base_piece(_as_base(it), it.start)  # the override wraps the generated function
            port_piece(*repl[it.name])
        else:
            base_piece(piece, it.start - len(it.gap))
        if k == last_pp:
            for p, inc in includes:
                port_piece(p, inc)
    if last_pp < 0 and includes:
        out.insert(0, "".join(_line(p, line_of(_read(p), inc.start)) + _abs_include(inc.text, Path(p).parent) + "\n"
                              for p, inc in includes))
    if first_func == len(gitems) and helpers:
        for p, h in helpers:
            port_piece(p, h)
    if gtail.strip():
        base_piece(gtail, len(gtext) - len(gtail))
    return "".join(out)


def merge(gen_dir, port_dir, platform, out_dir=None, engine_layers=None):
    """the generated files changed for one target. -> ({generated path: merged path}, report lines).
    out_dir None: only checked (nothing written). engine_layers: {stem: path} of wrapper C written by
    tools/port.py (port.json "layers"), checked like the engine's own. Raises OverrideError with every problem."""
    gen_dir, port_dir = Path(gen_dir), Path(port_dir)
    if platform not in PLATFORMS:
        raise OverrideError("unknown platform %r" % platform)
    problems = []
    files = _port_files(port_dir, gen_dir, problems)
    gen_names = _gen_names(gen_dir) if files else set()
    mapping, report = {}, []
    if engine_layers:
        for stem, path in sorted(engine_layers.items()):
            files.setdefault(stem, {})["engine"] = path
    for stem, by in sorted(files.items()):
        gen_path = gen_dir / (stem + ".c")
        try:
            gitems, _ = scan(_read(gen_path), str(gen_path))
        except OverrideError as e:
            problems.append(str(e))
            continue
        base_funcs = {it.name: it for it in gitems if it.kind == "func"}
        layers = []
        if "engine" in by:
            inc, hel, rep = _check_override(by["engine"], base_funcs, problems, gen_names, hashed=False)
            layers.append((by["engine"], inc, hel, rep))
        for layer in ("common",) + PLATFORMS:  # every layer is checked; only common and this platform apply
            if layer in by:
                inc, hel, rep = _check_override(by[layer], base_funcs, problems, gen_names)
                if layer in ("common", platform):
                    layers.append((by[layer], inc, hel, rep))
        if problems:
            continue
        text = _merge_one(gen_path, layers, problems)
        if text is None:
            continue
        names = sorted({n for _p, _i, _h, r in layers for n in r})
        report.append("%s: %s" % (stem + ".c", ", ".join(names) if names else "(helpers / includes only)"))
        if out_dir is not None:
            out = Path(out_dir) / (stem + ".c")
            out.parent.mkdir(parents=True, exist_ok=True)
            header = "/* %s merged with port/ overrides (port_override.py): do not edit */\n" % gen_path.name
            text = header + text
            if not out.exists() or out.read_text(encoding="utf-8") != text:
                out.write_text(text, encoding="utf-8", newline="\n")
            mapping[gen_path.resolve()] = out
    if problems:
        raise OverrideError("\n".join(problems))
    return mapping, report


def accept(gen_dir, port_dir):
    """write the current as2c-base hash above every replaced function (after the overrides were looked at
    again). Signature and other problems stay errors. -> list of changed functions"""
    gen_dir, port_dir = Path(gen_dir), Path(port_dir)
    problems = []
    files = _port_files(port_dir, gen_dir, problems)
    changed = []
    for stem, by in sorted(files.items()):
        gitems, _ = scan(_read(gen_dir / (stem + ".c")), stem)
        base_funcs = {it.name: it for it in gitems if it.kind == "func"}
        for layer, path in sorted(by.items()):
            text = _read(path)
            items, _ = scan(text, str(path))
            edits = []
            for it in items:
                if it.kind != "func" or it.name not in base_funcs:
                    continue
                b = base_funcs[it.name]
                if norm_sig(it.sig) != norm_sig(b.sig):
                    continue  # left to merge() to report
                want = base_hash(b)
                gap_start = it.start - len(it.gap)
                m = HASH_RE.search(it.gap)
                if m is None:
                    edits.append((it.start, it.start, "/* as2c-base: %s */\n" % want))
                elif m.group(1).lower() != want:
                    edits.append((gap_start + m.start(1), gap_start + m.end(1), want))
                else:
                    continue
                changed.append("%s: %s" % (path, it.name))
            for a, b2, s in sorted(edits, reverse=True):
                text = text[:a] + s + text[b2:]
            if edits:
                path.write_text(text, encoding="utf-8", newline="\n")
    try:
        merge(gen_dir, port_dir, "3ds")
        merge(gen_dir, port_dir, "pc")
    except OverrideError as e:
        problems.append(str(e))
    if problems:
        raise OverrideError("\n".join(problems))
    return changed
