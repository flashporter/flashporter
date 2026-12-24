"""AVM2 (ActionScript 3 bytecode) opcodes: names, operand shapes and a method
body disassembler.

    from avm2_ops import disassemble
    instructions, errors = disassemble(body_code)
    for ins in instructions:
        ins.offset, ins.name, ins.operands

The operand kinds are "u8" and "u30" (plain numbers), "branch" (a signed
24-bit offset from the opcode), "switch" (default offset + case offsets) and
the index kinds the caller can resolve against an ABC file: "multiname",
"string", "int", "uint", "double", "namespace", "method", "class",
"exception". The table follows the AVM2 instruction set (Ruffle's
swf/src/avm2/opcode.rs and read.rs; the AVM2 overview, appendix A). callmethod's
first number is a disp_id of the receiver's class, not a method's index.

An opcode not in the table (or an operand cut off by the end of the code)
ends the disassembly of that method with an entry in `errors`: the raw bytes
are kept on the instruction, so nothing is silently misread.
"""
from dataclasses import dataclass, field

# opcode -> (mnemonic, operand kinds)
OPCODES = {
    0x01: ("bkpt", ()),
    0x02: ("nop", ()),
    0x03: ("throw", ()),
    0x04: ("getsuper", ("multiname",)),
    0x05: ("setsuper", ("multiname",)),
    0x06: ("dxns", ("string",)),
    0x07: ("dxnslate", ()),
    0x08: ("kill", ("u30",)),
    0x09: ("label", ()),
    0x0C: ("ifnlt", ("branch",)),
    0x0D: ("ifnle", ("branch",)),
    0x0E: ("ifngt", ("branch",)),
    0x0F: ("ifnge", ("branch",)),
    0x10: ("jump", ("branch",)),
    0x11: ("iftrue", ("branch",)),
    0x12: ("iffalse", ("branch",)),
    0x13: ("ifeq", ("branch",)),
    0x14: ("ifne", ("branch",)),
    0x15: ("iflt", ("branch",)),
    0x16: ("ifle", ("branch",)),
    0x17: ("ifgt", ("branch",)),
    0x18: ("ifge", ("branch",)),
    0x19: ("ifstricteq", ("branch",)),
    0x1A: ("ifstrictne", ("branch",)),
    0x1B: ("lookupswitch", ("switch",)),
    0x1C: ("pushwith", ()),
    0x1D: ("popscope", ()),
    0x1E: ("nextname", ()),
    0x1F: ("hasnext", ()),
    0x20: ("pushnull", ()),
    0x21: ("pushundefined", ()),
    0x23: ("nextvalue", ()),
    0x24: ("pushbyte", ("u8",)),
    0x25: ("pushshort", ("u30",)),
    0x26: ("pushtrue", ()),
    0x27: ("pushfalse", ()),
    0x28: ("pushnan", ()),
    0x29: ("pop", ()),
    0x2A: ("dup", ()),
    0x2B: ("swap", ()),
    0x2C: ("pushstring", ("string",)),
    0x2D: ("pushint", ("int",)),
    0x2E: ("pushuint", ("uint",)),
    0x2F: ("pushdouble", ("double",)),
    0x30: ("pushscope", ()),
    0x31: ("pushnamespace", ("namespace",)),
    0x32: ("hasnext2", ("u30", "u30")),
    0x35: ("li8", ()),
    0x36: ("li16", ()),
    0x37: ("li32", ()),
    0x38: ("lf32", ()),
    0x39: ("lf64", ()),
    0x3A: ("si8", ()),
    0x3B: ("si16", ()),
    0x3C: ("si32", ()),
    0x3D: ("sf32", ()),
    0x3E: ("sf64", ()),
    0x40: ("newfunction", ("method",)),
    0x41: ("call", ("u30",)),
    0x42: ("construct", ("u30",)),
    0x43: ("callmethod", ("u30", "u30")),
    0x44: ("callstatic", ("method", "u30")),
    0x45: ("callsuper", ("multiname", "u30")),
    0x46: ("callproperty", ("multiname", "u30")),
    0x47: ("returnvoid", ()),
    0x48: ("returnvalue", ()),
    0x49: ("constructsuper", ("u30",)),
    0x4A: ("constructprop", ("multiname", "u30")),
    0x4C: ("callproplex", ("multiname", "u30")),
    0x4E: ("callsupervoid", ("multiname", "u30")),
    0x4F: ("callpropvoid", ("multiname", "u30")),
    0x50: ("sxi1", ()),
    0x51: ("sxi8", ()),
    0x52: ("sxi16", ()),
    0x53: ("applytype", ("u30",)),
    0x55: ("newobject", ("u30",)),
    0x56: ("newarray", ("u30",)),
    0x57: ("newactivation", ()),
    0x58: ("newclass", ("class",)),
    0x59: ("getdescendants", ("multiname",)),
    0x5A: ("newcatch", ("exception",)),
    0x5D: ("findpropstrict", ("multiname",)),
    0x5E: ("findproperty", ("multiname",)),
    0x5F: ("finddef", ("multiname",)),
    0x60: ("getlex", ("multiname",)),
    0x61: ("setproperty", ("multiname",)),
    0x62: ("getlocal", ("u30",)),
    0x63: ("setlocal", ("u30",)),
    0x64: ("getglobalscope", ()),
    0x65: ("getscopeobject", ("u8",)),
    0x66: ("getproperty", ("multiname",)),
    0x67: ("getouterscope", ("u30",)),
    0x68: ("initproperty", ("multiname",)),
    0x6A: ("deleteproperty", ("multiname",)),
    0x6C: ("getslot", ("u30",)),
    0x6D: ("setslot", ("u30",)),
    0x6E: ("getglobalslot", ("u30",)),
    0x6F: ("setglobalslot", ("u30",)),
    0x70: ("converts", ()),
    0x71: ("escxelem", ()),
    0x72: ("escxattr", ()),
    0x73: ("converti", ()),
    0x74: ("convertu", ()),
    0x75: ("convertd", ()),
    0x76: ("convertb", ()),
    0x77: ("converto", ()),
    0x78: ("checkfilter", ()),
    0x80: ("coerce", ("multiname",)),
    0x81: ("coerce_b", ()),
    0x82: ("coerce_a", ()),
    0x83: ("coerce_i", ()),
    0x84: ("coerce_d", ()),
    0x85: ("coerce_s", ()),
    0x86: ("astype", ("multiname",)),
    0x87: ("astypelate", ()),
    0x88: ("coerce_u", ()),
    0x89: ("coerce_o", ()),
    0x90: ("negate", ()),
    0x91: ("increment", ()),
    0x92: ("inclocal", ("u30",)),
    0x93: ("decrement", ()),
    0x94: ("declocal", ("u30",)),
    0x95: ("typeof", ()),
    0x96: ("not", ()),
    0x97: ("bitnot", ()),
    0xA0: ("add", ()),
    0xA1: ("subtract", ()),
    0xA2: ("multiply", ()),
    0xA3: ("divide", ()),
    0xA4: ("modulo", ()),
    0xA5: ("lshift", ()),
    0xA6: ("rshift", ()),
    0xA7: ("urshift", ()),
    0xA8: ("bitand", ()),
    0xA9: ("bitor", ()),
    0xAA: ("bitxor", ()),
    0xAB: ("equals", ()),
    0xAC: ("strictequals", ()),
    0xAD: ("lessthan", ()),
    0xAE: ("lessequals", ()),
    0xAF: ("greaterthan", ()),
    0xB0: ("greaterequals", ()),
    0xB1: ("instanceof", ()),
    0xB2: ("istype", ("multiname",)),
    0xB3: ("istypelate", ()),
    0xB4: ("in", ()),
    0xC0: ("increment_i", ()),
    0xC1: ("decrement_i", ()),
    0xC2: ("inclocal_i", ("u30",)),
    0xC3: ("declocal_i", ("u30",)),
    0xC4: ("negate_i", ()),
    0xC5: ("add_i", ()),
    0xC6: ("subtract_i", ()),
    0xC7: ("multiply_i", ()),
    0xD0: ("getlocal_0", ()),
    0xD1: ("getlocal_1", ()),
    0xD2: ("getlocal_2", ()),
    0xD3: ("getlocal_3", ()),
    0xD4: ("setlocal_0", ()),
    0xD5: ("setlocal_1", ()),
    0xD6: ("setlocal_2", ()),
    0xD7: ("setlocal_3", ()),
    0xEF: ("debug", ("u8", "string", "u8", "u30")),
    0xF0: ("debugline", ("u30",)),
    0xF1: ("debugfile", ("string",)),
    0xF2: ("bkptline", ("u30",)),
    0xF3: ("timestamp", ()),
}


@dataclass
class Instruction:
    offset: int
    opcode: int
    name: str = None            # None: unknown opcode
    operands: list = field(default_factory=list)   # [(kind, value)]
    raw: bytes = b""

    @property
    def size(self):
        return len(self.raw)


def read_u30(code, p):
    v = 0
    for i in range(5):
        if p >= len(code):
            raise IndexError("u30 cut off")
        b = code[p]
        p += 1
        v |= (b & 0x7F) << (7 * i)
        if not b & 0x80:
            break
    return v & 0xFFFFFFFF, p


def read_s24(code, p):
    if p + 3 > len(code):
        raise IndexError("s24 cut off")
    return int.from_bytes(code[p:p + 3], "little", signed=True), p + 3


def disassemble(code):
    """a method body's code -> (instructions, errors); stops cleanly at a bad one"""
    instructions, errors = [], []
    p = 0
    while p < len(code):
        start = p
        opcode = code[p]
        p += 1
        entry = OPCODES.get(opcode)
        if entry is None:
            instructions.append(Instruction(start, opcode, None, [], code[start:start + 16]))
            errors.append((start, "unknown opcode 0x%02X: stopped, %d bytes left" %
                           (opcode, len(code) - start - 1)))
            break
        name, kinds = entry
        operands = []
        try:
            for kind in kinds:
                if kind == "switch":
                    default, p = read_s24(code, p)
                    count, p = read_u30(code, p)
                    if count > (len(code) - p) // 3:
                        raise IndexError("switch case count %d does not fit" % count)
                    targets = []
                    for _ in range(count + 1):
                        t, p = read_s24(code, p)
                        targets.append(t)
                    operands.append(("switch", (default, targets)))
                elif kind == "branch":
                    v, p = read_s24(code, p)
                    operands.append(("branch", v))
                elif kind == "u8":
                    if p >= len(code):
                        raise IndexError("u8 cut off")
                    operands.append(("u8", code[p]))
                    p += 1
                else:   # every other kind is a u30 operand
                    at = p
                    v, p = read_u30(code, p)
                    operands.append((kind, v))
                    if p - at == 5 and code[p - 1] & 0xFC and name != "pushshort":
                        # the fifth byte only has room for bits 28 and 29;
                        # kept as read, the decoding goes on. pushshort is
                        # read as a signed 16-bit number, and a negative one
                        # is written as all 32 bits (-200: B8 FE FF FF 0F)
                        errors.append((start, "%s: u30 operand at %d is over 30 bits" % (name, at)))
        except IndexError:
            instructions.append(Instruction(start, opcode, name, operands, code[start:p]))
            errors.append((start, "%s: operand cut off after %d bytes" % (name, p - start)))
            break
        instructions.append(Instruction(start, opcode, name, operands, code[start:p]))
    return instructions, errors
