"""as2c: translate ActionScript 3 sources to C (the engine's conventions).

    python tools/as2c/as2c.py --src original/src --library original/src/org/flixel --out game/gen
                              [--skip REGEX ...] [--roots Class ...] [--only Class ...] [--engine DIR]
                              [--lang DIR] [--config NAME=VALUE ...] [--strict [--allow-todo] [--allow-undefined NAME ...]]

port.py gen runs it with the game's port.json; run it by hand only to try one option.

--src              root of the game's .as files (the folder the packages start in)
--library          an AS3 library the game uses, translated like the game (its own Flixel or any
                   framework; repeatable; the old name --flixel is still accepted)
--out              folder for the generated files (see below)
--skip             regular expressions of source paths to leave out
--roots            the document classes (the SWF's class and its [Frame] factoryClass): only the classes
                   they reach are translated, as the Flash compiler links only those
--only             translate only these classes and what they reach (a linkable subset)
--trace            C names of functions that get a log line before each top-level statement, to find a
                   slow or hanging line; remove again when found
--lang             the game's port/lang folder: texts its language tables name become the chosen
                   language's text at run time (lang.py)
--lang-scan FILE   write every string literal of the code with its id (JSON; port.py lang-scan)
--config N=V       a CONFIG::name compile constant (port.json config); repeatable
--engine           the FlashPorter folder whose headers (as3/, flash/) the tool reads (default: this one)
--strict           exit 1 when a source did not parse, a class crashed the tool or a place stayed
                   untranslated; port.py gen then keeps the last good translation
--allow-todo       with --strict: untranslated places are reported but do not fail (a partial port)
--allow-undefined  with --strict: calls of these names, which no source defines, do not fail

What --out gets: one .c per class, classes.c (the table of all classes), reflect.c (the tables behind
dyn_get / dyn_set / dyn_call, reflect.py), gen.h, players.txt (the sound-module players port.py makes
songs ready for, players.py; only when there are any) and gen_report.txt.

Read gen_report.txt after every run: it lists what the tool could not translate.
"""
import json
import argparse
import pathlib
import re
import sys

sys.path.insert(0, str(pathlib.Path(__file__).parent))
from model import World, add_language_builtins, BUILTIN_C_FIELDS  # noqa: E402
from parse import section_name  # noqa: E402
from players import use_prepared  # noqa: E402
import lazy_fill  # noqa: E402
from emit_base import TYPE_NAMES  # noqa: E402
from emit import Emitter  # noqa: E402
from reflect import emit_reflect, emit_class_table  # noqa: E402
import lang  # noqa: E402

# error classes the C runtime makes with as3_make_error (as3rt.c, bytes.c, flash.c): their classes must be
# linked even when the program never names them, or a throw becomes a plain String and catch (e:Error) misses it
RUNTIME_ERRORS = {"Error", "ReferenceError", "TypeError", "RangeError", "ArgumentError", "IOError", "EOFError"}


_WORD = re.compile(r"\w+")


def keep_used_library(w, lib, lib_files, src, game_files, more_files=(), exclude=(), always=()):
    """only the library classes the program names (and those they name, and what the runtime makes:
    as3_make_error -> ReferenceError) are translated: every game need not build all of flash.*"""
    for f in lib_files:
        f.lib = True
    text = {f: (lib / f.rel).read_text(encoding="utf-8", errors="replace") for f in lib_files}
    game_text = "\n".join((src / f.rel).read_text(encoding="utf-8", errors="replace") for f in game_files
                          if (src / f.rel).exists())
    game_text += "\n".join(f.path.read_text(encoding="utf-8", errors="replace") for f in more_files if getattr(f, "path", None))
    needed = RUNTIME_ERRORS | set(always)
    names = {getattr(c, "fn_name", None) or getattr(c, "simple", None) or c.name: f for f in lib_files for c in f.classes}

    def named_in(t):
        """the names that stand in the text t as a whole word (as re.search(r"\bname\b") finds them): the words of
        the text read once, not one regular expression search per name and text (under cProfile, 4.9 s of the 30 s
        that translating the tests took)"""
        words = set(_WORD.findall(t))
        found = {n for n in names if n in words}
        # a name with a character that is no word character (none so far) keeps the search
        return found | {n for n in names if not _WORD.fullmatch(n) and re.search(r"\b%s\b" % re.escape(n), t)}

    needed |= named_in(game_text)
    # every file of a needed name: the names its text has are needed too, until nothing new comes
    todo, done = list(needed), set()
    while todo:
        f = names.get(todo.pop())
        if f is None or f in done:
            continue
        done.add(f)
        for m in named_in(text[f]) - needed:
            needed.add(m)
            todo.append(m)
    needed -= set(exclude)
    for f in lib_files:
        if all((getattr(c, "fn_name", None) or getattr(c, "simple", None) or c.name) not in needed for c in f.classes):
            w.files.remove(f)
            for c in f.classes:
                if c.name in w.classes and w.classes[c.name].file is f:
                    del w.classes[c.name]


_CODE_ONLY = re.compile(r"""("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')|//[^\n]*|/\*.*?\*/""", re.S)


def keep_linked(w, files, roots, always=(), unparsed=()):
    """only the classes the Flash compiler links into the SWF: the document classes (roots) and every
    class their code names, again and again (mxmlc leaves out a class nothing reaches; such a class
    never existed in the game and never ran). A name is any word of the code, a string included
    (getDefinitionByName("Intra"), a Preloader's main class), comments not. -> names of the classes
    left out (for the report)."""
    def key(c):
        return getattr(c, "fn_name", None) or getattr(c, "simple", None) or c.name

    by_name = {}
    for f in files:
        for c in f.classes:
            by_name.setdefault(key(c), []).append(f)
    words = {}
    for f in files:
        path = getattr(f, "path", None)
        text = path.read_text(encoding="utf-8", errors="replace") if path else ""
        # a word may start with a digit: FFDec writes the SWF's own names as §0A_png$...§ and
        # parse.py keeps 0A_png$... (a class name that is no AS3 identifier but a real class)
        code = _CODE_ONLY.sub(lambda m: m.group(1) or " ", text)
        words[f] = set(re.findall(r"[A-Za-z0-9_$][\w$]*", code))
        # and §1_png$...-497...§ is kept as the sanitized 1_png$..._497...: the same rule as
        # parse.py's tokenizer, or the '-' hides the class from the search
        for inner in re.findall(r"§([^§\n]*)§", code):
            words[f].add(section_name(inner))
    needed = RUNTIME_ERRORS | set(always) | set(roots)
    todo = list(needed)
    seen_files = set()
    while todo:
        n = todo.pop()
        for f in by_name.get(n, ()):
            if f in seen_files:
                continue
            seen_files.add(f)
            for word in words[f]:
                if (word in by_name or word in unparsed) and word not in needed:
                    needed.add(word)
                    todo.append(word)
    left_out = []
    for f in files:
        if f in seen_files:
            continue
        if f in w.files:
            w.files.remove(f)
        for c in f.classes:
            if c.name in w.classes and w.classes[c.name].file is f:
                del w.classes[c.name]
                left_out.append(c.name)
    return sorted(left_out), needed


_COMPUTED_LOOKUP = re.compile(r"\b(getDefinitionByName|getClass)\s*\(\s*(?![\"')])")


def computed_class_lookups(files):
    """the calls of the linked code that look a class up by a name made at run time
    (getDefinitionByName(name), FlxU.getClass(prefix + n)): a class only such a name reaches is left
    out by keep_linked, as the Flash compiler does, and the lookup then throws ReferenceError. The report
    lists them; when the original SWF had such a class, name it in port.json "translated": {"keep"}.
    -> ["File.as:line: text"]"""
    out = []
    for f in files:
        path = getattr(f, "path", None)
        if not path:
            continue
        # a comment becomes spaces but keeps its line breaks: one space for a block comment moved every later
        # call up by the lines of the comment (FlxPreloader.as:154 was reported as :126; audit
        # CODE_REVIEW_TOOLS_B 2026-12-08, as2c.py:128-132)
        text = _CODE_ONLY.sub(lambda m: m.group(1) or re.sub(r"[^\n]", " ", m.group(0)),
                              path.read_text(encoding="utf-8", errors="replace"))
        for m in _COMPUTED_LOOKUP.finditer(text):
            line = text.count("\n", 0, m.start()) + 1
            src = text.splitlines()[line - 1].strip()
            out.append("%s:%d: %s" % (path.name, line, src[:100]))
    return out


def class_file_name(name, classes):
    """The generated C file of a class: <Name>.c. Two classes whose names differ only in case (Box2D's b2ContactListener
    and a game's B2ContactListener) would be one file on Windows and macOS: the case of each letter is in the name then."""
    low = name.lower()
    if sum(1 for other in classes if other.lower() == low) > 1:
        return "%s_%s.c" % (name, "".join("U" if ch.isupper() else "L" for ch in name))
    return name + ".c"


def error_stem(e):
    """a file's stem from a World error ("path: message"): a Windows drive letter is not a separator"""
    p = e.split(":")[0] if not re.match(r"^[A-Za-z]:", e) else e[:2] + e[2:].split(":")[0]
    stem = pathlib.Path(p).stem
    # §name§.as: the class is linked under the name the translator keeps (parse.py section_name)
    return section_name(stem[1:-1]) if len(stem) > 2 and stem[0] == stem[-1] == "\u00a7" else stem


def package_base(folder):
    """the folder that the package names of `folder`'s classes start from (org/flixel/FlxG.as with
    `package org.flixel` -> the folder above org): a Flixel outside the game's sources then names its
    files (and its [Embed]s) org/flixel/... as one inside them would"""
    folder = pathlib.Path(folder)
    for f in sorted(folder.glob("*.as")):
        m = re.search(r"^\s*package\s+([\w.]+)", f.read_text(encoding="utf-8", errors="replace"), re.M)
        if m:
            base = folder
            for _ in m.group(1).split("."):
                base = base.parent
            return base
    return folder


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--library", action="append", default=[], metavar="DIR",
                    help="an AS3 library the game uses, translated like the game (its own Flixel or any "
                         "framework); repeatable")
    ap.add_argument("--flixel", action="append", dest="library", help=argparse.SUPPRESS)  # the old name
    ap.add_argument("--out", required=True)
    ap.add_argument("--skip", nargs="*", default=[])
    ap.add_argument("--roots", nargs="*", default=[],
                    help="translated: the document classes (the SWF's class and its [Frame] factoryClass): only the "
                         "classes they reach are translated, as the Flash compiler links only those")
    ap.add_argument("--only", nargs="*", default=[], help="translate only these classes and what they reach (a linkable subset)")
    ap.add_argument("--trace", nargs="*", default=[],
                    help="C names of functions that get a log line (As3_stepHook) before each top-level statement: "
                         "to find a slow or hanging line on the console. Remove again when found.")
    ap.add_argument("--lang", default=None, metavar="DIR",
                    help="the game's port/lang: the texts its language tables name by id (\"<Class>.<member>#<n>\") become "
                         "NativeText.lang(id, text), the chosen language's text at run time (lang.py)")
    ap.add_argument("--lang-scan", default=None, metavar="FILE",
                    help="write every string literal of the game's and its libraries' code with its id (JSON; port.py lang-scan)")
    ap.add_argument("--config", action="append", default=[], metavar="NAME=VALUE",
                    help="a CONFIG::name compile constant (port.json config); undefined is false, as mxmlc")
    ap.add_argument("--engine", default=str(pathlib.Path(__file__).resolve().parents[2]))
    # the game's own Flixel sources (any version) are translated like the game, on top of the flash.* runtime
    # (flash/, tools/as2c/lib)
    ap.add_argument("--strict", action="store_true",
                    help="exit 1 when a source did not parse, a class crashed the tool, or a place stayed untranslated "
                         "(AS2C_TODO, an engine function the headers do not declare): port.py gen does not publish the "
                         "output then and the last good translation stays")
    ap.add_argument("--allow-todo", action="store_true",
                    help="with --strict: untranslated places are reported but do not fail (a partial port)")
    ap.add_argument("--allow-undefined", nargs="+", default=[], metavar="NAME",
                    help="with --strict: calls of these names, which no source defines, do not fail: the game's code reaches "
                         "them only where Flash Player throws ReferenceError too (port.json translated.allow_undefined)")
    ap.add_argument("--replace-texts", default=None, metavar="FILE",
                    help="JSON {a string literal of the sources: what is written in its place} (port.py: a SWF kept as "
                         "Base64 text in the code, of which only a stub is needed)")
    ap.add_argument("--faults", default=None, metavar="FILE",
                    help="what will be slow, missing or unlike Flash on the 3DS (faults.py): into this JSON file and at the end of gen_report.txt")
    ap.add_argument("--faults-swf", nargs="+", default=[], metavar="SWF", help="with --faults: the movies whose drawings are looked at (fault_drawing.py)")
    ap.add_argument("--faults-only", action="store_true", help="with --faults: write no C")
    ap.add_argument("--game", default=None, metavar="DIR", help="with --faults: the game's folder (its port.json, its assets)")
    ap.add_argument("--stage", default=None, metavar="W,H,FPS", help="with --faults: the stage's size and frame rate")
    a = ap.parse_args()

    engine = pathlib.Path(a.engine)
    w = World()
    for kv in a.config:
        # NAME alone is true; NAME= is the empty text, which is false (port.py writes "name=" for a port.json
        # value of "": it was taken for true; audit CODE_REVIEW_TOOLS_B 2026-12-08, as2c.py:186-188)
        k, eq, val = kv.partition("=")
        w.config[k] = val if eq else "true"
    add_language_builtins(w)
    headers = [engine / "as3" / "as3.h"] + sorted((engine / "flash").glob("*.h"))
    rt = engine / "as3" / "as3rt.h"
    if rt.exists():
        headers.append(rt)
    w.add_c_headers(headers)
    w.derive_builtin_methods()
    libraries = [pathlib.Path(p).resolve() for p in a.library]
    for library in libraries:
        if not any(library.rglob("*.as")):
            # without the library sources its names are all unknown: hundreds of AS2C_TODOs, no clear error
            sys.exit("as2c: no ActionScript sources (.as files) under --library %s (port.json \"translated\": {\"libraries\"})" % library)
    src = pathlib.Path(a.src).resolve()
    # a --src that is not there gave an empty port and exit 0, a --lang that is not there no texts at all; a
    # --skip that is no regular expression stopped with a traceback (audit CODE_REVIEW_TOOLS_B 2026-12-08,
    # as2c.py:201-217)
    if not src.is_dir():
        sys.exit("as2c: --src %s is not a folder" % a.src)
    if a.lang and not pathlib.Path(a.lang).is_dir():
        sys.exit("as2c: --lang %s is not a folder" % a.lang)  # lang.load reads no folder as no languages
    for pattern in a.skip:
        try:
            re.compile(pattern)
        except re.error as e:
            sys.exit("as2c: --skip %r is not a regular expression: %s" % (pattern, e))
    first_library = len(w.files)
    for library in libraries:
        w.add_source_tree(library, engine=False, rel_root=src if src in library.parents else package_base(library))
    library_files = w.files[first_library:]
    rel_libraries = [library.relative_to(src).as_posix() for library in libraries if src in library.parents]
    skip = list(a.skip) + ["^" + re.escape(r) + "/" for r in rel_libraries]
    # tools/as2c/lib: the parts of the AS3 language and of flash.* that are written in AS3 (Error and its
    # subclasses...), translated like the game's classes. First, so a game's own class of the same name wins.
    lib = pathlib.Path(__file__).resolve().parent / "lib"
    first_lib = len(w.files)
    w.add_source_tree(lib, engine=False)
    lib_files = w.files[first_lib:]
    # tools/as2c/lib_native: declarations of the engine's C functions that the library calls (TextRender)
    w.add_source_tree(lib.parent / "lib_native", engine=True)
    first_game = len(w.files)
    w.add_source_tree(src, engine=False, skip=skip)
    texts_of = library_files + w.files[first_game:]
    if a.lang_scan:
        pathlib.Path(a.lang_scan).write_text(json.dumps(lang.scan(texts_of), ensure_ascii=False, indent=1) + "\n",
                                             encoding="utf-8", newline="\n")
    try:
        lang_ids, lang_source = lang.load(a.lang) if a.lang else ({}, {})
    except lang.LangError as e:
        sys.exit("as2c: %s" % e)
    lang_found, lang_problems = lang.apply(lang_ids, lang_source, texts_of)
    if lang_problems:
        # a typing error in a table, or the game's code changed: the port would show the old text, unseen
        sys.exit("as2c: %s:\n  %s" % (a.lang, "\n  ".join(lang_problems)))
    players = use_prepared(library_files + w.files[first_game:])  # players.py
    for owner, name, cls, many in lazy_fill.apply(library_files + w.files[first_game:]):
        print("as2c: %s.%s: its %d %s objects are made as they are read (lazy_fill.py)" % (owner, name, many, cls))
    w.register_sources()
    # the library's classes stand for the Flash Player's native ones: see Emitter.lib_fields_function
    for f in lib_files:
        for c in f.classes:
            ci = w.classes.get(getattr(c, "fn_name", None) or c.name)
            if ci is not None and ci.file is f:
                ci.lib = True
    not_linked, lookups = [], []
    if a.roots:
        # the game, its Flixel and the library: what the compiler links from the document class; the
        # Flash Player part (platform/flash) makes Stage, KeyboardEvent... by name
        # a root that names no class (a typing error in port.json "keep" or the document class) linked
        # nothing and the output came out nearly empty with exit 0; --only already refuses an unknown name
        # (audit CODE_REVIEW_TOOLS_B 2026-12-08, as2c.py:235-241)
        known = {getattr(c, "fn_name", None) or getattr(c, "simple", None) or c.name for f in w.files for c in f.classes}
        known |= {error_stem(e) for e in w.errors}
        unknown = [n for n in a.roots if n not in known]
        if len(unknown) == len(a.roots):
            sys.exit("as2c: --roots: no such class: %s" % ", ".join(unknown))
        if unknown:
            print("as2c: --roots: no such class, left out: %s" % ", ".join(unknown))
        # a file that did not parse still counts as a name (a linked class naming it keeps its error)
        not_linked, linked = keep_linked(w, list(w.files), a.roots, always=("Stage", "KeyboardEvent", "MouseEvent", "Bitmap", "DisplayObject", "RegExp"),
                                         unparsed={error_stem(e) for e in w.errors})
        # a file that did not parse: an error only when its class is linked (file name = class name)
        kept = [e for e in w.errors if error_stem(e) in linked]
        not_linked += ["%s (did not parse)" % e for e in w.errors if e not in kept]
        w.errors = kept
        lookups = computed_class_lookups(w.files)
    else:
        # no document class (the tests): the library classes the game and its Flixel use
        keep_used_library(w, lib, lib_files, src, w.files[first_game:], library_files, exclude=(),
                          always=("Stage", "KeyboardEvent", "MouseEvent", "Bitmap", "DisplayObject", "RegExp"))
    if a.only:
        # --only X: X and everything it reaches, so the output is a whole program (as --roots for a
        # document class). Filtering only the written files left gen.h, reflect.c and the GVT
        # dispatch naming classes that were not there: the output did not link (2026-12-08).
        # as --roots: X is a class to translate (an engine class, --only NativeText, translated none of the
        # game with exit 0), a file that did not parse is an error only when X reaches it, and the report lists
        # what is left out (audit CODE_REVIEW_TOOLS_B 2026-12-08, as2c.py:251-261)
        known = {ci.name for ci in w.classes.values() if not ci.engine and not ci.builtin}
        roots = [n for n in a.only if n in known]
        if not roots:
            sys.exit("as2c: --only: no such class: %s" % ", ".join(a.only))
        not_linked, linked = keep_linked(w, list(w.files), roots, always=("Stage", "KeyboardEvent", "MouseEvent", "Bitmap", "DisplayObject", "RegExp"),
                                         unparsed={error_stem(e) for e in w.errors})
        kept = [e for e in w.errors if error_stem(e) in linked]
        not_linked += ["%s (did not parse)" % e for e in w.errors if e not in kept]
        w.errors = kept
    # an engine class (tools/as2c/lib_native: declarations of C) is not built on the library's AS3
    # classes: a C struct has no fields of an AS3 parent, and a member typed with a library class holds
    # no such object in C: it is used as an untyped value.
    lib_names = {c.name for f in lib_files for c in f.classes}
    for ci in w.classes.values():
        if not ci.engine:
            continue
        if ci.extends in lib_names:
            ci.extends = None
        for m in ci.members.values():
            if getattr(m, "type", None) in lib_names:
                m.type = "*"
            if getattr(m, "params", None):
                m.params = [(p[0], "*" if p[1] in lib_names else p[1]) + tuple(p[2:]) for p in m.params]
    # a translated class makes its own C functions (X_new, X_method): a C prototype of the same name
    # from the engine headers (filters.h Graphics_drawRect for the engine's Shape) is not its signature
    translated_classes = {ci.name for ci in w.classes.values() if not ci.engine and not ci.builtin}
    for cname in list(w.cprotos):
        if cname.split("_", 1)[0] in translated_classes:
            del w.cprotos[cname]
    w.link()
    # a static field whose C name Class_field is also the name of a class: its own C name
    for ci in w.classes.values():
        if ci.engine:
            continue
        for m in ci.members.values():
            if m.kind == "field" and (m.static or m.embed) and "%s_%s" % (ci.name, m.name) in w.classes:
                m.scname = m.name + "_"
    w.set_apart()
    # a field that a parent class also has: AS3 keeps both only when the parent's field is private
    # (not visible to the subclass), so only that one gets its own C name. A visible parent field
    # cannot be redeclared in AS3 (compiler 1152); code that still does it means the parent's field
    # (Away3D's Swf.ini is AbstractParser.ini), so the declaration is an alias of it.
    for ci in w.classes.values():
        if ci.engine or ci.interface:
            continue
        for m in ci.members.values():
            if m.kind != "field" or m.static:
                continue
            # a builtin parent's C struct fields (DICTIONARY_FIELDS...): Away3D's
            # MaterialLibrary extends Dictionary and declares its own length
            if m.name in BUILTIN_C_FIELDS.get(ci.extends, ()):
                m.cname = "%s__%s" % (ci.name, m.name)
                continue
            p = w.classes.get(ci.extends) if ci.extends else None
            seen = set()
            while p is not None and p.name not in seen:
                seen.add(p.name)
                pm = p.members.get(m.name)
                if pm is not None and pm.kind == "field" and not pm.static:
                    if pm.access == "'p'" or p.builtin or p.engine or m.apart:
                        m.cname = "%s__%s" % (ci.name, m.name)
                    else:
                        m.inherited_field = pm
                    break
                p = w.classes.get(p.extends) if p.extends else None

    faults = None
    if a.faults:
        import faults
        folder = pathlib.Path(a.game or a.src)
        config = folder / "port.json"
        noted = faults.prepare(w, lib_files, folder, json.loads(config.read_text(encoding="utf-8")) if config.exists() else {},
                               tuple(float(v) for v in a.stage.split(",")) if a.stage else None)
    TYPE_NAMES.update(w.classes)
    em = Emitter(w, src)
    em.allow_undefined = a.allow_undefined
    if a.replace_texts:
        em.replace_texts = json.loads(pathlib.Path(a.replace_texts).read_text(encoding="utf-8"))
    em.noted = [] if faults else None
    em.undefined = []
    em.undefined_calls = []
    em.unparsed = {error_stem(e) for e in w.errors}
    em.trace = set(a.trace)
    out = pathlib.Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    header = []
    count = 0
    failed = []
    for f in w.files:
        for cnode in f.classes:
            ci = w.classes[cnode.name]
            if ci.node is not cnode:
                continue  # a second class with the same name: the last one wins
            try:
                c, h = em.emit_class(ci)
            except Exception as e:  # report and go on: one bad class must not hide the others
                import traceback
                failed.append("%s: %s\n%s" % (f.rel, e, traceback.format_exc(limit=20)))
                continue
            header += h + [""]
            if c and not a.faults_only:
                c = [em.untyped_reads(line) if "dyn_" in line else line for text in c for line in text.split("\n")]
                (out / class_file_name(ci.name, w.classes)).write_text("\n".join(c) + "\n", encoding="utf-8", newline="\n")
                count += 1
    found = faults.find(noted, em, failed, a.faults_swf) if faults else []
    if faults:
        faults.write(a.faults, found)
    if a.faults_only:
        return
    top = ["/* Generated by as2c from the game's ActionScript. Do not edit. */", "#ifndef GEN_H", "#define GEN_H", ""]
    # interfaces too: a variable of an interface type is a pointer to an (incomplete) struct
    top += ["typedef struct %s %s;" % (ci.name, ci.name) for ci in sorted(w.classes.values(), key=lambda c: c.name) if not ci.engine]
    top += [""] + em.emit_gvt_header() + [""] + em.h_macros + [""]
    header = top + header
    header += em.emit_gvt_dispatch()
    header += em.emit_interface_checks()
    refl, no_thunk = emit_reflect(em)
    (out / "reflect.c").write_text("\n".join(refl) + "\n", encoding="utf-8", newline="\n")
    # AOT-compile any embedded Pixel Bender (.pbj) bytecode assets into pbj_aot.c
    import pbj2c
    pbj_entries = []
    pbj_seen_paths = set()
    for ci in sorted(w.classes.values(), key=lambda c: c.name):
        if ci.engine or ci.file is None:
            continue
        embed_sources = []
        for m in ci.members.values():
            if m.kind == "field" and m.embed:
                embed_sources.append(m.embed[0])
        for mt in (getattr(ci.node, "meta", None) or ()):
            if mt.name == "Embed" and mt.args.get("source"):
                embed_sources.append(mt.args["source"])
        for raw_src in embed_sources:
            if not raw_src:
                continue
            cand = None
            if raw_src.startswith(("/", "\\")):
                stripped = raw_src.lstrip("/\\")
                rel_p = em.real_case(stripped)
                c0 = src / rel_p
                if c0.is_file():
                    cand = c0
                else:
                    for lib_dir in libraries:
                        lc = (lib_dir / stripped).resolve()
                        if lc.is_file():
                            cand = lc
                            break
            else:
                base_dir = pathlib.Path(ci.file.path).parent
                c0 = (base_dir / raw_src).resolve()
                if c0.is_file():
                    cand = c0
                else:
                    rel_p = em.embed_path(ci, raw_src)
                    c1 = src / rel_p
                    if c1.is_file():
                        cand = c1
                    else:
                        for lib_dir in libraries:
                            lc = (lib_dir / rel_p).resolve()
                            if lc.is_file():
                                cand = lc
                                break
            if cand is None:
                continue
            try:
                key = str(cand.resolve())
            except OSError:
                continue
            if key in pbj_seen_paths or not cand.is_file():
                continue
            pbj_seen_paths.add(key)
            try:
                data = cand.read_bytes()
            except OSError:
                continue
            if pbj2c.is_pbj(data):
                pbj_entries.append((data, em.embed_path(ci, raw_src)))
    pbj_c = pbj2c.emit_aot_c(pbj_entries) if pbj_entries else None
    if pbj_c is not None:
        (out / "pbj_aot.c").write_text(pbj_c, encoding="utf-8", newline="\n")
    names = sorted(ci.name for ci in w.classes.values() if not ci.engine and not ci.interface)
    (out / "classes.c").write_text("\n".join(emit_class_table(em, names, has_pbj_aot=(pbj_c is not None))) + "\n", encoding="utf-8", newline="\n")
    header += ["", "#endif"]
    (out / "gen.h").write_text("\n".join(header) + "\n", encoding="utf-8", newline="\n")

    rep = ["as2c report", "classes written: %d" % count, "parse errors: %d" % len(w.errors)] + w.errors + w.source_errors
    rep += ["", "classes not linked (nothing the document classes reach names them; the Flash compiler leaves them out): %d" % len(not_linked)]
    rep += ["  " + n for n in not_linked]
    if lookups:
        rep += ["", "class lookups by a name made at run time (a class only such a name reaches is not linked above, "
                "as the Flash compiler does; one the original SWF had: port.json \"translated\": {\"keep\": [names]}): %d" % len(lookups)]
        rep += ["  " + n for n in lookups]
    rep += ["", "classes that crashed the tool: %d" % len(failed)] + failed
    rep += ["", "names no source defines (ReferenceError #1065 when reached, as in Flash Player): %d" % len(em.undefined)]
    rep += ["  %s:%d %s" % u for u in em.undefined]
    rep += ["", "untranslated places (AS2C_TODO): %d" % len(em.todos)]
    kinds = {}
    for (file, line, reason) in em.todos:
        key = reason.split(":")[0].split(" ")[0:2]
        kinds.setdefault(" ".join(key), []).append("%s:%d %s" % (file, line, reason))
    for k in sorted(kinds, key=lambda k: -len(kinds[k])):
        rep.append("  [%d] %s" % (len(kinds[k]), k))
        rep += ["      " + x for x in kinds[k][:12]]
    rep += lang.report(lang_found, lang_ids)
    rep += ["", "engine functions that are called but not declared in the engine headers: %d" % len(em.missing_c)]
    rep += ["  %4d %s" % (n, name) for name, n in sorted(em.missing_c.items(), key=lambda x: -x[1])]
    if em.case_fixes:
        rep += ["", "embedded files written with another letter case than the file has (fixed; the 3DS sees the case): %d" % len(em.case_fixes)]
        rep += ["  " + c for c in sorted(set(em.case_fixes))]
    rep += ["", "member names used on untyped values (dyn_get/dyn_set/dyn_call): %d" % len(em.dyn_names), "  " + " ".join(sorted(em.dyn_names))]
    if faults:
        rep += ["", faults.head("faults on the 3DS (faults.py)", found)] + faults.lines(found, 2, 0)
    linked_files = set(map(id, w.files))
    play = ["%s %s %s" % (c.name, method, f.rel) for c, method, f in players if id(f) in linked_files]
    if play:
        (out / "players.txt").write_text("\n".join(play) + "\n", encoding="utf-8", newline="\n")
    (out / "gen_report.txt").write_text("\n".join(rep) + "\n", encoding="utf-8", newline="\n")
    print("\n".join(rep[:3]))
    print("crashed: %d, todo: %d, missing engine functions: %d, dynamic names: %d" % (len(failed), len(em.todos), len(em.missing_c), len(em.dyn_names)))
    for e in w.source_errors:
        print("as2c: " + e, file=sys.stderr)
    undefined_calls = [n for n in em.undefined_calls if n not in a.allow_undefined]
    if a.strict and (w.errors or w.source_errors or failed or (not a.allow_todo and (em.todos or em.missing_c or undefined_calls))):
        # a source that did not parse is a class the C does not have: the rest still compiles and the
        # game fails later where it reaches that class (audit F3DS-03, 2026-11-25)
        print("as2c: %d parse errors, %d classes crashed the tool, %d untranslated places, %d engine functions not declared, "
              "%d calls of a function no source defines (see %s)"
              % (len(w.errors), len(failed), len(em.todos), len(em.missing_c), len(undefined_calls), out / "gen_report.txt"),
              file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    # a shader or a table written as one expression of a thousand "+" is a tree as deep (Away3D's tutorial): more than Python's
    # 1000 calls, and than the stack a program starts with
    import threading
    sys.setrecursionlimit(60000)
    threading.stack_size(200 << 20)
    code = []

    def whole():
        try:
            main()
        except SystemExit as e:
            code.append(e.code)
        except BaseException:
            import traceback
            traceback.print_exc()
            code.append(1)
    t = threading.Thread(target=whole)
    t.start()
    t.join()
    sys.exit(code[0] if code else 0)
