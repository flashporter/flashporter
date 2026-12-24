#!/usr/bin/env python3
"""Tests for abcdump: a hand-built ABC (pools, methods, a class, traits,
scripts, method bodies) read back field by field, the P-code reader, and
malformed / truncated input that must be reported and never crash.

    python tools/abcdump/test_abcdump.py
    python -m unittest discover -s tools/abcdump
"""
import os
import random
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import abcdump  # noqa: E402
from abcfile import Reader, _Parser, escape_string, parse  # noqa: E402
from avm2_ops import disassemble  # noqa: E402

LAVA_RIVER = Path(os.environ.get(
    "LAVA_RIVER_SWF",
    r"C:\Users\furka\Documents\GitHub\lava-river-3ds\original\v0\bin\LavaRiver.swf"))


# -- ABC bytes -------------------------------------------------------------
def u30(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def s32(n):
    return u30(n & 0xFFFFFFFF)


def d64(v):
    return struct.pack("<d", v)


def minimal_abc(code=b"\xD0\x30\x47"):
    """empty pools, one method with one body (getlocal_0/pushscope/returnvoid)"""
    out = bytearray(struct.pack("<HH", 16, 46))
    out += u30(1) * 7              # seven pools, each only the implicit entry 0
    out += u30(1)                 # one method
    out += u30(0) + u30(0) + u30(0) + bytes([0])   # 0 params, return 0, name 0, flags 0
    out += u30(0)                 # metadata
    out += u30(0)                 # classes
    out += u30(1) + u30(0) + u30(0)                # scripts: init 0, no traits
    out += u30(1)                 # method bodies
    out += (u30(0) + u30(1) + u30(1) + u30(0) + u30(1) + u30(len(code)) + code
            + u30(0) + u30(0))
    return bytes(out)


def rich_abc():
    """pools with real entries, two methods, metadata, a class with traits,
    a script and two method bodies (one with an exception, one with P-code)"""
    out = bytearray(struct.pack("<HH", 16, 46))
    # ints: 42, -7; uints: 4000000000; doubles: 1.5
    out += u30(3) + s32(42) + s32(-7)
    out += u30(2) + u30(4000000000)
    out += u30(2) + d64(1.5)
    # strings: "hello", "pkg", "Cls"
    out += u30(4)
    for s in (b"hello", b"pkg", b"Cls"):
        out += u30(len(s)) + s
    # namespaces: [1] = package "pkg" (string 2)
    out += u30(2) + bytes([0x16]) + u30(2)
    # namespace sets: [1] = [namespace 1]
    out += u30(2) + u30(1) + u30(1)
    # multinames: [1] QName(pkg, Cls), [2] Multiname("", set 1)
    out += u30(3)
    out += bytes([0x07]) + u30(1) + u30(3)
    out += bytes([0x09]) + u30(0) + u30(1)
    # methods
    out += u30(2)
    out += u30(1) + u30(1) + u30(1) + u30(1) + bytes([0x00])
    #   [0]: one param (type 1), returns 1, name 1 ("hello"), no flags
    out += u30(2) + u30(0) + u30(0) + u30(0) + u30(2) + bytes([0x88])
    #   [1]: two params, returns 0, name 2, has-optional + has-param-names
    out += u30(1) + u30(1) + bytes([0x01])   # one optional: string 1 ("hello")
    out += u30(2) + u30(1)                   # parameter names
    # metadata: one entry, name 0, one item (1, 2)
    out += u30(1) + u30(0) + u30(1) + u30(1) + u30(2)
    # one class
    out += u30(1)
    # instance: name 1, super 0, sealed+final, one interface (2), ctor 0
    out += u30(1) + u30(0) + bytes([0x03]) + u30(1) + u30(2) + u30(0)
    out += u30(3)                           # instance traits
    #   slot: name 2, slot 1, type 1, value 42 (int pool 1)
    out += u30(2) + bytes([0x00]) + u30(1) + u30(1) + u30(1) + bytes([0x03])
    #   method: name 1, disp 1, method 0
    out += u30(1) + bytes([0x01]) + u30(1) + u30(0)
    #   const with metadata: name 1, slot 2, type 0, no value, metadata [0]
    out += u30(1) + bytes([0x46]) + u30(2) + u30(0) + u30(0) + u30(1) + u30(0)
    # class part: ctor 1, one trait: function name 2 -> method 1, slot 3
    out += u30(1) + u30(1) + u30(2) + bytes([0x05]) + u30(3) + u30(1)
    # scripts: init 1, one slot trait (name 1, slot 0, type 0, no value)
    out += u30(1) + u30(1) + u30(1) + u30(1) + bytes([0x00]) + u30(0) + u30(0) + u30(0)
    # method bodies
    out += u30(2)
    #   body 0: method 0, code getlocal_0/pushscope/pushbyte 7/pop/returnvoid
    out += (u30(0) + u30(2) + u30(2) + u30(0) + u30(1) + u30(6)
            + bytes([0xD0, 0x30, 0x24, 0x07, 0x29, 0x47]) + u30(0) + u30(0))
    #   body 1: method 1, one exception, no traits
    out += (u30(1) + u30(1) + u30(1) + u30(0) + u30(1) + u30(3)
            + bytes([0xD0, 0x30, 0x47]) + u30(1)
            + u30(0) + u30(1) + u30(1) + u30(0) + u30(0) + u30(0))
    return bytes(out)


class TestEncoding(unittest.TestCase):
    def test_u30(self):
        self.assertEqual(Reader(b"\x81\x01").u30(), 129)
        self.assertEqual(Reader(u30(4000000000)).u30(), 4000000000)
        self.assertEqual(Reader(b"\x00").u30(), 0)

    def test_s32_negative_needs_five_bytes(self):
        data = s32(-7)
        self.assertEqual(len(data), 5)
        self.assertEqual(Reader(data).s32(), -7)
        self.assertEqual(Reader(s32(64)).s32(), 64)

    def test_d64_little_endian(self):
        for v in (1.5, -2.25, 0.0, 1e300):
            self.assertEqual(Reader(d64(v)).d64(), v)

    def test_escape_string(self):
        self.assertEqual(escape_string('a"b\\c\n\x00'), '"a\\"b\\\\c\\n\\x00"')


class TestMinimalAbc(unittest.TestCase):
    def test_header_and_tables(self):
        abc = parse(minimal_abc())
        self.assertEqual((abc.minor, abc.major), (16, 46))
        self.assertEqual(abc.errors, [])
        self.assertEqual(len(abc.methods), 1)
        self.assertEqual(len(abc.scripts), 1)
        self.assertEqual(len(abc.bodies), 1)
        self.assertEqual(abc.methods[0].body, 0)
        self.assertEqual(abc.bodies[0].method, 0)
        self.assertEqual(abc.bodies[0].code, bytes([0xD0, 0x30, 0x47]))
        self.assertEqual(abc.trailing, 0)

    def test_pool_zero_entries(self):
        abc = parse(minimal_abc())
        self.assertEqual(abc.pool.ints, [0])
        self.assertEqual(abc.pool.strings, [""])
        self.assertEqual(abc.pool.multinames, [None])


class TestRichAbc(unittest.TestCase):
    def setUp(self):
        self.abc = parse(rich_abc())
        self.assertEqual(self.abc.errors, [])

    def test_constant_pools(self):
        p = self.abc.pool
        self.assertEqual(p.ints, [0, 42, -7])
        self.assertEqual(p.uints, [0, 4000000000])
        self.assertAlmostEqual(p.doubles[1], 1.5)
        self.assertEqual(p.strings, ["", "hello", "pkg", "Cls"])
        self.assertEqual(len(p.namespaces), 2)
        self.assertEqual(p.namespaces[1].kind, 0x16)
        self.assertEqual(p.namespace_text(1), "pkg")
        self.assertEqual(p.ns_sets[1], [1])

    def test_multinames(self):
        p = self.abc.pool
        self.assertEqual(p.multinames[1].kind, 0x07)
        self.assertEqual(p.multiname_text(1), "pkg::Cls")
        self.assertEqual(p.multinames[2].kind, 0x09)
        self.assertEqual(p.multiname_text(2), "pkg")
        self.assertEqual(p.multiname_text(0), "*")
        self.assertEqual(p.multiname_text(99), "?#99")

    def test_methods(self):
        m0, m1 = self.abc.methods
        self.assertEqual(m0.param_count, 1)
        self.assertEqual(m0.param_types, [1])
        self.assertEqual(m0.return_type, 1)
        self.assertEqual(self.abc.string(m0.name), "hello")
        self.assertEqual(m0.flags, 0)
        self.assertEqual(m1.param_count, 2)
        self.assertEqual(m1.optional, [(1, 0x01)])
        self.assertEqual(m1.param_names, [2, 1])
        self.assertEqual(m1.body, 1)

    def test_metadata_has_all_its_keys_before_its_values(self):
        # Burrito Bison (2026-12-22): [Embed(source="mimeType", ../main/bin/sounds.swf="application/octet-stream")]
        r = _Parser(bytes([7, 2, 1, 2, 3, 4]))
        self.assertEqual(r.read_metadata(0).items, [(1, 3), (2, 4)])

    def test_metadata(self):
        md = self.abc.metadata[0]
        self.assertEqual(md.name, 0)
        self.assertEqual(md.items, [(1, 2)])

    def test_class_and_traits(self):
        inst = self.abc.instances[0]
        self.assertEqual(self.abc.multiname(inst.name), "pkg::Cls")
        self.assertEqual(inst.flags, 0x03)
        self.assertEqual(inst.interfaces, [2])
        self.assertEqual(inst.init, 0)
        kinds = [t.kind for t in inst.traits]
        self.assertEqual(kinds, [0, 1, 6])
        slot, method, const = inst.traits
        self.assertEqual((slot.slot_id, slot.type_name, slot.value), (1, 1, (1, 0x03)))
        self.assertEqual((method.disp_id, method.method), (1, 0))
        self.assertEqual(const.value, None)
        self.assertEqual(const.metadata, [0])
        cls = self.abc.classes[0]
        self.assertEqual(cls.init, 1)
        self.assertEqual(cls.traits[0].kind, 5)
        self.assertEqual((cls.traits[0].function, cls.traits[0].slot_id), (1, 3))
        self.assertEqual(self.abc.scripts[0].init, 1)
        self.assertEqual(self.abc.scripts[0].traits[0].kind, 0)

    def test_method_bodies(self):
        b0, b1 = self.abc.bodies
        self.assertEqual((b0.max_stack, b0.local_count), (2, 2))
        self.assertEqual(b0.code, bytes([0xD0, 0x30, 0x24, 0x07, 0x29, 0x47]))
        self.assertEqual(len(b1.exceptions), 1)
        e = b1.exceptions[0]
        self.assertEqual((e.from_offset, e.to_offset, e.target_offset), (0, 1, 1))

    def test_value_text(self):
        self.assertEqual(self.abc.value_text(1, 0x01), '"hello"')
        self.assertEqual(self.abc.value_text(1, 0x03), "42")
        self.assertEqual(self.abc.value_text(0, 0x0B), "true")


class TestPcode(unittest.TestCase):
    def test_small_method(self):
        abc = parse(minimal_abc())
        ins, errs = disassemble(abc.bodies[0].code)
        self.assertEqual(errs, [])
        self.assertEqual([i.name for i in ins], ["getlocal_0", "pushscope", "returnvoid"])
        self.assertEqual([i.offset for i in ins], [0, 1, 2])
        self.assertEqual(ins[0].opcode, 0xD0)
        self.assertEqual(ins[1].opcode, 0x30)
        self.assertEqual(ins[2].opcode, 0x47)

    def test_operands(self):
        ins, errs = disassemble(bytes([0xD0, 0x30, 0x24, 0x07, 0x29, 0x47]))
        self.assertEqual(errs, [])
        self.assertEqual(ins[2].name, "pushbyte")
        self.assertEqual(ins[2].operands, [("u8", 7)])
        self.assertEqual(ins[2].size, 2)

    def test_branch_and_switch(self):
        code = bytes([0x10, 0x02, 0x00, 0x00,              # jump +2
                      0x1B, 0x00, 0x00, 0x00, 0x01,        # lookupswitch default 0, 1 case
                      0x05, 0x00, 0x00, 0x0A, 0x00, 0x00])  # cases +5, +10
        ins, errs = disassemble(code)
        self.assertEqual(errs, [])
        self.assertEqual(ins[0].name, "jump")
        self.assertEqual(ins[0].operands, [("branch", 2)])
        self.assertEqual(ins[1].name, "lookupswitch")
        self.assertEqual(ins[1].operands, [("switch", (0, [5, 10]))])

    def test_a_super_call_names_a_multiname(self):
        # 2026-12-24: callsuper's index was read as a method's: `super.hello()` was listed with the name of
        # whichever method has that number
        for opcode in (0x45, 0x4E):
            ins, errs = disassemble(bytes([opcode, 0x01, 0x02]))
            self.assertEqual(errs, [])
            self.assertEqual(ins[0].operands, [("multiname", 1), ("u30", 2)])
            self.assertIn("#1 pkg::Cls", abcdump.instruction_line(parse(rich_abc()), ins[0]))

    def test_callmethod_takes_a_disp_id(self):
        ins, errs = disassemble(bytes([0x43, 0x01, 0x00]))
        self.assertEqual(errs, [])
        self.assertEqual(ins[0].operands, [("u30", 1), ("u30", 0)])

    def test_unknown_opcode_stops(self):
        ins, errs = disassemble(bytes([0xD0, 0xFE, 0x47]))
        self.assertEqual(len(ins), 2)
        self.assertIsNone(ins[1].name)
        self.assertEqual(ins[1].opcode, 0xFE)
        self.assertEqual(ins[1].raw[0], 0xFE)
        self.assertEqual(errs[0][0], 1)

    def test_cut_off_operand_stops(self):
        ins, errs = disassemble(bytes([0xD0, 0x24]))
        self.assertEqual(len(ins), 2)
        self.assertEqual(ins[1].name, "pushbyte")
        self.assertEqual(ins[1].raw, b"\x24")
        self.assertEqual(errs[0][0], 1)

    def test_u30_operand_over_30_bits_is_noted(self):
        # getlocal with a 5-byte operand, then returnvoid
        top = bytes([0xD0, 0x62, 0xFF, 0xFF, 0xFF, 0xFF, 0x03, 0x47])
        ins, errs = disassemble(top)
        self.assertEqual(errs, [])
        self.assertEqual(ins[1].operands[0][1], 0x3FFFFFFF)
        for last in (0x04, 0x0F, 0x80):
            code = top[:6] + bytes([last]) + top[7:]
            ins, errs = disassemble(code)
            self.assertEqual(errs, [(1, "getlocal: u30 operand at 2 is over 30 bits")], hex(last))
            self.assertEqual([i.name for i in ins], ["getlocal_0", "getlocal", "returnvoid"])

    def test_negative_pushshort_is_not_noted(self):
        # pushshort -200 as a 32-bit value; as3export fails a body on any disassembly error
        ins, errs = disassemble(bytes([0x25, 0xB8, 0xFE, 0xFF, 0xFF, 0x0F, 0x47]))
        self.assertEqual(errs, [])
        self.assertEqual(ins[0].operands[0][1], 0xFFFFFF38)


class TestMalformed(unittest.TestCase):
    def test_every_truncation_is_reported(self):
        for data in (minimal_abc(), rich_abc()):
            for cut in range(len(data)):
                abc = parse(data[:cut])   # must not raise
                self.assertTrue(abc.errors, "cut at %d of %d" % (cut, len(data)))

    def test_random_mutations_do_not_crash(self):
        rng = random.Random(1234)
        for data in (minimal_abc(), rich_abc()):
            for _ in range(300):
                bad = bytearray(data)
                for _ in range(rng.randint(1, 4)):
                    bad[rng.randrange(len(bad))] = rng.randrange(256)
                abc = parse(bytes(bad))   # must not raise
                self.assertIsInstance(abc.errors, list)

    def test_bad_multiname_kind_is_reported(self):
        data = bytearray(minimal_abc())
        # pool counts are bytes 4..10; the multiname pool (the 7th) gets a
        # second entry of an unknown kind, whose operands cannot be located
        data[10:11] = u30(2) + b"\x99"
        abc = parse(bytes(data))
        self.assertTrue(any("multinames[1]" in where for where, _why in abc.errors),
                        abc.errors)

    def test_pool_count_past_the_data_is_reported_at_the_count(self):
        data = bytearray(minimal_abc())
        data[4:5] = u30(1000)             # int pool count; far fewer bytes follow
        abc = parse(bytes(data))
        self.assertEqual(len(abc.errors), 1, abc.errors)
        where, why = abc.errors[0]
        self.assertEqual(where, "cpool ints")
        self.assertTrue(why.startswith("count 1000, "), why)

    def test_exception_count_needs_five_bytes_each(self):
        data = bytearray(minimal_abc())
        self.assertEqual(data[31:33], u30(0) + u30(0))   # exception count, trait count
        data[31:32] = u30(1)              # one exception: five u30, one byte left
        abc = parse(bytes(data))
        self.assertEqual(abc.errors, [("method bodies[0]",
                                       "exception count 1 needs 5 bytes, 1 left")])

    def exceptions_of(self, *entries):
        data = bytearray(minimal_abc())   # its code is 3 bytes
        table = u30(len(entries))
        for start, end, target in entries:
            table += u30(start) + u30(end) + u30(target) + u30(0) + u30(0)
        data[31:32] = table               # the exception count
        return parse(bytes(data))

    def test_exception_ranges_inside_the_code_are_quiet(self):
        abc = self.exceptions_of((0, 3, 2), (1, 1, 0))
        self.assertEqual(abc.errors, [])
        self.assertEqual(len(abc.bodies[0].exceptions), 2)

    def test_exception_ranges_outside_the_code_are_noted_and_kept(self):
        abc = self.exceptions_of((2, 1, 0), (0, 4, 0), (0, 3, 3), (0, 3, 2))
        self.assertEqual(abc.errors, [
            ("method bodies[0]", "exception[0]: end 1 before start 2"),
            ("method bodies[0]", "exception[1]: end 4 past the code (3 bytes)"),
            ("method bodies[0]", "exception[2]: target 3 past the code (3 bytes)"),
        ])
        body = abc.bodies[0]
        self.assertEqual(len(body.exceptions), 4)
        self.assertEqual(body.traits, [])
        self.assertEqual(body.exceptions[3].target_offset, 2)

    def test_bad_header(self):
        abc = parse(b"\x10")
        self.assertTrue(abc.errors)
        self.assertEqual(abc.methods, [])


def tag(code, body):
    n = len(body)
    if n < 63:
        return struct.pack("<H", (code << 6) | n) + body
    return struct.pack("<HI", (code << 6) | 63, n) + body


def doabc_body(abc, name=b"test", flags=1):
    return struct.pack("<I", flags) + name + b"\0" + abc


def build_swf(tags, compressed=False):
    """a SWF (FWS, or CWS when compressed) with a 0x0 stage and one frame"""
    body = b"\x00" + struct.pack("<HH", 0x1800, 1) + b"".join(tags) + tag(0, b"")
    head = ((b"CWS" if compressed else b"FWS") + bytes([10])
            + struct.pack("<I", 8 + len(body)))
    if compressed:
        import zlib
        return head + zlib.compress(body)
    return head + body


def blocks_of(data):
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        p = Path(d) / "test.swf"
        p.write_bytes(data)
        return abcdump.abc_blocks(p)


class TestSwf(unittest.TestCase):
    def test_doabc_flags_name_and_data(self):
        abc = minimal_abc()
        blocks = blocks_of(build_swf([tag(82, doabc_body(abc, b"root", 1))]))
        self.assertEqual(len(blocks), 1)
        b = blocks[0]
        self.assertEqual((b.tag, b.flags, b.name, b.data), (82, 1, "root", abc))
        self.assertIsNone(b.error)

    def test_cws_and_sprite_nesting(self):
        abc = minimal_abc()
        sprite = struct.pack("<HH", 7, 1) + tag(82, doabc_body(abc, b"in_sprite", 0))
        data = build_swf([tag(82, doabc_body(abc, b"root", 1)), tag(39, sprite)],
                         compressed=True)
        blocks = blocks_of(data)
        self.assertEqual([b.name for b in blocks], ["root", "in_sprite"])
        self.assertEqual(blocks[1].place, "root/sprite 7")
        self.assertEqual(blocks[1].data, abc)

    def test_legacy_doabc_has_no_flags(self):
        abc = minimal_abc()
        blocks = blocks_of(build_swf([tag(72, abc)]))
        self.assertEqual(len(blocks), 1)
        self.assertEqual((blocks[0].tag, blocks[0].flags, blocks[0].name), (72, None, ""))
        self.assertEqual(blocks[0].data, abc)

    def test_short_doabc_is_reported(self):
        blocks = blocks_of(build_swf([tag(82, b"\x01\x00")]))
        self.assertEqual(len(blocks), 1)
        self.assertTrue(blocks[0].error)
        self.assertEqual(blocks[0].data, b"")

    def test_no_abc(self):
        self.assertEqual(blocks_of(build_swf([tag(9, b"\xff\x00\x00")])), [])


@unittest.skipUnless(LAVA_RIVER.exists(), "LavaRiver.swf is not here")
class TestRealSwf(unittest.TestCase):
    def test_lava_river_blocks(self):
        blocks = abcdump.abc_blocks(LAVA_RIVER)
        self.assertTrue(blocks)
        for b in blocks:
            abc = parse(b.data, source=b.name)
            self.assertEqual(abc.errors, [])
            self.assertTrue(abc.methods, "block %d (%s)" % (b.index, b.name))
            self.assertGreater(len(abc.instances) + len(abc.scripts), 0)
            self.assertEqual(len(abc.classes), len(abc.instances))
            for body in abc.bodies:
                ins, errs = disassemble(body.code)
                self.assertEqual(errs, [], "method %d" % body.method)


if __name__ == "__main__":
    unittest.main(verbosity=2)
