package flash.net
{
	public final class URLRequest
	{
		public var url:String;
		public var method:String = "GET";
		public var data:Object;
		public var contentType:String; // null until it is set (OpenFL's URLRequestTest, which Adobe AIR runs as well)
		public var requestHeaders:Array = [];
		public var digest:String;
		public var followRedirects:Boolean = true;
		public var cacheResponse:Boolean = true;
		public var useCache:Boolean = true;
		public var manageCookies:Boolean = true;
		public var idleTimeout:Number = 0;
		public var userAgent:String = "as2c";
		public var authenticate:Boolean = true;

		public function URLRequest(url:String = null)
		{
			this.url = url;
		}
	}
}
