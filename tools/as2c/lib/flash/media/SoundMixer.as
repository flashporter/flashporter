// flash.media.SoundMixer: the global volume and stopAll over the channels of flash.media.SoundChannel.
package flash.media
{
	import flash.utils.ByteArray;

	public final class SoundMixer
	{
		private static var _transform:SoundTransform = new SoundTransform();
		public static var bufferTime:int = 1000;
		public static var audioPlaybackMode:String = "media";
		public static var useSpeakerphoneForVoice:Boolean = false;

		public static function get soundTransform():SoundTransform
		{
			return _transform;
		}

		public static function set soundTransform(t:SoundTransform):void
		{
			_transform = new SoundTransform(t.volume, t.pan);
			SoundChannel.applyMaster();
		}

		public static function stopAll():void
		{
			SoundChannel.stopAll();
		}

		public static function areSoundsInaccessible():Boolean
		{
			return false;
		}

		public static function computeSpectrum(outputArray:Object, FFTMode:Boolean = false, stretchFactor:int = 0):void
		{
			// The backend gives no PCM to the CPU (the 3DS's DSP decodes it), so no sound is mixed
			// here: Flash then fills the array with zeros - 256 values per channel, 512 floats
			// (2048 bytes). A real spectrum needs a software mixer (audit/plans/AUDIO_SPECTRUM_DESIGN.md).
			var ba:ByteArray = outputArray as ByteArray;
			if (ba == null)
				return;
			ba.length = 0;
			ba.position = 0;
			for (var i:int = 0; i < 512; i++)
				ba.writeFloat(0);
		}
	}
}
