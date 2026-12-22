// An object too large to be filtered whole keeps its shadow: made small once, drawn below the sharp object
// (Lume's key ring and wires fill the stage and had none, 2026-12-22)
package {
    import flash.display.BitmapData;
    import flash.display.DisplayObject;
    import flash.display.Sprite;
    import flash.filters.DropShadowFilter;
    import flash.filters.GlowFilter;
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
        }
    }
}
