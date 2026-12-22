// 2026-12-22, Battle Panic: bitmapData.draw(clip.background), a source whose type the program does not give. It was taken for
// a BitmapData: nothing was drawn and the game's screens had a white background.
package {
    import flash.display.BitmapData;
    import flash.display.MovieClip;
    import flash.display.Shape;
    import flash.geom.Matrix;

    public class T_DrawUntyped {
        public static function run():void {
            var shape:Shape = new Shape();
            shape.graphics.beginFill(0x336699);
            shape.graphics.drawRect(1, 1, 4, 4);
            shape.graphics.endFill();
            var clip:MovieClip = new MovieClip();
            clip.background = shape;
            var bmd:BitmapData = new BitmapData(8, 8, true, 0);
            bmd.draw(clip.background);
            trace(bmd.getPixel32(2, 2).toString(16), bmd.getPixel32(6, 6).toString(16));
            bmd.draw(clip.background, new Matrix(1, 0, 0, 1, 3, 3));
            trace(bmd.getPixel32(6, 6).toString(16));
            clip.background = new BitmapData(8, 8, true, 0xFF102030);
            bmd.draw(clip.background, null, null, null, null, false);
            trace(bmd.getPixel32(2, 2).toString(16));
            var o:Object = shape;
            bmd.draw(o);
            trace(bmd.getPixel32(2, 2).toString(16), bmd.getPixel32(0, 0).toString(16));
        }
    }
}
