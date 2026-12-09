// flash.media.SoundChannel written in AS3: one playing voice of the backend. Event.SOUND_COMPLETE is
// dispatched between frames once the voice finished (Stage.enterFrame -> SoundChannel.poll), as the
// Flash Player does.
package flash.media
{
	import flash.events.Event;
	import flash.events.EventDispatcher;

	public final class SoundChannel extends EventDispatcher
	{
		private static var _live:Array = [];

		private var _voice:int;
		private var _transform:SoundTransform;
		// what the backend was given last (volume with the master's, pan): the same again is not sent
		// (Flixel sets it every frame: 27 906 of 27 963 were repeats; audit CALLBACK_CARPISMA_FONT_SES)
		private var _sentVolume:Number = -1;
		private var _sentPan:Number = 0;
		// ADAPTATION: the sound backend gives no peak level: both stay 0 (FlxSound's amplitude is 0).
		public var leftPeak:Number = 0;
		public var rightPeak:Number = 0;

		public function SoundChannel()
		{
			super();
			_voice = -1;
			_transform = new SoundTransform();
		}

		public static function start(voice:int, transform:SoundTransform):SoundChannel
		{
			var c:SoundChannel = new SoundChannel();
			c._voice = voice;
			c._transform = new SoundTransform(transform.volume, transform.pan);
			c._sentVolume = transform.volume * SoundMixer.soundTransform.volume;
			c._sentPan = transform.pan;
			_live.push(c);
			return c;
		}

		public function get position():Number
		{
			return SoundBackend.position(_voice);
		}

		public function get soundTransform():SoundTransform
		{
			return new SoundTransform(_transform.volume, _transform.pan);
		}

		public function set soundTransform(t:SoundTransform):void
		{
			_transform = new SoundTransform(t.volume, t.pan);
			var v:Number = t.volume * SoundMixer.soundTransform.volume;
			if (_voice >= 0 && (v != _sentVolume || t.pan != _sentPan)) {
				_sentVolume = v;
				_sentPan = t.pan;
				SoundBackend.setTransform(_voice, v, t.pan);
			}
		}

		public function stop():void
		{
			if (_voice >= 0)
				SoundBackend.stop(_voice);
			_voice = -1;
			var i:int = _live.indexOf(this);
			if (i >= 0)
				_live.splice(i, 1);
		}

		// between frames: the channels whose sound ended get SOUND_COMPLETE
		public static function poll():void
		{
			// the live list itself until a channel ended: a SOUND_COMPLETE listener may start or stop
			// sounds, so the copy is made before the first one (not every frame; audit SINIR_METIN_SES)
			var now:Array = _live;
			var copied:Boolean = false;
			for (var i:int = 0; i < now.length; i++) {
				var c:SoundChannel = now[i];
				if (c._voice >= 0 && SoundBackend.finished(c._voice)) {
					if (!copied) {
						now = _live.slice();
						copied = true;
					}
					// the backend's voice is given back: without this every sound that ended kept its
					// voice, and after 24 of them no sound played any more (Mode: an effect once, then
					// never; every game's effects stopped after a while on the 3DS, 2026-11-21)
					SoundBackend.stop(c._voice);
					c._voice = -1;
					_live.splice(_live.indexOf(c), 1);
					c.dispatchEvent(new Event(Event.SOUND_COMPLETE));
				}
			}
		}

		public static function stopAll():void
		{
			var now:Array = _live.slice();
			for (var i:int = 0; i < now.length; i++)
				(now[i] as SoundChannel).stop();
		}

		public static function applyMaster():void
		{
			for (var i:int = 0; i < _live.length; i++) {
				var c:SoundChannel = _live[i];
				c._sentVolume = c._transform.volume * SoundMixer.soundTransform.volume;
				c._sentPan = c._transform.pan;
				SoundBackend.setTransform(c._voice, c._sentVolume, c._sentPan);
			}
		}
	}
}
