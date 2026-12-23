// 2026-12-23: blendMode "layer" was drawn like "normal", so an "erase" or "alpha" child cut what lay BELOW the object instead
// of the object itself. Demons vs Fairyland darkens the map with such a layer and erases the range of the chosen tower from it:
// the range came out black on the console and as dark as the rest on the PC. Flash puts a layer together in a picture of its own.
package {
    import flash.display.Bitmap;
    import flash.display.BitmapData;
    import flash.display.Sprite;

    public class T_LayerErase {
        private static function box(x:int, y:int, w:int, h:int, color:uint, alpha:Number):Sprite {
            var s:Sprite = new Sprite();
            s.graphics.beginFill(color, alpha);
            s.graphics.drawRect(x, y, w, h);
            s.graphics.endFill();
            return s;
        }

        // a colour as "background", "covered" or its value
        private static function at(bd:BitmapData, x:int, y:int):String {
            var c:uint = bd.getPixel(x, y);
            return c == 0x808080 ? "background" : c == 0 ? "covered" : c.toString(16);
        }

        private static function scene(layer:String, cut:String, bitmap:Boolean, alpha:Number):BitmapData {
            var root:Sprite = new Sprite(), group:Sprite = new Sprite(), cutter:Sprite = new Sprite();
            group.addChild(box(0, 0, 40, 40, 0, 1));
            // the blend mode is the holder's, the picture is a child of it, as in the game
            if (bitmap) {
                var b:Bitmap = new Bitmap(new BitmapData(10, 10, true, 0xFF00FF00));
                b.x = b.y = 15;
                cutter.addChild(b);
            } else {
                cutter.addChild(box(15, 15, 10, 10, 0x00FF00, 1));
            }
            cutter.blendMode = cut;
            group.addChild(cutter);
            group.blendMode = layer;
            group.alpha = alpha;
            root.addChild(group);
            var bd:BitmapData = new BitmapData(50, 50, false, 0x808080);
            bd.draw(root);
            return bd;
        }

        public static function run():void {
            for each (var bitmap:Boolean in [true, false]) {
                var bd:BitmapData = scene("layer", "erase", bitmap, 1);
                trace("erase", at(bd, 5, 5), at(bd, 20, 20), at(bd, 45, 45));
                bd = scene("layer", "alpha", bitmap, 1);
                trace("alpha", at(bd, 5, 5), at(bd, 20, 20), at(bd, 45, 45));
                // the group's own alpha counts for the picture it makes, not for how much is erased
                bd = scene("layer", "erase", bitmap, 0.5);
                trace("half", (bd.getPixel(5, 5) & 0xFF) < 0x48 && (bd.getPixel(5, 5) & 0xFF) > 0x38, at(bd, 20, 20), at(bd, 45, 45));
                // without "layer" an opaque picture has no alpha to change
                bd = scene("normal", "erase", bitmap, 1);
                trace("no layer", at(bd, 5, 5), at(bd, 20, 20), at(bd, 45, 45));
            }
        }
    }
}
