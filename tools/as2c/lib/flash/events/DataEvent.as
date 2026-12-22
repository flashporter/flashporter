package flash.events
{
	public class DataEvent extends TextEvent
	{
		public static const DATA:String = "data";
		public static const UPLOAD_COMPLETE_DATA:String = "uploadCompleteData";

		public function DataEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, data:String = "")
		{
			super(type, bubbles, cancelable, data);
		}

		public function get data():String { return text; }
		public function set data(value:String):void { text = value; }

		override public function clone():Event
		{
			return new DataEvent(type, bubbles, cancelable, text);
		}

		override public function toString():String
		{
			return formatToString("DataEvent", "type", "bubbles", "cancelable", "eventPhase", "data");
		}
	}
}
