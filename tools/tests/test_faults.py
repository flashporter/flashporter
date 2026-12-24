"""tools/as2c/faults.py: each rule on the smallest code that has its fault, and on code that has not. The faults are ones that players
found in games."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

AS2C = Path(__file__).resolve().parents[1] / "as2c"
sys.path[:0] = [str(AS2C), str(AS2C.parent)]
from fault_facts import Game, every_frame  # noqa: E402
from fault_rules import RULES, Ctx  # noqa: E402
from model import World, add_language_builtins  # noqa: E402
from parse import parse_file  # noqa: E402

STAGE = (800, 600, 30.0)
flash = []  # (World with our Flash alone, its files), made once


def our_flash():
    if not flash:
        w = World()
        add_language_builtins(w)
        w.add_c_headers([AS2C.parents[1] / "as3/as3.h"] + sorted((AS2C.parents[1] / "flash").glob("*.h")))
        w.derive_builtin_methods()
        w.add_source_tree(AS2C / "lib")
        w.register_sources()
        w.link()
        flash.append((w, list(w.files)))
    return flash[0]


def found(cfg=None, stage=STAGE, widest=0, **files):
    world, library = our_flash()
    with tempfile.TemporaryDirectory() as d:
        parsed = []
        for name, text in files.items():
            p = Path(d) / (name + ".as")
            p.write_text("package {\n%s\n}\n" % text, encoding="utf-8")
            parsed.append(parse_file(p))
            parsed[-1].rel = p.name
        game = Game(parsed, world)
        ctx = Ctx(game, every_frame(game), library, Path(d), cfg or {}, stage)
        ctx._widest = widest  # (fault_drawing.py: no SWF here)
        for rule in RULES:
            rule(ctx)
        return ctx.found


def causes(area, level, ds):
    return {d.cause for d in ds if d.area == area and d.level >= level}


class Memory(unittest.TestCase):
    LEVEL = """public class Main extends Sprite { private var bg:Sprite;
        public function Main() { go.addEventListener("click", begin); } private var go:Sprite;
        private function begin(e:Event):void { level(); }
        private function level():void { for (var i:int = 0; i < %d; i++) { bg.addChild(new Bitmap(flat(bg.getChildAt(i)))); } }
        private function flat(d:DisplayObject):BitmapData { var b:BitmapData = new BitmapData(d.width, d.height); b.draw(d); return b; } }"""

    def test_a_level_made_of_pictures_at_one_click(self):  # Happy Wheels
        ds = [d for d in found(Main=self.LEVEL % 80) if d.cause == "made at once"]
        self.assertEqual([(d.function, d.area, d.level) for d in ds], [("Main.begin", "long frames", 2)])
        self.assertNotIn("made at once", causes("long frames", 1, found(Main=self.LEVEL % 3)))

    def test_a_level_as_large_as_its_drawings(self):
        few = self.LEVEL.replace("i < %d", "i < bg.numChildren")
        self.assertNotIn("made at once", causes("long frames", 1, found(Main=few)))
        self.assertIn("made at once", causes("long frames", 3, found(Main=few, widest=36000000)))  # Happy Wheels' first level

    LIST = """public class Main extends Sprite { private var shots:Array = [];
        public function Main() { addEventListener("enterFrame", tick); }
        private function tick(e:Event):void { shots.push(new Sprite()); %s } }"""

    def test_a_list_nothing_is_taken_out_of(self):
        self.assertIn("only grows", causes("memory", 2, found(Main=self.LIST % "")))

    def test_a_list_that_is_emptied(self):
        for less in ("if (shots.length > 9) { shots.shift(); }", "if (over) { shots = []; }", "if (over) { shots.length = 0; }", "shots.splice(0, 1);"):
            self.assertNotIn("only grows", causes("memory", 1, found(Main=self.LIST % less)), less)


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

    def test_through_this_super_and_an_interface(self):  # (Happy Wheels' whole level was behind this._level.create())
        base = "public class Base extends Sprite { protected function tick(e:Event):void { this.shown.show(null); } protected var shown:IShow; }"
        main = """public class Main extends Base { public function Main() { super(); this.addEventListener("enterFrame", this.tick); }
            override protected function tick(e:Event):void { super.tick(e); } }"""
        ds = found(Main=main, Base=base, IShow="public interface IShow { function show(to:BitmapData):void; }",
                   Bar=self.BAR.replace("class Bar", "class Bar implements IShow"))
        self.assertEqual([d.way for d in ds if d.cause == "pixels"], [["enterFrame", "Main.tick", "Base.tick"]])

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

    def test_a_filter_with_the_same_values_is_kept_by_the_engine(self):
        for values, n in (("0xFF0000, 1, 4, 4, 2, 1, false, true", 0), ("0xFF0000, glow", 1)):
            ds = found(Main="""public class Main extends Sprite { private var glow:Number; public function Main() { addEventListener(Event.ENTER_FRAME, tick); }
                private function tick(e:Event):void { filters = [new GlowFilter(%s)]; filters = []; filters = null; } }""" % values)
            self.assertEqual([d.cause for d in ds].count("filter"), n)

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
        ds = found(Main="public class Main { public function f(v:Video, s:NetStream):void { v.attachNetStream(s); } }")
        self.assertIn("Video.attachNetStream", [d.text for d in ds])

    def test_typing_and_the_mouse(self):  # Don't Shit Your Pants
        ds = found(Main="""public class Main extends Sprite { public function Main() { var t:TextField = new TextField(); t.type = TextFieldType.INPUT;
            addEventListener(MouseEvent.MOUSE_WHEEL, f); addEventListener("rollOver", f); } private function f(e:Event):void { } }""")
        self.assertEqual(causes("input", 2, ds) - {"keys"}, {"typing", "mouse"})
        self.assertIn("hover", causes("input", 1, ds))

    def test_small_text(self):
        ds = found(Main="public class Main { public function f():void { new TextFormat('Arial', 10); new TextFormat('Arial', 30); } }")
        self.assertEqual([d.text for d in ds if d.cause == "small text"], ["size 10 is 4.0 pixels on the upper screen (1 places)"])

    def test_names_that_nobody_has(self):
        """through the translator: it knows the type where it writes the C"""
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "Main.as").write_text("""package { import flash.display.*; import flash.events.*; import flash.text.*;
                public class Main extends Sprite { public function f(b:BitmapData, t:TextField, e:Event):void {
                b.madeUp(1); b.lock(); t.madeUpToo = 3; t.text = 'a'; Math.given = 1; trace(Math.given, e.more, e.type); } } }""", encoding="utf-8")
            (Path(d) / "More.as").write_text("package { import flash.events.Event; public class More extends Event { public var more:int; "
                                             "public function More() { super('m'); } } }", encoding="utf-8")
            out = Path(d) / "faults.json"
            subprocess.run([sys.executable, str(AS2C / "as2c.py"), "--src", d, "--out", d, "--faults", str(out), "--faults-only"], check=True,
                           stdin=subprocess.DEVNULL, capture_output=True)
            ds = json.loads(out.read_text(encoding="utf-8"))
            self.assertEqual({(x["text"], x["level"]) for x in ds if x["cause"].startswith("no such")},
                             {("BitmapData.madeUp", 3), ("TextField.madeUpToo", 2)})
            self.assertEqual(list(Path(d).glob("*.c")), [])  # --faults-only writes no C

    def test_the_script_s_own_work(self):  # Alter, Hack Slash Crawl: slow in the game's code, where no rule for drawing looks
        def script(body):
            with tempfile.TemporaryDirectory() as d:
                (Path(d) / "Main.as").write_text("""package { import flash.display.*; import flash.events.*;
                    public class Main extends Sprite { private var all:Array = []; public function Main() { addEventListener(Event.ENTER_FRAME, tick); }
                    private function tick(e:Event):void { var i:int; var j:int; var n:int; %s } } }""" % body, encoding="utf-8")
                out = Path(d) / "faults.json"
                subprocess.run([sys.executable, str(AS2C / "as2c.py"), "--src", d, "--out", d, "--faults", str(out), "--faults-only"], check=True,
                               stdin=subprocess.DEVNULL, capture_output=True)
                return {x["cause"]: x for x in json.loads(out.read_text(encoding="utf-8"))}
        pairs = "for (i = 0; i < all.length; i++) { for (j = 0; j < all.length; j++) { %s } }"
        much = script(pairs % ("if (all[i].kind.substr(0, 3) == 'mob') { n += all[j].x - all[i].x; }" * 40))
        self.assertEqual((much["script"]["level"], much["script of"]["function"]), (3, "Main.tick"))
        self.assertIn("looked up by name", much["script of"]["text"])
        self.assertEqual(script(pairs % "n += i * j;")["script"]["level"], 1)


class Report(unittest.TestCase):
    def test_the_report_of_a_new_game(self):
        """swf2game.py asks for the faults before `gen` has made build/translated: an AS1/AS2 movie ended in FileNotFoundError"""
        import faults
        with tempfile.TemporaryDirectory() as d:
            file = Path(d) / "build/translated/faults.json"
            faults.write(file, [])
            self.assertEqual(faults.read(file), [])


class Drawings(unittest.TestCase):
    """fault_drawing.py: what the movie shows without the code's doing (Happy Wheels, You Only Live Once: blurs of the timeline)"""

    @staticmethod
    def movie(filtered, frames):
        import struct
        def tag(code, b):
            return struct.pack("<HI", code << 6 | 63, len(b)) + b
        def bits(*fields):
            s = "".join(format(v & ((1 << n) - 1), "0%db" % n) for v, n in fields)
            s += "0" * (-len(s) % 8)
            return bytes(int(s[i:i + 8], 2) for i in range(0, len(s), 8))
        box = lambda w, h: bits((17, 5), (0, 17), (w * 20, 17), (0, 17), (h * 20, 17))
        shape = tag(2, struct.pack("<H", 1) + box(2000, 800) + bytes(9))
        first = tag(26, struct.pack("<BHH", 2, 1, 1)) + tag(1, b"")
        larger = tag(26, struct.pack("<BH", 5, 1) + bits((1, 1), (19, 5), (2 << 16, 19), (2 << 16, 19), (0, 1), (0, 5))) + tag(1, b"")
        clip = first + larger * (frames - 1)
        sprite = tag(39, struct.pack("<HH", 2, frames) + clip + tag(0, b""))
        blur = bytes([1, 1]) + struct.pack("<ii", 8 << 16, 8 << 16) + bytes([8])
        place = tag(70, bytes([2, 1 if filtered else 0]) + struct.pack("<HH", 1, 2) + (blur if filtered else b""))
        body = box(550, 400) + struct.pack("<HH", 30 << 8, 1) + shape + sprite + place + tag(1, b"") + tag(0, b"")
        return b"FWS" + bytes([9]) + struct.pack("<I", 8 + len(body)) + body

    def causes(self, *a):
        from fault_drawing import scan
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "m.swf"
            p.write_bytes(self.movie(*a))
            return {(f.cause, f.level) for f in scan(p)}

    def test_a_large_blur_over_what_moves(self):
        self.assertEqual(self.causes(True, 3), {("filter drawn again", 3)})

    def test_none_without_it(self):
        self.assertEqual(self.causes(False, 3), set())

    def test_what_is_left_out_is_told(self):
        """a tag that nothing here plays or draws was dropped without a word; one that is carried over is not told"""
        import struct
        from fault_drawing import scan
        tag = lambda code, b: struct.pack("<HI", code << 6 | 63, len(b)) + b
        head = lambda codec: tag(18, bytes([0, codec << 4 | 8]) + struct.pack("<H", 100))
        plain = tag(15, struct.pack("<HBH", 5, 4, 2)) + head(2) + tag(19, bytes(8))
        odd = (tag(82, bytes(8)) + tag(56, struct.pack("<HH", 1, 7) + b"Panel\0") + tag(78, struct.pack("<H", 7) + bytes(5)) + tag(71, b"shared.swf\0\1\0" + struct.pack("<HH", 1, 9) + b"x\0") +
               tag(89, b"Snd\0\0") + tag(15, struct.pack("<HBI", 5, 9, 0) + b"\0") + tag(91, struct.pack("<H", 8) + bytes(3)) + head(1) + tag(19, bytes(8)))
        for tags, want in ((plain, set()), (odd, {"9-slice scaling", "symbols of another SWF", "sound of a frame", "sound of a timeline", "font not read"})):
            body = bytes([0]) + struct.pack("<HH", 30 << 8, 1) + tags + tag(1, b"") + tag(0, b"")
            with tempfile.TemporaryDirectory() as d:
                p = Path(d) / "m.swf"
                p.write_bytes(b"FWS" + bytes([9]) + struct.pack("<I", 8 + len(body)) + body)
                found = scan(p)
            self.assertEqual({f.cause for f in found}, want)
            self.assertLessEqual({(f.area, f.level) for f in found}, {("not like Flash", 2)})
        said = " / ".join(f.text for f in found)
        for part in ("Panel", "shared.swf", "an envelope (1), an in point (1)"):
            self.assertIn(part, said)

    def test_a_still_one_is_kept(self):
        self.assertEqual(self.causes(True, 1), {("still filters", 2)})


if __name__ == "__main__":
    unittest.main()
