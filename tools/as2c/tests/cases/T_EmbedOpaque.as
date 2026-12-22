package
{
	import flash.display.Bitmap;
	import flash.display.BitmapData;
	import flash.geom.Point;

	// 2026-12-22, Big Pixel Racing: its track is a picture without alpha (a PNG of RGB, 11,201 colours). In Flash such a
	// bitmap is not transparent: clear pixels copied onto it change nothing. Ours was transparent, and the start line, drawn on
	// a clear bitmap, cut a hole into the road. pics/track.png has 4480 colours, few in one place (flash.h PACKED_SQUARES).
	public class T_EmbedOpaque
	{
		[Embed(source = "pics/track.png")] private static var TrackImg:Class;
		[Embed(source = "pics/tiles.png")] private static var TilesImg:Class;

		public static function run():void
		{
			var track:BitmapData = Bitmap(new TrackImg()).bitmapData;
			trace(track.transparent, Bitmap(new TilesImg()).bitmapData.transparent);
			trace(track.width, track.height, track.getPixel32(0, 0).toString(16), track.getPixel32(199, 149).toString(16));
			var copy:BitmapData = track.clone();
			var line:BitmapData = new BitmapData(20, 20, true, 0);
			line.setPixel32(5, 5, 0xFF123456);
			copy.copyPixels(line, line.rect, new Point(60, 20));
			trace(copy.transparent, copy.getPixel32(65, 25).toString(16), copy.getPixel32(66, 25).toString(16), track.getPixel32(65, 25).toString(16));
			var wrong:int = 0;
			for (var y:int = 0; y < 150; y++)
				for (var x:int = 0; x < 200; x++)
					if (!(x == 65 && y == 25) && copy.getPixel(x, y) != ((int(y / 32) * 7 + int(x / 32) + 1) << 16 | int(x % 32 / 2) << 8 | int(y % 32 / 4)))
						wrong++;
			trace(wrong);
		}
	}
}
