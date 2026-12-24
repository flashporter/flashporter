package
{
	import flash.display.Bitmap;
	import flash.display.Loader;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.Event;
	import flash.events.IOErrorEvent;
	import flash.net.URLLoader;
	import flash.net.URLRequest;
	import flash.utils.getTimer;

	// 2026-12-18, Microputt: the game reads its sponsor's file next to it. It takes its own URL (loaderInfo.url,
	// file:///game.swf here), cuts it after the last "/" and loads file:///MicroPuttContent.txt: the loaders took
	// every "://" for the network and gave IOErrorEvent #2032, so its name and messages were never read.
	// Flash Player reads a file:/// URL of the SWF's own folder from the disk (a local SWF in the local-with-file
	// sandbox); a URL of the network is still an error offline.
	public class T_GameFolderUrl
	{
		public static function run():void
		{
			var stage:Stage = new Stage(320, 200);
			var log:Array = [];
			var me:Sprite = new Sprite();
			stage.addChild(me); // (off the stage loaderInfo is null: T_LoaderInfoOffStage)
			var url:String = me.loaderInfo.url;
			var folder:String = url.substring(0, url.lastIndexOf("/") + 1);
			trace(folder);

			var text:URLLoader = new URLLoader();
			text.addEventListener(Event.COMPLETE, function(e:Event):void { log.push("text " + String(text.data).split("\n")[0]); });
			text.addEventListener(IOErrorEvent.IO_ERROR, function(e:IOErrorEvent):void { log.push("text " + e.errorID); });
			text.load(new URLRequest(folder + "pics/words.csv"));

			var pic:Loader = new Loader();
			pic.contentLoaderInfo.addEventListener(Event.COMPLETE, function(e:Event):void {
				log.push("picture " + Bitmap(pic.content).bitmapData.width + "x" + Bitmap(pic.content).bitmapData.height);
			});
			pic.contentLoaderInfo.addEventListener(IOErrorEvent.IO_ERROR, function(e:IOErrorEvent):void { log.push("picture " + e.errorID); });
			pic.load(new URLRequest(folder + "pics/BOX.png"));

			var net:URLLoader = new URLLoader();
			net.addEventListener(Event.COMPLETE, function(e:Event):void { log.push("network complete"); });
			net.addEventListener(IOErrorEvent.IO_ERROR, function(e:IOErrorEvent):void { log.push("network " + e.errorID); });
			net.load(new URLRequest("http://www.example.com/pics/words.csv"));

			for (var frame:int = 0; frame < 4; frame++) {
				var t0:int = getTimer();
				while (getTimer() < t0 + 12) {} // the queue runs what is due (T_AuditLoaderTimer)
				stage.enterFrame();
			}
			trace(log.join(","));
			trace(pic.contentLoaderInfo.url);
		}
	}
}
