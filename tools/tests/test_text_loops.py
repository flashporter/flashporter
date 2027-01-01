"""emit_opt.py hoist_texts: a loop measures a text that it does not change once (the behaviour itself: tests/cases/T_TextLoop.as)"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "as2c"))
from emit_opt import EmitOptimize  # noqa: E402

NN = "AS3_NN(const char *, s)"


def done(*lines):
    return "\n".join(EmitOptimize().hoist_texts(["\t" + l for l in lines]))


class TextLoops(unittest.TestCase):
    def test_a_loop_over_a_text_measures_it_once(self):
        c = done("while (i < as3_strlen(%s)) {" % NN, "\tn += as3_str_charCodeAt(%s, i);" % NN, "\ti++;", "}")
        self.assertIn("As3Text _tx1 = {s, -1", c)
        self.assertIn("while (i < Text_lengthNN(&_tx1)) {", c)
        self.assertIn("n += Text_codeNN(&_tx1, i);", c)
        self.assertNotIn("as3_str", c)

    def test_without_the_null_check_it_stays_without(self):
        c = done("for (; i < as3_strlen(s); i++) {", '\tif (as3_streq(as3_str_charAt(s, i), "a")) {', "\t}", "}")
        self.assertIn("i < Text_length(&_tx1)", c)
        self.assertIn('as3_streq(Text_at(&_tx1, i), "a")', c)

    def test_do_while(self):
        c = done("do {", "\ti++;", "} while (i < as3_strlen(s));")
        self.assertIn("} while (i < Text_length(&_tx1));", c)

    def test_a_text_that_the_loop_changes_is_left(self):
        for change in ("s = as3_str_substr(s, 1, 9);", "x = (s = y);", "s = AS3_CAT_OWN(&s_own, s, t);", "take(&s);"):
            c = done("while (i < as3_strlen(s)) {", "\t" + change, "}")
            self.assertNotIn("_tx", c, change)

    def test_the_inner_loop_may_when_the_outer_one_may_not(self):
        c = done("while (k < 3) {", "\ts = list[k++];", "\tfor (i = 0; i < as3_strlen(s); i++) {", "\t\tn++;", "\t}", "}")
        self.assertIn("\t\t\tfor (i = 0; i < Text_length(&_tx1); i++) {", c)
        self.assertLess(c.index("s = list"), c.index("As3Text _tx1"))

    def test_only_locals(self):
        c = done("while (i < as3_strlen(self->name)) {", "\ti++;", "}", "while (i < as3_strlen(AS3_NN(const char *, _env->s))) {", "\ti++;", "}")
        self.assertNotIn("_tx", c)

    def test_words_in_a_text_are_no_code(self):
        c = done("while (i < as3_strlen(s)) {", '\ttrace("s = as3_strlen(s)");', "\ti++;", "}")
        self.assertIn('trace("s = as3_strlen(s)");', c)
        self.assertIn("Text_length(&_tx1)", c)


if __name__ == "__main__":
    unittest.main()
