package
{
	import flash.display.InteractiveObject;
	import flash.display.Loader;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.Event;
	import flash.events.IOErrorEvent;
	import flash.geom.Rectangle;
	import flash.net.URLLoader;
	import flash.net.URLRequest;
	import flash.utils.getTimer;

	// Code scan 2026-11-27, the AS3 library (tools/as2c/lib).
	// KS-65: the stylus target inside an object with a scrollRect: its children are drawn moved by
	//        -scrollRect.x, -scrollRect.y and were tested where they would be unscrolled.
	// KS-66: getBounds(null) is the object's own space (Ruffle: the object itself); it was the stage's.
	// KS-67: URLLoader.close() did nothing, and two load() calls both finished.
	// KS-68: Loader.load of a picture that is not in the game's files: IOErrorEvent #2035 (was COMPLETE).
	// KS-69: the SWF's loaderInfo.width / height are the stage's size (were 0).
	public class T_ScanLib
	{
		public static function run():void
		{
			var stage:Stage = new Stage(320, 200);

			// KS-65
			var root:Sprite = new Sprite();
			var view:Sprite = new Sprite();
			view.scrollRect = new Rectangle(100, 0, 50, 50);
			var child:Sprite = new Sprite();
			child.name = "child";
			child.x = 100;
			child.graphics.beginFill(0xFF0000);
			child.graphics.drawRect(0, 0, 10, 10);
			child.graphics.endFill();
			view.addChild(child);
			root.addChild(view);
			var hit:InteractiveObject = root.mouseTargetAt(5, 5);
			trace(hit == null ? "null" : hit.name);

			// KS-66
			var s:Sprite = new Sprite();
			s.x = 100;
			s.y = 50;
			s.graphics.beginFill(0);
			s.graphics.drawRect(10, 20, 30, 40);
			s.graphics.endFill();
			root.addChild(s);
			var b:Rectangle = s.getBounds(null);
			trace(b.x, b.y, b.width, b.height);

			// KS-67, KS-68
			var log:Array = [];
			var twice:URLLoader = new URLLoader();
			twice.addEventListener(IOErrorEvent.IO_ERROR, function(e:Event):void { log.push("twice"); });
			twice.load(new URLRequest("ks67_none.txt"));
			twice.load(new URLRequest("ks67_none.txt"));
			var shut:URLLoader = new URLLoader();
			shut.addEventListener(IOErrorEvent.IO_ERROR, function(e:Event):void { log.push("closed"); });
			shut.load(new URLRequest("ks67_none.txt"));
			shut.close();
			var pic:Loader = new Loader();
			pic.contentLoaderInfo.addEventListener(Event.COMPLETE, function(e:Event):void { log.push("picture complete"); });
			pic.contentLoaderInfo.addEventListener(IOErrorEvent.IO_ERROR, function(e:IOErrorEvent):void { log.push("picture " + e.errorID); });
			pic.load(new URLRequest("ks68_none.png"));
			for (var frame:int = 0; frame < 4; frame++) {
				var t0:int = getTimer();
				while (getTimer() < t0 + 12) {} // the queue runs what is due (T_AuditLoaderTimer)
				stage.enterFrame();
			}
			trace(log.join(","));

			// KS-69
			stage.addChild(root); // (off the stage loaderInfo is null: T_LoaderInfoOffStage)
			trace(s.loaderInfo.width, s.loaderInfo.height);
		}
	}
}
