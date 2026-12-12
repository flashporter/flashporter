"""Exercise C emission on a synthetic movie, independent of any game."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS / "avm1"))
import assemble as asm


class Native(unittest.TestCase):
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
            self.assertIn("Avm1_storeVariable(", text)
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
        self.assertIn("vm->stack->length < 1", text)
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
