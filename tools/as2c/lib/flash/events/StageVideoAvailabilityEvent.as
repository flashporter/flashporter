package flash.events
{
	public class StageVideoAvailabilityEvent extends Event
	{
		public static const STAGE_VIDEO_AVAILABILITY:String = "stageVideoAvailability";

		private var _availability:String;

		public function StageVideoAvailabilityEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, availability:String = null)
		{
			super(type, bubbles, cancelable);
			_availability = availability;
		}

		public function get availability():String { return _availability; }

		override public function clone():Event
		{
			return new StageVideoAvailabilityEvent(type, bubbles, cancelable, _availability);
		}
	}
}
