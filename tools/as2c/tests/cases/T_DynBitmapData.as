// 2026-12-11: a BitmapData kept in an Array is untyped, and its members are read at run time. Naya's
// Quest's bitmap font does `templetter.copyPixels(bfont[cur], bfont[cur].rect, tl)` and
// `bfont[cur].colorTransform(rect, ct)`: only width, height and transparent were known by name, so `rect`
// came back as nothing and the program crashed (a Rectangle copied from a null pointer), and the methods
// were "no such method".
package {
	import flash.display.BitmapData;
	import flash.geom.ColorTransform;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class T_DynBitmapData {
		public static function run():void {
			var letters:Array = [];
			var letter:BitmapData = new BitmapData(4, 5, true, 0);
			letter.setPixel32(1, 2, 0xFF112233);
			letters.push(letter);

			trace(letters[0].width, letters[0].height, letters[0].transparent);
			trace(letters[0].rect.x, letters[0].rect.y, letters[0].rect.width, letters[0].rect.height);

			var target:BitmapData = new BitmapData(4, 5, true, 0);
			target.copyPixels(letters[0], letters[0].rect, new Point(0, 0));
			trace(target.getPixel32(1, 2).toString(16));

			var area:Rectangle = letters[0].rect;
			trace(area.width * area.height);

			var any:Array = [new BitmapData(4, 5, true, 0)];
			any[0].copyPixels(letters[0], letters[0].rect, new Point(0, 0));
			trace(any[0].getPixel32(1, 2).toString(16), any[0].getPixel(1, 2).toString(16));
			any[0].colorTransform(any[0].rect, new ColorTransform(1, 1, 1, 1, 0x10, 0, 0, 0));
			trace(any[0].getPixel32(1, 2).toString(16));
			any[0].fillRect(new Rectangle(0, 0, 2, 2), 0xFF445566);
			trace(any[0].getPixel32(0, 0).toString(16));
			any[0].setPixel32(3, 4, 0xFF010203);
			any[0].setPixel32(2, 4, 0xFF000000); // setPixel keeps the alpha: at alpha 0 the colour is lost, as in Flash
			any[0].setPixel(2, 4, 0x040506);
			trace(any[0].getPixel32(3, 4).toString(16), any[0].getPixel(2, 4).toString(16));

			var copy:Object = any[0].clone();
			trace(copy.width, copy.height, copy.getPixel32(0, 0).toString(16));
			copy.dispose();
		}
	}
}
