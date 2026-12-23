package
{
	import flash.display.Loader;
	import flash.display.Stage;
	import flash.events.Event;
	import flash.events.IOErrorEvent;
	import flash.net.URLRequest;
	import flash.utils.getTimer;

	// 2026-12-23, Demons vs Fairyland: the game loads its site's http://agi.armorgames.com/assets/agi/AGI.swf, which
	// port.json "movies" gives it (translated with the game: LoadedMovie_<url>). load() took every "://" for the
	// network first and gave IOErrorEvent #2035, so the game waited for it on LOADING. A URL without one still fails.
	public class T_LoaderSiteMovie
	{
		public static function run():void
		{
			var stage:Stage = new Stage(320, 200);
			var log:Array = [];
			var known:Class = LoadedMovie_http___www_example_com_api_swf;
			var given:Loader = new Loader();
			given.contentLoaderInfo.addEventListener(Event.COMPLETE, function(e:Event):void {
				log.push("complete " + (given.content is known) + " " + Object(e.currentTarget.content).isLoggedIn());
			});
			given.contentLoaderInfo.addEventListener(IOErrorEvent.IO_ERROR, function(e:IOErrorEvent):void { log.push("error " + e.errorID); });
			given.load(new URLRequest("http://www.example.com/api.swf"));

			var other:Loader = new Loader();
			other.contentLoaderInfo.addEventListener(Event.COMPLETE, function(e:Event):void { log.push("other complete"); });
			other.contentLoaderInfo.addEventListener(IOErrorEvent.IO_ERROR, function(e:IOErrorEvent):void { log.push("other " + e.errorID); });
			other.load(new URLRequest("http://www.example.com/other.swf"));

			for (var frame:int = 0; frame < 4; frame++) {
				var t0:int = getTimer();
				while (getTimer() < t0 + 12) {} // the queue runs what is due (T_AuditLoaderTimer)
				stage.enterFrame();
			}
			trace(log.join(", "));
			trace(given.contentLoaderInfo.url);
		}
	}
}

import flash.display.Sprite;

class LoadedMovie_http___www_example_com_api_swf extends Sprite
{
	public function isLoggedIn():Boolean { return false; }
}
