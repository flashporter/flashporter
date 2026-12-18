package
{
	import flash.events.SampleDataEvent;
	import flash.media.Sound;
	import flash.media.SoundChannel;
	import flash.media.SoundTransform;
	import flash.utils.ByteArray;

	/** 2026-12-18, Big Pixel Racing (DynamicSound): a Sound with a SAMPLE_DATA listener that writes no samples (its
	 * extract() source gave none) returned null from play(); the program then set `channel.soundTransform` and got
	 * TypeError #1009 in its vehicle's addToStage, so the cruise world never loaded. Flash returns a channel. */
	public class T_SoundExtractEmpty
	{
		public static function run():void
		{
			var silent:Sound = new Sound();
			silent.addEventListener(SampleDataEvent.SAMPLE_DATA, function(e:SampleDataEvent):void {});
			var c:SoundChannel = silent.play();
			trace("silent", c != null);
			c.soundTransform = new SoundTransform(0.5);
			trace(c.soundTransform.volume);

			var f:ByteArray = new ByteArray();
			for (var k:int = 0; k < 4410; k++)
				f.writeFloat(k % 3 - 1);
			f.position = 0;
			var src:Sound = new Sound();
			src.loadPCMFromByteArray(f, 4410, "float", false);
			var bytes:ByteArray = new ByteArray();
			src.extract(bytes, 1000);
			var dyn:Sound = new Sound();
			dyn.addEventListener(SampleDataEvent.SAMPLE_DATA, function(e:SampleDataEvent):void {});
			var d:SoundChannel = dyn.play();
			trace("extracted", d != null);
			d.soundTransform = new SoundTransform(0.25);
			trace(d.soundTransform.volume);
		}
	}
}
