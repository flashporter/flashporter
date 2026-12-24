// flash.display.FrameLabel sends "frameLabel" (Flash Player 11.3) when the playhead enters its frame, before the frame's
// script (2026-12-23): it was a plain object without addEventListener. The clip is the one of T_SwfTimeline
// (tests/timeline_case.py): two frames, "first" and "second".
package {
	import flash.display.DisplayObject;
	import flash.display.FrameLabel;
	import flash.display.MovieClip;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.display.SwfTimeline;
	import flash.events.Event;
	import flash.events.EventDispatcher;

	public class T_FrameLabelEvent {
		private static function frame():void {
			MovieClip.advanceAll();
			MovieClip.runFrameScripts();
		}

		public static function run():void {
			SwfTimeline.symbolId = function(o:Object):int { return o is SwfPanelCase ? 4 : o is SwfParentCase ? 14 : -1; };
			SwfTimeline.symbolCreate = function(id:int):DisplayObject {
				return id == 4 ? new SwfPanelCase() : id == 14 ? new SwfParentCase() : null;
			};
			SwfTimeline.symbolClass = function(id:int):Class { return id == 4 ? SwfPanelCase : id == 14 ? SwfParentCase : null; };
			Sprite.swfAttach = SwfTimeline.attach;
			// on a stage: a clip off it waits while an incremental collection has not reached it (MovieClip.advanceAll), and
			// the frames counted below would hang on where the collector is
			var stage:Stage = new Stage();
			var panel:SwfPanelCase = new SwfPanelCase();
			stage.addChild(panel);
			var ball:MovieClip = panel.ball;
			ball.gotoAndStop(1);
			MovieClip.runFrameScripts();

			var labels:Array = ball.currentLabels;
			var second:FrameLabel = labels[1];
			trace(labels.length, second.name, second.frame, second is EventDispatcher, second == ball.currentLabels[1]);
			second.addEventListener(Event.FRAME_LABEL, function(e:Event):void {
				trace("frameLabel", (e.target as FrameLabel).name, "on frame", ball.currentFrame);
			});
			ball.addFrameScript(1, function():void { trace("script of frame 2"); });
			ball.play();
			frame();
			trace("frame", ball.currentFrame);
			frame();
			trace("frame", ball.currentFrame);
			ball.gotoAndStop("second");
			trace("sent there");
			frame();
			frame();
			trace("still there");
		}
	}
}
