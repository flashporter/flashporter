package {
	import flash.display.BitmapData;
	import flash.display.Shape;

	/** 2026-12-24: Graphics.drawRoundRectComplex was missing (Scylla draws its panels with it), and drawRoundRect made a corner
	 * of one curve, which lies outside the circle: at 45 degrees a corner of radius r began at 0.25 r where a circle begins at
	 * 1 - sin 45 = 0.293 r. Flash draws a corner as two curves (OpenFL's Graphics.drawRoundRectComplex and mx.utils.GraphicsUtil
	 * have the numbers), so the pixels below are the circle's, a pixel away from its edge. */
	public class T_RoundRect {
		private static function picture(s:Shape):BitmapData {
			var b:BitmapData = new BitmapData(200, 200, true, 0);
			b.draw(s);
			return b;
		}

		// is the pixel k steps in from each corner along its diagonal filled: top left, top right, bottom left, bottom right
		private static function corners(b:BitmapData, k:int, w:int, h:int):String {
			return [b.getPixel(k, k) != 0, b.getPixel(w - 1 - k, k) != 0, b.getPixel(k, h - 1 - k) != 0, b.getPixel(w - 1 - k, h - 1 - k) != 0].join(" ");
		}

		public static function run():void {
			// radius 80: the circle is 23.4 pixels in, one curve was 20 in
			var s:Shape = new Shape();
			s.graphics.beginFill(0xFF0000);
			s.graphics.drawRoundRect(0, 0, 200, 200, 160);
			s.graphics.endFill();
			var b:BitmapData = picture(s);
			trace(corners(b, 21, 200, 200), "|", corners(b, 25, 200, 200), "|", b.getPixel(100, 0) != 0, b.getPixel(0, 100) != 0, b.getPixel(100, 100) != 0);
			trace(s.width, s.height);

			// four radii: 0, 20 (5.9 in), 40 (11.7), 80 (23.4)
			s = new Shape();
			s.graphics.beginFill(0x0000FF);
			s.graphics.drawRoundRectComplex(0, 0, 200, 160, 0, 20, 40, 80);
			s.graphics.endFill();
			b = picture(s);
			for each (var k:int in [0, 4, 7, 10, 13, 22, 25])
				trace(k, corners(b, k, 200, 160));
			trace(s.width, s.height, s.hitTestPoint(1, 1, true), s.hitTestPoint(198, 158, true));

			// nothing for a size that is not above 0
			s = new Shape();
			s.graphics.beginFill(0x0000FF);
			s.graphics.drawRoundRectComplex(0, 0, 0, 50, 5, 5, 5, 5);
			s.graphics.drawRoundRectComplex(0, 0, 50, -1, 5, 5, 5, 5);
			trace(s.width, s.height);
			// a call by name, and a line round it
			var g:Object = s.graphics;
			g.clear();
			g.lineStyle(2, 0x00FF00);
			g.drawRoundRectComplex(10, 10, 100, 100, 10, 10, 10, 10);
			b = picture(s);
			trace(b.getPixel(60, 9).toString(16), b.getPixel(60, 60).toString(16), b.getPixel(10, 10).toString(16), b.getPixel(109, 60).toString(16));
		}
	}
}
