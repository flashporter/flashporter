// flash.media.StageVideo (2026-12-23): the classes and stage.stageVideos were missing. A program asks with a listener whether there is
// one and takes a Video when there is not.
package {
	import flash.display.Stage;
	import flash.events.StageVideoAvailabilityEvent;
	import flash.events.StageVideoEvent;
	import flash.media.StageVideo;
	import flash.media.StageVideoAvailability;
	import flash.utils.getTimer;

	public class T_StageVideo {
		public static function run():void {
			var stage:Stage = new Stage();
			var all:Vector.<StageVideo> = stage.stageVideos;
			trace(all.length);
			stage.addEventListener(StageVideoAvailabilityEvent.STAGE_VIDEO_AVAILABILITY, function(e:StageVideoAvailabilityEvent):void {
				trace(e.type, e.availability == StageVideoAvailability.UNAVAILABLE);
			});
			trace("added");
			var t0:int = getTimer();
			while (getTimer() < t0 + 3) {}
			stage.enterFrame();
			stage.enterFrame();
			trace(new StageVideoEvent(StageVideoEvent.RENDER_STATE, false, false, "software", "BT.709").colorSpace);
		}
	}
}
