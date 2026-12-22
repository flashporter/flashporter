// An error that a setTimeout or setInterval function does not catch (2026-12-23): nothing above it caught it, so the program
// ended ("as3: uncaught error", abort). Flash Player reports it and goes on: the other timers of the same moment run, an
// interval comes again, and so does the next frame.
package {
	import flash.display.Stage;
	import flash.utils.clearInterval;
	import flash.utils.getTimer;
	import flash.utils.setInterval;
	import flash.utils.setTimeout;

	public class T_TimerQueueError {
		private static function wait(ms:int):void {
			var t0:int = getTimer();
			while (getTimer() < t0 + ms) {}
		}

		public static function run():void {
			var stage:Stage = new Stage();
			var ticks:int = 0;
			setTimeout(function():void { trace("first"); throw new Error("not caught"); }, 1);
			setTimeout(function():void { trace("second"); var o:Object = null; trace(o.x); }, 1);
			setTimeout(function():void { trace("third"); }, 1);
			var id:uint = setInterval(function():void { ticks++; throw new RangeError("again"); }, 1);
			wait(3);
			stage.enterFrame();
			trace("frame 1 done, ticks", ticks);
			wait(3);
			stage.enterFrame();
			trace("frame 2 done, ticks", ticks);
			clearInterval(id);
			wait(3);
			stage.enterFrame();
			trace("cleared, ticks", ticks);
		}
	}
}
