"""tools/as2c/lazy_fill.py: which lists of scratch objects are made as they are read (the behaviour: T_LazyFill)."""
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "as2c"))
import lazy_fill  # noqa: E402
from parse import Parser  # noqa: E402

ITEM = "package { class Item { public var x:Number = 0; %s } }"
OWNER = """package { class Owner { protected var pool:Array;
function make():void { this.pool = new Array(); var i:int = 0; while (i %s) { this.pool[i] = new Item(); i++; } }
function use(n:int):* { return this.pool[n]; } %s } }"""


def run(limit="<= 100", more="", item="", other=""):
    texts = [OWNER % (limit, more), ITEM % item] + ([other] if other else [])
    return lazy_fill.apply([Parser(t, "t.as").parse_file() for t in texts])


class LazyFill(unittest.TestCase):
    def test_taken(self):
        self.assertEqual(run(), [("Owner", "pool", "Item", 101)])
        self.assertEqual(run("< 40", "function end():void { pool = null; }"), [("Owner", "pool", "Item", 40)])
        self.assertEqual(run(item="public function Item() { super(); this.x = 3; }"), [("Owner", "pool", "Item", 101)])

    def test_the_list_is_used_as_a_whole(self):
        for more in ("function f():int { return pool.length; }", "function f():* { return pool; }", "function f():void { pool.push(1); }",
                     "function f():void { pool[3] = null; }", "function f():void { delete pool[3]; }", "function f():void { pool[3]++; }",
                     "function f():* { return this['pool']; }", "function f():void { for each (var o:* in pool) { } }"):
            self.assertEqual(run(more=more), [], more)

    def test_named_in_another_file(self):
        self.assertEqual(run(other="package { class Sub extends Owner { function f():* { return pool[1]; } } }"), [])

    def test_making_one_does_more(self):
        for item in ("public static var made:int; public function Item() { made++; }", "public function Item() { trace(1); }",
                     "public var y:Number = Math.random();", "public function Item() { Owner.last = this; }"):
            self.assertEqual(run(item=item), [], item)

    def test_few_or_unknown(self):
        self.assertEqual(run("< 10"), [])
        self.assertEqual(run("< max"), [])


if __name__ == "__main__":
    unittest.main()
