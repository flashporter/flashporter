// 2026-12-24: a mask is all or nothing, unless it and what it cuts are both cached as bitmaps: how transparent its fills and objects
// are does not count, nor that a child is invisible, lines cut nothing, and a picture is its whole box. The ground of You Only Live
// Once is under a rectangle of alpha 0 and was not drawn. All but the last two lines are Flash Player 32's own answers
// (the masked red's pixel at (50, 50) and at (90, 50)); the circle: a mask that is no rectangle.
package {
    import flash.display.*;

    public class T_MaskAllOrNothing {
        private static function shape(fill:Number):Sprite {
            var s:Sprite = new Sprite();
            s.graphics.beginFill(255, fill);
            s.graphics.drawRect(20, 20, 60, 60);
            return s;
        }

        private static function show(what:String, m:DisplayObject, cached:Boolean = false):void {
            var p:Sprite = new Sprite(), red:Sprite = new Sprite();
            red.graphics.beginFill(0xFF0000);
            red.graphics.drawRect(0, 0, 100, 100);
            p.addChild(red);
            p.addChild(m);
            red.cacheAsBitmap = m.cacheAsBitmap = cached;
            red.mask = m;
            var to:BitmapData = new BitmapData(100, 100, true, 0);
            to.draw(p);
            var alpha:uint = to.getPixel32(50, 50) >>> 24;
            trace(what, alpha > 124 && alpha < 130 ? "half" : alpha, to.getPixel32(90, 50) >>> 24);
        }

        public static function run():void {
            show("fill 1", shape(1));
            show("fill 0", shape(0));
            show("fill 0.5", shape(0.5));
            show("both cached, fill 0.5", shape(0.5), true);
            show("both cached, fill 0", shape(0), true);
            var line:Sprite = new Sprite();
            line.graphics.lineStyle(30, 255);
            line.graphics.moveTo(50, 10);
            line.graphics.lineTo(50, 90);
            show("line only", line);
            var bits:Sprite = new Sprite();
            bits.graphics.beginBitmapFill(new BitmapData(10, 10, true, 0));
            bits.graphics.drawRect(20, 20, 60, 60);
            show("empty bitmap fill", bits);
            show("empty Bitmap", new Bitmap(new BitmapData(80, 80, true, 0)));
            var names:Array = ["alpha 0", "alpha 0.5", "invisible"];
            for (var i:int = 0; i < 6; i++) {
                var s:Sprite = shape(1), m:Sprite = s;
                if (i < 3) {
                    m = new Sprite();
                    m.addChild(s);
                }
                if (i % 3 == 2)
                    s.visible = false;
                else
                    s.alpha = i % 3 * 0.5;
                show((i < 3 ? "child " : "mask ") + names[i % 3], m);
            }
            var round:Sprite = new Sprite();
            round.graphics.beginFill(255, 0);
            round.graphics.drawCircle(50, 50, 30);
            show("circle, fill 0", round);
            // two things in it, one of them an empty picture: no single rectangle
            var two:Sprite = new Sprite();
            two.addChild(shape(0));
            two.addChild(new Bitmap(new BitmapData(5, 5, true, 0)));
            two.getChildAt(0).x = 100;
            two.getChildAt(1).x = two.getChildAt(1).y = 48;
            show("a picture and another", two);
        }
    }
}
