package flash.events
{
	public class StageVideoEvent extends Event
	{
		public static const RENDER_STATE:String = "renderState";
		public static const RENDER_STATUS_ACCELERATED:String = "accelerated";
		public static const RENDER_STATUS_SOFTWARE:String = "software";
		public static const RENDER_STATUS_UNAVAILABLE:String = "unavailable";

		private var _status:String;
		private var _colorSpace:String;

		public function StageVideoEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, status:String = null, colorSpace:String = null)
		{
			super(type, bubbles, cancelable);
			_status = status;
			_colorSpace = colorSpace;
		}

		public function get status():String { return _status; }
		public function get colorSpace():String { return _colorSpace; }

		override public function clone():Event
		{
			return new StageVideoEvent(type, bubbles, cancelable, _status, _colorSpace);
		}
	}
}
