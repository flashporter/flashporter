// flash.media.Microphone: the console's microphone (flash/capture.c). It listens from the first sampleData listener (or setLoopBack) to
// the last one's leaving, and gives its samples once a frame, as Flash does: numbers from -1 to 1 at the rate that was asked for.
// ADAPTATION: nobody is asked for permission, there is no such window: the status event says "Microphone.Unmuted" and muted is false.
// setLoopBack takes samples and plays none; the codecs' and the echo's values are kept only: there is no NetStream to publish to.
package flash.media
{
	import flash.events.ActivityEvent;
	import flash.events.EventDispatcher;
	import flash.events.SampleDataEvent;
	import flash.events.StatusEvent;
	import flash.utils.ByteArray;
	import flash.utils.Endian;
	import flash.utils.TimerQueue;
	import flash.utils.getTimer;

	public final class Microphone extends EventDispatcher
	{
		private static var _one:Microphone;

		public var codec:String = SoundCodec.NELLYMOSER;
		public var encodeQuality:int = 6;
		public var framesPerPacket:int = 2;
		public var enableVAD:Boolean = false;
		public var noiseSuppressionLevel:int = -30;
		public var enhancedOptions:Object = null;

		private var _rate:int = 8;
		private var _gain:Number = 50;
		private var _silenceLevel:Number = 10;
		private var _silenceTimeout:int = 2000;
		private var _echo:Boolean = false;
		private var _loopBack:Boolean = false;
		private var _transform:SoundTransform = new SoundTransform();
		private var _activity:Number = -1;
		private var _loud:Boolean = false;
		private var _loudAt:int = 0;
		private var _asked:Boolean = false;
		private var _poll:uint = 0;
		private var _real:int = 0;       // the device's samples a second, 0: it is closed
		private var _at:Number = 0;      // the next sample's place among the device's, from the last one kept
		private var _last:Number = 0;
		private var _position:Number = 0;

		// (Microphone.getMicrophone makes it)
		public function Microphone()
		{
			super();
		}

		public static function get isSupported():Boolean { return NativeCapture.hasMicrophone(); }
		public static function get names():Array { return isSupported ? ["Microphone"] : []; }

		public static function getMicrophone(index:int = -1):Microphone
		{
			if (!isSupported || index > 0)
				return null;
			if (_one == null)
				_one = new Microphone();
			return _one;
		}

		public static function getEnhancedMicrophone(index:int = -1):Microphone { return getMicrophone(index); }

		public function get index():int { return 0; }
		public function get name():String { return "Microphone"; }
		public function get muted():Boolean { return false; }
		public function get activityLevel():Number { return _activity; }
		public function get silenceLevel():Number { return _silenceLevel; }
		public function get silenceTimeout():int { return _silenceTimeout; }
		public function get useEchoSuppression():Boolean { return _echo; }
		public function setUseEchoSuppression(useEchoSuppression:Boolean):void { _echo = useEchoSuppression; }

		public function get soundTransform():SoundTransform { return _transform; }
		public function set soundTransform(value:SoundTransform):void { _transform = value; }

		// 0 to 100, 50: as loud as it is
		public function get gain():Number { return _gain; }
		public function set gain(value:Number):void
		{
			_gain = Math.max(0, Math.min(100, value));
			NativeCapture.setGain(_gain);
		}

		// kHz: 5, 8, 11, 16, 22 or 44; another number is the next higher one of them
		public function get rate():int { return _rate; }
		public function set rate(value:int):void
		{
			var all:Array = [5, 8, 11, 16, 22, 44];
			_rate = 44;
			for (var i:int = all.length - 1; i >= 0; i--)
				if (all[i] >= value)
					_rate = all[i];
			if (_real > 0) {
				stop();
				start();
			}
		}

		private function get hertz():Number
		{
			return _rate == 5 ? 5512.5 : _rate == 11 ? 11025 : _rate == 22 ? 22050 : _rate == 44 ? 44100 : _rate * 1000;
		}

		public function setSilenceLevel(silenceLevel:Number, timeout:int = -1):void
		{
			_silenceLevel = Math.max(0, Math.min(100, silenceLevel));
			if (timeout >= 0)
				_silenceTimeout = timeout;
		}

		public function setLoopBack(state:Boolean = true):void
		{
			_loopBack = state;
			if (state && _real == 0)
				start();
		}

		override public function addEventListener(type:String, listener:Function, useCapture:Boolean = false, priority:int = 0, useWeakReference:Boolean = false):void
		{
			super.addEventListener(type, listener, useCapture, priority, useWeakReference);
			if (type == SampleDataEvent.SAMPLE_DATA && _real == 0)
				start();
		}

		private function start():void
		{
			_real = NativeCapture.openMicrophone(Math.ceil(hertz), _gain);
			if (_real == 0)
				return;
			_at = 0;
			var self:Microphone = this;
			_poll = TimerQueue.add(function():void { self.poll(); }, 0, [], true);
		}

		private function stop():void
		{
			TimerQueue.remove(_poll);
			NativeCapture.closeMicrophone();
			_real = 0;
		}

		private function poll():void
		{
			if (!_asked) {
				_asked = true;
				dispatchEvent(new StatusEvent(StatusEvent.STATUS, false, false, "Microphone.Unmuted", "status"));
			}
			if (!_loopBack && !hasEventListener(SampleDataEvent.SAMPLE_DATA)) {
				stop();
				return;
			}
			var raw:ByteArray = new ByteArray();
			raw.endian = Endian.LITTLE_ENDIAN;
			var n:int = NativeCapture.samples(raw);
			if (n == 0)
				return;
			// the device's rate is not Flash's: in between two of its samples on a straight line
			var out:ByteArray = new ByteArray(), step:Number = _real / hertz, peak:Number = 0, count:int = 0;
			raw.position = 0;
			for (var i:int = 0; i < n; i++) {
				var value:Number = raw.readShort() / 32768;
				peak = Math.max(peak, Math.abs(value));
				for (; _at < 1; _at += step) {
					out.writeFloat(_last + (value - _last) * _at);
					count++;
				}
				_at -= 1;
				_last = value;
			}
			listen(peak * 100);
			if (_loud || _silenceLevel == 0 || getTimer() - _loudAt < _silenceTimeout) {
				out.position = 0;
				_position += count;
				dispatchEvent(new SampleDataEvent(SampleDataEvent.SAMPLE_DATA, false, false, _position - count, out));
			}
		}

		// louder than silenceLevel, or silent for silenceTimeout: an activity event at each change. In silence no samples are told
		private function listen(level:Number):void
		{
			_activity = level;
			var now:int = getTimer();
			if (level >= _silenceLevel) {
				_loudAt = now;
				if (!_loud) {
					_loud = true;
					dispatchEvent(new ActivityEvent(ActivityEvent.ACTIVITY, false, false, true));
				}
			} else if (_loud && now - _loudAt >= _silenceTimeout) {
				_loud = false;
				dispatchEvent(new ActivityEvent(ActivityEvent.ACTIVITY, false, false, false));
			}
		}
	}
}
