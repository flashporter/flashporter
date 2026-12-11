package flash.events
{
	public class TimerEvent extends Event
	{
		public static const TIMER:String = "timer";
		public static const TIMER_COMPLETE:String = "timerComplete";

		public function TimerEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false)
		{
			super(type, bubbles, cancelable);
		}

		// ADAPTATION: Flash redraws the screen now; the port draws every frame anyway
		public function updateAfterEvent():void
		{
		}

		override public function clone():Event
		{
			return new TimerEvent(type, bubbles, cancelable);
		}
	}
}
