// Loader.loadBytes of a SWF embedded in the game's code that was translated with it: what is in its place says which
// character its document is (tools/swftimeline/export_timeline.py stub); the document is made when the load completes
package
{
	import flash.display.DisplayObject;
	import flash.display.Loader;
	import flash.display.MovieClip;
	import flash.display.Stage;
	import flash.events.Event;
	import flash.utils.ByteArray;
	import flash.utils.getTimer;

	public class T_LoaderEmbedded
	{
		private static var made:Array = [];
		private static var stage:Stage = new Stage();

		// 550x400, 30 frames a second, 7 frames; the tag: character 300
		private static function swf(tag:Array):ByteArray
		{
			var b:ByteArray = new ByteArray();
			for each (var n:int in [0x46, 0x57, 0x53, 10, 0, 0, 0, 0, 0x78, 0x00, 0x05, 0x5F, 0x00, 0x00, 0x0F, 0xA0, 0x00, 0, 30, 7, 0].concat(tag))
				b.writeByte(n);
			b[4] = b.length;
			return b;
		}

		private static function load(name:String, bytes:ByteArray):void
		{
			var l:Loader = new Loader();
			l.contentLoaderInfo.addEventListener(Event.COMPLETE, function(e:Event):void {
				var mc:MovieClip = l.content as MovieClip;
				trace(name, "document", mc.name == "document", "frames", mc.totalFrames, "stage", l.contentLoaderInfo.width, l.contentLoaderInfo.height,
					"parent", mc.parent == l, "info", mc.loaderInfo == l.contentLoaderInfo);
			});
			l.loadBytes(bytes);
			trace(name, "asked, made", made.length);
			var t:int = getTimer();
			while (getTimer() < t + 5) {}
			stage.enterFrame();
			trace(name, "done, made", made.length, made[0]);
		}

		public static function run():void
		{
			Loader.swfCreate = function(id:int):DisplayObject {
				made.push(id);
				if (id == 301) {
					DisplayObject.adoptingInfoClass = LoadedDocument; // (as SwfTimeline.create)
					return new LoadedDocument();
				}
				if (id != 300)
					return null;
				var mc:MovieClip = new MovieClip();
				mc.name = "document";
				return mc;
			};
			load("translated", swf([0x84, 0xFF, 0x46, 0x50, 1, 44, 0, 0]));
			made = [];
			load("with a class", swf([0x84, 0xFF, 0x46, 0x50, 1, 45, 0, 0]));
			made = [];
			load("another SWF", swf([0x40, 0, 0, 0]));
			load("short", swf([]));
		}
	}
}
