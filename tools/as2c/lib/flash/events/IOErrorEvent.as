package flash.events
{
	// text and errorID are TextEvent's and ErrorEvent's, as in Flash
	public class IOErrorEvent extends ErrorEvent
	{
		public static const IO_ERROR:String = "ioError";
		public static const STANDARD_OUTPUT_IO_ERROR:String = "standardOutputIoError";
		public static const STANDARD_ERROR_IO_ERROR:String = "standardErrorIoError";
		public static const STANDARD_INPUT_IO_ERROR:String = "standardInputIoError";

		public function IOErrorEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, text:String = "", id:int = 0)
		{
			super(type, bubbles, cancelable, text, id);
		}

		override public function clone():Event
		{
			return new IOErrorEvent(type, bubbles, cancelable, text, errorID);
		}
	}
}
