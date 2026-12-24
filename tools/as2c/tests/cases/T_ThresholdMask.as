package
{
	import flash.display.*;
	import flash.geom.*;

	// 2026-12-24: BitmapData.threshold masks the threshold as well as the pixel; bits of it outside the mask made == never true.
	// getColorBoundsRect of one pixel at the origin is empty; noise draws a number only for the channels it writes; a clear pixel
	// stays clear under an alphaOffset. All read from Flash Player 32 (the recording bitmap-ops of swf2es, pull request 294).
	public class T_ThresholdMask
	{
		private static function row(b:BitmapData):String
		{
			var out:Array = [];
			for (var x:int = 0; x < b.width; x++)
				out.push(b.getPixel32(x, 0).toString(16));
			return out.join(" ");
		}

		public static function run():void
		{
			var s:BitmapData = new BitmapData(4, 1, true, 0xFF000000), t:BitmapData;
			s.setPixel32(0, 0, 0x80FF0000);
			s.setPixel32(1, 0, 0xFF00FF00);
			s.setPixel32(2, 0, 0);
			for each (var op:String in ["<", "<=", ">", ">=", "==", "!="]) {
				t = new BitmapData(4, 1, true, 0x11223344);
				var n:uint = t.threshold(s, s.rect, new Point(0, 0), op, 0x80FF0000, 0xFFFFFFFF, 0xFF00FF00, true);
				trace(op, n, row(t));
			}
			var b:BitmapData = new BitmapData(4, 4, true, 0xFFFFFFFF);
			b.setPixel32(0, 0, 0xFF00FF00);
			trace(b.getColorBoundsRect(0xFFFFFFFF, 0xFF00FF00, true));
			b.setPixel32(1, 0, 0xFF00FF00);
			trace(b.getColorBoundsRect(0xFFFFFFFF, 0xFF00FF00, true));
			var z:BitmapData = new BitmapData(3, 1, true, 0);
			z.noise(0, 0, 255, 7, false);
			trace(row(z));
			z.noise(99, 0, 255, 1, true);
			trace(row(z));
			z = new BitmapData(3, 1, false, 0);
			z.noise(5, 0, 255, 7, false);
			trace(row(z));
			for each (var ct:ColorTransform in [new ColorTransform(1, 1, 1, 1, 0, 0, 0, 255), new ColorTransform(1, 1, 1, 1, 50, 60, 70, 128)]) {
				var c:BitmapData = new BitmapData(2, 1, true, 0);
				c.setPixel32(1, 0, 0x01FFFFFF);
				c.colorTransform(c.rect, ct);
				trace(row(c));
			}
		}
	}
}
