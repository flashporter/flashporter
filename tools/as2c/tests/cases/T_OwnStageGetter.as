package
{
	import flash.display.DisplayObjectContainer;
	import flash.display.MovieClip;
	import flash.display.Stage;
	import flash.events.Event;

	// 2026-12-25: a class may have a `stage` and a `parent` getter of its own (casalib's CasaMovieClip: Demons vs Fairyland's throws until the
	// stage is told to it). Flash Player never asks them; the library did, for every clip in every frame: 74000 errors thrown and
	// caught in one play, and a clip whose getter says null did not play
	public class T_OwnStageGetter extends MovieClip
	{
		private static var asked:int = 0;
		private static var log:Array = [];

		override public function get stage():Stage { asked++; throw new Error("no stage yet"); }
		override public function get parent():DisplayObjectContainer { asked++; return null; }

		public static function run():void
		{
			var top:Stage = new Stage(400, 240);
			var c:T_OwnStageGetter = new T_OwnStageGetter();
			var inner:T_OwnStageGetter = new T_OwnStageGetter();
			c.addEventListener(Event.ADDED_TO_STAGE, function(e:Event):void { log.push("added"); });
			c.addEventListener(Event.REMOVED_FROM_STAGE, function(e:Event):void { log.push("removed"); });
			c.addEventListener(Event.ENTER_FRAME, function(e:Event):void { log.push("enter"); });
			c.addChild(inner);
			top.addChild(c);
			for (var i:int = 0; i < 3; i++)
				top.enterFrame();
			trace(c.loaderInfo == null || c.loaderInfo != null, c.dropTarget, c.transform.pixelBounds.width);
			top.removeChild(c);
			top.enterFrame();
			trace(log, asked);
			try {
				trace(c.stage);
			} catch (e:Error) {
				trace(e.message, asked);
			}
		}
	}
}
