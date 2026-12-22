// flash.events.ActivityEvent (Flash Player 10): an activity event (camera/microphone) with `activating`.
// The console has no such devices; the class is here for code that listens for or reads it (Doodle God).
package flash.events
{
	public class ActivityEvent extends Event
	{
		public static const ACTIVITY:String = "activity";

		public var activating:Boolean;

		public function ActivityEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, activating:Boolean = false)
		{
			super(type, bubbles, cancelable);
			this.activating = activating;
		}

		override public function clone():Event
		{
			return new ActivityEvent(type, bubbles, cancelable, activating);
		}
	}
}
