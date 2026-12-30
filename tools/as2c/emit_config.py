"""CONFIG:: compile constants (mxmlc): from port.json "config" (World.config), false when undefined."""
import math
import re

from emit_base import E, cstr

_NUMBER = re.compile(r"^[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?$")
_SPECIAL = {
    "nan": ("NAN", False), "+nan": ("NAN", False), "-nan": ("NAN", False),
    "inf": ("INFINITY", True), "+inf": ("INFINITY", True), "infinity": ("INFINITY", True),
    "+infinity": ("INFINITY", True), "-inf": ("(-INFINITY)", True), "-infinity": ("(-INFINITY)", True),
}


def config_number(v):
    """-> (C numeric expression, truthiness), or None for a non-number config value"""
    s = v.strip()
    special = _SPECIAL.get(s.lower())
    if special is not None:
        return special
    if re.fullmatch(r"[+-]?0[xX][0-9a-fA-F]+", s):
        try:
            x = float.fromhex(s)
        except OverflowError:
            x = -math.inf if s.startswith("-") else math.inf
    elif _NUMBER.match(s):
        x = float(s)
    else:
        return None
    if math.isnan(x):
        return "NAN", False
    if math.isinf(x):
        return ("INFINITY" if x > 0 else "(-INFINITY)"), True
    return ("(%r)" % x if math.copysign(1, x) < 0 else repr(x)), x != 0


def config_on(config, name):
    """is the constant true: does what stands under CONFIG::name belong to the program"""
    v = config.get(name, "false")
    num = config_number(v)
    return v not in ("false", "") and (num is None or num[1])


def drop_unset(f, config):
    """takes the classes, functions and variables out of a parsed file that stand under a CONFIG:: constant that is not true
    (parse.py config_items); `CONFIG::a const X = 1; CONFIG::b const X = 2;` leaves one X"""
    def kept(nodes):
        return [x for x in nodes if all(config_on(config, name) for name in getattr(x, "config", ()))]
    f.classes, f.functions, f.vars = kept(f.classes), kept(f.functions), kept(f.vars)
    for c in f.classes:
        c.members = kept(c.members)


class EmitConfig:
    def s_ConfigBlock(self, n, ind):
        return self.block_lines(n.body, ind) if config_on(self.w.config, n.name) else []

    def x_Config(self, n):
        v = self.w.config.get(n.name, "false")
        if v in ("true", "false"):
            return E(v, "Boolean", "bool")
        num = config_number(v)
        if num is not None:
            return E(num[0], "Number")
        return E(cstr(v), "String")
