"""The port.json schema (docs/MIMARI_HEDEFLER.md 2.2): the fields port.py reads, checked before use.

A field this module does not know is a WARNING, not an error: an old game's port.json stays valid
(the plan's backward compatibility). validate() returns (errors, warnings); port.py doctor prints
them and fails on the errors.
"""
_TOP = {"name", "title", "description", "author", "original_repo", "original_commit", "asset_root", "data_root",
        "timeline", "font_sizes", "typed_letters", "hooks", "layers", "config", "translated", "avm1", "3ds", "azahar_sdmc", "devkitpro", "azahar_exe"}


def _is_str(v):
    return isinstance(v, str)


def _is_num(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def _str_list(v):
    return isinstance(v, list) and all(isinstance(s, str) for s in v)


def validate(cfg):
    """-> (errors, warnings): errors stop doctor, warnings are printed"""
    errors, warnings = [], []
    if not isinstance(cfg, dict):
        return ["port.json is not an object"], []
    for k in cfg:
        if k.startswith("_"):  # a comment field ("_about" in every game's port.json)
            continue
        if k not in _TOP:
            warnings.append("unknown key %r (an old field is still read; a typo is not)" % k)
    for k in ("name", "title", "description", "author", "original_repo", "original_commit", "asset_root", "data_root", "timeline", "azahar_sdmc", "devkitpro", "azahar_exe"):
        if k in cfg and not _is_str(cfg[k]):
            errors.append("%s: a string" % k)
    if "font_sizes" in cfg and not (isinstance(cfg["font_sizes"], list) and all(_is_num(v) for v in cfg["font_sizes"])):
        errors.append("font_sizes: a list of numbers (port.py: the sizes of the fonts it embeds)")
    if "typed_letters" in cfg and not isinstance(cfg["typed_letters"], bool):
        errors.append("typed_letters: true or false (port.py: the accented letters an input TextField may be typed)")
    if "config" in cfg and not isinstance(cfg["config"], dict):
        errors.append("config: an object of CONFIG::name constants (port.py)")
    hooks = cfg.get("hooks")
    if hooks is not None:
        if not isinstance(hooks, dict):
            errors.append("hooks: an object")
        else:
            for k, v in hooks.items():
                if not (isinstance(v, dict) and _is_str(v.get("class")) and _is_str(v.get("member"))):
                    errors.append("hooks.%s: {class, member, game?}" % k)
                elif "game" in v and not _is_str(v["game"]):
                    errors.append("hooks.%s.game: a string" % k)
    layers = cfg.get("layers")
    if layers is not None:
        if not isinstance(layers, list):
            errors.append("layers: a list of {file, function, stereo?}")
        else:
            for i, layer in enumerate(layers):
                if not (isinstance(layer, dict) and _is_str(layer.get("file")) and _is_str(layer.get("function"))):
                    errors.append("layers[%d]: {file, function, stereo?}" % i)
                elif "stereo" in layer and not isinstance(layer["stereo"], bool):
                    errors.append("layers[%d].stereo: true or false" % i)
    t = cfg.get("translated")
    if t is not None:
        if not isinstance(t, dict):
            errors.append("translated: an object")
        else:
            for k in ("src", "flixel"):
                if k in t and not _is_str(t[k]):
                    errors.append("translated.%s: a path string" % k)
            if "libraries" in t and not _str_list(t["libraries"]):
                errors.append("translated.libraries: a list of path strings")
            if "like_native" in t and not isinstance(t["like_native"], bool):
                errors.append("translated.like_native: true or false")
            for k in ("skip", "trace", "keep", "allow_undefined"):
                if k in t and not _str_list(t[k]):
                    errors.append("translated.%s: a list of strings" % k)
            d = t.get("document")
            if d is not None:
                if not isinstance(d, dict):
                    errors.append("translated.document: an object")
                else:
                    if not _is_str(d.get("class")):
                        errors.append("translated.document.class: a string (the document class)")
                    for k in ("width", "height"):
                        if not _is_num(d.get(k)):
                            errors.append("translated.document.%s: a number" % k)
                    for k in ("color", "frameRate"):
                        if k in d and not (_is_num(d[k]) or _is_str(d[k])):
                            errors.append("translated.document.%s: a number or a string" % k)
    a = cfg.get("avm1")
    if a is not None:
        if not isinstance(a, dict):
            errors.append("avm1: an object ({source, player?, compact?})")
        else:
            if "source" in a and not _is_str(a["source"]):
                errors.append("avm1.source: a path string")
            for k in ("player", "compact"):
                if k in a and not isinstance(a[k], bool):
                    errors.append("avm1.%s: true or false" % k)
    p = cfg.get("3ds")
    if p is not None:
        if not isinstance(p, dict):
            errors.append("3ds: an object")
        else:
            keys = p.get("keys")
            if keys is not None:
                if not isinstance(keys, list):
                    errors.append("3ds.keys: a list of [button, key code, state?, label?]")
                else:
                    for i, row in enumerate(keys):
                        if not (isinstance(row, list) and 2 <= len(row) <= 4 and isinstance(row[0], str) and isinstance(row[1], int)):
                            errors.append("3ds.keys[%d]: [button, key code, state?, label?]" % i)
                        elif len(row) > 2 and not (row[2] is None or _is_str(row[2])):
                            errors.append("3ds.keys[%d][2]: a state class name or null" % i)
                        elif len(row) > 3 and not (row[3] is None or _is_str(row[3])):
                            errors.append("3ds.keys[%d][3]: a label string or null" % i)
            cia = p.get("cia")
            if cia is not None:
                if not isinstance(cia, dict):
                    errors.append("3ds.cia: an object ({unique_id, product_code})")
                else:
                    if "unique_id" in cia and not (isinstance(cia["unique_id"], int) and not isinstance(cia["unique_id"], bool) or _is_str(cia["unique_id"])):
                        errors.append("3ds.cia.unique_id: a number or a hex string")
                    if "product_code" in cia and not _is_str(cia["product_code"]):
                        errors.append("3ds.cia.product_code: a string")
            touch = p.get("touch")
            if touch is not None:
                if not isinstance(touch, dict):
                    errors.append("3ds.touch: an object")
                else:
                    for k in touch:
                        if k not in ("click_on_release", "aim", "cursor"):
                            errors.append("3ds.touch.%s: unknown (click_on_release, aim, cursor)" % k)
                    for k in ("click_on_release", "aim"):
                        if touch.get(k) is not None and not _str_list(touch[k]):
                            errors.append('3ds.touch.%s: a list of state class names, or ["*"]' % k)
                    if "cursor" in touch and not isinstance(touch["cursor"], bool):
                        errors.append("3ds.touch.cursor: true or false")
            if p.get("screens") not in (None, "tall"):
                errors.append('3ds.screens: "tall" or nothing')
            if p.get("clock") not in (None, "frames"):
                errors.append('3ds.clock: "frames" or nothing')
            for k in ("network", "capture", "film"):
                if k in p and not isinstance(p[k], bool):
                    errors.append("3ds.%s: true or false" % k)
            f = p.get("focus")
            if f is not None:
                if not (isinstance(f, dict) and _is_str(f.get("state")) and _is_str(f.get("object"))):
                    errors.append("3ds.focus: {state, object, dy?}")
                elif "dy" in f and not _is_num(f["dy"]):
                    errors.append("3ds.focus.dy: a number")
    return errors, warnings


def describe():
    """the schema as text (port.py rules)"""
    return ["port.json fields (game_schema.py):",
            "  name, title, description, author, original_repo, original_commit, asset_root, data_root, azahar_sdmc, devkitpro, azahar_exe: strings",
            "  font_sizes: a list of numbers; hooks: {state: {class, member, game?}, camera, mouse, stageWidth, score: {class, member}}",
            "  layers: [{file, function, stereo?}]: the generated draw functions wrapped for PortHooks_layer",
            "  config: {CONFIG::name: value}; translated: src, libraries (a list) or the old flixel, skip, trace, keep, document, like_native",
            "  translated: src, libraries (or the old flixel) (paths); skip, trace, keep (lists); document: class, width, height, color, frameRate",
            "  3ds: keys [[button, key code, state?, label?]]; touch: click_on_release, aim, cursor; screens: \"tall\"; focus: {state, object, dy?}",
            "  a key this module does not know is a warning, not an error"]
