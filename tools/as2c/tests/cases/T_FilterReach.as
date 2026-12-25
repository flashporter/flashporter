// What a filter paints outside its object is not cut: a glow of a child under a filter or a mask of its parent (the Dashkin's moon, whose
// clip has a blur of 0), and one that reaches further than 64 pixels (its sun, blur 86 three times). Both were cut to a square, the
// real Flash Player shows them round (2026-12-25)
package {
    import flash.display.BitmapData;
    import flash.display.DisplayObject;
    import flash.display.Sprite;
    import flash.filters.BlurFilter;
    import flash.filters.GlowFilter;
    public class T_FilterReach {
        private static function shown(parent:Sprite, bd:BitmapData):void {
            DisplayObject.layersBegin();
            bd.fillRect(bd.rect, 0xFF000000);
            bd.draw(parent);
        }
        private static function box(x:int, y:int, w:int, h:int):Sprite {
            var s:Sprite = new Sprite();
            s.graphics.beginFill(0xFF0000);
            s.graphics.drawRect(x, y, w, h);
            s.graphics.endFill();
            return s;
        }
        private static function lit(bd:BitmapData, x:int, y:int):Boolean { return (bd.getPixel(x, y) & 0xFF00) > 0x0800; }
        public static function run():void {
            var bd:BitmapData = new BitmapData(300, 280, false, 0xFF000000);
            var stage:Sprite = new Sprite(), parent:Sprite = new Sprite(), moon:Sprite = box(100, 100, 40, 40);
            stage.addChild(parent);
            parent.addChild(moon);
            moon.filters = [new GlowFilter(0x00FF00, 1, 20, 20, 4, 1)];
            shown(stage, bd);
            trace("alone", lit(bd, 146, 120), lit(bd, 120, 94), lit(bd, 170, 120));
            for each (var blur:Number in [0, 1, 3]) {
                parent.filters = [new BlurFilter(blur, blur, 1)];
                for (var i:int = 0; i < 3; i++) {
                    shown(stage, bd);
                    trace("under a blur of", blur, lit(bd, 146, 120), lit(bd, 120, 94), lit(bd, 170, 120));
                }
            }
            parent.filters = [];
            var hole:Sprite = new Sprite();
            hole.graphics.beginFill(0);
            hole.graphics.drawCircle(120, 120, 90);
            hole.graphics.endFill();
            stage.addChild(hole);
            parent.mask = hole;
            shown(stage, bd);
            trace("under a mask", lit(bd, 146, 120), lit(bd, 120, 94), lit(bd, 170, 120));
            parent.mask = null;
            stage.removeChild(hole);
            // far: 86 / 2 three times, 129 pixels
            var sun:Sprite = box(130, 120, 40, 40);
            stage.removeChild(parent);
            stage.addChild(sun);
            sun.filters = [new GlowFilter(0x00FF00, 1, 86, 86, 8, 3)];
            for (i = 0; i < 3; i++) {
                shown(stage, bd);
                trace("far", lit(bd, 175, 140), lit(bd, 232, 140), lit(bd, 238, 140), lit(bd, 150, 50));
            }
        }
    }
}
