package {
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.geom.Matrix;
	import flash.geom.Rectangle;

	/** 2026-12-24: BitmapData.drawWithQuality (Flash Player 11.3) was missing. It is draw here: the engine has one quality. OpenFL's
	 * does the same but for LOW, which has no smoothing there; its own test only asks that it is there. */
	public class T_DrawWithQuality {
		private static function quality():String { trace("asked"); return "low"; }

		public static function run():void {
			var s:Shape = new Shape(), b:BitmapData = new BitmapData(4, 4, true, 0), src:BitmapData = new BitmapData(2, 2, true, 0xFF0000FF);
			s.graphics.beginFill(0xFF0000);
			s.graphics.drawRect(0, 0, 2, 2);
			b.drawWithQuality(s, null, null, null, null, false, quality());
			trace(b.getPixel32(1, 1).toString(16), b.getPixel32(2, 2).toString(16));
			b.drawWithQuality(src, new Matrix(1, 0, 0, 1, 2, 2), null, null, new Rectangle(2, 2, 1, 1), false, "best");
			trace(b.getPixel32(2, 2).toString(16), b.getPixel32(3, 3).toString(16));
			b.drawWithQuality(src);
			trace(b.getPixel32(0, 0).toString(16));
		}
	}
}
