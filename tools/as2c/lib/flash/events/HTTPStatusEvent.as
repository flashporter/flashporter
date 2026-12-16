package flash.events
{
	public class HTTPStatusEvent extends Event
	{
		public static const HTTP_STATUS:String = "httpStatus";
		public static const HTTP_RESPONSE_STATUS:String = "httpResponseStatus";

		public var status:int;
		public var responseURL:String;
		public var responseHeaders:Array = [];
		public var redirected:Boolean = false;

		public function HTTPStatusEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, status:int = 0, redirected:Boolean = false)
		{
			super(type, bubbles, cancelable);
			this.status = status;
			this.redirected = redirected;
		}

		override public function clone():Event
		{
			// the fields the constructor does not take, or they are lost when an event is dispatched again (audit DR4)
			var e:HTTPStatusEvent = new HTTPStatusEvent(type, bubbles, cancelable, status, redirected);
			e.responseURL = responseURL;
			e.responseHeaders = responseHeaders;
			return e;
		}
	}
}
