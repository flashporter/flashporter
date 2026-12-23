// Declarations only (tools/as2c/lib_native): files for the AS3 library (as3/as3rt.c NativeFile_*).
// read: a file of the game's own data (romfs, relative to Embed_root), null when missing;
// readData / writeData: files in the game's data folder on the console, for SharedObject, File and FileStream
// (audit YM8).
package
{
	import flash.utils.ByteArray;

	public class NativeFile
	{
		public static function read(path:String):String { return null; }
		// readBytes: the same file whole and binary (a NUL byte and any byte, not UTF-8 text): URLStream
		public static function readBytes(path:String):ByteArray { return null; }
		// sizeOf: that file's bytes, -1 when there is none; readPart: n of its bytes from `at` on, into `into` at `offset`
		// (made longer when needed), false when they are not all there
		public static function sizeOf(path:String):int { return -1; }
		public static function readPart(path:String, at:uint, into:ByteArray, offset:uint, n:uint):Boolean { return false; }
		public static function textBytes(text:String):int { return 0; } // a String's length in UTF-8
		public static function readData(name:String):String { return null; }
		// readDataLegacy: the file under its name before code scan KS-42 (any byte other than letters,
		// digits, - _ . was '_'): for SharedObject's read of a save of an older name
		public static function readDataLegacy(name:String):String { return null; }
		public static function writeData(name:String, text:String):Boolean { return false; }
		// the same files with any bytes in them (File, FileStream); dataSize: -1 when there is none; dataNames: the names of
		// all of them, a line each
		public static function readDataBytes(name:String):ByteArray { return null; }
		public static function writeDataBytes(name:String, bytes:ByteArray):Boolean { return false; }
		public static function dataSize(name:String):int { return -1; }
		public static function dataNames():String { return ""; }
		// deleteData: removes the file; false when there was none
		public static function deleteData(name:String):Boolean { return false; }
		// SharedObject's ByteArray text: its bytes as hex digits; and count bytes back from the digits at
		// position at of s (null when they are not all hex digits)
		public static function hexOf(bytes:*):String { return null; }
		// an AS2 value as SharedObject writes it: own members only, no functions (as3/avm1.c); an AS3 value as it is
		public static function savedForm(value:*):* { return null; }
		// a number for all that is in a save's data (as3rt.c); makes nothing: asked every few seconds
		public static function dataHash(value:*):uint { return 0; }
		public static function bytesOfHex(s:String, at:int, count:int):* { return null; }
	}
}
