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
    mark = fx.tag(12, a.push("ok", 4) + a.op("pushDuplicate") + a.op("add") + a.op("setVariable") + a.op("end"))
    data = fx.swf([fx.sprite(7, [stop, mark, fx.show_frame()]), place, aot_tag, fx.show_frame(),
                   move, stop, fx.show_frame(), fx.tag(28, struct.pack("<H", 1)), fx.show_frame(),
                   place, fx.show_frame(), move, fx.show_frame(), fx.show_frame()])
    path = folder / "actions.swf"
    # fx.swf writes a one-frame header. The root in this test has six ShowFrames.
    frame_count = 8 + len(fx.rect(0, 11000, 0, 8000)) + 2
    path.write_bytes(data[:frame_count] + struct.pack("<H", 6) + data[frame_count + 2:])
    subprocess.run([sys.executable, str(TOOLS / "avm1/avm1c.py"), str(path), "--native", "--out", str(folder / "actions.inc")],
                   check=True)
    write_loaded(folder)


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
