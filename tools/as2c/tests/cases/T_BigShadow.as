// An object too large to be filtered whole keeps its shadow: made small once, drawn below the sharp object
// (Lume's key ring and wires fill the stage and had none, 2026-12-22)
package {
    import flash.display.BitmapData;
    import flash.display.DisplayObject;
    import flash.display.Sprite;
    import flash.filters.BevelFilter;
    import flash.filters.ConvolutionFilter;
    import flash.filters.DropShadowFilter;
    import flash.filters.GlowFilter;
    import flash.filters.GradientBevelFilter;
    public class T_BigShadow {
        private static function shown(parent:Sprite, bd:BitmapData):void {
            DisplayObject.layersBegin();
            bd.fillRect(bd.rect, 0xFFFFFFFF);
            bd.draw(parent);
        }
        private static function dark(bd:BitmapData, x:int, y:int):String {
            var v:int = bd.getPixel(x, y) & 0xFF;
            return v > 250 ? "white" : v < 120 ? "dark" : "between";
        }
        public static function run():void {
            var parent:Sprite = new Sprite(), big:Sprite = new Sprite();
            parent.addChild(big);
            big.graphics.beginFill(0xFF0000);
            big.graphics.drawRect(20, 20, 600, 100);
            big.graphics.drawRect(20, 400, 600, 100);
            big.graphics.endFill();
            var bd:BitmapData = new BitmapData(700, 600, false, 0xFFFFFFFF);
            big.filters = [new DropShadowFilter(24, 90, 0, 1, 4, 4, 1)];
            shown(parent, bd);
            shown(parent, bd);
            // the object, its shadow 24 pixels below it, nothing further down
            trace(bd.getPixel(300, 60).toString(16), bd.getPixel(300, 119).toString(16));
            trace(dark(bd, 300, 132), dark(bd, 300, 160), dark(bd, 300, 512), dark(bd, 300, 540), dark(bd, 300, 10));
            // moved: the same picture goes with it
            big.y = 30;
            shown(parent, bd);
            trace(dark(bd, 300, 162), dark(bd, 300, 190), bd.getPixel(300, 149).toString(16));
            // half as visible, half as dark
            big.alpha = 0.5;
            shown(parent, bd);
            trace(dark(bd, 300, 162));
            big.alpha = 1;
            // no filter, no shadow; a glow lies all round
            big.filters = [];
            shown(parent, bd);
            shown(parent, bd);
            trace(dark(bd, 300, 162));
            big.filters = [new GlowFilter(0, 1, 24, 24, 4)];
            shown(parent, bd);
            shown(parent, bd);
            trace(dark(bd, 300, 153), dark(bd, 300, 47), dark(bd, 300, 200));
            // a filter that leaves the object itself out ("knockout"): at once, the first time as well. The hill of littleFoot's night,
            // a black shape whose edges only are to be seen, hid all that is behind it (2026-12-25)
            var hollow:Array = [new GradientBevelFilter(6, 90, [0x0000FF, 0x0000FF, 0x000000], [1, 0, 1], [0, 128, 255], 12, 12, 4, 1, "full", true),
                new DropShadowFilter(24, 90, 0, 1, 4, 4, 1, 1, false, true), new DropShadowFilter(24, 90, 0, 1, 4, 4, 1, 1, false, false, true)];
            for each (var one:Object in hollow) {
                big.filters = [one];
                shown(parent, bd);
                var first:String = bd.getPixel(300, 100).toString(16);
                shown(parent, bd);
                trace(first, bd.getPixel(300, 100).toString(16), bd.getPixel(300, 66).toString(16), dark(bd, 300, 160), dark(bd, 300, 146), bd.getPixel(300, 50) != 0xFFFFFF);
            }
            // a gradient of other colours is another picture, of a large object and of a small one (its settings were in no key)
            var little:Sprite = new Sprite();
            parent.addChild(little);
            little.graphics.beginFill(0xFF0000);
            little.graphics.drawRect(20, 220, 60, 60);
            little.graphics.endFill();
            for each (var tint:uint in [0x00FF00, 0x0000FF]) {
                big.filters = little.filters = [new GradientBevelFilter(6, 90, [tint, tint, 0x000000], [1, 0, 1], [0, 128, 255], 12, 12, 4, 1, "full", true)];
                shown(parent, bd);
                shown(parent, bd);
                trace(bd.getPixel(300, 148).toString(16), bd.getPixel(50, 278).toString(16));
            }
            // (a bevel's kind, and a filter that tells no key of its own)
            big.filters = [];
            for each (var kind:String in ["inner", "outer"]) {
                little.filters = [new BevelFilter(8, 90, 0x000000, 1, 0x000000, 1, 12, 12, 4, 1, kind)];
                shown(parent, bd);
                shown(parent, bd);
                trace(kind, bd.getPixel(50, 278).toString(16));
            }
            for each (var way:int in [1, 0]) {
                little.filters = [new ConvolutionFilter(1, 1, [way], 1, 0, true)];
                shown(parent, bd);
                shown(parent, bd);
                trace(bd.getPixel(50, 250).toString(16));
            }
            parent.removeChild(little);
            // what a filter paints on the object: its lower edge is darker, its middle as it was
            for each (one in [new DropShadowFilter(0, 90, 0, 1, 24, 24, 4, 1, true), new GlowFilter(0, 1, 24, 24, 4, 1, true),
                    new BevelFilter(8, 90, 0x000000, 1, 0x000000, 1, 12, 12, 4)]) {
                big.filters = [one];
                shown(parent, bd);
                shown(parent, bd);
                trace((bd.getPixel(300, 146) >> 16) < 160, bd.getPixel(300, 100).toString(16), bd.getPixel(300, 160).toString(16));
            }
        }
    }
}
