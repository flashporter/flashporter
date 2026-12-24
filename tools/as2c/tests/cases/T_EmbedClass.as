package
{
	import flash.display.Bitmap;

	// 2026-12-24, Relic of War: [Embed] on a class of its own gave C that wrote the field bitmapData, a property since the same day
	// (its setter takes smoothing off): the game did not compile. No test had such a class.
	public class T_EmbedClass
	{
		public static function run():void
		{
			var direct:EmbedPicture = new EmbedPicture();
			var named:Class = EmbedPicture;
			var made:Bitmap = new named();
			trace(direct.bitmapData != null, direct.width > 0, direct.width == made.width, direct.height == made.height);
			trace(direct.smoothing, direct.bitmapData.getPixel32(0, 0) == made.bitmapData.getPixel32(0, 0));
		}
	}
}
