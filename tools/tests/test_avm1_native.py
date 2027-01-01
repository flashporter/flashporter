"""Exercise C emission on a synthetic movie, independent of any game."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS / "avm1"))
import assemble as asm
import avm1c
import swf


class Native(unittest.TestCase):
    def test_last_if_can_fall_out_of_body(self):
        sys.path.insert(0, str(TOOLS / "as2c"))
        from emit_avm1 import compile_movie
        for prefix in (b"", asm.push("obj") + asm.op("enumerate2")):
            for cond in (asm.push(False), asm.push(True) + asm.op("not")):
                with self.subTest(dynamic=bool(prefix), fused=len(cond) > 5):
                    loop = prefix + cond
                    code = loop + asm.if_(-len(loop) - 5)
                    source = "\n".join(compile_movie([code], lambda name, data: []))
                    self.assertIn("goto L_0;", source)
                    self.assertEqual("Avm1_enumerate2" in source, bool(prefix))
                    self.assertRegex(source, r"goto L_0;\s*\}\s*\*returned = false;\s*return true;")

    def test_emit(self):
        with tempfile.TemporaryDirectory() as folder:
            movie = Path(folder) / "native.swf"
            source = movie.with_suffix(".c")
            asm.write(movie, asm.push("result", 3, 4) + asm.op("add") + asm.op("setVariable"))
            cmd = [sys.executable, str(TOOLS / "avm1/avm1c.py"), str(movie), "--out", str(source)]
            result = subprocess.run(cmd + ["--native"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            text = source.read_text("utf8")
            self.assertIn("any_add(", text)
            self.assertIn("Avm1_setVarPlain(", text)
            self.assertIn("avm1_program", text)
            subprocess.run(cmd, check=True, capture_output=True)
            self.assertNotIn("avm1_program", source.read_text("utf8"))

    def test_stack_and_register_guards(self):
        sys.path.insert(0, str(TOOLS / "as2c"))
        from emit_avm1 import body, runs
        # A method result already on the stack becomes the receiver.
        code = asm.push("x") + asm.op("getMember") + bytes.fromhex("87 01 00 03")
        [(offset, seq)] = runs(code)
        self.assertEqual(offset, 0)
        text = body(seq)
        self.assertIn("(vm->stack->length - vm->stackBase) < 1", text)
        self.assertIn("vm->registerCount", text)
        self.assertLess(text.index("return false"), text.index("Avm1_loadMember"))
        self.assertIn("vm->registers[", text)
        self.assertEqual(list(runs(code[:4])), [])
        self.assertEqual(list(runs(asm.push(3) + bytes.fromhex("87 00 00"))), [])

    def test_native_calls_and_branch(self):
        sys.path.insert(0, str(TOOLS / "as2c"))
        from emit_avm1 import compile_movie
        code = asm.push(3.5) + bytes.fromhex("52 3d 9d 02 00 00 00 99 02 00 00 00")
        tables = {}
        def array(name, data):
            tables[name] = data
            return []
        generated = "\n".join(compile_movie([code], array))
        self.assertIn("Avm1_callMethod(vm)", generated)
        self.assertIn("Avm1_callFunction(vm)", generated)
        self.assertIn("Avm1_pushNumber", generated)
        self.assertIn("target", generated)
        self.assertEqual(sum(bool(x) for x in tables["avm1_sites"]), 5)

    def test_target_properties(self):
        sys.path.insert(0, str(TOOLS / "as2c"))
        from emit_avm1 import body, runs
        code = asm.push("", 0) + b"\x22" + asm.push(3) + b"\x48"
        [(offset, sequence)] = runs(code)
        text = body(sequence)
        self.assertIn("Avm1_loadProperty(vm, *current", text)
        self.assertIn("Avm1_less", text)
        [(offset, sequence)] = runs(asm.push("", 0, 12) + b"\x23")
        self.assertIn("Avm1_storeProperty(vm, *current", body(sequence))

    def test_whole_body_function_aot(self):
        sys.path.insert(0, str(TOOLS / "as2c"))
        from emit_avm1 import compile_movie
        # function sumTo(r2=n): r1 = 0; while (r2 > 0) { r1 += r2; r2 -= 1; } return r1;
        loop_body = (
            asm.push_register(1) + asm.push_register(2) + asm.op("add2") + asm.store_register(1) + asm.op("pop")
            + asm.push_register(2) + asm.op("decrement") + asm.store_register(2) + asm.op("pop")
        )
        cond_head = asm.push_register(2) + asm.push(0) + asm.op("greater") + asm.op("not")
        # cond_head -> If(+len(loop_body)+5) -> loop_body -> Jump(-(len(cond_head)+5+len(loop_body)+5))
        jump_back = asm.jump(-(len(cond_head) + 5 + len(loop_body) + 5))
        fn_body = (
            asm.push(0) + asm.store_register(1) + asm.op("pop")
            + cond_head + asm.if_(len(loop_body) + len(jump_back))
            + loop_body + jump_back
            + asm.push_register(1) + asm.op("return")
        )
        outer = (
            asm.constant_pool("sumTo")
            + asm.define_function2("sumTo", [("n", 2)], fn_body, registers=3, flags=0x08)
            + asm.push(5, 1, ("const", 0)) + asm.op("callFunction")
            + asm.push("res") + asm.op("stackSwap") + asm.op("setVariable")
        )
        tables = {}
        def array(name, data):
            tables[name] = data
            return []
        generated = "\n".join(compile_movie([outer], array))
        self.assertIn("avm1_bodies", generated)
        self.assertIn("Avm1_defineFunc", generated)
        self.assertIn("Avm1_callFunctionArgs", generated)
        self.assertNotIn("avm1_sites", tables)

    def test_for_in_keeps_its_operands_in_c_variables(self):
        """The stack has no fixed depth where the blocks of a for..in meet; inside a block it has. Every operand of such a body went
        through the stack (Monster Evolution, 2027-01-01)"""
        sys.path.insert(0, str(TOOLS / "as2c"))
        sys.path.insert(0, str(TOOLS / "as2c/tests"))
        from avm1_case import each_name
        from emit_avm1 import compile_movie
        body = (asm.push("total") + asm.push("total") + asm.op("getVariable") + asm.push_register(1) + asm.push("hp") + asm.op("getMember")
                + asm.op("add2") + asm.op("setVariable"))
        outer = asm.define_function2("sum", [("o", 1)], each_name(1, 2, body) + asm.push(1) + asm.op("return"), registers=3)
        generated = "\n".join(compile_movie([outer], lambda name, data: []))
        code = next(part for part in generated.split("static bool ") if "Avm1_enumerate2" in part)
        self.assertEqual(code.count("Avm1_push("), 1, code)  # (the object that is gone through)
        self.assertIn('Avm1_getMemberPlain(', code)
        self.assertIn('Avm1_setVarPlain(vm, "total"', code)
        self.assertNotIn("Avm1_loadVariable", code)

    def test_whole_body_try_fallback(self):
        sys.path.insert(0, str(TOOLS / "as2c"))
        from emit_avm1 import compile_movie
        # Block with Try (0x8F) must safely fall back while preserving valid avm1_program
        try_block = bytes.fromhex("8F 0A 00 00 02 00 02 00 00 00 65 00 17 00") + asm.push(1) + asm.op("end")
        tables = {}
        def array(name, data):
            tables[name] = data
            return []
        generated = "\n".join(compile_movie([try_block], array))
        self.assertIn("avm1_program", generated)
        self.assertIn("avm1_sites", tables)

    def test_place3_blend_clip_depth_and_skew(self):
        sys.path.insert(0, str(TOOLS / "swfdraw"))
        sys.path.insert(0, str(TOOLS / "avm1"))
        import struct
        import swf
        import avm1c
        import test_draw as fx

        # Sprite 2 placed via PlaceObject3 (tag 70) with blend=8 (add), no ClipActions, skewed matrix;
        # Sprite 3 placed via PlaceObject2 with clipDepth=5.
        skew_mat = fx.matrix(a=1.0, b=0.0, c=0.5, d=1.0, tx=200, ty=400)
        place3_blend = fx.tag(70, struct.pack("<HHH", 0x0206, 1, 2) + skew_mat + bytes([8]))
        place2_clip = fx.place2(3, 2, fx.matrix(), clip=5)
        movie_bytes = fx.swf([
            fx.sprite(2, [fx.show_frame()]),
            fx.sprite(3, [fx.show_frame()]),
            place3_blend,
            place2_clip,
            fx.show_frame(),
        ])
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "fidelity.swf"
            path.write_bytes(movie_bytes)
            m = swf.read(path)
            self.assertEqual(m.root.blends.get(0), 8)
            self.assertEqual(m.root.clips.get(1), 5)
            out_rows = []
            r0 = avm1c.place_text(m.root.places[0], (), "e0", lambda n, b: "NULL", out_rows, None,
                                  blend=m.root.blends.get(0, 0), clip_depth=m.root.clips.get(0, 0))
            r1 = avm1c.place_text(m.root.places[1], (), "e1", lambda n, b: "NULL", out_rows, None,
                                  blend=m.root.blends.get(1, 0), clip_depth=m.root.clips.get(1, 0))
            self.assertIn(", 8, 0, 1, 1, 0, 0.5, 1, NULL, 0, 0, NULL}", r0)
            self.assertIn(", 0, 5, 0, ", r1)

    def test_bits_read_eof(self):
        import swf
        bits = swf.Bits(b"\xa5")
        self.assertEqual(bits.read(4), 0xA)
        self.assertEqual(bits.read(8), 0x50)
        self.assertEqual(bits.read(16), 0)

    def test_no_local_scope_nested_v2_and_no_arguments_v1(self):
        sys.path.insert(0, str(TOOLS / "as2c"))
        from emit_avm1 import compile_movie

        # Outer DefineFunction2 (PreloadThis|SuppressArgs) with nested DefineFunction2 (PreloadThis)
        inner_v2 = asm.define_function2("", [], asm.push(1) + asm.op("return"), registers=2, flags=0x09)
        outer_v2 = asm.define_function2("f2", [("x", 2)], inner_v2 + asm.push_register(2) + asm.op("return"), registers=3, flags=0x09)
        # Outer DefineFunction2 with nested DefineFunction v1 must NOT set noLocalScope (bit 0)
        inner_v1 = asm.define_function("", [], asm.push(2) + asm.op("return"))
        outer_mixed = asm.define_function2("fm", [("x", 2)], inner_v1 + asm.push_register(2) + asm.op("return"), registers=3, flags=0x09)
        # DefineFunction v1 that does NOT touch arguments gets noArguments (bit 1)
        v1_clean = asm.define_function("v1c", [], asm.push("x") + asm.op("getVariable") + asm.op("return"))
        # DefineFunction v1 that reads arguments must NOT get noArguments
        v1_args = asm.define_function("v1a", [], asm.push("arguments") + asm.op("getVariable") + asm.op("return"))

        tables = {}
        def array(name, data):
            tables[name] = data
            return []

        generated = "\n".join(compile_movie([outer_v2, outer_mixed, v1_clean, v1_args], array))
        # Parse avm1_bodies rows: {offset, length, avm1_b_i, flags}
        import re
        rows = re.findall(r"\{(\d+), (\d+), avm1_b_\d+, (\d+)\}", generated)
        self.assertTrue(len(rows) >= 8, generated)
        by_len = {int(ln): int(fl) for _off, ln, fl in rows}
        self.assertEqual(by_len[len(inner_v2) + len(asm.push_register(2)) + 1] & 1, 1)
        self.assertEqual(by_len[len(inner_v1) + len(asm.push_register(2)) + 1] & 1, 0)
        self.assertEqual(by_len[len(asm.push("x") + asm.op("getVariable") + asm.op("return"))] & 2, 2)
        self.assertEqual(by_len[len(asm.push("arguments") + asm.op("getVariable") + asm.op("return"))] & 2, 0)

    def test_start_sound_and_place3_filters(self):
        sys.path.insert(0, str(TOOLS / "swfdraw"))
        sys.path.insert(0, str(TOOLS / "avm1"))
        import struct
        import swf
        import avm1c
        import test_draw as fx

        # FilterList: 2 filters -> BlurFilter (kind 1: 9 bytes), GlowFilter (kind 2: 15 bytes)
        blur = bytes([1]) + struct.pack("<iiB", 4 << 16, 6 << 16, 2 << 3)
        glow = bytes([2]) + bytes([255, 0, 128, 255]) + struct.pack("<iihB", 5 << 16, 5 << 16, 2 << 8, 2)
        flist = bytes([2]) + blur + glow
        # PlaceObject3: flags = 0x0106 (hasChar | hasMatrix | hasFilters)
        place3_flt = fx.tag(70, struct.pack("<HHH", 0x0106, 1, 2) + fx.matrix() + flist)
        # StartSound (tag 15): sid=9, info=0x14 (SyncNoMultiple | HasLoops), loops=2
        start_snd = fx.tag(15, struct.pack("<HBH", 9, 0x14, 2))
        stop_snd = fx.tag(15, struct.pack("<HB", 9, 0x20))
        movie_bytes = fx.swf([
            fx.sprite(2, [fx.show_frame()]),
            place3_flt,
            start_snd,
            fx.show_frame(),
            stop_snd,
            fx.show_frame(),
        ])
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "sndflt.swf"
            path.write_bytes(movie_bytes)
            m = swf.read(path)
            self.assertEqual(m.root.sounds, [(1, 9, 2, 2), (2, 9, 1, 1)])
            self.assertEqual(len(m.root.filters[0]), 2)
            out_rows = []
            r0 = avm1c.place_text(m.root.places[0], (), "ef0", lambda n, b: "NULL", out_rows, None,
                                  filters=m.root.filters.get(0, ()))
            self.assertTrue(any("Avm1Filter flt_ef0[]" in row for row in out_rows))
            self.assertIn("flt_ef0, 2, 0, NULL}", r0)
            import re
            for row in out_rows:
                self.assertIsNone(re.search(r"(?<![.\deE])\d+f\b", row), row)
            self.assertTrue(any("4.0f" in row for row in out_rows), out_rows)

    def test_place_matrix_inherit_flip_and_edit_vars(self):
        sys.path.insert(0, str(TOOLS / "swfdraw"))
        sys.path.insert(0, str(TOOLS / "avm1"))
        import struct
        import swf
        import avm1c
        import test_draw as fx

        # Horizontal flip matrix (-1, 0, 0, 1, 10, 20) -> sx=-1, sy=1, rotation=0
        r_flip = avm1c.place_text((1, 1, 2, None, (-1.0, 0.0, 0.0, 1.0, 10.0, 20.0)),
                                  (), "flp", lambda n, b: "NULL", [], None)
        self.assertIn("10, 20, -1, 1, 0, 1,", r_flip)

        # DefineEditText (tag 37): cid=5, rect=(0,100,0,20), flags=0x00, more=0x02 (HTML), var="_root.msg"
        edit_tag = fx.tag(37, struct.pack("<H", 5) + fx.rect(0, 100, 0, 20) + bytes([0x00, 0x02]) + b"_root.msg\x00")
        # PlaceObject2 frame 1: cid=2 at depth 1 with matrix (1,0,0,1,40,60)
        p1 = fx.tag(26, struct.pack("<BHH", 0x06, 1, 2) + fx.matrix(tx=40 * 20, ty=60 * 20))
        # PlaceObject2 frame 2: replace depth 1 with cid=3, PlaceFlagMove|PlaceFlagHasCharacter (0x03), NO matrix!
        p2 = fx.tag(26, struct.pack("<BHH", 0x03, 1, 3))
        movie_bytes = fx.swf([
            fx.sprite(2, [fx.show_frame()]),
            fx.sprite(3, [fx.show_frame()]),
            edit_tag,
            p1,
            fx.show_frame(),
            p2,
            fx.show_frame(),
        ])
        with tempfile.TemporaryDirectory() as folder:
            swf_path = Path(folder) / "inherit.swf"
            c_path = Path(folder) / "inherit.c"
            swf_path.write_bytes(movie_bytes)
            m = swf.read(swf_path)
            self.assertEqual(m.edit_vars.get(5), ("_root.msg", True))
            old_argv = sys.argv
            try:
                sys.argv = ["avm1c.py", str(swf_path), "--out", str(c_path)]
                self.assertEqual(avm1c.main(), 0)
            finally:
                sys.argv = old_argv
            ctext = c_path.read_text(encoding="utf-8")
            self.assertIn('{2, 1, 3, NULL, 40, 60, 1, 1, 0, 1,', ctext)
            self.assertIn('{5, "_root.msg", true}', ctext)


class ReplacedKeeps(unittest.TestCase):
    """2026-12-24: The YuYu's clouds are a new shape every frame, darkened by the first one's colour transform: they were
    bright. A character that takes a depth over keeps the matrix, colour, filters, blend mode and mask of the one before"""

    def timeline(self):
        tl = swf.Timeline()
        blur = [swf.Filter(1, (4.0, 4.0), quality=1)]
        dark = (0.5, 0.5, 0.5, 1.0, 0.0, 0.0, 0.0, 0.0)
        tl.places = [(1, 1, 5, None, (1, 0, 0, 1, 10, 20)), (2, 1, 6, None, None), (3, 1, -1, None, (1, 0, 0, 1, 30, 20)),
                     (4, 1, 7, None, None), (5, 1, -1, None, None), (6, 1, 8, None, None), (7, 1, 0, None, None),
                     (8, 1, 9, None, None)]
        tl.moves = {1, 2, 3, 4, 5}
        tl.opacity = {0: 256}
        tl.cxforms = {0: dark}
        tl.filters = {0: blur, 4: []}
        tl.blends = {0: 3, 4: 1}
        tl.clips = {0: 12}
        return tl, dark, blur

    def test_all_is_kept(self):
        tl, dark, blur = self.timeline()
        full = avm1c.complete(tl)
        for i, x in ((1, 10), (3, 30)):
            self.assertEqual(full.places[i][4], (1, 0, 0, 1, x, 20))
            self.assertEqual((full.cxforms[i], full.filters[i], full.blends[i], full.clips[i], full.opacity[i]), (dark, blur, 3, 12, 256))

    def test_what_a_move_ends_is_not_kept(self):
        full = avm1c.complete(self.timeline()[0])
        self.assertEqual((full.filters[4], full.blends[4]), ([], 1))
        self.assertNotIn(5, full.filters)
        self.assertNotIn(5, full.blends)

    def test_an_empty_depth_gives_nothing(self):
        full = avm1c.complete(self.timeline()[0])
        for kept in (full.cxforms, full.filters, full.blends, full.clips, full.opacity):
            self.assertNotIn(7, kept)
        self.assertIsNone(full.places[7][4])

    def test_a_loop_begins_plain(self):
        """the object stays when a clip goes back to frame 1: its place has to undo what the moves after it set"""
        tl = swf.Timeline()
        red = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0)
        tl.places = [(1, 1, 5, None, (1, 0, 0, 1, 0, 0)), (2, 1, -1, None, None), (1, 2, 6, None, (1, 0, 0, 1, 0, 0))]
        tl.moves = {1}
        tl.opacity, tl.cxforms, tl.blends = {1: 100}, {1: red}, {1: 3}
        tl.filters = {1: [swf.Filter(1, (4.0, 4.0), quality=1)]}
        full = avm1c.complete(tl)
        self.assertEqual((full.opacity[0], full.cxforms[0][:3], full.blends[0], full.filters[0]), (256, (1, 1, 1), 1, []))
        self.assertEqual(avm1c.coloured_places(full.places, full.cxforms), {0, 1})
        for kept in (full.cxforms, full.filters, full.blends, full.opacity):
            self.assertNotIn(2, kept)

    def test_the_timeline_itself_is_left(self):
        tl = self.timeline()[0]
        avm1c.complete(tl)
        self.assertEqual((tl.cxforms.keys(), tl.places[1][4]), ({0}, None))
