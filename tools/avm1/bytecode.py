"""AVM1 action records: a DoAction / DoInitAction / button / clip action block
decoded into actions, with the payload of each one (tools/avm1/swf.py reads the
SWF around them).

    from bytecode import decode
    actions, errors = decode(block_bytes)

The record format is the SWF one: a code byte; from 0x80 on a u16 length and
that many bytes. The payloads follow swf/src/avm1/read.rs of Ruffle (the
reference the AS2 plan uses) and the SWF specification.
"""
import struct
from dataclasses import dataclass, field


class DecodeError(Exception):
    pass


# The AVM1 opcodes with a name (Ruffle's swf/src/avm1/opcode.rs); the others
# print as their hex code. Many opcodes have no payload.
NAMES = {
    0x00: "End", 0x04: "NextFrame", 0x05: "PreviousFrame", 0x06: "Play", 0x07: "Stop",
    0x08: "ToggleQuality", 0x09: "StopSounds", 0x0A: "Add", 0x0B: "Subtract", 0x0C: "Multiply",
    0x0D: "Divide", 0x0E: "Equals", 0x0F: "Less", 0x10: "And", 0x11: "Or", 0x12: "Not",
    0x13: "StringEquals", 0x14: "StringLength", 0x15: "StringExtract", 0x17: "Pop",
    0x18: "ToInteger", 0x1C: "GetVariable", 0x1D: "SetVariable", 0x20: "SetTarget2",
    0x21: "StringAdd", 0x22: "GetProperty", 0x23: "SetProperty", 0x24: "CloneSprite",
    0x25: "RemoveSprite", 0x26: "Trace", 0x27: "StartDrag", 0x28: "EndDrag", 0x29: "StringLess",
    0x2A: "Throw", 0x2B: "CastOp", 0x2C: "ImplementsOp", 0x30: "RandomNumber",
    0x31: "MBStringLength", 0x32: "CharToAscii", 0x33: "AsciiToChar", 0x34: "GetTime",
    0x35: "MBStringExtract", 0x36: "MBCharToAscii", 0x37: "MBAsciiToChar", 0x3A: "Delete",
    0x3B: "Delete2", 0x3C: "DefineLocal", 0x3D: "CallFunction", 0x3E: "Return", 0x3F: "Modulo",
    0x40: "NewObject", 0x41: "DefineLocal2", 0x42: "InitArray", 0x43: "InitObject",
    0x44: "TypeOf", 0x45: "TargetPath", 0x46: "Enumerate", 0x47: "Add2", 0x48: "Less2",
    0x49: "Equals2", 0x4A: "ToNumber", 0x4B: "ToString", 0x4C: "PushDuplicate",
    0x4D: "StackSwap", 0x4E: "GetMember", 0x4F: "SetMember", 0x50: "Increment",
    0x51: "Decrement", 0x52: "CallMethod", 0x53: "NewMethod", 0x54: "InstanceOf",
    0x55: "Enumerate2", 0x60: "BitAnd", 0x61: "BitOr", 0x62: "BitXor", 0x63: "BitLShift",
    0x64: "BitRShift", 0x65: "BitURShift", 0x66: "StrictEquals", 0x67: "Greater",
    0x68: "StringGreater", 0x69: "Extends", 0x81: "GotoFrame", 0x83: "GetURL",
    0x87: "StoreRegister", 0x88: "ConstantPool", 0x8A: "WaitForFrame", 0x8B: "SetTarget",
    0x8C: "GotoLabel", 0x8D: "WaitForFrame2", 0x8E: "DefineFunction2", 0x8F: "Try",
    0x94: "With", 0x96: "Push", 0x99: "Jump", 0x9A: "GetURL2", 0x9B: "DefineFunction",
    0x9D: "If", 0x9E: "Call", 0x9F: "GotoFrame2",
}


def name(code):
    return NAMES.get(code) or "Unknown(0x%02X)" % code


class Reader:
    """a bounded reader: every read past the end is a DecodeError, not a crash"""

    def __init__(self, data, at=0, end=None):
        self.data = data
        self.at = at
        self.end = len(data) if end is None else end

    def left(self):
        return self.end - self.at

    def take(self, n):
        if n < 0 or self.at + n > self.end:
            raise DecodeError("wanted %d bytes at %d, %d left" % (n, self.at, self.left()))
        b = self.data[self.at:self.at + n]
        self.at += n
        return b

    def u8(self):
        return self.take(1)[0]

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def i16(self):
        return struct.unpack("<h", self.take(2))[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def i32(self):
        return struct.unpack("<i", self.take(4))[0]

    def f32(self):
        return struct.unpack("<f", self.take(4))[0]

    def f64_flash(self):
        # Flash stores a double as two little-endian 32-bit words, the HIGH word first
        bits = struct.unpack("<Q", self.take(8))[0]
        bits = ((bits << 32) | (bits >> 32)) & 0xFFFFFFFFFFFFFFFF
        return struct.unpack("<d", struct.pack("<Q", bits))[0]

    def cstr(self):
        """a NUL-terminated string (Flash's encoding is close enough to UTF-8 for names)"""
        e = self.data.find(b"\0", self.at, self.end)
        if e < 0:
            raise DecodeError("a string with no end at %d" % self.at)
        s = self.data[self.at:e]
        self.at = e + 1
        return s.decode("utf-8", "replace")


@dataclass
class Action:
    code: int
    offset: int          # in the block
    end: int             # just after it (payload included)
    data: bytes = b""    # the payload
    parsed: dict = field(default_factory=dict)

    @property
    def name(self):
        return name(self.code)


def decode_block(data, at=0, end=None, depth=0):
    """-> (actions, errors). Nested code (function bodies, try, with) is decoded
    too: an action's parsed has 'actions' (or 'try'/'catch'/'finally'). A nested
    body lies after the action's declared payload (the length grows with it,
    as in Flash)."""
    actions, errors = [], []
    r = Reader(data, at, end)
    while r.left() > 0:
        start = r.at
        try:
            code = r.u8()
            declared = r.u16() if code >= 0x80 else 0
            # Flash's older, lenient reading (Ruffle does the same): an action that
            # says more than the block holds takes what is there and ends the block
            truncated = 0
            if declared > r.left():
                truncated, declared = declared - r.left(), r.left()
            hdr_end = r.at + declared
            header = Reader(data, r.at, hdr_end)
            a = Action(code=code, offset=start, end=hdr_end, data=data[r.at:hdr_end])
            r.at = hdr_end  # nested code (function bodies...) starts after the declared part
            if truncated:
                a.parsed["truncated"] = truncated
            _parse(a, header, r, depth, errors)
            r.at = a.end
            actions.append(a)
            if code == 0x00:  # End
                break
        except DecodeError as e:
            errors.append((start, str(e)))
            break
    return actions, errors


def _nested(a, data, errors, depth):
    acts, errs = decode_block(data, depth=depth + 1)
    errors.extend(errs)
    return acts


def _whole_pool(data, at, end, n):
    """the n strings of a constant pool that go on after the length its action says (5 Minutes to Kill: 246 bytes said, 324 used;
    Flash reads on), and where they end; None when what follows is no text: loaders of hacked games cut theirs on purpose.
    as3/avm1.c whole_pool is the same"""
    out = []
    for _ in range(n):
        stop = data.find(b"\0", at, end)
        if stop < 0 or any(c < 32 and c not in (9, 10, 13) for c in data[at:stop]):
            return None
        out.append(data[at:stop].decode("utf-8", "replace"))
        at = stop + 1
    return out, at


def _parse(a, h, r, depth, errors):
    """the payload of a in h (the declared part); nested code from r (after it).
    r is left after everything the action takes."""
    try:
        if a.code == 0x96:  # Push
            vals = []
            try:
                while h.left() > 0:
                    kind = h.u8()
                    if kind == 0:
                        vals.append(("str", h.cstr()))
                    elif kind == 1:
                        vals.append(("float", h.f32()))
                    elif kind == 2:
                        vals.append(("null", None))
                    elif kind == 3:
                        vals.append(("undefined", None))
                    elif kind == 4:
                        vals.append(("register", h.u8()))
                    elif kind == 5:
                        vals.append(("bool", h.u8() != 0))
                    elif kind == 6:
                        vals.append(("double", h.f64_flash()))
                    elif kind == 7:
                        vals.append(("int", h.i32()))
                    elif kind == 8:
                        vals.append(("constant", h.u8()))
                    elif kind == 9:
                        vals.append(("constant", h.u16()))
                    else:
                        raise DecodeError("push of kind %d" % kind)
            except DecodeError:
                a.parsed["pushIncomplete"] = True  # the values before it are kept
            a.parsed["values"] = vals
        elif a.code == 0x88:  # ConstantPool
            strings = a.parsed["strings"] = []   # a cut pool keeps the strings before the cut
            n = h.u16()
            try:
                for _ in range(n):
                    strings.append(h.cstr())
            except DecodeError as e:
                whole = _whole_pool(h.data, a.offset + 5, r.end, n)
                if whole is not None:
                    strings[:], a.end = whole
                    a.parsed["trailing"] = 0
                    return
                a.parsed["poolMissing"] = n - len(strings)
                raise DecodeError("%d of %d strings, then %s" % (len(strings), n, e)) from None
            a.parsed["trailing"] = h.left()
        elif a.code == 0x8E:  # DefineFunction2
            a.parsed["name"] = h.cstr()
            n = h.u16()
            a.parsed["registerCount"] = h.u8()
            a.parsed["flags"] = h.u16()
            a.parsed["params"] = [(h.u8(), h.cstr()) for _ in range(n)]
            code_len = h.u16()
            a.parsed["actions"] = _nested(a, r.take(code_len), errors, depth)
            a.end = r.at
        elif a.code == 0x9B:  # DefineFunction
            a.parsed["name"] = h.cstr()
            n = h.u16()
            a.parsed["params"] = [h.cstr() for _ in range(n)]
            code_len = h.u16()
            a.parsed["actions"] = _nested(a, r.take(code_len), errors, depth)
            a.end = r.at
        elif a.code == 0x8F:  # Try
            if h.left() > 0:
                a.parsed["flags"] = h.u8()
                try_size, catch_size, finally_size = h.u16(), h.u16(), h.u16()
                a.parsed["catchVar"] = (h.u8() if a.parsed["flags"] & 4 else h.cstr())
                a.parsed["try"] = _nested(a, r.take(try_size), errors, depth)
                a.parsed["catch"] = _nested(a, r.take(catch_size), errors, depth)
                a.parsed["finally"] = _nested(a, r.take(finally_size), errors, depth)
                a.end = r.at
        elif a.code == 0x94:  # With
            code_len = h.u16()
            a.parsed["actions"] = _nested(a, r.take(code_len), errors, depth)
            a.end = r.at
        elif a.code == 0x99 or a.code == 0x9D:  # Jump / If
            if h.left() >= 2:
                a.parsed["offset"] = h.i16()
            else:
                a.parsed["truncated"] = 2 - h.left()
        elif a.code == 0x81:  # GotoFrame
            a.parsed["frame"] = h.u16()
        elif a.code == 0x9F:  # GotoFrame2
            flags = h.u8()
            a.parsed["setPlaying"] = (flags & 1) != 0
            a.parsed["frame"] = h.u16() if flags & 2 else None
        elif a.code == 0x8A:  # WaitForFrame
            a.parsed["frame"] = h.u16()
            a.parsed["skip"] = h.u8()
        elif a.code == 0x8D:  # WaitForFrame2
            a.parsed["skip"] = h.u8()
        elif a.code == 0x87:  # StoreRegister
            a.parsed["register"] = h.u8()
        elif a.code == 0x83:  # GetURL
            a.parsed["url"] = h.cstr()
            a.parsed["target"] = h.cstr()
        elif a.code == 0x8B:  # SetTarget
            a.parsed["target"] = h.cstr()
        elif a.code == 0x8C:  # GotoLabel
            a.parsed["label"] = h.cstr()
        elif a.code == 0x9A:  # GetURL2
            a.parsed["flags"] = h.u8()
        else:
            return
        if h.left() > 0:
            a.parsed["trailing"] = h.left()
    except DecodeError as e:
        errors.append((a.offset, "%s: %s" % (a.name, e)))


def walk(actions):
    """every action, nested ones too (a generator)."""
    for a in actions:
        yield a
        for key in ("actions", "try", "catch", "finally"):
            sub = a.parsed.get(key)
            if isinstance(sub, list):
                yield from walk(sub)
