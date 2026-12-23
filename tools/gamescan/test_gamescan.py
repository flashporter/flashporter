"""Each rule on the smallest code that has its fault, and on code that has not. The faults are ones that players found in games."""
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
from scan import scan  # noqa: E402

STAGE = (800, 600, 30.0)


def found(cfg=None, stage=STAGE, **files):
    with tempfile.TemporaryDirectory() as d:
        src = Path(d) / "src"
        src.mkdir()
        for name, text in files.items():
            (src / (name + ".as")).write_text("package {\n%s\n}\n" % text, encoding="utf-8")
        cfg = dict(cfg or {})
        cfg["translated"] = dict(cfg.get("translated") or {}, src="src")
        return scan(Path(d), cfg, stage)[0]


def causes(area, level, ds):
    return {d.cause for d in ds if d.area == area and d.level >= level}


class Speed(unittest.TestCase):
    MAIN = """public class Main extends Sprite {
        private var bars:Array = []; private var canvas:BitmapData = new BitmapData(600, 450);
        public function Main() { addEventListener(Event.ENTER_FRAME, tick); %s }
        private function tick(e:Event):void { for each (var b:Bar in bars) { b.show(canvas); } }
        private function never():void { canvas.perlinNoise(3, 3, 2, 1, false, true); }
    }"""
    BAR = "public class Bar { public function show(to:BitmapData):void { for (var x:int = 0; x < 20; x++) { to.setPixel32(x, 3, 0xFFFF0000); } } }"

    def test_health_bars_of_pixels(self):  # Hack Slash Crawl
        ds = [d for d in found(Main=self.MAIN % "", Bar=self.BAR) if d.cause == "pixels"]
        self.assertEqual([(d.function, d.area) for d in ds], [("Bar.show", "speed")])
        self.assertEqual(ds[0].way, ["ENTER_FRAME", "Main.tick"])

    def test_what_no_frame_calls_is_not_told(self):
        self.assertNotIn("CPU picture", causes("speed", 1, found(Main=self.MAIN % "never();", Bar=self.BAR)))

    def test_a_start_is_told_apart(self):
        ds = found(Main="""public class Main extends Sprite { public function Main() { addEventListener("enterFrame", tick); }
            private function tick(e:Event):void { if (k == 3) { initLevel(); } } private var k:int;
            private function initLevel():void { var b:BitmapData = new BitmapData(300, 200); } }""")
        self.assertEqual([(d.area, d.cause) for d in ds], [("long frames", "new picture")])

    def test_an_override_is_reached_and_a_cycle_ends(self):  # Flixel's update()
        ds = found(Base="public class Base { public function update():void { } }",
                   Man="public class Man extends Base { public var f:Array; override public function update():void { filters = f; next.update(); } public var next:Base; }",
                   Main="""public class Main extends Sprite { private var one:Base; public function Main() { addEventListener(Event.ENTER_FRAME, tick); }
                   private function tick(e:Event):void { one.update(); } }""")
        self.assertIn("filter", causes("speed", 2, ds))

    def test_a_loop_written_in_numbers(self):
        ds = found(Main="""public class Main extends Sprite { private static const W:int = 320; public function Main() { addEventListener(Event.ENTER_FRAME, tick); }
            private function tick(e:Event):void { for (var y:int = 0; y < 240; y++) { for (var x:int = 0; x < W; x++) { a += x; } } } private var a:int; }""")
        self.assertIn("a loop of 76800 rounds", [d.text for d in ds])

    def test_a_listener_that_takes_itself_off(self):
        ds = found(Main="""public class Main extends Sprite { public function Main() { addEventListener(Event.ENTER_FRAME, once); }
            private function once(e:Event):void { removeEventListener(Event.ENTER_FRAME, once); var b:BitmapData = new BitmapData(9, 9); } }""")
        self.assertEqual(ds, [])


class Others(unittest.TestCase):
    LOAD = """public class Main extends Sprite { private var l:Loader = new Loader(); public function Main() {
        l.contentLoaderInfo.addEventListener(Event.COMPLETE, done); %s l.load(new URLRequest("http://agi.armorgames.com/AGI.swf")); }
        private function done(e:Event):void { } }"""

    def test_waits_for_a_site(self):  # Relic of War
        self.assertIn("load without a way out", causes("waiting", 3, found(Main=self.LOAD % "")))
        self.assertEqual(set(), causes("waiting", 2, found(Main=self.LOAD % "l.contentLoaderInfo.addEventListener(IOErrorEvent.IO_ERROR, done);")))
        cfg = {"translated": {"movies": {"http://agi.armorgames.com/AGI.swf": "original/AGI.swf"}}}
        self.assertEqual(set(), causes("waiting", 2, found(cfg, Main=self.LOAD % "")))

    def test_site_lock(self):
        main = "public class Main extends Sprite { public function Main() { if (loaderInfo.url.indexOf('x.com') < 0) { visible = false; } } }"
        self.assertIn("looks at its own address", causes("waiting", 2, found(Main=main)))
        self.assertEqual(set(), causes("waiting", 2, found({"translated": {"url": "http://x.com/a.swf"}}, Main=main)))

    def test_a_busy_wait(self):
        ds = found(Main="public class Main { public function f(t:int):void { while (getTimer() < t) { } while (a < t) { a++; } } private var a:int; }")
        self.assertEqual([d.cause for d in ds], ["busy wait"])

    def test_large_picture(self):
        ds = found(Main="public class Main { private const W:int = 2000; public function f():void { new BitmapData(W, W * 2); new BitmapData(90, 90); } }")
        self.assertEqual([(d.cause, d.level) for d in ds], [("large picture", 3)])

    def test_empty_in_our_library(self):
        ds = found(Main="public class Main { public function f(v:Video, c:Camera):void { v.attachCamera(c); } }")
        self.assertIn("Video.attachCamera", [d.text for d in ds])

    def test_typing_and_the_mouse(self):  # Don't Shit Your Pants
        ds = found(Main="""public class Main extends Sprite { public function Main() { var t:TextField = new TextField(); t.type = TextFieldType.INPUT;
            addEventListener(MouseEvent.MOUSE_WHEEL, f); addEventListener("rollOver", f); } private function f(e:Event):void { } }""")
        self.assertEqual(causes("input", 2, ds) - {"keys"}, {"typing", "mouse"})
        self.assertIn("hover", causes("input", 1, ds))

    def test_small_text(self):
        ds = found(Main="public class Main { public function f():void { new TextFormat('Arial', 10); new TextFormat('Arial', 30); } }")
        self.assertEqual([d.text for d in ds if d.cause == "small text"], ["size 10 is 4.0 pixels on the upper screen (1 places)"])


if __name__ == "__main__":
    unittest.main()
