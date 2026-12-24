package {
	import flash.display.Bitmap;
	import flash.display.BitmapData;

	/** 2026-12-24: a Bitmap kept its smoothing when another picture was set. The values are OpenFL's test_smoothing
	 * (tests/displayobject/src/BitmapTest.hx, MIT), which OpenFL's CI runs in Adobe AIR as well. */
	public class T_BitmapSmoothing {
		public static function run():void {
			var b:Bitmap = new Bitmap();
			trace(b.smoothing);
			b.smoothing = true;
			trace(b.smoothing);
			b = new Bitmap(null, "auto", true);
			trace(b.smoothing);
			var d:BitmapData = new BitmapData(1, 1);
			b.bitmapData = d;
			trace(b.smoothing, b.bitmapData == d);
			b.smoothing = true;
			b.bitmapData = d;
			trace(b.smoothing);
			b.smoothing = true;
			b.bitmapData = new BitmapData(3, 2);
			trace(b.smoothing, b.width, b.height);
			trace(new Bitmap(d, "auto", true).smoothing);
			var any:* = b;
			any.bitmapData = d;
			trace(any.bitmapData == d, b.width);
			b.bitmapData = null;
			trace(b.width, b.bitmapData);
		}
	}
}
