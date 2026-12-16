// flash.net.URLLoader: the game's own files (a relative URL, read from the console's game files) load
// as in Flash: OPEN, PROGRESS, COMPLETE between frames, `data` by dataFormat. Anything else is the
// network, which the console port does not have: IOErrorEvent.IO_ERROR #2032, Flash's answer offline.
// ADAPTATION: dataFormat BINARY gives the text too (ByteArray is not complete yet).
package flash.net
{
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.HTTPStatusEvent;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.utils.TimerQueue;

	public class URLLoader extends EventDispatcher
	{
		public var data:*;
		public var dataFormat:String = "text";
		public var bytesLoaded:uint = 0;
		public var bytesTotal:uint = 0;
		// the load that may still finish: a second load() or close() stops the one before, as in Flash. Both
		// finished, each with its COMPLETE, and close() did nothing (code scan KS-67)
		private var _loading:int = 0;

		public function URLLoader(request:URLRequest = null)
		{
			super();
			if (request != null)
				load(request);
		}

		public static function isLocal(url:String):Boolean
		{
			return url != null && url.indexOf("://") < 0 && url.indexOf("mailto:") != 0;
		}

		public function load(request:URLRequest):void
		{
			var url:String = request.url;
			var text:String = isLocal(url) ? NativeFile.read(url) : null;
			var self:URLLoader = this;
			var id:int = ++_loading;
			TimerQueue.add(function():void {
				if (id != self._loading)
					return; /* stopped (close) or replaced (load again) */
				if (text == null) {
					self.dispatchEvent(new HTTPStatusEvent(HTTPStatusEvent.HTTP_STATUS, false, false, 0));
					self.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2032: Stream Error. URL: " + url, 2032));
					return;
				}
				self.dispatchEvent(new Event(Event.OPEN));
				if (id != self._loading)
					return;
				self.bytesLoaded = self.bytesTotal = text.length;
				self.dispatchEvent(new ProgressEvent(ProgressEvent.PROGRESS, false, false, text.length, text.length));
				if (id != self._loading)
					return;
				if (self.dataFormat == URLLoaderDataFormat.VARIABLES)
					self.data = new URLVariables(text);
				else
					self.data = text;
				self.dispatchEvent(new HTTPStatusEvent(HTTPStatusEvent.HTTP_STATUS, false, false, 200));
				if (id != self._loading)
					return;
				self.dispatchEvent(new Event(Event.COMPLETE));
			}, 0, [], false);
		}

		public function close():void
		{
			_loading++;
		}
	}
}
