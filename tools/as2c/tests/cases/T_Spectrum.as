package
{
	import flash.media.SoundMixer;
	import flash.utils.ByteArray;

	// computeSpectrum with no sound playing: Flash fills the ByteArray with zeros (1024 floats)
	public class T_Spectrum
	{
		public static function run():void
		{
			var ba:ByteArray = new ByteArray();
			SoundMixer.computeSpectrum(ba, true, 0);
			trace(ba.length, ba.length == 2048);
			var sum:Number = 0;
			ba.position = 0;
			while (ba.bytesAvailable > 0)
				sum += Math.abs(ba.readFloat());
			trace(sum);
			// an array with something in it is filled too
			var small:ByteArray = new ByteArray();
			small.writeUTF("keep");
			SoundMixer.computeSpectrum(small, false, 0);
			trace(small.length);
		}
	}
}
