// Declarations only (tools/as2c/lib_native): a picture of the game's files as a BitmapData
// (flash.h Embed_bitmapData; NativePicture_load is its name for the library).
package flash.display
{
	import flash.utils.ByteArray;
	public class NativePicture
	{
		public static function alphaMask(bd:BitmapData):ByteArray { return null; }
		public static function load(path:String):BitmapData { return null; }
		// flash.h Embed_exists: the picture is in the game's files (code scan KS-68)
		public static function exists(path:String):Boolean { return false; }
		// flash.h Embed_ahead: a picture the game will likely need, read into the picture cache in a frame with time to spare
		public static function ahead(path:String):void {}
		// flash.h NativePicture_recorded: drawing into bd is recorded as GPU commands (its pixels are not shown)
		public static function recorded(bd:BitmapData):Boolean { return false; }
		// flash.h NativePicture_gen: changes whenever the pixels change
		public static function gen(bd:BitmapData):int { return 0; }
	}
}
