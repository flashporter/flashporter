// 2026-12-24: a mask layer of a SWF's timeline cuts every object up to its clip depth, not only the last one: "a mask masks one
// object" is the rule of the property `mask`. The closing circle of the film "Bitey of Brackenwood" cut nothing but the last of 23
// layers, and another shot lost its backdrop (compared with Flash Player 32's frames, tools/pictures/flash_frames.py).
package {
    import flash.display.*;

    public class T_LayerMask {
        private static function box(x:int, colour:uint):Sprite {
            var s:Sprite = new Sprite();
            s.graphics.beginFill(colour);
            s.graphics.drawRect(x, 0, 50, 100);
            return s;
        }

        private static function show(what:String, layer:Boolean):void {
            var p:Sprite = new Sprite(), m:Sprite = new Sprite();
            m.graphics.beginFill(0);
            m.graphics.drawRect(0, 0, 100, 50);
            var a:Sprite = box(0, 0xFF0000), b:Sprite = box(50, 0x00FF00);
            p.addChild(m);
            p.addChild(a);
            p.addChild(b);
            if (layer)
                m.setMaskLayer(); // what the timeline's player does
            a.mask = m;
            b.mask = m;
            var to:BitmapData = new BitmapData(100, 100, true, 0);
            to.draw(p);
            trace(what, to.getPixel32(25, 25).toString(16), to.getPixel32(75, 25).toString(16),
                to.getPixel32(25, 75).toString(16), to.getPixel32(75, 75).toString(16), a.mask == m, b.mask == m);
        }

        public static function run():void {
            show("a timeline's layer", true);
            show("the property", false);
        }
    }
}
