// flash.events.FullScreenEvent: FULL_SCREEN when the stage goes full screen and back (Doodle God listens for
// it to lay its dialog out again); FULL_SCREEN_INTERACTIVE_ACCEPTED from the full-screen permission dialog.
// Extends ActivityEvent as in Flash Player.
package flash.events
{
	public class FullScreenEvent extends ActivityEvent
	{
		public static const FULL_SCREEN:String = "fullScreen";
		public static const FULL_SCREEN_INTERACTIVE_ACCEPTED:String = "fullScreenInteractiveAccepted";

		public var fullScreen:Boolean;
		public var interactive:Boolean;

		public function FullScreenEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false,
			fullScreen:Boolean = false, interactive:Boolean = false)
		{
			super(type, bubbles, cancelable);
			this.fullScreen = fullScreen;
			this.interactive = interactive;
		}

		override public function clone():Event
		{
			return new FullScreenEvent(type, bubbles, cancelable, fullScreen, interactive);
		}
	}
}
