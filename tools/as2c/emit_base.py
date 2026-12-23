"""The names the Emitter and its responsibility groups share (emit.py, emit_opt.py, emit_stmt.py):
E (C text, AS3 type, C type), the C control stack and a few helpers."""
import re
from dataclasses import dataclass
from parse import Node


@dataclass(frozen=True, slots=True, eq=False)  # eq=False: an E keeps identity semantics (as before)
class E:
    """one translated expression: its C text, its AS3 type and its C type (tools/as2c/README.md).
    Immutable: a step that changes one makes a new E (the Typed IR direction, 2026-12-08)."""
    c: str        # C text
    t: str        # AS3 type
    ct: str | None = None    # C type
    kind: str | None = None  # 'class' (a class name), 'method' (a method reference), 'super', 'assign', 'setter', None
    val: object = None  # 'setter': E of the assigned value (the C setter returns nothing)

class CtlTry(str):
    """a try body (or a catch body of a try with finally) on Emitter.ctl: equal to "try", with the
    try's `finally` block (or None) that a jump out of it runs first (Emitter.leave_tries)"""

    def __new__(cls, final):
        s = str.__new__(cls, "try")
        s.final = final
        return s

PRIM_CT = {"int": "int32_t", "uint": "uint32_t", "Number": "Number", "Boolean": "bool", "String": "const char *",
           "void": "void", "*": "Any", "Object": "Any", "Function": "Any", "Class": "const void *",
           "Array": "As3List *", "XML": "As3Xml *", "XMLList": "As3List *", "Dictionary": "As3Dict *", "ByteArray": "As3Bytes *"}

def cid(name):
    return name + "_" if name in C_KEYWORDS or GENERATED_NAME.match(name) else name

TYPE_NAMES = set()  # the classes of the program (as2c.py): C types

def lid(name):
    """the C name of a local or a parameter: one called like a class would hide the C type (T_FullNameBesideLocal)"""
    return name + "_" if name in TYPE_NAMES else cid(name)

C_KEYWORDS = {"auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum", "extern", "float", "for",
              # the Windows SDK's excpt.h defines _try/_except/_finally/_leave as __try/...: a field
              # of one of these names would not compile on MSVC (Papervision3D's QuadTree._except)
              "_try", "_except", "_finally", "_leave",
              "goto", "if", "inline", "int", "long", "register", "restrict", "return", "short", "signed", "sizeof", "static", "struct",
              "switch", "typedef", "union", "unsigned", "void", "volatile", "while", "bool", "true", "false", "NULL", "main", "near", "far",
              "abs", "exit", "rand", "time", "random", "index", "remove", "stdin", "stdout", "errno", "y0", "y1", "j0", "j1", "div", "exp", "log",
              # C math functions the translation calls (Math.cos -> cos): a variable named `cos` would hide
              # the function (Kingdom's ColorMatrix: var cos:Number; ... cos = Math.cos(a))
              "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "sqrt", "pow", "floor", "ceil", "round", "trunc", "fabs",
              "fmod", "isnan", "isinf",
              # names the translation itself uses in every function (the object, the closure environments)
              "self", "_env", "_penv", "_this"}

GENERATED_NAME = re.compile(r"^_(t|s|ds|i|l|lbl|table|try)\d+$")

NUM_CT = ("int32_t", "uint32_t", "Number", "double", "float", "int", "unsigned", "uint8_t", "int16_t", "uint16_t", "int64_t")

VALUE_STRUCTS = {"Point", "Rectangle", "Matrix", "ColorTransform"}
# the struct inside an object of a class that extends one of them (flash/flash.h POINT_FIELDS...: the class pointer comes first)
VALUE_PART = {"Point": "point_", "Rectangle": "rect_", "ColorTransform": "colorTransform_"}

def cstr(s):
    out = []
    prev_q = False
    for ch in s:
        o = ord(ch)
        if ch == "\\":
            out.append("\\\\")
            prev_q = False
        elif ch == '"':
            out.append('\\"')
            prev_q = False
        elif ch == "?" and prev_q:
            # Break C trigraphs like ??! inside generated string literals.
            out.append("\\?")
            prev_q = True
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\t":
            out.append("\\t")
        elif ch == "\r":
            out.append("\\r")
        elif o == 0:
            # U+0000 inside a C string would end it: kept as C0 80 (as Java's modified UTF-8);
            # as3rt counts it as one character of code 0 (2026-11-22: it was lost)
            out.append("\\300\\200")
            prev_q = False
        elif 0xD800 <= o <= 0xDFFF:
            # a lone UTF-16 surrogate ("\uD83D"): its 3-byte form (WTF-8), see as3.h as3_surrogate_join
            out.append("\\%03o\\%03o\\%03o" % (0xE0 | (o >> 12), 0x80 | ((o >> 6) & 63), 0x80 | (o & 63)))
            prev_q = False
        elif o < 32:
            out.append("\\%03o" % o)
            prev_q = False
        else:
            out.append(ch)
            prev_q = ch == "?"
    if len(out) > 1500:
        # MSVC refuses one string literal longer than about 16000 bytes: adjacent pieces
        pieces = ["".join(out[i:i + 1500]) for i in range(0, len(out), 1500)]
        return '"' + '" "'.join(pieces) + '"'
    return '"' + "".join(out) + '"'

def fcid(m):
    """the C name of an instance field: a field of the same name as a parent class's field (AS3: two
    private fields, two variables) gets the class's name in front (as2c.py sets m.cname)"""
    return cid(getattr(m, "cname", None) or m.name)

def scid(m):
    """the C name of a static field after `Class_`: a field whose Class_field is also a class's name
    (FlxG.ImgDefaultCursor next to the asset class FlxG_ImgDefaultCursor) gets a _ (as2c.py m.scname)"""
    if getattr(m, "static_twin", False):  # model.add_member: a static and an instance member of one name
        return m.name + "_static"
    return cid(getattr(m, "scname", None) or m.name)

NUMERIC = ("int", "uint", "Number")


def any_binary(op, left, right):
    """Shared AS2/AS3 runtime operations on already evaluated Any operands."""
    if op == "+":
        return E("any_add(%s, %s)" % (left, right), "*", "Any")
    if op in ("==", "==="):
        fn = "any_strict_eq" if op == "===" else "any_eq"
        return E("%s(%s, %s)" % (fn, left, right), "Boolean")
    if op not in ("-", "*", "/", "==num", "<", ">"):
        raise ValueError(op)
    kind = "Boolean" if op in ("==num", "<", ">") else "Number"
    return E("any_to_num(%s) %s any_to_num(%s)" % (left, "==" if op == "==num" else op, right), kind)


def walk_nodes(root, skip=()):
    """Depth-first pre-order yield of every AST Node under `root`, without recursing into `skip` kinds."""
    stack = [root]
    while stack:
        item = stack.pop()
        if isinstance(item, Node):
            if item.kind in skip:
                continue
            yield item
            stack.extend(reversed(list(item.__dict__.values())))
        elif isinstance(item, (list, tuple)):
            stack.extend(reversed(item))
