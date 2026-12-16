// 2026-12-16: setTimeout / setInterval with a NaN or infinite delay: TimerQueue kept getTimer() + Math.max(delay, 1),
// which is NaN or Infinity, so the entry never ran and was never removed (audit NK9, LIB-11). Now such a delay is
// treated like 0: the next frame, as a delay below 1 ms already was.
package
{
	import flash.display.Stage;
	import flash.utils.clearInterval;
	import flash.utils.getTimer;
	import flash.utils.setInterval;
	import flash.utils.setTimeout;

	public class T_TimerQueueDelay
	{
		public static function run():void
		{
			var stage:Stage = new Stage();
			var log:Array = [];
			setTimeout(function():void { log.push("nan"); }, NaN);
			setTimeout(function():void { log.push("inf"); }, Number.POSITIVE_INFINITY);
			setTimeout(function():void { log.push("neg"); }, -5);
			var runs:int = 0;
			var id:uint = setInterval(function():void { if (++runs == 2) clearInterval(id); }, NaN);
			for (var frame:int = 0; frame < 4; frame++) {
				var t0:int = getTimer();
				while (getTimer() < t0 + 3) {}
				stage.enterFrame();
			}
			trace(log.join(","), runs);
		}
	}
}
