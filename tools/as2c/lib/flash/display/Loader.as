// flash.display.Loader written in AS3. A picture of the game's own files (load(URLRequest) of a .png /
// .jpg / .gif) becomes a Bitmap; anything else (a SWF: loadBytes of an embedded movie, a sponsor
// intro; a URL on the network) cannot run on the console: ADAPTATION, the load completes with an empty
// one-frame MovieClip as content (a network URL: IOErrorEvent #2035 "URL Not Found", as offline Flash).
// The sounds such a SWF starts in its first frame are played when they are plain samples (SwfSound.as: programs
// made a SWF around samples they computed, the way to play them before Flash Player 10).
// Events on contentLoaderInfo between frames: OPEN, PROGRESS, INIT, COMPLETE (Flash's order).
// A SWF of the game's own files that port.json "translated": {"movies"} names was translated with the game
// (port.py): load() of its URL makes an instance of its document class (LoadedMovie_<url>.document) as
// content, and its sprites, shapes and text come from its own timeline (SwfTimeline.addMovie).
package flash.display
{
	import flash.events.Event;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.events.UncaughtErrorEvents;
	import flash.media.SwfSound;
	import flash.net.URLLoader;
	import flash.net.URLRequest;
	import flash.utils.ByteArray;
	import flash.utils.TimerQueue;
	import flash.system.LoaderContext;
	import flash.utils.getDefinitionByName;

	public class Loader extends DisplayObjectContainer
	{
		private var _info:LoaderInfo = new LoaderInfo();
		private var _content:DisplayObject;
		// the load that has not finished yet (TimerQueue id, 0: none): close(), unload() and a new load()
		// cancel it; it completed anyway and the first of two loads was reported under the second's URL
		// (audit OT-02, 2026-11-25)
		private var _pending:uint = 0;
		// counts the cancels: a load whose events are being sent stops sending them when a listener of
		// one of them cancels it (unload, close, another load): its INIT and COMPLETE came after an
		// unload, or a second COMPLETE for the new URL (audit DS-05, 2026-11-26)
		private var _gen:uint = 0;

		private function cancel():void
		{
			_gen++;
			if (_pending != 0) {
				TimerQueue.remove(_pending);
				_pending = 0;
			}
		}
		public var uncaughtErrorEvents:UncaughtErrorEvents = new UncaughtErrorEvents();

		// LoaderContext.parameters: contentLoaderInfo.parameters of what is loaded with it
		private function begin(context:Object):void
		{
			cancel();
			_info.contentType = "application/x-shockwave-flash";
			var given:LoaderContext = context as LoaderContext;
			_info.parameters = given != null && given.parameters != null ? given.parameters : {};
		}

		public function Loader()
		{
			super();
			_info.loader = this;
			_info.url = null; // nothing is loaded yet (OpenFL's LoaderInfoTest, which Adobe AIR runs as well)
			_info.contentType = null;
		}

		public function get content():DisplayObject { return _content; }
		public function get contentLoaderInfo():LoaderInfo { return _info; }

		public static function isPicture(url:String):Boolean
		{
			var u:String = url == null ? "" : url.toLowerCase().split("?")[0];
			return endsWith(u, ".png") || endsWith(u, ".jpg") || endsWith(u, ".gif") || endsWith(u, ".jpeg");
		}

		// `u.lastIndexOf(x) == u.length - x.length` alone was true for a name one character shorter than x
		// (-1 == -1): a 3-letter name without an extension ("abc", "swf") was loaded as a picture (2026-11-22)
		private static function endsWith(u:String, x:String):Boolean
		{
			return u.length >= x.length && u.lastIndexOf(x) == u.length - x.length;
		}

		// the IOErrorEvent #2035 of a URL that cannot be loaded, once after the current frame
		private function failSoon(url:String):void
		{
			var self:Loader = this;
			_pending = TimerQueue.add(function():void {
				self._pending = 0;
				self._info.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2035: URL Not Found. URL: " + url, 2035));
			}, 0, [], false);
		}

		public function load(request:URLRequest, context:Object = null):void
		{
			var url:String = request == null ? null : request.url;
			begin(context);
			_info.url = url;
			if (KongregateOffline.isApiUrl(url)) {
				finish(new KongregateOffline()); // ADAPTATION: KongregateOffline.as
				return;
			}
			var path:String = URLLoader.gameFile(url); // file:/// of the game's own folder: its own file (URLLoader.as)
			var movie:Class = translatedMovie(path); // also of a site's URL (T_LoaderSiteMovie)
			if (movie != null) {
				finish(null, null, movie);
				return;
			}
			if (path != null && path.indexOf("://") > 0) {
				failSoon(url);
				return;
			}
			if (isPicture(path) && !NativePicture.exists(path)) {
				// a picture that is not in the game's files: Flash's IOErrorEvent #2035, as for a URL. It
				// completed with an empty Bitmap (code scan KS-68)
				failSoon(url);
				return;
			}
			if (isPicture(path)) {
				finish(new Bitmap(NativePicture.load(path)));
				return;
			}
			finish(new MovieClip());
		}

		// the class port.py made for a SWF that port.json "movies" names (null: the SWF was not translated)
		public static function movieClassName(url:String):String
		{
			if (url == null)
				return null;
			var u:String = url;
			while (u.indexOf("./") == 0)
				u = u.substr(2);
			var out:String = "LoadedMovie_";
			for (var i:int = 0; i < u.length; i++) {
				var c:String = u.charAt(i);
				out += (c >= "a" && c <= "z") || (c >= "A" && c <= "Z") || (c >= "0" && c <= "9") ? c : "_";
			}
			return out;
		}

		private static function translatedMovie(url:String):Class
		{
			var name:String = movieClassName(url);
			if (name == null)
				return null;
			try {
				return getDefinitionByName(name) as Class;
			} catch (e:Error) {
			}
			return null;
		}

		// Optional hook installed by SwfSymbols (tools/swftimeline/symbols.py) when port.json names a
		// timeline SWF loaded via loadBytes(): returns a MovieClip built from its root timeline when
		// the ByteArray matches, or null otherwise.
		public static var swfTimeline:Function;

		// Set by SwfSymbols when the SWFs embedded in the game's code were translated with it (port.json "translated":
		// {"embedded": true}): SwfTimeline.create, (character:int):DisplayObject
		public static var swfCreate:Function;

		public function loadBytes(bytes:Object, context:Object = null):void
		{
			// a PNG or JPEG becomes a Bitmap, as in Flash (it was an empty MovieClip, 2026-11-22).
			begin(context);
			var ba:ByteArray = bytes as ByteArray;
			var picture:BitmapData = decodePng(ba);
			if (picture == null)
				picture = NativePicture.decodeJpeg(ba);
			if (picture != null) {
				finish(new Bitmap(picture));
				return;
			}
			var size:Array = SwfHeader.size(ba);
			var document:int = swfCreate != null ? SwfHeader.character(ba) : -1;
			if (document >= 0) {
				finish(null, null, null, document, size); // (its timeline starts its sounds)
				return;
			}
			var tl:MovieClip = swfTimeline != null ? (swfTimeline(ba) as MovieClip) : null;
			if (tl != null) {
				finish(tl, SwfSound.read(ba), null, -1, size);
				return;
			}
			var mc:MovieClip = new MovieClip();
			mc.setTimeline(swfFrames(ba));
			finish(mc, SwfSound.read(ba), null, -1, size);
		}

		// A PNG file -> BitmapData (null: not a PNG, or one this cannot read): PngDecoder.as
		public static function decodePng(b:ByteArray):BitmapData
		{
			return PngDecoder.decode(b);
		}

		// the frame count in a SWF header (1 when there is none): SwfHeader.as
		public static function swfFrames(b:ByteArray):int
		{
			return SwfHeader.frames(b);
		}

		// `movie`: port.py's class for a translated SWF, whose static `document` is the document class made when the load completes (its constructor runs
		// before INIT, off the display list, as a loaded SWF's does); `document`: the same for the timeline's character of
		// that number; `size`: the loaded SWF's stage
		private function finish(c:DisplayObject, sounds:Array = null, movie:Class = null, document:int = -1,
			size:Array = null):void
		{
			var self:Loader = this;
			var gen:uint = _gen;
			_pending = TimerQueue.add(function():void {
				self._pending = 0;
				if (movie != null || document >= 0) {
					// port.py's class for a translated SWF: its static `document` is the SWF's document class
					var made:Class = movie != null && movie["document"] is Class ? movie["document"] as Class : movie;
					DisplayObject.adoptingInfo = self._info;
					DisplayObject.adoptingInfoClass = made;
					try {
						c = (made != null ? new made() : swfCreate(document)) as DisplayObject;
					} finally {
						DisplayObject.adoptingInfo = null;
						DisplayObject.adoptingInfoClass = null;
					}
				}
				if (c == null)
					c = new MovieClip();
				self.removeChildren();
				self._content = c;
				self._info.content = c;
				// the size of what was loaded (a picture's, a SWF's stage) (KS-69)
				var bm:Bitmap = c as Bitmap;
				self._info.width = bm != null && bm.bitmapData != null ? bm.bitmapData.width : size != null ? size[0] : 0;
				self._info.height = bm != null && bm.bitmapData != null ? bm.bitmapData.height : size != null ? size[1] : 0;
				c.loadedBy = self._info; // content.loaderInfo == contentLoaderInfo (OT-03)
				self.addChild(c);
				for each (var s:SwfSound in sounds)
					s.start();
				self._info.dispatchEvent(new Event(Event.OPEN));
				if (self._gen != gen)
					return;
				self._info.dispatchEvent(new ProgressEvent(ProgressEvent.PROGRESS, false, false, 1, 1));
				if (self._gen != gen)
					return;
				self._info.dispatchEvent(new Event(Event.INIT));
				if (self._gen != gen)
					return;
				self._info.dispatchEvent(new Event(Event.COMPLETE));
			}, 0, [], false);
		}

		public function unload():void
		{
			cancel();
			removeChildren();
			_content = null;
			_info.content = null; // the old content is not held through contentLoaderInfo (OT-03)
			_info.dispatchEvent(new Event(Event.UNLOAD));
		}

		public function unloadAndStop(gc:Boolean = true):void { unload(); }
		public function close():void
		{
			cancel();
		}
	}
}
