package
{
	import flash.events.ActivityEvent;
	import flash.events.Event;
	import flash.events.FullScreenEvent;

	// 2026-12-19: flash.events.ActivityEvent / FullScreenEvent (Doodle God listens for FullScreenEvent.FULL_SCREEN
	// and reads event.fullScreen); AS3 API: FullScreenEvent extends ActivityEvent extends Event.
	public class T_FullScreenEvent
	{
		public static function run():void
		{
			var e:FullScreenEvent = new FullScreenEvent(FullScreenEvent.FULL_SCREEN, false, false, true, true);
			trace(e.type, e.fullScreen, e.interactive, e is ActivityEvent, e is Event);
			var c:FullScreenEvent = FullScreenEvent(e.clone());
			trace(c.type, c.fullScreen, c.interactive, c.bubbles, c.cancelable);
			var a:ActivityEvent = new ActivityEvent(ActivityEvent.ACTIVITY, true, true, true);
			trace(a.type, a.activating, a.bubbles, a.cancelable);
			var ac:ActivityEvent = ActivityEvent(a.clone());
			trace(ac.type, ac.activating, ac.bubbles, ac.cancelable);
		}
	}
}
