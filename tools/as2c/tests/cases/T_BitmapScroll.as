package
{
	import flash.display.BitmapData;

	// Tests BitmapData.scroll shifting overlapping regions cleanly.
	public class T_BitmapScroll
	{
		public static function run():void
		{
			var b:BitmapData = new BitmapData(4, 4, false, 0xFF000000);
			b.setPixel32(0, 0, 0xFFFF0000);
			b.setPixel32(1, 0, 0xFF00FF00);
			b.scroll(2, 1);
			trace("pos:", b.getPixel32(2, 1).toString(16), b.getPixel32(3, 1).toString(16));
			b.scroll(-1, -1);
			trace("neg:", b.getPixel32(1, 0).toString(16), b.getPixel32(2, 0).toString(16));
		}
	}
}
