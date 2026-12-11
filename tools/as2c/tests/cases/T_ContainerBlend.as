// 2026-12-11: the blendMode of a Sprite or MovieClip was dropped when it was drawn: only a Bitmap applied its own.
// A SWF places a dirt overlay over a white panel with "screen" on its sprite (Microputt): the panel came out black.
// Flash composites the container with its blend mode; one picture in it gives these values.
package {
    import flash.display.Bitmap;
    import flash.display.BitmapData;
    import flash.display.SimpleButton;
    import flash.display.Sprite;

    public class T_ContainerBlend {
        private static function pixel(blend:String, color:uint):String {
            var root:Sprite = new Sprite();
            var holder:Sprite = new Sprite();
            holder.addChild(new Bitmap(new BitmapData(4, 4, false, color)));
            holder.blendMode = blend;
            root.addChild(holder);
            var target:BitmapData = new BitmapData(4, 4, false, 0x808080);
            target.draw(root);
            return target.getPixel(1, 1).toString(16);
        }

        // a button's mode, too (Microputt's sound and info buttons are placed with one)
        private static function button():String {
            var root:Sprite = new Sprite();
            var b:SimpleButton = new SimpleButton(new Bitmap(new BitmapData(4, 4, false, 0xFF0000)));
            b.blendMode = "multiply";
            root.addChild(b);
            var target:BitmapData = new BitmapData(4, 4, false, 0x808080);
            target.draw(root);
            return target.getPixel(1, 1).toString(16);
        }

        public static function run():void {
            trace(button());
            trace(pixel("normal", 0xFF0000));
            trace(pixel("multiply", 0xFF0000));
            trace(pixel("screen", 0x000000));
            trace(pixel("add", 0x204060));
        }
    }
}
