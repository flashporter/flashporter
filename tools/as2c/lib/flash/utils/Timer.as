// flash.utils.Timer: TimerEvent.TIMER every `delay` ms (through TimerQueue, one per frame at most),
// TIMER_COMPLETE after repeatCount timers (0: forever). Error: #2066 negative / infinite delay.
// ADAPTATION: repeatCount is not range-checked: a negative value repeats forever like 0 (Flash
// throws RangeError #2007).
package flash.utils
{
	import flash.events.EventDispatcher;
	import flash.events.TimerEvent;

	public class Timer extends EventDispatcher
	{
		private var _delay:Number;
		private var _repeatCount:int;
		private var _currentCount:int = 0;
		private var _id:uint = 0;

		public function Timer(delay:Number, repeatCount:int = 0)
		{
			super();
			if (delay < 0 || !isFinite(delay))
				throw new RangeError("Error #2066: The Timer delay specified is out of range.", 2066);
			_delay = delay;
			_repeatCount = repeatCount;
		}

		public function get delay():Number { return _delay; }

		public function set delay(value:Number):void
		{
			if (value < 0 || !isFinite(value))
				throw new RangeError("Error #2066: The Timer delay specified is out of range.", 2066);
			_delay = value;
			if (running) {
				stop();
				start();
			}
		}

		public function get repeatCount():int { return _repeatCount; }
		public function set repeatCount(value:int):void
		{
			_repeatCount = value;
			if (running && _repeatCount > 0 && _currentCount >= _repeatCount)
				stop();
		}

		public function get currentCount():int { return _currentCount; }
		public function get running():Boolean { return _id != 0; }

		public function start():void
		{
			if (_id == 0)
				_id = TimerQueue.add(fire, _delay, [], true);
		}

		public function stop():void
		{
			if (_id != 0) {
				TimerQueue.remove(_id);
				_id = 0;
			}
		}

		public function reset():void
		{
			stop();
			_currentCount = 0;
		}

		private function fire():void
		{
			// the TIMER listeners first, then the count is compared: a listener that raises repeatCount gets
			// another tick, one that stops the timer gets no TIMER_COMPLETE (audit OT-04, 2026-11-25; the
			// order of Ruffle's Timer, which follows Flash Player)
			_currentCount++;
			dispatchEvent(new TimerEvent(TimerEvent.TIMER));
			if (_id != 0 && _repeatCount > 0 && _currentCount >= _repeatCount) {
				stop();
				dispatchEvent(new TimerEvent(TimerEvent.TIMER_COMPLETE));
			}
		}
	}
}
