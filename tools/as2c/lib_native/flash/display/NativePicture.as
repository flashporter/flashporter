// Declarations only (tools/as2c/lib_native): a picture of the game's files as a BitmapData
// (flash.h Embed_bitmapData; NativePicture_load is its name for the library).
package flash.display
{
	import flash.utils.ByteArray;
	public class NativePicture
	{
		// flash.h Stereo_enter, Stereo_leave: what is drawn between them lies at this depth in the 3D picture
		public static function stereoEnter(depth:Number):int { return 0; }
		public static function stereoLeave(was:int):void {}
		public static function alphaMask(bd:BitmapData):ByteArray { return null; }
		public static function decodeJpeg(bytes:ByteArray):BitmapData { return null; }
		// flash/png_rows.inc: a PNG's uncompressed rows into bd; false: too short or an unknown depth
		public static function pngDeflated(bd:BitmapData, data:ByteArray, depth:int, ctype:int, palette:ByteArray, alphas:ByteArray):Boolean { return false; } // (still compressed)
		public static function pngRows(bd:BitmapData, data:ByteArray, depth:int, ctype:int, palette:ByteArray, alphas:ByteArray):Boolean { return false; }
		// flash.h NativePicture_video: a frame of a SWF's embedded video, the same object with new pixels for each
		public static function video(path:String, frame:int):BitmapData { return null; }
		public static function videoRoom(path:String):void {}
		public static function load(path:String):BitmapData { return null; }
		// flash.h Embed_exists: the picture is in the game's files (code scan KS-68)
		public static function exists(path:String):Boolean { return false; }
		// flash.h Embed_ahead: a picture the game will likely need, read into the picture cache in a frame with time to spare
		public static function ahead(path:String):void {}
		// flash.h Embed_soon: one that will be shown within seconds: read first, kept until it is shown
		// likely: whenever a script goes on; read after the others, and it makes room for them
		public static function soon(path:String, likely:Boolean):void {}
		// flash.h Embed_now: one that this frame placed
		public static function now(path:String):void {}
		public static function hintStamp(previous:uint, evictions:uint):uint { return 0; }
		public static function visibleAhead():Boolean { return false; }
		public static function promote(path:String):void {}
		// flash.h Embed_rest: the pixels go, its texture stays. false: it has none, nothing changed
		public static function rest(bd:BitmapData):Boolean { return false; }
		// flash.h NativePicture_gone: its texture went as well: it will be read from its file when it is drawn
		public static function gone(bd:BitmapData):Boolean { return false; }
		// flash.h NativePicture_recorded: drawing into bd is recorded as GPU commands (its pixels are not shown)
		public static function recorded(bd:BitmapData):Boolean { return false; }
		// flash.h NativePicture_clipBegin, clipEnd: what is recorded between them is cut to the rectangle
		public static function clipBegin(bd:BitmapData, x:Number, y:Number, w:Number, h:Number):Boolean { return false; }
		public static function clipEnd():void {}
		// flash.h NativePicture_piece: bd is a tile of a larger picture
		public static function piece(bd:BitmapData):void {}
		// flash.h NativePicture_solidEdges: is it a filled rectangle
		public static function solidEdges(bd:BitmapData):int { return -1; }
		// flash.h NativePicture_roomFor: a picture that only saves time asks first
		public static function roomFor(w:int, h:int):Boolean { return true; }
		// platform/common/joblog.h (diagnosis): around the making of a copy that is kept. which: 1 a filtered object, 2 a large one
		// (bigBlur), 3 a shadow alone, 4 what is masked, 5 the children of a clip
		public static function keepBegin():void {}
		public static function keepEnd(which:int, pixels:int, parts:int):void {}
		// flash.h NativePicture_gen: changes whenever the pixels change
		public static function gen(bd:BitmapData):int { return 0; }
		// flash.h NativePicture_serial: no two pictures have the same one
		public static function serial(bd:BitmapData):int { return 0; }
	}
}
