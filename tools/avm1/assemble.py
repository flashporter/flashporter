"""A small AVM1 assembler for the tests (audit/plans/AS2_PLAN.md F2):

    import assemble
    code = assemble.push(1, 2) + assemble.op("add") + assemble.push("3") + assemble.op("trace")
    assemble.write("test.swf", code)      # a minimal SWF with one DoAction
    assemble.check()                      # --check: assemble, decode again, compare

The values of a Push are Python ones: int -> Int, float -> Float, str -> Str,
bool -> Bool, None -> Null, assemble.UNDEF -> Undefined, ("const", n) -> the
constant pool entry n.
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from bytecode import decode_block  # noqa: E402

UNDEF = object()

# the opcodes by name (the ones a test writes; anything else with op_with)
OPS = {
    "add": 0x0A, "subtract": 0x0B, "multiply": 0x0C, "divide": 0x0D, "equals": 0x0E,
    "less": 0x0F, "and": 0x10, "or": 0x11, "not": 0x12, "stringEquals": 0x13,
    "pop": 0x17, "getVariable": 0x1C, "setVariable": 0x1D, "trace": 0x26,
    "throw": 0x2A, "defineLocal": 0x3C, "return": 0x3E, "modulo": 0x3F,
    "add2": 0x47, "less2": 0x48, "equals2": 0x49, "toNumber": 0x4A, "toString": 0x4B,
    "getMember": 0x4E, "setMember": 0x4F, "increment": 0x50, "decrement": 0x51,
    "getProperty": 0x22, "setProperty": 0x23,
    "callMethod": 0x52, "callFunction": 0x3D, "strictEquals": 0x66, "stop": 0x07, "play": 0x06,
    "end": 0x00, "stopSounds": 0x09, "initArray": 0x42, "initObject": 0x43,
    "typeof": 0x44, "enumerate2": 0x55, "pushDuplicate": 0x4C, "stackSwap": 0x4D,
    "newObject": 0x40, "throw": 0x2A, "bitAnd": 0x60, "bitOr": 0x61, "bitXor": 0x62,
    "bitLShift": 0x63, "bitRShift": 0x64, "bitURShift": 0x65, "stringAdd": 0x21,
    "stringLength": 0x14, "stringExtract": 0x15, "stringLess": 0x29, "greater": 0x67,
}


def op(name):
    """a record without payload, by name"""
    return bytes([OPS[name]])


def op_with(code, payload=b""):
    """a record with a payload: code, u16 length, bytes"""
    return bytes([code]) + struct.pack("<H", len(payload)) + payload


def push(*values):
    """ActionPush of these values"""
    body = b""
    for v in values:
        if v is UNDEF:
            body += b"\x03"
        elif v is None:
            body += b"\x02"
        elif isinstance(v, bool):
            body += b"\x05" + bytes([1 if v else 0])
        elif isinstance(v, int):
            body += b"\x07" + struct.pack("<i", v)
        elif isinstance(v, float):
            body += b"\x01" + struct.pack("<f", v)
        elif isinstance(v, str):
            body += b"\x00" + v.encode("utf-8") + b"\0"
        elif isinstance(v, tuple) and v[0] == "const":
            body += (b"\x08" + bytes([v[1]])) if v[1] < 256 else (b"\x09" + struct.pack("<H", v[1]))
        else:
            raise ValueError("no push for %r" % (v,))
    return op_with(0x96, body)


def constant_pool(*strings):
    """ActionConstantPool"""
    body = struct.pack("<H", len(strings)) + b"".join(s.encode("utf-8") + b"\0" for s in strings)
    return op_with(0x88, body)


def jump(offset):
    return op_with(0x99, struct.pack("<h", offset))


def if_(offset):
    return op_with(0x9D, struct.pack("<h", offset))


def store_register(n):
    return op_with(0x87, bytes([n]))


def push_register(n):
    """Push of one register's value"""
    return op_with(0x96, b"\x04" + bytes([n]))


def define_function(name, params, body):
    """DefineFunction: the body is raw AVM1 code"""
    head = name.encode("utf-8") + b"\0" + struct.pack("<H", len(params))
    head += b"".join(p.encode("utf-8") + b"\0" for p in params)
    head += struct.pack("<H", len(body))
    return op_with(0x9B, head) + body


def define_function2(name, params, body, registers=0, flags=0):
    """DefineFunction2: params is [(name, register)], a register 0 = a local variable"""
    head = name.encode("utf-8") + b"\0" + struct.pack("<H", len(params))
    head += bytes([registers]) + struct.pack("<H", flags)
    head += b"".join(bytes([reg]) + n.encode("utf-8") + b"\0" for n, reg in params)
    head += struct.pack("<H", len(body))
    return op_with(0x8E, head) + body


def swf(actions):
    """a minimal SWF (FWS, version 8) with one DoAction of these actions"""
    code = actions + (b"" if actions.endswith(b"\0") else b"\0")  # the final End
    if len(code) < 63:
        do_action = struct.pack("<H", (12 << 6) | len(code)) + code
    else:
        do_action = struct.pack("<H", (12 << 6) | 63) + struct.pack("<I", len(code)) + code
    show = struct.pack("<H", 1 << 6)
    end = struct.pack("<H", 0)
    tags = do_action + show + end
    rect = b"\0"  # nbits 0: all four sides 0
    frame = rect + struct.pack("<H", 24 << 8) + struct.pack("<H", 1)
    body = frame + tags
    total = 8 + len(body)
    return b"FWS" + bytes([8]) + struct.pack("<I", total) + body


def write(path, actions):
    Path(path).write_bytes(swf(actions))


def check():
    """assemble a sample, decode it again, compare (--check)"""
    code = constant_pool("foo") + push(1, 2.5, "x", True, None, UNDEF) + op("add2")
    code += define_function("f", ["a"], push("a") + op("return"))
    actions, errors = decode_block(code)
    assert not errors, errors
    names = [a.name for a in actions]
    assert names == ["ConstantPool", "Push", "Add2", "DefineFunction"], names
    assert actions[0].parsed["strings"] == ["foo"]
    vals = [k for k, _ in actions[1].parsed["values"]]
    assert vals == ["int", "float", "str", "bool", "null", "undefined"], vals
    fn = actions[3].parsed
    assert fn["name"] == "f" and fn["params"] == ["a"] and [a.name for a in fn["actions"]] == ["Push", "Return"], fn
    # the SWF around it reads back as one DoAction block
    import swf
    tmp = Path(__file__).resolve().parent / "build"
    tmp.mkdir(exist_ok=True)
    write(tmp / "assemble_check.swf", code)
    m = swf.read(tmp / "assemble_check.swf")
    assert len(m.action_blocks) == 1, len(m.action_blocks)
    again, errors = m.decode()
    assert not errors, errors
    print("assemble: ok (%d actions, %d blocks)" % (sum(len(v) for v in again.values()), len(again)))
    return 0


def main():
    if sys.argv[1:] == ["--check"]:
        return check()
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
