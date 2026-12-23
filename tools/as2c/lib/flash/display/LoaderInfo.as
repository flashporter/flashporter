// flash.display.LoaderInfo: the SWF's own loading state. The program is all there from the start:
// bytesLoaded == bytesTotal, so preloaders go on at once; the events come after the first frame (tellLoaded).
package flash.display
{
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.ProgressEvent;
	import flash.events.UncaughtErrorEvents;
	import flash.system.ApplicationDomain;

	public class LoaderInfo extends EventDispatcher
	{
		// the address the game runs at: a local file, or the address it was published at (port.json "translated": {"url"}), set
		// before the document is made. ADAPTATION: a game that only runs on its own site looks at it (loaderInfo.url,
		// LocalConnection.domain); Flashpoint opens each such game at its own address through a local server
		public static var gameUrl:String = "file:///game.swf";

		// the host of gameUrl ("" for a file)
		public static function gameHost():String
		{
			var at:int = gameUrl.indexOf("://");
			if (at < 0 || gameUrl.indexOf("file:") == 0)
				return "";
			return gameUrl.substr(at + 3).split("/")[0].split(":")[0];
		}

		public var url:String = gameUrl;
		public var loaderURL:String = gameUrl;
		public var bytesLoaded:uint = 1;
		public var bytesTotal:uint = 1;
		public var contentType:String = "application/x-shockwave-flash";
		public var frameRate:Number = 30;
		public var width:int = 0;
		public var height:int = 0;
		public var swfVersion:uint = 10;
		public var actionScriptVersion:uint = 3;
		public var parameters:Object = {};
		public var content:DisplayObject;
		public var loader:Object;
		public var sharedEvents:EventDispatcher = new EventDispatcher();
		// the SWF's own domain: what getDefinition / getDefinitionByName look in (Doodle God's FlashApplication)
		public var applicationDomain:ApplicationDomain = ApplicationDomain.currentDomain;
		public var isURLInaccessible:Boolean = false;
		public var childAllowsParent:Boolean = true;
		public var parentAllowsChild:Boolean = true;
		public var sameDomain:Boolean = true;
		public var bytes:Object;
		public var uncaughtErrorEvents:UncaughtErrorEvents = new UncaughtErrorEvents();

		// the SWF is loaded: Stage.enterFrame calls it once, when the first frame's scripts have added their listeners
		public function tellLoaded():void
		{
			dispatchEvent(new ProgressEvent(ProgressEvent.PROGRESS, false, false, bytesLoaded, bytesTotal));
			dispatchEvent(new Event(Event.INIT));
			dispatchEvent(new Event(Event.COMPLETE));
		}

		public function LoaderInfo()
		{
			super();
		}
	}
}
