package
{
	import flash.display.Bitmap;
	import flash.display.BitmapData;
	import flash.geom.Rectangle;

	// 2026-12-22, Big Pixel Racing: 35 trees of one embedded picture held its pixels 35 times. The bitmaps of a picture share
	// one packed block (flash.c embed_packed); a write into one of them changes that one alone, whoever is written first
	public class T_EmbedShared
	{
		[Embed(source = "pics/track.png")] private static var TrackImg:Class;
		[Embed(source = "pics/tiles.png")] private static var TilesImg:Class;

		private static function made(c:Class):BitmapData
		{
			return Bitmap(new c()).bitmapData;
		}

		private static function same(a:BitmapData, b:BitmapData):Boolean
		{
			for (var y:int = 0; y < a.height; y += 3)
				for (var x:int = 0; x < a.width; x += 2)
					if (a.getPixel32(x, y) != b.getPixel32(x, y))
						return false;
			return a.width == b.width && a.height == b.height;
		}

		private static function check(c:Class):void
		{
			var a:BitmapData = made(c), b:BitmapData = made(c), d:BitmapData = made(c);
			var was:uint = a.getPixel32(3, 4), last:uint = a.getPixel32(a.width - 1, a.height - 1);
			trace(a != b, same(a, b), same(b, d));
			a.setPixel32(3, 4, 0xFF102030);
			trace(a.getPixel32(3, 4).toString(16), b.getPixel32(3, 4) == was, d.getPixel32(3, 4) == was);
			b.fillRect(new Rectangle(0, 0, 8, 8), 0xFF405060);
			trace(a.getPixel32(3, 4).toString(16), b.getPixel32(3, 4).toString(16), d.getPixel32(3, 4) == was);
			var e:BitmapData = made(c);
			trace(same(e, d), e.getPixel32(3, 4) == was);
			d.dispose();
			trace(e.getPixel32(3, 4) == was, made(c).getPixel32(e.width - 1, e.height - 1) == last);
			var all:Array = [];
			for (var i:int = 0; i < 40; i++) {
				all.push(made(c));
				if (i % 3 == 0)
					all.shift();
			}
			var wrong:int = 0;
			for each (var one:BitmapData in all)
				wrong += same(one, e) ? 0 : 1;
			trace(wrong);
		}

		public static function run():void
		{
			check(TrackImg);
			check(TilesImg);
		}
	}
}
