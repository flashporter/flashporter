// flash.media.Sound written in AS3: an embedded sound ([Embed] mp3 / wav: `new SndClass()` gives a
// Sound through loadEmbedded, as3rt.c Embed_object) or a file of the game's data loaded by URL;
// playing goes to the engine's backend (SoundBackend). ADAPTATION: no streaming from the network
// (a URL outside the game's files dispatches IOErrorEvent.IO_ERROR, Flash's answer offline);
// extract / id3 give nothing.
// ADAPTATION, dynamic sound: a Sound without data of its own that has a SampleDataEvent.SAMPLE_DATA
// listener (Anodyne's FlxSound: seamless looping music) is asked for samples once when it is played;
// the embedded sound its listener reads with extract() is then played instead, looped. The loop point
// the listener would choose is not kept. A listener that writes samples itself: all of them are asked for when the
// sound is played, and it is played when it ends within SAMPLED_MAX (a made effect); one that goes on (a synthesizer)
// stays silent.
package flash.media
{
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.IOErrorEvent;
	import flash.events.SampleDataEvent;
	import flash.utils.ByteArray;
	import flash.net.URLRequest;
	import flash.utils.TimerQueue;

	public class Sound extends EventDispatcher
	{
		private static const SAMPLED_MAX:int = 44100 * 3;
		private var _id:int = -1;
		// samples the program gave (loadPCMFromByteArray): 16 bits, little-endian. The backend's copy lasts for one
		// play, so each play makes it again from here
		private var _pcm:ByteArray;
		private var _pcmRate:int;
		private var _pcmChannels:int;
		public var url:String;
		public var isBuffering:Boolean = false;
		public var isURLInaccessible:Boolean = false;
		public var id3:Object = {};

		public function Sound(stream:URLRequest = null, context:SoundLoaderContext = null)
		{
			super();
			if (stream != null)
				load(stream, context);
		}

		// the embedded file: as3rt.c Embed_object for an [Embed] of a sound
		public function loadEmbedded(embedName:String):void
		{
			url = embedName;
			_id = SoundBackend.load(embedName);
		}

		public function load(stream:URLRequest, context:SoundLoaderContext = null):void
		{
			url = stream.url;
			// a missing file: IO_ERROR and no sound (audit EKT-06; the backends keep a silent one)
			_id = SoundBackend.exists(stream.url) ? SoundBackend.load(stream.url) : -1;
			var self:Sound = this;
			TimerQueue.add(function():void {
				if (self._id >= 0)
					self.dispatchEvent(new Event(Event.COMPLETE));
				else
					self.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2032: Stream Error. URL: " + self.url, 2032));
			}, 0, [], false);
		}

		public function loadPCMFromByteArray(bytes:ByteArray, samples:uint, format:String = "float", stereo:Boolean = true, sampleRate:Number = 44100):void
		{
			_pcm = new ByteArray();
			_pcm.endian = "littleEndian";
			_pcmRate = int(sampleRate);
			_pcmChannels = stereo ? 2 : 1;
			toPcm(bytes, samples * _pcmChannels, format == "short", _pcm);
		}

		// ADAPTATION: an MP3 in memory is not decoded here (the 3DS has no time for it). The sound of these bytes that
		// port.py made ready is played (SoundBackend.prepared: a game's port/files/_made/sounds/<their CRC-32>.mp3);
		// without one the sound is silent.
		public function loadCompressedDataFromByteArray(bytes:ByteArray, bytesLength:uint):void
		{
			if (bytes == null)
				throw new TypeError("Error #2007: Parameter bytes must be non-null.", 2007);
			var data:ByteArray = new ByteArray();
			if (bytesLength > 0)
				bytes.readBytes(data, 0, bytesLength);
			_id = SoundBackend.prepared(data);
		}

		private static function toPcm(from:ByteArray, values:uint, short16:Boolean, to:ByteArray):void
		{
			for (var i:uint = 0; i < values && from.bytesAvailable >= (short16 ? 2 : 4); i++) {
				if (short16) {
					to.writeShort(from.readShort());
				} else {
					var v:Number = from.readFloat() * 32767;
					to.writeShort(v > 32767 ? 32767 : v > -32768 ? int(v) : v <= -32768 ? -32768 : 0);
				}
			}
		}

		public function get length():Number
		{
			if (_pcm != null)
				return _pcm.length / (2 * _pcmChannels) * 1000 / _pcmRate;
			return SoundBackend.length(_id);
		}

		public function get bytesLoaded():uint { return _id >= 0 ? 1 : 0; }
		public function get bytesTotal():int { return _id >= 0 ? 1 : 0; }

		// the sound a SAMPLE_DATA listener read last (extract)
		private static var extracted:Sound;
		// the sound extract() was called on last, in the listener or before
		private static var lastExtracted:Sound;

		private function playable():Boolean
		{
			return _id >= 0 || _pcm != null;
		}

		public function play(startTime:Number = 0, loops:int = 0, sndTransform:SoundTransform = null):SoundChannel
		{
			if (_id < 0 && hasEventListener(SampleDataEvent.SAMPLE_DATA)) {
				extracted = null;
				var data:ByteArray = new ByteArray();
				dispatchEvent(new SampleDataEvent(SampleDataEvent.SAMPLE_DATA, false, false, 0, data));
				var source:Sound = extracted;
				extracted = null;
				// ADAPTATION: extract() gives no samples here, so a listener that reads them (Big Pixel Racing's
				// DynamicSound: a looped engine sound, extract in the constructor, the samples read by the listener
				// at play time) finds none and writes none. The sound the program extracted last is played looped
				// instead (its pitch changes are lost), and when there is none a silent channel is returned: Flash
				// gives a channel to every sound that plays, and a program sets its soundTransform at once.
				if (source == null && data.length == 0)
					source = lastExtracted;
				if (source != null && source.playable())
					return source.play(0, 0x7fffffff, sndTransform);
				if (data.length == 0)
					return new SoundChannel();
				return playSampled(data, sndTransform);
			}
			if (_pcm != null)
				return begin(SoundBackend.fromBytes(_pcm, 0, _pcm.length, 16, _pcmChannels, _pcmRate), startTime, loops, sndTransform);
			if (_id < 0)
				return new SoundChannel(); // ADAPTATION: silent, not null when its file did not load
			return begin(_id, startTime, loops, sndTransform);
		}

		// the samples its listener writes (44100 Hz, stereo, floats), to its end: fewer than 2048 in one event
		private function playSampled(data:ByteArray, sndTransform:SoundTransform):SoundChannel
		{
			var all:ByteArray = new ByteArray();
			all.endian = "littleEndian";
			for (;;) {
				var got:uint = data.length >> 3;
				data.position = 0;
				toPcm(data, got * 2, false, all);
				if (got < 2048)
					break;
				var at:uint = all.length >> 2;
				if (at > SAMPLED_MAX)
					return null;
				data = new ByteArray();
				dispatchEvent(new SampleDataEvent(SampleDataEvent.SAMPLE_DATA, false, false, at, data));
			}
			return begin(SoundBackend.fromBytes(all, 0, all.length, 16, 2, 44100), 0, 0, sndTransform);
		}

		private static function begin(id:int, startTime:Number, loops:int, sndTransform:SoundTransform):SoundChannel
		{
			// ADAPTATION: Flash returns null when there is no sound or the sound card has no free channel. A 3DS
			// sound that failed to load or play (missing file, no free channel) still gives a silent channel, so
			// a program that attaches its listener to what play() returns (Naya's Quest's music class: the
			// console's black screen, TypeError #1009 at its first play, 2026-12-19) goes on without sound.
			if (id < 0)
				return new SoundChannel();
			var t:SoundTransform = sndTransform != null ? sndTransform : new SoundTransform();
			var voice:int = SoundBackend.play(id, startTime, loops, t.volume * SoundMixer.soundTransform.volume, t.pan);
			if (voice < 0)
				return new SoundChannel();
			return SoundChannel.start(voice, t);
		}

		public function close():void {}
		public function extract(target:Object, length:Number, startPosition:Number = -1):Number
		{
			extracted = this;
			lastExtracted = this;
			return 0;
		}
	}
}
