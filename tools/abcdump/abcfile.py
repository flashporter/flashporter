"""ABC (AVM2 bytecode container) reading: the constant pools, methods,
metadata, class instances, classes, scripts, method bodies and traits of one
DoABC block.

    from abcfile import parse
    abc = parse(data, source="frame1")
    abc.major, abc.minor
    abc.pool.string(3)
    abc.class_name(0)              # "com.foo::Bar"
    abc.errors                     # [(where, why)]: bad data is reported, not raised

The format is the one of Adobe's AVM2 overview: a variable-length u30/s32
encoding, seven constant pools, then the method / metadata / class / script /
method body tables. Index 0 of every pool is the implicit default entry (0, "",
the public namespace, ...), as in the player, so a pool here always has it.

Parsing is defensive: a truncated pool or a table that cannot be read stops
that ABC block with an entry in `errors`; nothing raises out of parse().
"""
import struct
from dataclasses import dataclass, field

# namespace_info kinds (AVM2 overview, "namespace_info")
NS_KINDS = {
    0x05: "private", 0x08: "namespace", 0x16: "package", 0x17: "package-internal",
    0x18: "protected", 0x19: "explicit", 0x1A: "static-protected",
}

# multiname_info kinds
MN_KINDS = {
    0x07: "QName", 0x0D: "QNameA", 0x09: "Multiname", 0x0E: "MultinameA",
    0x0F: "RTQName", 0x10: "RTQNameA", 0x11: "RTQNameL", 0x12: "RTQNameLA",
    0x1B: "MultinameL", 0x1C: "MultinameLA", 0x1D: "TypeName",
}

TRAIT_KINDS = ["slot", "method", "getter", "setter", "class", "function", "const"]

METHOD_FLAGS = [
    (0x01, "need-arguments"), (0x02, "need-activation"), (0x04, "need-rest"),
    (0x08, "has-optional"), (0x40, "set-dxns"), (0x80, "has-param-names"),
]


class DecodeError(Exception):
    """the bytes ended or did not make sense; the parser records it and goes on"""


def escape_string(s):
    """a string as a quoted, escaped one-line form ("a\\nb", "\\x00"...)"""
    out = []
    for ch in s:
        o = ord(ch)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif 0x20 <= o < 0x7F:
            out.append(ch)
        elif o <= 0xFF:
            out.append("\\x%02x" % o)
        elif o <= 0xFFFF:
            out.append("\\u%04x" % o)
        else:
            out.append("\\U%08x" % o)
    return '"%s"' % "".join(out)


class Reader:
    """a bounded big-endian reader: a read past the end is a DecodeError"""

    def __init__(self, data, at=0):
        self.data = data
        self.at = at

    def left(self):
        return len(self.data) - self.at

    def take(self, n):
        start = self.at
        left = len(self.data) - start
        if n < 0 or n > left:
            self.at = len(self.data)
            raise DecodeError("wanted %d bytes at %d, %d left" % (n, start, left))
        b = self.data[self.at:self.at + n]
        self.at += n
        return b

    def u8(self):
        return self.take(1)[0]

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def u30(self):
        """the variable-length unsigned 30-bit value (1-5 bytes, 7 bits each)"""
        v = 0
        for i in range(5):
            b = self.u8()
            v |= (b & 0x7F) << (7 * i)
            if not b & 0x80:
                break
        return v & 0xFFFFFFFF

    def s32(self):
        """the variable-length signed 32-bit value: a u30 read as two's complement

        Negative values take the full 5 bytes (the AVM2 spec's sign extension
        is not what the player does)."""
        v = self.u30()
        return v - 0x100000000 if v & 0x80000000 else v

    def d64(self):
        """an IEEE double: 8 bytes, little-endian (not the word-swapped
        encoding of an AVM1 action record)"""
        return struct.unpack("<d", self.take(8))[0]

    def utf8(self):
        n = self.u30()
        return self.take(n).decode("utf-8", "replace")


@dataclass
class Namespace:
    kind: int
    name: int          # string index of the URI


@dataclass
class Multiname:
    kind: int
    name: int = 0
    ns: int = 0
    ns_set: int = 0
    params: list = field(default_factory=list)


@dataclass
class ConstantPool:
    # index 0 of each is the implicit default entry
    ints: list = field(default_factory=lambda: [0])
    uints: list = field(default_factory=lambda: [0])
    doubles: list = field(default_factory=lambda: [float("nan")])
    strings: list = field(default_factory=lambda: [""])
    namespaces: list = field(default_factory=lambda: [None])
    ns_sets: list = field(default_factory=lambda: [[]])
    multinames: list = field(default_factory=lambda: [None])

    def string(self, i):
        return self.strings[i] if 0 <= i < len(self.strings) else ""

    def int_at(self, i):
        return self.ints[i] if 0 <= i < len(self.ints) else 0

    def uint_at(self, i):
        return self.uints[i] if 0 <= i < len(self.uints) else 0

    def double_at(self, i):
        return self.doubles[i] if 0 <= i < len(self.doubles) else float("nan")

    def namespace_text(self, i):
        if i <= 0 or i >= len(self.namespaces) or self.namespaces[i] is None:
            return ""
        return self.string(self.namespaces[i].name)

    def ns_set_text(self, i):
        if i <= 0 or i >= len(self.ns_sets):
            return ""
        return ",".join(self.namespace_text(n) or "?" for n in self.ns_sets[i])

    def multiname_text(self, i):
        """a multiname resolved to a readable name ("flash.display::Sprite")"""
        if i == 0:
            return "*"
        if not 0 <= i < len(self.multinames) or self.multinames[i] is None:
            return "?#%d" % i
        mn = self.multinames[i]
        k = mn.kind
        name = self.string(mn.name)
        if k in (0x07, 0x0D):
            uri = self.namespace_text(mn.ns)
            return "%s::%s" % (uri, name) if uri and name else (uri or name or "*")
        if k in (0x09, 0x0E):
            uri = self.ns_set_text(mn.ns_set)
            return "%s::%s" % (uri, name) if uri and name else (uri or name or "*")
        if k in (0x0F, 0x10):
            return "runtime::%s" % name
        if k in (0x11, 0x12):
            return "runtime-late::%s" % name
        if k in (0x1B, 0x1C):
            return "%s::*" % self.ns_set_text(mn.ns_set)
        if k == 0x1D:
            base = self.multiname_text(mn.name)
            params = ", ".join(self.multiname_text(p) for p in mn.params)
            if base == "Vector":
                return "Vector.<%s>" % params
            return "%s.<%s>" % (base, params)
        return "kind0x%02X::%s" % (k, name)


@dataclass
class MethodInfo:
    index: int = 0
    param_count: int = 0
    return_type: int = 0
    param_types: list = field(default_factory=list)
    name: int = 0
    flags: int = 0
    optional: list = field(default_factory=list)      # (value index, kind)
    param_names: list = field(default_factory=list)   # string indexes
    body: int = None                                # method body index, if any


@dataclass
class Metadata:
    index: int = 0
    name: int = 0
    items: list = field(default_factory=list)          # (key, value) string indexes


@dataclass
class Trait:
    name: int = 0          # multiname index
    flags: int = 0
    slot_id: int = None
    type_name: int = None
    value: tuple = None    # (value index, kind)
    disp_id: int = None
    method: int = None
    class_index: int = None
    function: int = None
    metadata: list = field(default_factory=list)       # metadata indexes

    @property
    def kind(self):
        return self.flags & 0x0F

    @property
    def kind_name(self):
        k = self.kind
        return TRAIT_KINDS[k] if 0 <= k < len(TRAIT_KINDS) else "kind%d" % k

    @property
    def attr(self):
        return self.flags >> 4


@dataclass
class Exception:
    from_offset: int = 0
    to_offset: int = 0
    target_offset: int = 0
    type_name: int = 0     # multiname index
    var_name: int = 0      # multiname index


@dataclass
class MethodBody:
    index: int = 0
    method: int = 0
    max_stack: int = 0
    local_count: int = 0
    init_scope_depth: int = 0
    max_scope_depth: int = 0
    code: bytes = b""
    exceptions: list = field(default_factory=list)
    traits: list = field(default_factory=list)


@dataclass
class Instance:
    index: int = 0
    name: int = 0
    super_name: int = 0
    flags: int = 0
    protected_ns: int = 0
    interfaces: list = field(default_factory=list)
    init: int = 0
    traits: list = field(default_factory=list)


@dataclass
class Class:
    index: int = 0
    init: int = 0
    traits: list = field(default_factory=list)


@dataclass
class Script:
    index: int = 0
    init: int = 0
    traits: list = field(default_factory=list)


@dataclass
class AbcFile:
    source: str = ""
    minor: int = 0
    major: int = 0
    pool: ConstantPool = field(default_factory=ConstantPool)
    methods: list = field(default_factory=list)
    metadata: list = field(default_factory=list)
    instances: list = field(default_factory=list)
    classes: list = field(default_factory=list)
    scripts: list = field(default_factory=list)
    bodies: list = field(default_factory=list)
    errors: list = field(default_factory=list)   # (where, why)
    trailing: int = 0

    def string(self, i):
        return self.pool.string(i)

    def multiname(self, i):
        return self.pool.multiname_text(i)

    def type_name(self, i):
        return "*" if i == 0 else self.pool.multiname_text(i)

    def method_name(self, i):
        if 0 <= i < len(self.methods):
            return self.string(self.methods[i].name)
        return ""

    def class_name(self, i):
        if 0 <= i < len(self.instances):
            return self.multiname(self.instances[i].name)
        return ""

    def value_text(self, index, kind):
        """a default value (trait slot / optional parameter) as text"""
        if kind == 0x01:
            return escape_string(self.string(index))
        if kind == 0x03:
            return str(self.pool.int_at(index))
        if kind == 0x04:
            return str(self.pool.uint_at(index))
        if kind == 0x06:
            # as AS3 source: repr() gave nan / inf, which as3export wrote into declarations (2026-12-10)
            v = self.pool.double_at(index)
            if v != v:
                return "NaN"
            if v in (float("inf"), float("-inf")):
                return "Infinity" if v > 0 else "-Infinity"
            return repr(v)
        if kind == 0x00:
            return "undefined"
        if kind == 0x0A:
            return "false"
        if kind == 0x0B:
            return "true"
        if kind == 0x0C:
            return "null"
        if kind in NS_KINDS:
            return "%s %s" % (NS_KINDS[kind], self.pool.namespace_text(index))
        if kind == 0x07:
            return "qname %s" % self.pool.multiname_text(index)
        return "kind0x%02X[%d]" % (kind, index)


def _read_u30_list(r, count):
    if count > r.left():   # every entry is at least one byte
        raise DecodeError("count %d, %d bytes left" % (count, r.left()))
    return [r.u30() for _ in range(count)]


def exception_range_problem(e, code_len):
    """why an exception entry does not fit its method's code, or None

    The try range is from_offset..to_offset (to_offset may equal the code
    length) and the catch target must be inside the code."""
    if e.to_offset < e.from_offset:
        return "end %d before start %d" % (e.to_offset, e.from_offset)
    if e.to_offset > code_len:
        return "end %d past the code (%d bytes)" % (e.to_offset, code_len)
    if e.target_offset >= code_len:
        return "target %d past the code (%d bytes)" % (e.target_offset, code_len)
    return None


class _Parser:
    def __init__(self, data):
        self.r = Reader(data)
        self.errors = []
        self.lost = False   # a bad item: the rest of this ABC cannot be located

    def fail(self, where, why):
        self.errors.append((where, why))
        self.lost = True

    def note(self, where, why):
        self.errors.append((where, why))

    # -- pools -------------------------------------------------------------
    def read_namespace(self):
        return Namespace(self.r.u8(), self.r.u30())

    def read_ns_set(self):
        return _read_u30_list(self.r, self.r.u30())

    def read_multiname(self):
        kind = self.r.u8()
        mn = Multiname(kind)
        if kind in (0x07, 0x0D):
            mn.ns = self.r.u30()
            mn.name = self.r.u30()
        elif kind in (0x09, 0x0E):
            mn.name = self.r.u30()
            mn.ns_set = self.r.u30()
        elif kind in (0x0F, 0x10):
            mn.name = self.r.u30()
        elif kind in (0x11, 0x12):
            pass
        elif kind in (0x1B, 0x1C):
            mn.ns_set = self.r.u30()
        elif kind == 0x1D:
            mn.name = self.r.u30()
            mn.params = _read_u30_list(self.r, self.r.u30())
        else:
            raise DecodeError("multiname kind 0x%02X at %d" % (kind, self.r.at - 1))
        return mn

    def read_pool(self, label, read_one, default):
        """one constant pool: [implicit entry 0] + count-1 items, bad ones reported"""
        if self.lost:
            return [default()]
        try:
            count = self.r.u30()
        except DecodeError as e:
            self.fail(label, "count: %s" % e)
            return [default()]
        if count - 1 > self.r.left():   # every entry is at least one byte
            self.fail(label, "count %d, %d bytes left" % (count, self.r.left()))
            return [default()]
        out = [default()]
        for i in range(1, count):
            if self.lost:
                break
            try:
                out.append(read_one())
            except DecodeError as e:
                self.fail("%s[%d]" % (label, i), str(e))
                out.append(default())
        return out

    # -- tables ------------------------------------------------------------
    def read_vec(self, label, read_one, count=None):
        if self.lost:
            return []
        try:
            n = self.r.u30() if count is None else count
        except DecodeError as e:
            self.fail(label, "count: %s" % e)
            return []
        out = []
        for i in range(n):
            if self.lost:
                break
            try:
                out.append(read_one(i))
            except DecodeError as e:
                self.fail("%s[%d]" % (label, i), str(e))
        return out

    def read_traits(self):
        n = self.r.u30()
        if n > self.r.left():
            raise DecodeError("trait count %d, %d bytes left" % (n, self.r.left()))
        return [self.read_trait() for _ in range(n)]

    def read_trait(self):
        t = Trait(name=self.r.u30(), flags=self.r.u8())
        kind = t.kind
        if kind in (0, 6):          # slot / const
            t.slot_id = self.r.u30()
            t.type_name = self.r.u30()
            vindex = self.r.u30()
            if vindex:
                t.value = (vindex, self.r.u8())
        elif kind in (1, 2, 3):     # method / getter / setter
            t.disp_id = self.r.u30()
            t.method = self.r.u30()
        elif kind == 4:            # class
            t.slot_id = self.r.u30()
            t.class_index = self.r.u30()
        elif kind == 5:            # function
            t.slot_id = self.r.u30()
            t.function = self.r.u30()
        else:
            raise DecodeError("trait kind %d at %d" % (kind, self.r.at - 1))
        if t.flags & 0x40:          # metadata
            t.metadata = _read_u30_list(self.r, self.r.u30())
        return t

    def read_method(self, i):
        m = MethodInfo(index=i)
        m.param_count = self.r.u30()
        m.return_type = self.r.u30()
        m.param_types = _read_u30_list(self.r, m.param_count)
        m.name = self.r.u30()
        m.flags = self.r.u8()
        if m.flags & 0x08:          # has optional
            n = self.r.u30()
            if n > m.param_count:
                raise DecodeError("optional count %d > parameter count %d" % (n, m.param_count))
            if n > self.r.left():
                raise DecodeError("optional count %d, %d bytes left" % (n, self.r.left()))
            m.optional = [(self.r.u30(), self.r.u8()) for _ in range(n)]
        if m.flags & 0x80:          # has param names
            m.param_names = _read_u30_list(self.r, m.param_count)
        return m

    def read_metadata(self, i):
        md = Metadata(index=i, name=self.r.u30())
        n = self.r.u30()
        if n > self.r.left():
            raise DecodeError("metadata item count %d, %d bytes left" % (n, self.r.left()))
        # all the keys, then all the values (not in pairs, as the format's document says)
        keys = [self.r.u30() for _ in range(n)]
        md.items = [(k, self.r.u30()) for k in keys]
        return md

    def read_instance(self, i):
        inst = Instance(index=i)
        inst.name = self.r.u30()
        inst.super_name = self.r.u30()
        inst.flags = self.r.u8()
        if inst.flags & 0x08:       # protected namespace
            inst.protected_ns = self.r.u30()
        inst.interfaces = _read_u30_list(self.r, self.r.u30())
        inst.init = self.r.u30()
        inst.traits = self.read_traits()
        return inst

    def read_class(self, i):
        c = Class(index=i, init=self.r.u30())
        c.traits = self.read_traits()
        return c

    def read_script(self, i):
        s = Script(index=i, init=self.r.u30())
        s.traits = self.read_traits()
        return s

    def read_body(self, i):
        b = MethodBody(index=i)
        b.method = self.r.u30()
        b.max_stack = self.r.u30()
        b.local_count = self.r.u30()
        b.init_scope_depth = self.r.u30()
        b.max_scope_depth = self.r.u30()
        code_len = self.r.u30()
        b.code = self.r.take(code_len)
        n = self.r.u30()
        if n * 5 > self.r.left():   # five u30 each, at least one byte a u30
            raise DecodeError("exception count %d needs %d bytes, %d left" % (n, n * 5, self.r.left()))
        for k in range(n):
            e = Exception(self.r.u30(), self.r.u30(), self.r.u30(), self.r.u30(), self.r.u30())
            b.exceptions.append(e)
            why = exception_range_problem(e, code_len)
            if why:   # reported, and the entry is kept as read
                self.note("method bodies[%d]" % i, "exception[%d]: %s" % (k, why))
        b.traits = self.read_traits()
        return b

    # -- the whole block ---------------------------------------------------
    def run(self, source):
        abc = AbcFile(source=source)
        try:
            abc.minor = self.r.u16()
            abc.major = self.r.u16()
        except DecodeError as e:
            self.fail("header", str(e))
            abc.errors = self.errors
            return abc
        pool = abc.pool
        pool.ints = self.read_pool("cpool ints", self.r.s32, lambda: 0)
        pool.uints = self.read_pool("cpool uints", self.r.u30, lambda: 0)
        pool.doubles = self.read_pool("cpool doubles", self.r.d64, lambda: float("nan"))
        pool.strings = self.read_pool("cpool strings", self.r.utf8, lambda: "")
        pool.namespaces = self.read_pool("cpool namespaces", self.read_namespace, lambda: None)
        pool.ns_sets = self.read_pool("cpool namespace sets", self.read_ns_set, list)
        pool.multinames = self.read_pool("cpool multinames", self.read_multiname, lambda: None)

        abc.methods = self.read_vec("methods", self.read_method)
        abc.metadata = self.read_vec("metadata", self.read_metadata)
        abc.instances = self.read_vec("instances", self.read_instance)
        abc.classes = self.read_vec("classes", self.read_class, count=len(abc.instances))
        abc.scripts = self.read_vec("scripts", self.read_script)
        abc.bodies = self.read_vec("method bodies", self.read_body)

        for bi, body in enumerate(abc.bodies):
            if 0 <= body.method < len(abc.methods):
                m = abc.methods[body.method]
                if m.body is not None:
                    self.note("method bodies[%d]" % bi,
                              "method %d already has body %d" % (body.method, m.body))
                else:
                    m.body = bi
            else:
                self.note("method bodies[%d]" % bi,
                          "method index %d out of %d methods" % (body.method, len(abc.methods)))
        abc.trailing = self.r.left()
        abc.errors = self.errors
        return abc


def parse(data, source=""):
    """read one ABC block -> AbcFile; never raises for bad data (see `errors`)"""
    p = _Parser(data)
    try:
        return p.run(source)
    except DecodeError as e:   # only if a read escaped a section's own guard
        abc = AbcFile(source=source, errors=p.errors + [("abc", str(e))])
        return abc
