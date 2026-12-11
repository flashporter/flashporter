// 2026-12-11: copyPixels from a transparent bitmap to an opaque one without mergeAlpha wrote the source's
// colours over the target with alpha 255: Naya's Quest's bitmap fonts (transparent white around the
// letters) came out as white blocks. Flash blends there: the target has no alpha to take (Ruffle
// core/src/bitmap/operations.rs copy_pixels: blends when (source_transparency && !transparency) ||
// merge_alpha). A transparent target is still overwritten.
package {
	import flash.display.BitmapData;
	import flash.geom.Point;

	public class T_CopyPixelsOpaque {
		public static function run():void {
			var letter:BitmapData = new BitmapData(3, 1, true, 0x00FFFFFF);
			letter.setPixel32(1, 0, 0xFF112233);
			letter.setPixel32(2, 0, 0x80FF0000);

			var opaque:BitmapData = new BitmapData(3, 1, false, 0x204060);
			opaque.copyPixels(letter, letter.rect, new Point(0, 0));
			trace(opaque.getPixel32(0, 0).toString(16), opaque.getPixel32(1, 0).toString(16));
			var half:uint = opaque.getPixel32(2, 0);
			trace(half >>> 24, ((half >> 16) & 255) > 0x80, ((half >> 8) & 255) < 0x40, (half & 255) < 0x60);

			var clear:BitmapData = new BitmapData(3, 1, true, 0xFF204060);
			clear.copyPixels(letter, letter.rect, new Point(0, 0));
			trace(clear.getPixel32(0, 0) >>> 24, clear.getPixel32(1, 0).toString(16), clear.getPixel32(2, 0) >>> 24);
		}
	}
}
