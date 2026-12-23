package flash.events
{
	public class FileListEvent extends Event
	{
		public static const DIRECTORY_LISTING:String = "directoryListing";
		public static const SELECT_MULTIPLE:String = "selectMultiple";

		public var files:Array;

		public function FileListEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, files:Array = null)
		{
			super(type, bubbles, cancelable);
			this.files = files;
		}

		override public function clone():Event
		{
			return new FileListEvent(type, bubbles, cancelable, files);
		}
	}
}
