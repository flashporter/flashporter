// flash.events.UncaughtErrorEvent: an error that nothing of the program caught, sent to loaderInfo.uncaughtErrorEvents
// (UncaughtErrorEvents). error: what was thrown, an Error or any other value.
package flash.events
{
	public class UncaughtErrorEvent extends ErrorEvent
	{
		public static const UNCAUGHT_ERROR:String = "uncaughtError";

		private var _error:*;

		public function UncaughtErrorEvent(type:String = "uncaughtError", bubbles:Boolean = true, cancelable:Boolean = true, error_in:* = null)
		{
			super(type, bubbles, cancelable);
			_error = error_in;
		}

		public function get error():*
		{
			return _error;
		}

		override public function clone():Event
		{
			return new UncaughtErrorEvent(type, bubbles, cancelable, _error);
		}

		override public function toString():String
		{
			return formatToString("UncaughtErrorEvent", "type", "bubbles", "cancelable", "eventPhase", "error");
		}
	}
}
