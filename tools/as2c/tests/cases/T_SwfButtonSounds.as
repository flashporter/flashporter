// 2026-12-24: the sounds of a button symbol (DefineButtonSound) were not carried over: a button of the timeline was silent
// when the pointer came onto it or pressed it, in an AVM1 movie too. The SWF is tests/timeline_case.py. The expected lines are
// the SWF specification's: a sound for each of OverUpToIdle, IdleToOverUp, OverUpToOverDown and OverDownToOverUp, and none for
// another change (dragged off, back on, released outside). Not run in Flash Player.
package {
	import flash.display.SimpleButton;
	import flash.display.Stage;
	import flash.display.SwfTimeline;
	import flash.events.MouseEvent;
	import flash.media.SoundTransform;

	public class T_SwfButtonSounds {
		private static function send(o:*, type:String, down:Boolean):void {
			var e:MouseEvent = new MouseEvent(type, type != MouseEvent.ROLL_OUT && type != MouseEvent.ROLL_OVER);
			e.buttonDown = down;
			o.dispatchEvent(e);
		}

		public static function run():void {
			var log:Array = [];
			var heard:Function = function(id:int, flags:int, loops:int, transform:SoundTransform = null):void {
				log.push(id + "/" + flags + "/" + loops + (transform != null ? "/" + transform.volume : ""));
			};
			var stage:Stage = new Stage(200, 100);
			var b:SimpleButton = SwfTimeline.create(3) as SimpleButton;
			stage.addChild(b);

			// the sounds themselves: the third is not started while the second plays, the fourth is a stop
			var before:int = SwfTimeline.soundsStarted;
			send(b, MouseEvent.ROLL_OVER, false);
			trace("over", SwfTimeline.soundsStarted - before);
			send(b, MouseEvent.ROLL_OUT, false);
			trace("out", SwfTimeline.soundsStarted - before);

			b.setSwfSounds(SwfTimeline.character(3).sounds, heard);
			var step:Function = function(name:String, o:*, type:String, down:Boolean):void {
				log = [];
				send(o, type, down);
				trace(name, log.length == 0 ? "-" : log.join(" "));
			};
			step("mouseOver", b, MouseEvent.MOUSE_OVER, false);
			step("rollOver", b, MouseEvent.ROLL_OVER, false);
			step("mouseDown", b, MouseEvent.MOUSE_DOWN, true);
			step("mouseUp", b, MouseEvent.MOUSE_UP, false);
			step("click", b, MouseEvent.CLICK, false);
			step("rollOut", b, MouseEvent.ROLL_OUT, false);
			b.soundTransform = new SoundTransform(0.5);
			step("rollOver", b, MouseEvent.ROLL_OVER, false);
			step("mouseDown", b, MouseEvent.MOUSE_DOWN, true);
			step("dragged off", b, MouseEvent.ROLL_OUT, true);
			step("dragged back", b, MouseEvent.ROLL_OVER, true);
			step("dragged off", b, MouseEvent.ROLL_OUT, true);
			step("released outside", stage, MouseEvent.MOUSE_UP, false);
			step("rollOver", b, MouseEvent.ROLL_OVER, false);
			log = [];
			b.enabled = false;
			trace("disabled", log.length);
			trace(SwfTimeline.character(1).sounds, new SimpleButton().dispatchEvent(new MouseEvent(MouseEvent.ROLL_OVER)));
		}
	}
}
