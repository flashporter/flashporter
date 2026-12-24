// 2026-12-24: the blend mode of an object with a filter is for the filtered picture: it is drawn normally into a layer of its own,
// filtered, and that is blended with what is below. Ours used the mode inside the filter's empty layer: Happy Wheels' spotlights were
// white on the PC and black on the console. The colours are Flash Player 32's own answers, at (50, 50), at the blurred edge (20, 50)
// and beside it (5, 50); 3 of 255 off is let pass (the blur's rounding).
package {
    import flash.display.*;
    import flash.filters.BlurFilter;

    public class T_FilterBlend {
        private static const FLASH:Array = [
            ["plain", "normal", 0xc0a020, 0xc0a020, 0x406080],
            ["plain", "multiply", 0x303c10, 0x303c10, 0x406080],
            ["plain", "overlay", 0x607820, 0x607820, 0x406080],
            ["plain", "hardlight", 0xa08820, 0xa08820, 0x406080],
            ["plain", "add", 0xffffa0, 0xffffa0, 0x406080],
            ["plain", "screen", 0xcfc38f, 0xcfc38f, 0x406080],
            ["plain", "subtract", 0x000060, 0x000060, 0x406080],
            ["plain", "difference", 0x804060, 0x804060, 0x406080],
            ["plain", "darken", 0x406020, 0x406020, 0x406080],
            ["plain", "lighten", 0xc0a080, 0xc0a080, 0x406080],
            ["plain", "invert", 0xbf9f7f, 0xbf9f7f, 0x406080],
            ["filter", "normal", 0xc0a020, 0x908844, 0x406080],
            ["filter", "multiply", 0x303c10, 0x36493a, 0x406080],
            ["filter", "overlay", 0x607820, 0x546f44, 0x406080],
            ["filter", "hardlight", 0xa08820, 0x7c7944, 0x406080],
            ["filter", "add", 0xffffa0, 0xb8c494, 0x406080],
            ["filter", "screen", 0xcfc38f, 0x999e89, 0x406080],
            ["filter", "subtract", 0x000060, 0x00006c, 0x406080],
            ["filter", "difference", 0x804060, 0x684c6c, 0x406080],
            ["filter", "darken", 0x406020, 0x406044, 0x406080],
            ["filter", "lighten", 0xc0a080, 0x908880, 0x406080],
            ["filter", "invert", 0xbf9f7f, 0x8f877f, 0x406080],
            ["child", "normal", 0xc0a020, 0x908844, 0x406080],
            ["child", "multiply", 0x303c10, 0x36493a, 0x406080],
            ["child", "overlay", 0x607820, 0x546f44, 0x406080],
            ["child", "hardlight", 0xa08820, 0x7c7944, 0x406080],
            ["child", "add", 0xffffa0, 0xb8c494, 0x406080],
            ["child", "screen", 0xcfc38f, 0x999e89, 0x406080],
            ["child", "subtract", 0x000060, 0x00006c, 0x406080],
            ["child", "difference", 0x804060, 0x684c6c, 0x406080],
            ["child", "darken", 0x406020, 0x406044, 0x406080],
            ["child", "lighten", 0xc0a080, 0x908880, 0x406080],
            ["child", "invert", 0xbf9f7f, 0x8f877f, 0x406080],
            ["alpha", "normal", 0x808050, 0x687462, 0x406080],
            ["alpha", "multiply", 0x384e48, 0x3b555d, 0x406080],
            ["alpha", "overlay", 0x506c50, 0x4a6762, 0x406080],
            ["alpha", "hardlight", 0x707450, 0x5e6d62, 0x406080],
            ["alpha", "add", 0xa0b090, 0x7c928a, 0x406080],
            ["alpha", "screen", 0x879187, 0x6c7f84, 0x406080],
            ["alpha", "subtract", 0x001070, 0x042e76, 0x406080],
            ["alpha", "difference", 0x605070, 0x545676, 0x406080],
            ["alpha", "darken", 0x406050, 0x406062, 0x406080],
            ["alpha", "lighten", 0x808080, 0x687480, 0x406080],
            ["alpha", "invert", 0x7f7f7f, 0x67737f, 0x406080]];

        // the same with nothing (0) or a half transparent box (0.5) below, with the alpha
        private static const CLEAR:Array = [
            ["plain", "normal", 0, 0xffc0a020, 0xffc0a020, 0x0],
            ["plain", "multiply", 0, 0xffc0a020, 0xffc0a020, 0x0],
            ["plain", "overlay", 0, 0xffc0a020, 0xffc0a020, 0x0],
            ["plain", "hardlight", 0, 0xffbf9f20, 0xffbf9f20, 0x0],
            ["plain", "add", 0, 0xffc0a020, 0xffc0a020, 0x0],
            ["plain", "screen", 0, 0xffc0a020, 0xffc0a020, 0x0],
            ["plain", "subtract", 0, 0xff000000, 0xff000000, 0x0],
            ["plain", "difference", 0, 0xffc0a020, 0xffc0a020, 0x0],
            ["plain", "darken", 0, 0xffc0a020, 0xffc0a020, 0x0],
            ["plain", "lighten", 0, 0xffc0a020, 0xffc0a020, 0x0],
            ["plain", "invert", 0, 0xffffffff, 0xffffffff, 0x0],
            ["alpha", "normal", 0, 0x7fc1a120, 0x4fc2a120, 0x0],
            ["alpha", "multiply", 0, 0x7fc1a120, 0x4fc2a120, 0x0],
            ["alpha", "overlay", 0, 0x7fc1a120, 0x4fc2a120, 0x0],
            ["alpha", "hardlight", 0, 0x7fbf9f20, 0x4fbe9e20, 0x0],
            ["alpha", "add", 0, 0x7fc1a120, 0x4fc2a120, 0x0],
            ["alpha", "screen", 0, 0x7fc1a120, 0x4fc2a120, 0x0],
            ["alpha", "subtract", 0, 0x7f000000, 0x4f000000, 0x0],
            ["alpha", "difference", 0, 0x7fc1a120, 0x4fc2a120, 0x0],
            ["alpha", "darken", 0, 0x7fc1a120, 0x4fc2a120, 0x0],
            ["alpha", "lighten", 0, 0x7fc1a120, 0x4fc2a120, 0x0],
            ["alpha", "invert", 0, 0x7fffffff, 0x4fffffff, 0x0],
            ["plain", "normal", 0.5, 0xffc0a020, 0xffc0a020, 0x7f406080],
            ["plain", "multiply", 0.5, 0xff786e18, 0xff786e18, 0x7f406080],
            ["plain", "overlay", 0.5, 0xff908c20, 0xff908c20, 0x7f406080],
            ["plain", "hardlight", 0.5, 0xffb09420, 0xffb09420, 0x7f406080],
            ["plain", "add", 0.5, 0xffe0d060, 0xffe0d060, 0x7f406080],
            ["plain", "screen", 0.5, 0xffc7b157, 0xffc7b157, 0x7f406080],
            ["plain", "subtract", 0.5, 0xff000020, 0xff000020, 0x7f406080],
            ["plain", "difference", 0.5, 0xffa07040, 0xffa07040, 0x7f406080],
            ["plain", "darken", 0.5, 0xff808020, 0xff808020, 0x7f406080],
            ["plain", "lighten", 0.5, 0xffc0a050, 0xffc0a050, 0x7f406080],
            ["plain", "invert", 0.5, 0xffdfcfbf, 0xffdfcfbf, 0x7f406080],
            ["alpha", "normal", 0.5, 0xbe968b40, 0xa67e7f53, 0x7f406080],
            ["alpha", "multiply", 0.5, 0xbe666a3b, 0xa65b674e, 0x7f406080],
            ["alpha", "overlay", 0.5, 0xbe767e40, 0xa6677653, 0x7f406080],
            ["alpha", "hardlight", 0.5, 0xbe8b8340, 0xa6767953, 0x7f406080],
            ["alpha", "add", 0.5, 0xfe808050, 0xce72795b, 0x7f406080],
            ["alpha", "screen", 0.5, 0xbe9a9664, 0xa681876d, 0x7f406080],
            ["alpha", "subtract", 0.5, 0xfe000030, 0xce000043, 0x7f406080],
            ["alpha", "difference", 0.5, 0xbe816b56, 0xa66f6862, 0x7f406080],
            ["alpha", "darken", 0.5, 0xbe6b7640, 0xa65f7053, 0x7f406080],
            ["alpha", "lighten", 0.5, 0xbe968b60, 0xa67e7f6a, 0x7f406080],
            ["alpha", "invert", 0.5, 0xbeaaaaaa, 0xa68c959e, 0x7f406080]];

        // premultiplied: a colour with little alpha is known only roughly
        private static function offClear(a:uint, b:uint):int {
            var most:int = Math.abs(int(a >>> 24) - int(b >>> 24));
            for (var s:int = 0; s < 24; s += 8)
                most = Math.max(most, Math.abs(int((a >> s) & 255) * int(a >>> 24) - int((b >> s) & 255) * int(b >>> 24)) / 255);
            return most;
        }

        private static function off(a:uint, b:uint):int {
            var most:int = 0;
            for (var s:int = 0; s < 24; s += 8)
                most = Math.max(most, Math.abs(int((a >> s) & 255) - int((b >> s) & 255)));
            return most;
        }

        private static function box(color:uint, at:int, size:int):Sprite {
            var s:Sprite = new Sprite();
            s.graphics.beginFill(color);
            s.graphics.drawRect(at, at, size, size);
            return s;
        }

        public static function run():void {
            var good:int = 0;
            for each (var row:Array in FLASH) {
                var p:Sprite = new Sprite(), m:Sprite = box(0xC0A020, 20, 60);
                if (row[0] == "child") {
                    var k:Sprite = m;
                    m = new Sprite();
                    m.addChild(k);
                }
                p.addChild(box(0x406080, 0, 100));
                p.addChild(m);
                m.blendMode = row[1];
                if (row[0] != "plain")
                    m.filters = [new BlurFilter(4, 4, 1)];
                if (row[0] == "alpha")
                    m.alpha = 0.5;
                for (var again:int = 0; again < 3; again++) { // (kept pictures too)
                    var to:BitmapData = new BitmapData(100, 100, true, 0);
                    to.draw(p);
                    var a:uint = to.getPixel(50, 50), b:uint = to.getPixel(20, 50), c:uint = to.getPixel(5, 50);
                    if (off(a, row[2]) <= 3 && off(b, row[3]) <= 3 && off(c, row[4]) <= 3)
                        good++;
                    else
                        trace(row[0], row[1], again, a.toString(16), b.toString(16), c.toString(16), "Flash:", row[2].toString(16), row[3].toString(16),
                            row[4].toString(16));
                }
            }
            trace(good, "of", FLASH.length * 3);
            good = 0;
            for each (row in CLEAR) {
                p = new Sprite();
                m = box(0xC0A020, 20, 60);
                var back:Sprite = new Sprite();
                back.graphics.beginFill(0x406080, row[2]);
                back.graphics.drawRect(0, 0, 100, 100);
                p.addChild(back);
                p.addChild(m);
                m.blendMode = row[1];
                if (row[0] == "alpha") {
                    m.filters = [new BlurFilter(4, 4, 1)];
                    m.alpha = 0.5;
                }
                to = new BitmapData(100, 100, true, 0);
                to.draw(p);
                a = to.getPixel32(50, 50);
                b = to.getPixel32(20, 50);
                c = to.getPixel32(5, 50);
                if (offClear(a, row[3]) <= 3 && offClear(b, row[4]) <= 3 && offClear(c, row[5]) <= 3)
                    good++;
                else
                    trace(row[0], row[1], row[2], a.toString(16), b.toString(16), c.toString(16), "Flash:", row[3].toString(16), row[4].toString(16),
                        row[5].toString(16));
            }
            trace(good, "of", CLEAR.length);
        }
    }
}
