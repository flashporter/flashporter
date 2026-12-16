#!/usr/bin/env python3
"""The controls a game's ActionScript uses, and the 3DS key mapping they suggest.

Idea from Flash3DS (FlashGamesHub-Data, flash3ds/tools/analyze_controls.py): read the game's own
program statically, find the keys and mouse events it asks for, and recommend a console input layout
with a confidence level and the reasons, as a JSON report. Here the sources are the game's translated
ActionScript (.as), not SWF bytecode.

    python tools/controls_report.py --game ../snailiad              report -> <game>/build/controls.json
    python tools/controls_report.py --game ../snailiad --apply      the recommendation into port.json
    python tools/controls_report.py --game ../snailiad --apply --dry-run   only show the change
    python tools/controls_report.py --batch ..                      every game of games.txt -> out/controls/
    python tools/controls_report.py --game ../snailiad --include-library   also scan Flixel itself

The same report is `python tools/port.py --game ../<name> controls`.

It reads: Key.isDown(Key.X), Key.isDown(38), Key.getCode()/keyCode comparisons, FlxG.keys.X,
FlxG.keys["X"], FlxG.keys.pressed/justPressed/justReleased("X"), onKeyDown/onKeyUp,
KeyboardEvent.KEY_DOWN/UP, mouse handlers (onPress, onRelease, MouseEvent.CLICK, FlxG.mouse...),
and visible text ("press X", "click to start"). A key given through a constant
(JUMP_KEY = DEFAULT_JUMP_KEY = "Z") is resolved through the assignments in the sources.

A static report is a proposal: a key drawn as a picture, or built at run time, is not seen. The
report says so in its warnings; check the mapping in the game.
"""
import argparse
import collections
import json
import re
import sys
from pathlib import Path

# ---- key names --------------------------------------------------------------------------------

# the names a Flash program writes (Flash Key, Flixel Keyboard) that mean one key
KEY_ALIASES = {
    "ARROWUP": "UP", "ARROWDOWN": "DOWN", "ARROWLEFT": "LEFT", "ARROWRIGHT": "RIGHT",
    "RETURN": "ENTER", "ESC": "ESCAPE", "CTRL": "CONTROL", "SPACEBAR": "SPACE", "PGUP": "PAGEUP",
    "PGDN": "PAGEDOWN",
}

# Flixel 2.x Keyboard property names that are one key (the ones a game can name)
DIGIT_NAMES = ("ZERO", "ONE", "TWO", "THREE", "FOUR", "FIVE", "SIX", "SEVEN", "EIGHT", "NINE")
SPECIAL_NAMES = (
    "BACKSPACE", "TAB", "ENTER", "SHIFT", "CONTROL", "ESCAPE", "SPACE", "PAGEUP", "PAGEDOWN",
    "HOME", "END", "INSERT", "DELETE", "LEFT", "UP", "RIGHT", "DOWN", "MINUS", "PLUS",
    "LBRACKET", "RBRACKET", "SEMICOLON", "QUOTE", "COMMA", "PERIOD", "SLASH", "BACKSLASH",
    "ALT", "CAPSLOCK",
) + tuple("F%d" % i for i in range(1, 13))
KEY_NAMES = set(SPECIAL_NAMES) | set(DIGIT_NAMES) | set("ABCDEFGHIJKLMNOPQRSTUVWXYZ")

# Flash key codes (flash.ui.Keyboard), for port.json's [button, key code]
SPECIAL_CODES = {
    "BACKSPACE": 8, "TAB": 9, "ENTER": 13, "SHIFT": 16, "CONTROL": 17, "ESCAPE": 27, "SPACE": 32,
    "PAGEUP": 33, "PAGEDOWN": 34, "END": 35, "HOME": 36, "LEFT": 37, "UP": 38, "RIGHT": 39,
    "DOWN": 40, "INSERT": 45, "DELETE": 46,
}
CODE_NAMES = {code: name for name, code in SPECIAL_CODES.items()}
CODE_NAMES.update({48 + i: name for i, name in enumerate(DIGIT_NAMES)})
CODE_NAMES.update({65 + i: chr(65 + i) for i in range(26)})


def key_code(name):
    """the Flash key code of a key name, 0 when it has none (F1, ALT...)"""
    name = KEY_ALIASES.get(name.upper(), name.upper())
    if name in SPECIAL_CODES:
        return SPECIAL_CODES[name]
    if name in DIGIT_NAMES:
        return 48 + DIGIT_NAMES.index(name)
    if len(name) == 1 and name.isalnum():
        return ord(name)
    return 0


def code_name(code):
    return CODE_NAMES.get(code, str(code))


# ---- patterns ---------------------------------------------------------------------------------

STRING_RE = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'')
# NAME = "value"; NAME = OTHER; public static const NAME:String = ...
ASSIGN_RE = re.compile(
    r"^[ \t]*(?:(?:public|private|protected|internal|static|const|var|final)\s+)*"
    r"([A-Za-z_$][\w$]*)\s*(?::\s*String\s*)?=\s*(\"[^\"]*\"|'[^']*'|[A-Za-z_$][\w$]*|\d+)\s*[;,)]",
    re.M,
)
FLX_CALL_RE = re.compile(r"FlxG\.keys\.(?:pressed|justPressed|justReleased|press|unpress)\s*\(\s*([^)]*?)\s*\)")
FLX_PROP_RE = re.compile(r"FlxG\.keys\.([A-Za-z_][\w]*)")
FLX_INDEX_RE = re.compile(r"FlxG\.keys\s*\[\s*([^\]]*?)\s*\]")
KEY_ISDOWN_RE = re.compile(r"Key\.isDown\s*\(\s*([^)]*?)\s*\)")
KEY_CONST_RE = re.compile(r"\bKey\.([A-Za-z_][\w]*)")
KEYCODE_CMP_RE = re.compile(r"(?:keyCode|getCode\s*\(\s*\))\s*(?:==|===)\s*(\d+)")
ONKEY_RE = re.compile(r"\bonKey(?:Down|Up)\b")
KEYBOARD_EVENT_RE = re.compile(r"KeyboardEvent\.KEY_(?:DOWN|UP)\b")
MOUSE_RE = re.compile(
    r"\bon(?:Press|Release|RollOver|RollOut|MouseDown|MouseUp|MouseMove)\b"
    r"|MouseEvent\.(?:CLICK|DOUBLE_CLICK|MOUSE_DOWN|MOUSE_UP|MOUSE_MOVE|MOUSE_WHEEL|ROLL_OVER|ROLL_OUT)\b"
    r"|FlxG\.mouse\.(?!hide\b|show\b)[A-Za-z_]\w*"
    r"|\buseHandCursor\b"
)
MOUSE_CURSOR_RE = re.compile(r"FlxG\.mouse\.(?:hide|show)\s*\(")
CLICK_WORD_RE = re.compile(r"\b(?:click|tap|mouse)\b", re.I)


def unquote(literal):
    """'text' or "text" -> text (the escapes kept as written: a key name has none)"""
    return literal[1:-1]


def normalize_key(value):
    """a key name written in many ways -> the canonical name, None when it is not one key"""
    if value is None:
        return None
    token = re.sub(r"[^A-Z0-9]", "", str(value).upper())
    token = KEY_ALIASES.get(token, token)
    return token if token in KEY_NAMES else None


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


# ---- reading a game ---------------------------------------------------------------------------

def load_port(game):
    path = Path(game) / "port.json"
    if not path.exists():
        raise SystemExit("%s has no port.json" % game)
    return json.loads(path.read_text(encoding="utf-8"))


def source_roots(game, cfg, include_library=False):
    """the folders port.py translates from: translated.src, else original_swf/scripts, else asset_root"""
    game = Path(game)
    t = cfg.get("translated") or {}
    roots = []
    src = t.get("src")
    if src is None:
        src = "original_swf/scripts" if (game / "original_swf/scripts").exists() else cfg.get("asset_root", "original/src")
    if (game / src).is_dir():
        roots.append((game / src).resolve())
    if include_library:
        for lib in t.get("libraries") or []:
            if (game / lib).is_dir():
                roots.append((game / lib).resolve())
    return roots


def symbol_table(texts):
    """NAME -> "value" | OTHER (the constants a key is given through), resolved transitively later"""
    table = {}
    for text in texts:
        for m in ASSIGN_RE.finditer(text):
            table[m.group(1)] = m.group(2)
    return table


def resolve_symbol(name, table, depth=0):
    """the value of NAME through the assignments; a key name ("Z", "UP") or None"""
    if depth > 8:
        return None
    value = table.get(name)
    if value is None:
        return None
    if value[:1] in ("'", '"'):
        return unquote(value)
    if value.isdigit():
        return code_name(int(value))
    return resolve_symbol(value, table, depth + 1)


def resolve_key(expr, table):
    """a key expression (a literal, Key.X, a number, a constant) -> a key name or None"""
    if expr is None:
        return None
    expr = expr.strip()
    if not expr:
        return None
    if expr[:1] in ("'", '"') and expr[-1:] == expr[:1]:
        return normalize_key(unquote(expr))
    m = re.fullmatch(r"Key\.(\w+)", expr)
    if m:
        return normalize_key(m.group(1))
    if expr.isdigit():
        return normalize_key(code_name(int(expr)))
    return normalize_key(resolve_symbol(expr, table))


def keys_of_text(text, table):
    """(key name, line) for every key the text asks for"""
    out = []
    for m in FLX_CALL_RE.finditer(text):
        key = resolve_key(m.group(1), table)
        if key:
            out.append((key, line_of(text, m.start())))
    for m in FLX_PROP_RE.finditer(text):
        key = normalize_key(m.group(1))
        if key:
            out.append((key, line_of(text, m.start())))
    for m in FLX_INDEX_RE.finditer(text):
        key = resolve_key(m.group(1), table)
        if key:
            out.append((key, line_of(text, m.start())))
    for m in KEY_ISDOWN_RE.finditer(text):
        key = resolve_key(m.group(1), table)
        if key:
            out.append((key, line_of(text, m.start())))
    for m in KEY_CONST_RE.finditer(text):
        key = normalize_key(m.group(1))
        if key:
            out.append((key, line_of(text, m.start())))
    for m in KEYCODE_CMP_RE.finditer(text):
        key = normalize_key(code_name(int(m.group(1))))
        if key:
            out.append((key, line_of(text, m.start())))
    return out


def keys_from_labels(labels):
    """the keys a visible text names ("press X", "arrows to move", "click to start"): Flash3DS's idea"""
    keys = set()
    for label in labels:
        lower = label.lower()
        if re.search(r"\bwasd\b", lower):
            keys.update(("W", "A", "S", "D"))
        directions = [key for key in ("UP", "DOWN", "LEFT", "RIGHT")
                      if re.search(r"\b%s\s+arrows?\b" % key.lower(), lower)]
        if directions:
            keys.update(directions)
        elif re.search(r"\barrows?\b", lower):
            keys.update(("UP", "DOWN", "LEFT", "RIGHT"))
        if re.search(r"\b(?:press|hold|use|hit)\s+(?:(?:the|your)\s+)?space(?:bar)?\b|\bspace(?:bar)?\s+key\b", lower):
            keys.add("SPACE")
        for key in ("enter", "escape", "esc", "shift", "control", "ctrl"):
            if re.search(r"\b(?:press|hold|use|hit)\s+(?:(?:the|your)\s+)?%s\b|\b%s\s+key\b" % (key, key), lower):
                keys.add(KEY_ALIASES.get(key.upper(), key.upper()))
        for letter in "abcdefghijklmnopqrstuvwxyz":
            # "X key", "key X", "X to jump": not a bare "press a" (that is an article)
            if re.search(r"\b%s\s+(?:key|button)\b|\bkey\s+%s\b|\b%s\s+to\s+(?:pause|resume|continue|start|select|move|jump|fire|shoot|open|close|talk|run|dash)\b"
                         % (letter, letter, letter), lower):
                keys.add(letter.upper())
        if re.search(r"\b(?:pause|resume)\b", lower):
            keys.add("P")
    return keys


def analyze(game, include_library=False):
    """-> the report dict (see the docstring); game: the game folder"""
    game = Path(game).resolve()
    cfg = load_port(game)
    roots = source_roots(game, cfg, include_library)
    if not roots:
        raise SystemExit("%s: no source folder found (port.json translated.src, original_swf/scripts, asset_root)" % game)
    files = sorted(p for root in roots for p in root.rglob("*.as"))
    texts = [(p, p.read_text(encoding="utf-8", errors="replace")) for p in files]
    table = symbol_table(text for _, text in texts)

    key_places = collections.defaultdict(list)  # key -> ["file.as:12", ...]
    mouse_events = keyboard_events = 0
    labels = []
    for path, text in texts:
        name = path.name
        for key, line in keys_of_text(text, table):
            key_places[key].append("%s:%d" % (name, line))
        mouse_events += len(MOUSE_RE.findall(text))
        mouse_events += len(MOUSE_CURSOR_RE.findall(text))
        keyboard_events += len(ONKEY_RE.findall(text)) + len(KEYBOARD_EVENT_RE.findall(text))
        for literal in STRING_RE.findall(text):
            value = unquote(literal)
            if value and len(value) <= 160:
                labels.append(value)

    # a line asking for ten keys or more is a text field, not a control (Snailiad's name entry
    # asks for every letter A-Z on one line): those keys are told apart, not recommended
    per_line = collections.defaultdict(set)
    for key, places in key_places.items():
        for place in places:
            per_line[place].add(key)
    noisy = set()
    for place, keys in per_line.items():
        if len(keys) >= 10:
            noisy.update(keys)
    text_input_keys = sorted(k for k in noisy if all(p in per_line and len(per_line[p]) >= 10 for p in key_places[k]))
    script_keys = sorted(k for k in key_places if k not in text_input_keys)
    label_keys = sorted(keys_from_labels(labels))
    detected = sorted(set(script_keys) | set(label_keys))

    label_texts = [l for l in labels if CLICK_WORD_RE.search(l) or re.search(r"\b(press|key|arrow|wasd|space)\b", l, re.I)]
    recommendation = recommend(detected, script_keys, label_keys, bool(mouse_events),
                               {k: len(v) for k, v in key_places.items()})
    warnings = [
        "Static reading: a key drawn as a picture, or built at run time, is not seen.",
        "Check the mapping in the game: a menu can use arrows without naming them in the source.",
    ]
    if not detected:
        warnings.append("No key was found: the mapping stays the default one.")
    if text_input_keys:
        warnings.append("Asked for like text input, not as controls (not recommended): %s."
                        % ", ".join(text_input_keys))
    if mouse_events:
        warnings.append("Mouse events: the stylus is the mouse on the lower screen; a menu that shows a price under it "
                        "may want \"touch\": {\"click_on_release\": [\"<state>\"]} (PORTING_GUIDE section 3).")
    return {
        "schema_version": 1,
        "game": cfg.get("name") or game.name,
        "sources": [str(r) for r in roots],
        "observed": {
            "files": len(files),
            "keys": {k: key_places[k] for k in sorted(key_places)},
            "flash_key_codes": sorted({key_code(k) for k in detected} - {0}),
            "text_input_keys": text_input_keys,
            "script_keys": script_keys,
            "label_keys": label_keys,
            "mouse_events": mouse_events,
            "keyboard_events": keyboard_events,
            "labels": label_texts[:100],
        },
        "recommendation": recommendation,
        "warnings": warnings,
    }


# ---- the recommendation -----------------------------------------------------------------------

DEFAULT_KEYS = [
    ["UP", 38, None, None], ["DOWN", 40, None, None], ["LEFT", 37, None, None], ["RIGHT", 39, None, None],
    ["A", 88, None, None], ["B", 67, None, None], ["X", 90, None, None], ["Y", 32, None, None],
    ["L", 16, None, None], ["R", 17, None, None], ["SELECT", 27, None, None], ["START", 13, None, None],
]
ACTION_KEYS = ("SPACE", "Z", "X", "C", "ENTER", "V", "B", "A", "SHIFT", "CONTROL")
PAUSE_KEYS = ("ESCAPE", "P", "ENTER")
DIRECTIONS = ("UP", "DOWN", "LEFT", "RIGHT")
WASD = {"UP": "W", "DOWN": "S", "LEFT": "A", "RIGHT": "D"}


def recommend(detected, script_keys, label_keys, has_mouse, counts=None):
    """the default mapping, changed only where the game asks for something it does not cover"""
    found = set(detected)
    counts = counts or {}
    rows = [list(row) for row in DEFAULT_KEYS]
    by_button = {row[0]: row for row in rows}
    rationale = []

    # directions: only WASD and no arrow -> the D-pad sends WASD
    arrows = found & set(DIRECTIONS)
    wasd = found & set(WASD.values())
    if not arrows and wasd:
        for direction, letter in WASD.items():
            if letter in wasd:
                by_button[direction][1] = key_code(letter)
        rationale.append("No arrow key found: the D-pad sends WASD (%s)." % ", ".join(sorted(wasd)))

    occupied = {row[1] for row in rows}
    # a button may send more than one key: a spare button first, then a second code on the
    # buttons whose meaning is closest (the same action on either key)
    # pause keys first, on START/SELECT (not on an action button)
    for key in [k for k in PAUSE_KEYS if k in found]:
        code = key_code(key)
        if code in occupied:
            continue
        # SELECT carries ESCAPE by default: a second pause key goes there too (START keeps ENTER
        # for menus), so START does not pause and confirm on the same press
        button = "SELECT" if "SELECT" not in {r[0] for r in rows[12:]} else "START"
        rows.append([button, code, None, None])
        occupied.add(code)
        rationale.append("%s (pause) is not in the default mapping: %s." % (key, button))
    spare = ["ZL", "ZR", "A", "B", "X", "Y", "L", "R"]
    order = [k for k in ACTION_KEYS if k in found]
    order += sorted((k for k in found if k not in order), key=lambda k: (-counts.get(k, 0), k))
    for key in order:
        code = key_code(key)
        if code == 0 or code in occupied or not spare:
            continue
        button = spare.pop(0)
        rows.append([button, code, None, None])
        occupied.add(code)
        rationale.append("%s is not in the default mapping: %s." % (key, button))

    covered = sorted(found & set(CODE_NAMES[c] for c in occupied if c in CODE_NAMES))
    uncovered = sorted(found - set(covered))
    if uncovered:
        rationale.append("Not put on a button (no free one): %s." % ", ".join(uncovered))
    if not rationale:
        rationale.append("The default mapping already covers every key found.")
    label_only = sorted(set(label_keys) - set(script_keys))
    if label_only:
        rationale.append("Some keys come from visible text (%s): confirm them in the game." % ", ".join(label_only))
    confidence = "high" if found and (found - set(label_keys)) else "medium" if found else "low"
    return {
        "keys": rows,
        "touch": {"click_on_release": []} if has_mouse else {},
        "confidence": confidence,
        "rationale": rationale,
        "uncovered_keys": uncovered,
        "default_covers_all": not uncovered,
    }


# ---- writing ----------------------------------------------------------------------------------

def apply_recommendation(game, report, dry_run=False):
    """the report's keys into port.json's 3ds.keys; every other 3ds field and key row stays.
    -> True when the file changed (or would, with dry_run)"""
    path = Path(game) / "port.json"
    cfg = json.loads(path.read_text(encoding="utf-8"))
    three = cfg.setdefault("3ds", {})
    old = three.get("keys") or []
    recommended = report["recommendation"]["keys"]
    buttons = {row[0] for row in recommended}
    # a row for one state (or one Flixel button label) is kept: the recommendation knows no states
    merged = recommended + [row for row in old
                            if row and (row[0] not in buttons or (len(row) > 2 and row[2]))]
    if merged == old:
        return False
    if dry_run:
        print("3ds.keys would become:")
        print(json.dumps(merged, indent=2))
        return True
    three["keys"] = merged
    path.write_text(_with_keys(path.read_text(encoding="utf-8"), cfg, merged), encoding="utf-8")
    return True


def _with_keys(text, cfg, rows):
    """port.json's text with only 3ds.keys replaced: every port.json is written by hand (rows on one
    line, blank lines, its own order), and json.dumps of the whole file rewrote every line of it.
    The whole file is written only when the keys array cannot be found or the result reads back
    different from cfg."""
    full = json.dumps(cfg, indent=2, ensure_ascii=False) + "\n"
    three = re.search(r'"3ds"\s*:\s*\{', text)
    keys = re.compile(r'"keys"\s*:\s*\[').search(text, three.end()) if three else None
    if keys is None:
        # no keys yet: the array goes in first in "3ds", or a "3ds" object at the end of the file
        rows_text = ",\n".join("      " + json.dumps(row, ensure_ascii=False) for row in rows)
        if three:
            rest = text[three.end():].lstrip()
            sep = "" if rest.startswith("}") else ","
            new = text[:three.end()] + '\n    "keys": [\n' + rows_text + "\n    ]" + sep + text[three.end():]
        else:
            end = text.rstrip().rfind("}")
            new = text[:end].rstrip() + ',\n  "3ds": {\n    "keys": [\n' + rows_text + "\n    ]\n  }\n" + text[end:]
        try:
            if json.loads(new) == cfg:
                return new
        except ValueError:
            pass
        return full
    start = keys.end() - 1  # the [
    depth, i, in_str = 0, start, False
    while i < len(text):
        ch = text[i]
        if in_str:
            if ch == "\\":
                i += 1
            elif ch == '"':
                in_str = False
        elif ch == '"':
            in_str = True
        elif ch == "[":
            depth += 1
        elif ch == "]":
            depth -= 1
            if depth == 0:
                break
        i += 1
    line_start = text.rfind("\n", 0, keys.start()) + 1
    indent = re.match(r"[ \t]*", text[line_start:]).group(0)
    body = ",\n".join(indent + "  " + json.dumps(row, ensure_ascii=False) for row in rows)
    new = text[:start] + "[\n" + body + "\n" + indent + "]" + text[i + 1:]
    try:
        if json.loads(new) == cfg:
            return new
    except ValueError:
        pass
    return full


def summary(report):
    """a few lines for the console"""
    rec = report["recommendation"]
    obs = report["observed"]
    lines = [
        "%s: %d files, keys: %s" % (report["game"], obs["files"],
                                    ", ".join(sorted(set(obs["script_keys"]) | set(obs["label_keys"]))) or "none"),
        "  mouse events: %d, keyboard handlers: %d" % (obs["mouse_events"], obs["keyboard_events"]),
        "  confidence: %s" % rec["confidence"],
    ]
    for reason in rec["rationale"]:
        lines.append("  - %s" % reason)
    for warning in report["warnings"]:
        lines.append("  ! %s" % warning)
    return "\n".join(lines)


# ---- command line -----------------------------------------------------------------------------

def batch_games(folder):
    """the games of a folder: games.txt inside it (or in its flashporter/), else every subfolder with a port.json"""
    folder = Path(folder)
    listing = folder / "games.txt"
    if not listing.exists() and (folder / "flashporter" / "games.txt").exists():
        listing = folder / "flashporter" / "games.txt"
    if listing.exists():
        names = [line.strip() for line in listing.read_text(encoding="utf-8").splitlines()
                 if line.strip() and not line.strip().startswith("#")]
        return [folder / name for name in names if (folder / name).is_dir()]
    return sorted(p.parent for p in folder.glob("*/port.json"))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", help="the game folder")
    ap.add_argument("--batch", help="a folder with the games (games.txt or subfolders with port.json)")
    ap.add_argument("--out", help="report file (default: <game>/build/controls.json)")
    ap.add_argument("--out-dir", help="batch report folder (default: out/controls)")
    ap.add_argument("--apply", action="store_true", help="write the recommended keys into port.json")
    ap.add_argument("--dry-run", action="store_true", help="with --apply: only show the change")
    ap.add_argument("--include-library", action="store_true", help="also scan the game's libraries (Flixel)")
    a = ap.parse_args(argv)
    if a.batch:
        if a.game or a.apply:
            ap.error("--batch cannot be combined with --game or --apply")
        folder = Path(a.batch).resolve()
        out_dir = Path(a.out_dir) if a.out_dir else folder / "out" / "controls"
        out_dir.mkdir(parents=True, exist_ok=True)
        index = []
        failed = 0
        for game in batch_games(folder):
            try:
                report = analyze(game)
            except SystemExit as e:
                print("ERROR %s: %s" % (game.name, e), file=sys.stderr)
                index.append({"game": game.name, "error": str(e)})
                failed += 1
                continue
            path = out_dir / ("%s.json" % report["game"])
            path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
            observed = report["observed"]
            index.append({"game": report["game"], "report": path.name,
                          "confidence": report["recommendation"]["confidence"],
                          "detected_keys": sorted(set(observed["script_keys"]) | set(observed["label_keys"])),
                          "uncovered_keys": report["recommendation"]["uncovered_keys"],
                          "mouse_events": observed["mouse_events"],
                          "warnings": report["warnings"]})
            print(summary(report))
            print()
        (out_dir / "index.json").write_text(
            json.dumps({"schema_version": 1, "folder": str(folder), "games": index}, indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8")
        print("%d game(s) reported in %s, %d error(s)" % (len(index) - failed, out_dir, failed))
        return 1 if failed else 0
    if not a.game:
        ap.error("give --game FOLDER or --batch FOLDER")
    game = Path(a.game).resolve()
    report = analyze(game, include_library=a.include_library)
    out = Path(a.out) if a.out else game / "build" / "controls.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(summary(report))
    print("report: %s" % out)
    if a.apply:
        changed = apply_recommendation(game, report, dry_run=a.dry_run)
        print("port.json %s" % ("would change" if a.dry_run and changed else "changed" if changed else "unchanged"))
    else:
        print("(nothing written to port.json: --apply does that)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
