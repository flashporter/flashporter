// A masked picture too large to be kept is put together in pieces on the CPU too: three pictures as large as the stage at once were
// 5.6 MB, and the end of Battle Panic's first battle (Azahar, 64 MB, 2026-12-24). The pieces show no line and no picture made for
// them is as large as the whole.
package {
    import flash.display.BitmapData;
    import flash.display.DisplayObject;
    import flash.display.Sprite;
    public class T_MaskPieces {
        public static function run():void {
            var parent:Sprite = new Sprite(), big:Sprite = new Sprite(), hole:Sprite = new Sprite();
            big.graphics.beginFill(0x3060C0);
            big.graphics.drawRect(0, 0, 800, 600);
            big.graphics.endFill();
            hole.graphics.beginFill(0);
            hole.graphics.drawCircle(400, 300, 290);
            hole.graphics.endFill();
            parent.addChild(big);
            parent.addChild(hole);
            big.mask = hole;
            var bd:BitmapData = new BitmapData(800, 600, false, 0xFFFFFFFF);
            DisplayObject.layersBegin();
            bd.draw(parent);
            var inside:int = 0, outside:int = 0, wrong:int = 0;
            for (var y:int = 0; y < 600; y++) {
                for (var x:int = 0; x < 800; x++) {
                    var d:Number = Math.sqrt((x - 399.5) * (x - 399.5) + (y - 299.5) * (y - 299.5));
                    var c:uint = bd.getPixel(x, y);
                    if (d < 286) {
                        inside++;
                        if (c != 0x3060C0) wrong++;
                    } else if (d > 294) {
                        outside++;
                        if (c != 0xFFFFFF) wrong++;
                    }
                }
            }
            trace(inside > 250000, outside > 200000, wrong);
            trace(DisplayObject.largestCut() < 800 * 600 / 2);
        }
    }
}
