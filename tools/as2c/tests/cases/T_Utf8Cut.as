package
{
	import flash.utils.ByteArray;

	// Text read from a file may end in the middle of a UTF-8 character. toLowerCase/toUpperCase read it
	// character by character (as3rt.c utf8_char): a cut character must not make them step over the end of
	// the string (the address sanitizer run stops on such a read).
	public class T_Utf8Cut
	{
		public static function run():void
		{
			var b:ByteArray = new ByteArray();
			b.writeByte(0x41); // A
			b.writeByte(0xC3); // the first byte of a two-byte character, and nothing after it
			b.position = 0;
			var s:String = b.readUTFBytes(2);
			var low:String = s.toLowerCase();
			var up:String = s.toUpperCase();
			trace(low.charAt(0), up.charAt(0), low.length > 0, up.length > 0);
			trace("ÀÉÖÇ".toLowerCase(), "àéöç".toUpperCase());
		}
	}
}
