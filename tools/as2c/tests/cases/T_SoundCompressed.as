package
{
	import flash.media.Sound;
	import flash.utils.ByteArray;

	// Sound.loadCompressedDataFromByteArray (2026-12-22, Samorost 1 keeps its MP3s in level files): the bytes are read from
	// the array's position, which goes on; null is #2007. An MP3 nobody prepared (no port/files/_made/sounds file) is a
	// silent sound that plays without an error.
	public class T_SoundCompressed
	{
		public static function run():void
		{
			var b:ByteArray = new ByteArray();
			for (var i:int = 0; i < 40; i++)
				b.writeByte(i);
			b.position = 4;
			var s:Sound = new Sound();
			s.loadCompressedDataFromByteArray(b, 16);
			trace("position", b.position, "of", b.length);
			trace("length", s.length);
			s.play();
			s.loadCompressedDataFromByteArray(b, 0);
			trace("nothing read", b.position);
			try {
				s.loadCompressedDataFromByteArray(null, 0);
				trace("no error");
			} catch (e:TypeError) {
				trace("null:", e.errorID);
			}
			try {
				s.loadCompressedDataFromByteArray(b, 100);
				trace("no error");
			} catch (e:Error) {
				trace("too many:", e.errorID);
			}
		}
	}
}
