// flash.events.UncaughtErrorEvents: where a program listens for the errors nothing caught (LoaderInfo.uncaughtErrorEvents,
// Loader.uncaughtErrorEvents). The errors come from NativeError.uncaught.
// ADAPTATION: every error goes to the program's own LoaderInfo, also one from a loaded SWF: there is one program here, and in
// Flash such an error comes to the outermost SWF last. A Loader's own object is kept and gets none.
package flash.events
{
	import flash.display.DisplayObject;

	public class UncaughtErrorEvents extends EventDispatcher
	{
		private static var _telling:Boolean = false;

		public function UncaughtErrorEvents()
		{
			super();
		}

		// false: a listener's preventDefault() keeps the error out of the log (Flash: no error window in the debug player)
		public static function tell(error:*):Boolean
		{
			var to:UncaughtErrorEvents = DisplayObject.programErrorEvents();
			// an error of a listener of these events goes to the log: not round and round
			if (to != null && !_telling && to.hasEventListener(UncaughtErrorEvent.UNCAUGHT_ERROR)) {
				_telling = true;
				var go:Boolean = true;
				try {
					go = to.dispatchEvent(new UncaughtErrorEvent(UncaughtErrorEvent.UNCAUGHT_ERROR, true, true, error));
				} finally {
					_telling = false;
				}
				return go;
			}
			return true;
		}
	}
}
