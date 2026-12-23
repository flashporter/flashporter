// What the library calls where Flash Player ends a listener, a frame script or a timer's function on an error nothing caught
// and goes on (EventDispatcher, MovieClip, TimerQueue): the program's listeners first, then the log.
package
{
	import flash.events.UncaughtErrorEvents;

	public class NativeError
	{
		public static function uncaught(error:*):void
		{
			if (UncaughtErrorEvents.tell(error))
				NativeErrorLog.uncaught(error);
		}
	}
}
