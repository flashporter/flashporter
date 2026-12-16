"""CONFIG:: compile constants (mxmlc): from port.json "config" (World.config), false when undefined."""
import math
import re

from emit_base import E, cstr

# what mxmlc reads as a Number: a decimal or hex literal, NaN, Infinity (anything else is a String)
AS3_NUMBER = re.compile(r"[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?|[+-]?0[xX][0-9a-fA-F]+|NaN|[+-]?Infinity")


def config_number(v):
    """the Number a CONFIG:: value is, or None when it is not one"""
    if not AS3_NUMBER.fullmatch(v):
        return None
    if "x" in v.lower() and "Infinity" not in v:
        sign = -1 if v.startswith("-") else 1
        return float(sign * int(v.lstrip("+-"), 16))
    return float(v.replace("Infinity", "inf").replace("NaN", "nan"))


class EmitConfig:
    def s_ConfigBlock(self, n, ind):
        v = self.w.config.get(n.name, "false")
        f = config_number(v)
        # false as a condition: false, "", NaN and 0 (0.0, -0 and 0x0 too, as in x_Config)
        if v in ("false", "") or (f is not None and (math.isnan(f) or f == 0)):
            return []
        return self.block_lines(n.body, ind)

    def x_Config(self, n):
        v = self.w.config.get(n.name, "false")
        if v in ("true", "false"):
            return E(v, "Boolean", "bool")
        f = config_number(v)
        if f is None:
            return E(cstr(v), "String")
        # the number as C text: NaN and Infinity are not C names (NAN and INFINITY are, math.h), a leading
        # zero would make 010 octal in C, and a negative one is in parentheses (-CONFIG::a must not be --5)
        # (audit CODE_REVIEW_TOOLS_C 2026-12-08)
        if math.isnan(f):
            return E("NAN", "Number")
        if math.isinf(f):
            return E("INFINITY" if f > 0 else "(-INFINITY)", "Number")
        return E("(%r)" % f if math.copysign(1, f) < 0 else repr(f), "Number")
