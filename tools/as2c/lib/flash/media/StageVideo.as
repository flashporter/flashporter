// flash.media.StageVideo: a video that the hardware shows behind the stage. This console has none: stage.stageVideos is empty and a
// StageVideoAvailabilityEvent says "unavailable", so a program takes a Video instead. The class is here for its type.
package flash.media
{
	import flash.events.EventDispatcher;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class StageVideo extends EventDispatcher
	{
		public var depth:int = 0;
		public var pan:Point = new Point(0, 0);
		public var viewPort:Rectangle = new Rectangle();
		public var zoom:Point = new Point(1, 1);

		public function get colorSpaces():Vector.<String> { return new Vector.<String>(); }
		public function get videoWidth():int { return 0; }
		public function get videoHeight():int { return 0; }
		public function attachNetStream(netStream:Object):void {}
		public function attachCamera(theCamera:Object):void {}
	}
}
