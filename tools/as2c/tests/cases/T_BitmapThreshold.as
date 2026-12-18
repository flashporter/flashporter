package {
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	/** 2026-12-18, Big Pixel Racing's PixelReplacer: it recolours a car's picture with BitmapData.threshold("==", ...). The
	 * engine had no threshold: "no such method" and the car kept its first colours. */
	public class T_BitmapThreshold {
		public static function run():void {
			var src:BitmapData = new BitmapData(4, 1, true, 0xFF000000);
			src.setPixel32(0, 0, 0xFFFF0000);
			src.setPixel32(1, 0, 0xFF00FF00);
			src.setPixel32(2, 0, 0xFFFF0000);
			src.setPixel32(3, 0, 0xFF804000);
			var dst:BitmapData = new BitmapData(4, 1, true, 0xFF000000);
			var rect:Rectangle = new Rectangle(0, 0, 4, 1);
			var n:uint = dst.threshold(src, rect, new Point(0, 0), "==", 0xFFFF0000, 0xFF0000FF, 0xFFFFFFFF, false);
			trace(n, dst.getPixel32(0, 0).toString(16), dst.getPixel32(1, 0).toString(16), dst.getPixel32(2, 0).toString(16), dst.getPixel32(3, 0).toString(16));
			// copySource: what does not match is copied
			var dst2:BitmapData = new BitmapData(4, 1, true, 0xFFFFFFFF);
			n = dst2.threshold(src, rect, new Point(0, 0), "==", 0xFFFF0000, 0xFF0000FF, 0xFFFFFFFF, true);
			trace(n, dst2.getPixel32(0, 0).toString(16), dst2.getPixel32(1, 0).toString(16), dst2.getPixel32(3, 0).toString(16));
			// a mask looks at the red channel only; ">=" at the value
			var dst3:BitmapData = new BitmapData(4, 1, true, 0xFF000000);
			n = dst3.threshold(src, rect, new Point(0, 0), ">=", 0x00800000, 0xFFFFFFFF, 0x00FF0000, false);
			trace(n, dst3.getPixel32(0, 0).toString(16), dst3.getPixel32(1, 0).toString(16), dst3.getPixel32(3, 0).toString(16));
		}
	}
}
