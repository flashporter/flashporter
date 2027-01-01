"""emit_opt.py untyped_reads: untyped[n], untyped.length and Numbers read by name (the behaviour itself: tests/cases/T_UntypedPlaces.as)"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "as2c"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port_override  # noqa: E402
from emit import Emitter  # noqa: E402

GET = 'dyn_get_site(&_ds1, NULL, o, "%s")'


class UntypedReads(unittest.TestCase):
    def same(self, before, after):
        self.assertEqual(Emitter.untyped_reads(before), after)

    def test_an_index_that_is_a_number(self):
        self.same("v = dyn_index_in(&A_class, x, any_num((i + 1)));", "v = dyn_index_n(&A_class, x, (i + 1));")
        self.same("n = any_to_num(dyn_index_in(NULL, x, any_num(i)));", "n = dyn_index_num(NULL, x, i);")

    def test_one_in_another(self):
        self.same("n += any_to_num(dyn_index_in(NULL, dyn_index_in(NULL, rows, any_num(y)), any_num(x)));",
                  "n += dyn_index_num(NULL, dyn_index_n(NULL, rows, y), x);")
        self.same("v = dyn_index_in(NULL, m, any_num(any_to_num(dyn_index_in(NULL, w, any_num(y)))));",
                  "v = dyn_index_n(NULL, m, dyn_index_num(NULL, w, y));")

    def test_another_key_stays(self):
        for key in ("any_str(k)", "k", "any_num(a), any_num(b)"):
            self.same("v = dyn_index_in(NULL, x, %s);" % key, "v = dyn_index_in(NULL, x, %s);" % key)

    def test_a_length(self):
        self.same("if (i < any_to_num(%s)) {" % GET % "length", "if (i < dyn_length_num(&_ds1, NULL, o)) {")
        self.same("v = %s;" % GET % "length", "v = dyn_length(&_ds1, NULL, o);")

    def test_a_number_by_name(self):
        self.same("n = any_to_num(%s) * 2;" % GET % "worldx", 'n = dyn_num_site(&_ds1, NULL, o, "worldx") * 2;')
        self.same("v = %s;" % GET % "worldx", "v = %s;" % GET % "worldx")
        # only a part of what becomes a number
        self.same("n = any_to_num(any_add(%s, v));" % GET % "x", "n = any_to_num(any_add(%s, v));" % GET % "x")

    def test_a_text_is_no_code(self):
        self.same('trace("any_to_num(dyn_index_in(NULL, x, any_num(1)))");', 'trace("any_to_num(dyn_index_in(NULL, x, any_num(1)))");')


class OverrideHash(unittest.TestCase):
    """A port/ override is written against a generated function. The faster forms say the same as the plain ones: the hash above an
    override must not change with them (Snailiad did not build, 2027-01-01), and must with anything else"""

    def hash(self, text):
        return port_override.base_hash(port_override.Item("fn", text, 0, 0, ""))

    def test_the_reads(self):
        for line in ("v = dyn_index_in(&A_class, x, any_num((i + 1)));", "n = any_to_num(dyn_index_in(NULL, x, any_num(i)));",
                     "n += any_to_num(dyn_index_in(NULL, dyn_index_in(NULL, rows, any_num(y)), any_num(x)));",
                     "if (i < any_to_num(%s) && %s) {" % (GET % "length", GET % "length"),
                     "n = any_to_num(%s) * any_to_num(%s);" % (GET % "x", GET % "y")):
            fast = Emitter.untyped_reads(line)
            self.assertNotEqual(fast, line)
            self.assertEqual(self.hash(fast), self.hash(line), fast)

    def test_the_texts(self):
        body = ["\twhile (i < as3_strlen(AS3_NN(const char *, s))) {", "\t\tif (as3_str_charCodeAt(s, i) == 3) {", "\t\t\ti++;", "\t\t}",
                "\t\tt = as3_str_charAt(AS3_NN(const char *, s), i);", "\t}", "\treturn i;"]
        fast = Emitter.hoist_texts(Emitter.__new__(Emitter), body)
        self.assertIn("As3Text _tx1", "\n".join(fast))
        self.assertEqual(self.hash("\n".join(fast)), self.hash("\n".join(body)))

    def test_another_function_is_another(self):
        self.assertNotEqual(self.hash("v = dyn_index_n(NULL, x, 1);"), self.hash("v = dyn_index_in(NULL, x, any_num(2));"))
        self.assertNotEqual(self.hash("v = dyn_index_n(NULL, x, 1);"), self.hash("v = any_to_num(dyn_index_in(NULL, x, any_num(1)));"))


if __name__ == "__main__":
    unittest.main()
