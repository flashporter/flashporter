// flash.net.URLLoader: the game's own files (a relative URL, read from the console's game files) load
// as in Flash: OPEN, PROGRESS, COMPLETE between frames, `data` by dataFormat. Anything else is the
// network, which the console port does not have: IOErrorEvent.IO_ERROR #2032, Flash's answer offline.
package flash.net
{
	import flash.display.LoaderInfo;
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.HTTPStatusEvent;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.utils.ByteArray;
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
			url = gameFile(url);
			return url != null && url.indexOf("://") < 0 && url.indexOf("mailto:") != 0;
		}

		// the game's own folder as a URL: its loaderInfo.url is file:///game.swf (LoaderInfo.as), so a game that
		// makes the URL of a file next to it from its own asks for file:///<name> (Microputt's MicroPuttContent.txt).
		// Flash Player reads such a file from the SWF's folder too. -> the path in the game's files (else the URL)
		public static function gameFile(url:String):String
		{
			if (url != null && url.indexOf(GAME_FOLDER) == 0)
				return url.substr(GAME_FOLDER.length);
			// the folder of the address the game was published at (LoaderInfo.gameUrl) is its own folder too
			var folder:String = LoaderInfo.gameUrl.substr(0, LoaderInfo.gameUrl.lastIndexOf("/") + 1);
			if (url != null && folder.length > 0 && url.indexOf(folder) == 0)
				return url.substr(folder.length);
			return url;
		}

		public static const GAME_FOLDER:String = "file:///";

		public function load(request:URLRequest):void
		{
			var url:String = request.url;
			var binary:Boolean = dataFormat == URLLoaderDataFormat.BINARY;
			var bytes:ByteArray = isLocal(url) && binary ? NativeFile.readBytes(gameFile(url)) : null;
			var text:String = isLocal(url) && !binary ? NativeFile.read(gameFile(url)) : null;
			var self:URLLoader = this;
			var id:int = ++_loading;
			TimerQueue.add(function():void {
				if (id != self._loading)
					return; /* stopped (close) or replaced (load again) */
				var len:uint = 0;
				if (binary) {
					if (bytes == null) {
						self.dispatchEvent(new HTTPStatusEvent(HTTPStatusEvent.HTTP_STATUS, false, false, 0));
						self.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2032: Stream Error. URL: " + url, 2032));
						return;
					}
					len = bytes.length;
				} else {
					if (text == null) {
						self.dispatchEvent(new HTTPStatusEvent(HTTPStatusEvent.HTTP_STATUS, false, false, 0));
						self.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2032: Stream Error. URL: " + url, 2032));
						return;
					}
					len = text.length;
				}
				self.dispatchEvent(new Event(Event.OPEN));
				if (id != self._loading)
					return;
				self.bytesLoaded = self.bytesTotal = len;
				self.dispatchEvent(new ProgressEvent(ProgressEvent.PROGRESS, false, false, len, len));
				if (id != self._loading)
					return;
				if (binary)
					self.data = bytes;
				else if (self.dataFormat == URLLoaderDataFormat.VARIABLES)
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
