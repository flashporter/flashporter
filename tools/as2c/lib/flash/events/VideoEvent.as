package flash.events
{
	public class VideoEvent extends Event
	{
		public static const RENDER_STATE:String = "renderState";
		public static const RENDER_STATUS_ACCELERATED:String = "accelerated";
		public static const RENDER_STATUS_SOFTWARE:String = "software";
		public static const RENDER_STATUS_UNAVAILABLE:String = "unavailable";

		private var _status:String;

		public function VideoEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, status:String = null)
		{
			super(type, bubbles, cancelable);
			_status = status;
		}

		public function get status():String { return _status; }

		override public function clone():Event
		{
			return new VideoEvent(type, bubbles, cancelable, _status);
		}
	}
}
