"""Build a real AVM1 movie for @avm1_places, through the production packer."""
import struct
import subprocess
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(TOOLS / "avm1"))
sys.path.insert(0, str(TOOLS / "swfdraw"))
import assemble as a
import test_draw as fx


def write(folder):
    load = a.push("start", "this") + a.op("getVariable") + a.push("_x") + a.op("getMember") + a.op("setVariable")
    tick = a.push("ticks", "ticks") + a.op("getVariable") + a.op("increment") + a.op("setVariable")
    load += a.push("ticks", 0) + a.op("setVariable")
    for prop in ("getBytesLoaded", "getBytesTotal"):
        load += a.push(prop + "Result", 0, "this") + a.op("getVariable") + a.push(prop) + a.op("callMethod") + a.op("setVariable")
    events = struct.pack("<HI", 0, 3)
    for flags, code in [(1, load), (2, tick)]:
        events += struct.pack("<II", flags, len(code) + 1) + code + b"\0"
    place = fx.tag(26, struct.pack("<BHH", 0xAE, 1, 7) + fx.matrix(tx=200) + fx.cxform((256, 256, 256, 0)) + b"child\0" + events + bytes(4))
    move = fx.place2(None, 1, fx.matrix(0, 1, -1, 0, tx=400), move=True)
    stop = fx.tag(12, a.op("stop") + a.op("end"))
    # Whole-body AOT fixture: DefineFunction2 loop, ConstantPool closure, Bit/Modulo, InitObject/NewObject, SetTarget
    loop_step = (
        a.push_register(1) + a.push_register(2) + a.op("add2") + a.store_register(1) + a.op("pop")
        + a.push_register(2) + a.op("decrement") + a.store_register(2) + a.op("pop")
    )
    cond = a.push_register(2) + a.push(0) + a.op("greater") + a.op("not")
    jmp_back = a.jump(-(len(cond) + 5 + len(loop_step) + 5))
    sum_body = (
        a.push(0) + a.store_register(1) + a.op("pop")
        + cond + a.if_(len(loop_step) + len(jmp_back))
        + loop_step + jmp_back
        + a.push_register(1) + a.op("return")
    )
    closure_inner = a.push(("const", 0)) + a.op("getVariable") + a.push(("const", 1)) + a.op("getMember") + a.op("return")
    ctor_body = a.push("this") + a.op("getVariable") + a.push("v") + a.push(42) + a.op("setMember")
    aot_code = (
        a.constant_pool("aotObj", "k")
        + a.define_function2("sumTo", [("n", 2)], sum_body, registers=3, flags=0x08)
        + a.push("aotSum", 5, 1, "sumTo") + a.op("callFunction") + a.op("setVariable")
        + a.push("aotObj", "k", 77, 1) + a.op("initObject") + a.op("setVariable")
        + a.define_function("getK", [], closure_inner)
        + a.push("aotClosure", 0, "getK") + a.op("callFunction") + a.op("setVariable")
        + a.push("aotBits", 5, 3) + a.op("bitOr") + a.push(1) + a.op("bitLShift") + a.push(5) + a.op("modulo") + a.op("setVariable")
        + a.define_function("Box", [], ctor_body)
        + a.push("aotBox", 0, "Box") + a.op("newObject") + a.op("setVariable")
        + a.push("aotInst", "aotBox") + a.op("getVariable") + a.push("Box") + a.op("getVariable") + a.op("op" if False else "strictEquals")
        + a.op("pop")
        + a.push("aotInst", "aotBox") + a.op("getVariable") + a.push("Box") + a.op("getVariable") + bytes([0x54]) + a.op("setVariable")
        + a.push("aotType", "aotBox") + a.op("getVariable") + a.op("typeof") + a.op("setVariable")
        # Whole-body AOT With: with (o) { k = 9 } changes o.k (body is a compiled body called in the with scope)
        + a.push("o", "k", 5, 1) + a.op("initObject") + a.op("setVariable")
        + a.push("o") + a.op("getVariable")
        + b"\x94\x02\x00" + struct.pack("<H", len(a.push("k", 9) + a.op("setVariable"))) + a.push("k", 9) + a.op("setVariable")
        + a.push("aotWith", "o") + a.op("getVariable") + a.push("k") + a.op("getMember") + a.op("setVariable")
        # substring counts from 1 (0 is 1 too); two texts are compared as texts ("10" > "9" is false)
        + a.push("aotCut", "http://a.net/x", 1, 12) + a.op("stringExtract") + a.op("setVariable")
        + a.push("aotCutRest", "abcdef", 0, -1) + a.op("stringExtract") + a.push("abcdef", 3, 2) + a.op("stringExtract") + a.op("stringAdd")
        + a.op("setVariable")
        + a.push("aotTexts", "10", "9") + a.op("greater") + a.op("setVariable")
        + a.op("end")
    )
    aot_tag = fx.tag(12, aot_code)
    stack_tag = fx.tag(12, no_fixed_depth()) + fx.tag(12, rare_actions()) + fx.tag(12, try_actions())
    mark = fx.tag(12, a.push("ok", 4) + a.op("pushDuplicate") + a.op("add") + a.op("setVariable") + a.op("end"))
    data = fx.swf([fx.sprite(7, [stop, mark, fx.show_frame()]), place, aot_tag, stack_tag, fx.show_frame(),
                   move, stop, fx.show_frame(), fx.tag(28, struct.pack("<H", 1)), fx.show_frame(),
                   place, fx.show_frame(), move, fx.show_frame(), fx.show_frame()])
    path = folder / "actions.swf"
    # fx.swf writes a one-frame header. The root in this test has six ShowFrames.
    frame_count = 8 + len(fx.rect(0, 11000, 0, 8000)) + 2
    path.write_bytes(data[:frame_count] + struct.pack("<H", 6) + data[frame_count + 2:])
    subprocess.run([sys.executable, str(TOOLS / "avm1/avm1c.py"), str(path), "--native", "--out", str(folder / "actions.inc")],
                   check=True)
    write_loaded(folder)


def each_name(register, name_in, body, after=b""):
    """for (name_in in register) body, as Flash's compiler writes it: the names on the stack, a null under them"""
    head = a.store_register(name_in) + a.push(None) + a.op("equals2")
    loop = head + a.if_(len(body) + 5) + body
    return a.push_register(register) + a.op("enumerate2") + loop + a.jump(-(len(loop) + 5)) + after


def no_fixed_depth():
    """Bodies whose stack has no fixed depth where blocks meet (emit_avm1_body.py _emit_mixed_block): for..in, one in another, one
    that is left in the middle, a call with a worked out number of arguments, operands that lie under a branch"""
    def call(name, count=1):
        return a.push(count, name) + a.op("callFunction")

    def keep(register):
        return a.store_register(register) + a.op("pop")

    item = a.push_register(1) + a.push_register(3) + a.op("getMember")
    digits = (a.push(0) + keep(2)
              + each_name(1, 3, a.push_register(2) + a.push(10) + a.op("multiply") + item + call("sumTo") + a.op("add2") + keep(2))
              + a.push_register(2) + a.op("return"))
    inner = each_name(1, 4, a.push_register(2) + item + a.push_register(1) + a.push_register(4) + a.op("getMember") + a.op("multiply")
                      + a.op("add2") + keep(2))
    pairs = a.push(0) + keep(2) + each_name(1, 3, inner) + a.push_register(2) + a.op("return")
    drain = a.push(None) + a.op("equals2") + a.op("not")
    drain += a.if_(-(len(drain) + 5))
    found = a.push_register(3) + keep(2) + drain
    leave = a.push_register(2) + a.op("return")
    test = item + a.push(2) + a.op("equals2") + a.op("not")
    first = a.push("none") + keep(2) + each_name(1, 3, test + a.if_(len(found) + len(leave)) + found + leave, leave)
    bag = a.push("bag") + a.op("getVariable")
    more = a.push(4) + a.op("add2")
    return (a.push("bag", "a", 1, "b", 2, "c", 3, 3) + a.op("initObject") + a.op("setVariable") + a.push("one", 1) + a.op("setVariable")
            + a.define_function2("digitsIn", [("o", 1)], digits, registers=5) + a.define_function2("pairsIn", [("o", 1)], pairs, registers=5)
            + a.define_function2("twoIn", [("o", 1)], first, registers=5)
            + a.push("aotIn") + bag + call("digitsIn") + a.op("setVariable")
            + a.push("aotPairs") + bag + call("pairsIn") + a.op("setVariable")
            + a.push("aotBreak") + bag + call("twoIn") + a.op("setVariable")
            + a.push("aotCounted", 4, "one") + a.op("getVariable") + a.push("sumTo") + a.op("callFunction") + a.op("setVariable")
            + a.push("aotUnder", 3, False) + a.if_(len(more)) + more + a.op("setVariable")
            + a.push(9, "aotSwapped", True) + a.if_(0) + a.op("stackSwap") + a.op("setVariable")
            + a.push("aotTwice", 5, True) + a.if_(0) + a.op("pushDuplicate") + a.op("multiply") + a.op("setVariable")
            + a.op("end"))


def rare_actions():
    """Actions that Super Mario 63, which the compiler was written for, does not use: one of them in a body, and the whole body was
    interpreted (26 of You Only Live Once's, 62 of Death in Sakkara's; 2027-01-01)"""
    def raw(code):
        return bytes([code])

    def variable(name):
        return a.push(name) + a.op("getVariable")

    names = (a.push(0) + a.store_register(2) + a.op("pop") + a.push("bag") + raw(0x46))
    body = a.push_register(2) + a.op("increment") + a.store_register(2) + a.op("pop")
    loop = a.push(None) + a.op("equals2") + a.if_(len(body) + 5)
    names += loop + body + a.jump(-(len(loop) + len(body) + 5)) + a.push_register(2) + a.op("return")
    return (a.push("few", "a", 1, 1) + a.op("initObject") + a.op("setVariable")
            + a.push("aotDeleted") + variable("few") + a.push("a") + raw(0x3A) + a.op("setVariable")
            + a.push("aotGone") + variable("few") + a.push("a") + a.op("getMember") + a.op("typeof") + a.op("setVariable")
            + a.push("aotAgain") + variable("few") + a.push("a") + raw(0x3A) + a.op("setVariable")
            + a.push("aotInt", -7.75) + raw(0x18) + a.op("setVariable")
            + a.push("aotCodes", "A") + raw(0x32) + a.push("\u20ac") + raw(0x36) + a.op("add2") + a.push("") + raw(0x32) + a.op("add2") + a.op("setVariable")
            + a.push("aotLetters", "h\u00e9llo", 2, 3) + raw(0x35) + a.push("h\u00e9") + raw(0x31) + a.op("add2") + a.push(960) + raw(0x37) + a.op("add2")
            + a.op("setVariable")
            + a.push("aotPath") + variable("this") + raw(0x45) + a.op("setVariable") + a.push("aotNoPath", 5) + raw(0x45) + a.op("typeof") + a.op("setVariable")
            + a.define_function2("namesOfBag", [], names, registers=5) + a.push("aotNames", 0, "namesOfBag") + a.op("callFunction") + a.op("setVariable")
            + a.define_function("Base", [], b"") + a.define_function("Sub", [], b"") + variable("Sub") + variable("Base") + raw(0x69)
            + variable("Base") + a.push("prototype") + a.op("getMember") + a.push("k", 5) + a.op("setMember")
            + a.push("kin", 0, "Sub") + a.op("newObject") + a.op("setVariable") + a.push("aotKin") + variable("kin") + a.push("k") + a.op("getMember") + a.op("setVariable")
            + a.push("aotCast") + variable("Base") + variable("kin") + raw(0x2B) + a.push("k") + a.op("getMember") + a.op("setVariable")
            + a.push("aotNoCast") + variable("Base") + variable("few") + raw(0x2B) + a.push(None) + a.op("strictEquals") + a.op("setVariable")
            + a.op("stopSounds") + raw(0x08) + b"\x8a\x03\x00\x01\x00\x01" + a.push(1) + b"\x8d\x01\x00\x01" + raw(0x28)
            + a.push("aotEnd", 1) + a.op("setVariable") + a.op("end"))


def link(items):
    """code with places: bytes as they are, ("at", name) a place, ("jump"/"if", name) a branch to it, ("try", variable or register,
    body, catch or None, finally or None) with such lists in it"""
    def flat(items):
        for it in items:
            if isinstance(it, bytes) or it[0] in ("at", "jump", "if"):
                yield it
                continue
            _, var, *parts = it
            parts = [None if p is None else list(flat(p)) for p in parts]
            sizes = [sum(size(x) for x in p or ()) for p in parts]
            flags = (1 if parts[1] is not None else 0) | (2 if parts[2] is not None else 0) | (4 if isinstance(var, int) else 0)
            name = bytes([var]) if isinstance(var, int) else var.encode() + b"\0"
            yield a.op_with(0x8F, struct.pack("<BHHH", flags, *sizes) + name)
            for p in parts:
                yield from p or ()

    def size(it):
        return len(it) if isinstance(it, bytes) else 0 if it[0] == "at" else 5

    items, places, at = list(flat(items)), {}, 0
    for it in items:
        if not isinstance(it, bytes) and it[0] == "at":
            places[it[1]] = at
        at += size(it)
    out = b""
    for it in items:
        if isinstance(it, bytes):
            out += it
        elif it[0] != "at":
            out += (a.jump if it[0] == "jump" else a.if_)(places[it[1]] - len(out) - 5)
    return out


def try_actions():
    """try: what is thrown here and deeper, into a variable and a register, a return, an error of the catch block, break and continue
    out of it, in a for..in, one in another; and with, whose body ran twice in the interpreter (2027-01-01)"""
    def get(name):
        return a.push(name) + a.op("getVariable")

    def put(name, value):
        return a.push(name) + value + a.op("setVariable")

    def add(name, value):
        return put(name, get(name) + value + a.op("add2"))

    def throw(text):
        return a.push(text) + a.op("throw")

    def call(name):
        return a.push(0, name) + a.op("callFunction")

    def is_(name, n):
        return get(name) + a.push(n) + a.op("equals2")

    returns = link([("try", "e", [a.push(5) + a.op("return")], [b""], [add("tryNotes", a.push("r"))]), a.push(6) + a.op("return")])
    in_register = link([("try", 1, [call("thrower")], [a.push_register(1) + a.push("!") + a.op("add2") + a.op("return")], None), a.push(0) + a.op("return")])
    drain = a.push(None) + a.op("equals2")
    return link([
        put("tryNotes", a.push("")), put("tryA", a.push("")),
        ("try", "e", [throw("a"), put("tryA", a.push("never"))], [add("tryA", get("e"))], [add("tryA", a.push("f"))]),
        a.define_function("thrower", [], throw("deep")), a.define_function("returns", [], returns),
        a.define_function2("inRegister", [], in_register, registers=3),
        put("tryReturn", call("returns")), put("tryDeep", call("inRegister")),
        # the error of a catch block goes through its finally to the try around it
        put("tryOut", a.push("")),
        ("try", "x", [("try", "e", [throw("1")], [throw("2")], [add("tryOut", a.push("f"))]), add("tryOut", a.push("never"))], [add("tryOut", get("x"))], None),
        # without a catch block
        ("try", "x", [("try", "e", [call("thrower")], None, [add("tryOut", a.push("g"))])], [add("tryOut", get("x"))], None),
        put("i", a.push(0)), put("trySum", a.push(0)), put("tryTimes", a.push(0)),
        ("at", "loop"), is_("i", 9), ("if", "done"), add("i", a.push(1)),
        ("try", "e", [is_("i", 2), ("if", "loop"), is_("i", 4), ("if", "done"), add("trySum", get("i"))], [b""], [add("tryTimes", a.push(1))]),
        add("trySum", a.push(100)), ("jump", "loop"), ("at", "done"),
        # the same, two try deep
        put("i", a.push(0)), put("tryDeepSum", a.push(0)),
        ("at", "loop2"), is_("i", 9), ("if", "done2"), add("i", a.push(1)),
        ("try", "e", [("try", "e", [is_("i", 2), ("if", "loop2"), is_("i", 4), ("if", "done2")], [b""], None), add("tryDeepSum", get("i"))], [b""], None),
        ("jump", "loop2"), ("at", "done2"),
        put("tryBag", a.push(0)), get("bag"), a.op("enumerate2"),
        ("at", "names"), a.store_register(0), drain, ("if", "end"),
        ("try", "e", [add("tryBag", a.push(1)), call("thrower")], [add("tryBag", a.push(10))], None),
        ("jump", "names"), ("at", "end"),
        put("held", a.push("m", 1, 1) + a.op("initObject")), get("held"),
        b"\x94\x02\x00" + struct.pack("<H", len(add("m", a.push(1)))) + add("m", a.push(1)),
        put("withOnce", get("held") + a.push("m") + a.op("getMember")), put("withNone", get("m") + a.op("typeof")),
        put("tryEnd", a.push(1)), a.op("end")])


def write_loaded(folder):
    """a SWF that a game loads (check_avm1_loads), through avm1c.py --load as tools/port.py does it. _global.log gets a letter from
    each of its scripts: i its DoInitAction, 1 and 2 its frames, k its sprite 7 (which holds the shape 3; the game's 7 is another
    one). Frame 1 also attaches "part", sprite 7 by its name in this SWF, and sets own = 5"""
    def log(letter):
        at = a.push("_global") + a.op("getVariable") + a.push("log")
        return at + at + a.op("getMember") + a.push(letter) + a.op("add2") + a.op("setMember")

    def script(*parts):
        return fx.tag(12, b"".join(parts) + a.op("end"))

    # attachMovie("part", "att", 5): the arguments are pushed last first
    attach = a.push(5, "att", "part", 3, "this") + a.op("getVariable") + a.push("attachMovie") + a.op("callMethod") + a.op("pop")
    exports = fx.tag(56, struct.pack("<HH", 1, 7) + b"part\0")
    data = fx.swf([fx.shape_tag(32, 3, (0, 0, 400, 400)),
                   fx.sprite(7, [fx.place2(3, 1, fx.matrix()), script(log("k")), fx.show_frame()]), exports,
                   fx.tag(59, struct.pack("<H", 7) + log("i") + a.op("end")), fx.place2(7, 1, fx.matrix(tx=200)),
                   script(log("1"), attach, a.push("own", 5) + a.op("setVariable")), fx.show_frame(),
                   script(log("2"), a.op("stop")), fx.show_frame()])
    path = folder / "loaded.swf"
    path.write_bytes(data)
    gen = folder / "game" / "gen"
    subprocess.run([sys.executable, str(TOOLS / "avm1/avm1c.py"), str(path), "--load", "1", "parts/loaded.swf", "_swf/movies/loaded/",
                    "--out", str(gen / "movie_load1.c")], check=True)
    (gen / "movie_loads.c").write_text('#include "avm1.h"\nextern const Avm1Load avm1_load_1;\n'
                                       "const Avm1Load *const avm1_loads[] = {&avm1_load_1};\nconst int avm1_loadCount = 1;\n", encoding="utf-8")
