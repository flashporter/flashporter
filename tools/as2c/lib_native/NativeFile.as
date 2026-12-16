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
		public static function readData(name:String):String { return null; }
		// readDataLegacy: the file under its name before code scan KS-42 (any byte other than letters,
		// digits, - _ . was '_'): for SharedObject's read of a save of an older name
		public static function readDataLegacy(name:String):String { return null; }
		public static function writeData(name:String, text:String):Boolean { return false; }
		// deleteData: removes the file; false when there was none
		public static function deleteData(name:String):Boolean { return false; }
		// SharedObject's ByteArray text: its bytes as hex digits; and count bytes back from the digits at
		// position at of s (null when they are not all hex digits)
		public static function hexOf(bytes:*):String { return null; }
		public static function bytesOfHex(s:String, at:int, count:int):* { return null; }
	}
}
