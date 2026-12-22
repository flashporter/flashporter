package
{
	import flash.display.BitmapData;
	import flash.display.MovieClip;
	import flash.display.Shape;
	import flash.display.Stage;
	import flash.events.Event;
	import flash.events.ProgressEvent;
	import flash.filters.GlowFilter;

	// The SWF's own loading: Flash Player runs the first frame (its script adds the listeners), then says how much is loaded
	// and that all of it is. A preloader that waits for these events waited for ever (Icarus Needs, Every Day the Same Dream).
	public class T_OwnLoadEvents
	{
		public static function run():void
		{
			var stage:Stage = new Stage(400, 240);
			var doc:MovieClip = new MovieClip();
			stage.addChild(doc);
			var log:Array = [];
			doc.addFrameScript(0, function():void {
				log.push("script");
				doc.loaderInfo.addEventListener(ProgressEvent.PROGRESS, function(e:ProgressEvent):void {
					log.push("progress " + e.bytesLoaded / e.bytesTotal * 100 + " " + (e.target.bytesLoaded == e.target.bytesTotal));
				});
				doc.loaderInfo.addEventListener(Event.INIT, function(e:Event):void { log.push("init"); });
				doc.loaderInfo.addEventListener(Event.COMPLETE, function(e:Event):void { log.push("complete"); });
			});
			stage.enterFrame();
			stage.enterFrame();
			trace(log);

			// BitmapData.draw(object): with the object's own filters (Don't Escape's button: dark text on a dark ground,
			// seen by its white glow)
			var shape:Shape = new Shape();
			shape.graphics.beginFill(0x202020);
			shape.graphics.drawRect(10, 10, 10, 10);
			shape.graphics.endFill();
			shape.filters = [new GlowFilter(0xFFFFFF, 1, 2, 2, 20)];
			var bd:BitmapData = new BitmapData(30, 30, false, 0x202020);
			bd.draw(shape);
			trace((bd.getPixel(9, 15) & 255) > 128, bd.getPixel(15, 15).toString(16), bd.getPixel(3, 3).toString(16));
		}
	}
}
