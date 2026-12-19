package
{
	import flash.events.Event;
	import flash.events.IOErrorEvent;
	import flash.media.Sound;
	import flash.media.SoundChannel;
	import flash.media.SoundTransform;
	import flash.net.URLRequest;
	import flash.utils.ByteArray;

	// 2026-12-19: on the console Naya's Quest's music .dsp was not found in the ROMFS (makerom wrote its § name
	// wrong); Sound.play returned null and its music class attached soundComplete to null: TypeError #1009 in
	// Main_gameinit, black top screen. A sound whose file did not load or whose play has no voice gives a silent
	// channel, so the program can set its transform and attach its listeners (as T_SoundExtractEmpty's sound does).
	public class T_SoundSilentChannel
	{
		public static function run():void
		{
			var missing:Sound = new Sound(new URLRequest("/assets/no_such_sound.mp3"));
			missing.addEventListener(IOErrorEvent.IO_ERROR, function(e:IOErrorEvent):void {});
			var c1:SoundChannel = missing.play();
			trace("missing", c1 != null);
			c1.addEventListener(Event.SOUND_COMPLETE, function(e:Event):void {});
			c1.soundTransform = new SoundTransform(0.5);
			trace("missing transform", c1.soundTransform.volume, c1.position);
			c1.stop();

			var empty:Sound = new Sound();
			empty.loadPCMFromByteArray(new ByteArray(), 0, "float", false);
			var c2:SoundChannel = empty.play();
			trace("empty pcm", c2 != null);
			c2.soundTransform = new SoundTransform(0.25);
			trace("empty pcm transform", c2.soundTransform.volume);
			c2.stop();

			var s:Sound = new Sound();
			s.loadEmbedded("/assets/no_such_sound.mp3");
			var gone:SoundChannel = s.play();
			trace("missing embed", gone != null);
			gone.stop();

			var chans:Array = [];
			for (var i:int = 0; i < 25; i++)
				chans.push(s.play());
			var all:Boolean = true;
			for (var j:int = 0; j < chans.length; j++)
				if (chans[j] == null)
					all = false;
			trace("25 plays", all);
			for (var k:int = 0; k < chans.length; k++)
				(chans[k] as SoundChannel).stop();
		}
	}
}
