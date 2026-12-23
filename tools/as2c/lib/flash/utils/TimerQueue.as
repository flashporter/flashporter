// The clock of flash.utils.Timer, setTimeout and setInterval (not a Flash class). Flash runs a due
// timer between frames; here Stage.enterFrame (the main loop) calls tick() once per frame, and a
// timer that is late runs once per tick (Flash does not run missed intervals twice either).
package flash.utils
{
	public class TimerQueue
	{
		// [id, function, arguments, delay, next time, repeats (Boolean)]
		private static var _entries:Array = [];
		private static var _nextId:uint = 1;

		public static function add(fn:Function, delay:Number, args:Array, repeats:Boolean):uint
		{
			var id:uint = _nextId++;
			// NaN or Infinity as 0: getTimer() + NaN never came, and the entry stayed for ever (audit NK9)
			if (!isFinite(delay))
				delay = 0;
			_entries.push([id, fn, args, delay, getTimer() + Math.max(delay, 1), repeats]);
			return id;
		}

		public static function remove(id:uint):void
		{
			for (var i:int = 0; i < _entries.length; i++)
				if (_entries[i][0] == id) {
					_entries.splice(i, 1);
					return;
				}
		}

		public static function tick():void
		{
			if (_entries.length == 0)
				return; // no Array every frame for nothing (Snailiad: 16 500 of 16 580 ticks, audit 2026-11-26)
			var now:int = getTimer();
			var due:Array = null;
			var i:int;
			for (i = 0; i < _entries.length; i++)
				if (_entries[i][4] <= now) {
					due = [];
					break;
				}
			if (due == null)
				return;
			for (i = 0; i < _entries.length; i++)
				if (_entries[i][4] <= now)
					due.push(_entries[i]);
			for (i = 0; i < due.length; i++) {
				var e:Array = due[i];
				if (_entries.indexOf(e) < 0)
					continue; // removed by an earlier one
				if (e[5]) {
					// the next time from the last one's time, not from now: each frame's lateness was added
					// to every interval (50 x 100 ms took 5250 ms at 35 ms frames: audit OT-05, 2026-11-25).
					// More than one interval behind: from now (one run per tick, as Flash)
					e[4] += Math.max(e[3], 1);
					if (e[4] <= now)
						e[4] = now + Math.max(e[3], 1);
				} else
					remove(e[0]);
				// an error the function does not catch ends that call only, as a listener's (EventDispatcher.fireListeners):
				// Flash Player goes on with the other timers and the next frame. It ended the program here
				try {
					(e[1] as Function).apply(null, e[2]);
				} catch (err:*) {
					NativeError.uncaught(err);
				}
			}
		}
	}
}
