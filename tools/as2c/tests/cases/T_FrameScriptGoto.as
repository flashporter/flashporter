package
{
	import flash.display.MovieClip;
	import flash.display.Stage;
	import flash.events.Event;

	// 2026-12-23, Demons vs Fairyland: its curtain's frame script is `dispatchEvent(new Event("closed")); stop();` and the
	// listener sends the curtain on with gotoAndPlay("open"). The stop() held it there: LOADING for ever. In Flash a clip that
	// is sent to a frame by its own frame script goes there after the script, with the state the goto says, whatever
	// stop() or play() came after it, and until then the script sees the frame it is on.
	// The numbers are those of Adobe's Flash Player 32 (a SWF of six frames for each line, its window looked at).
	public class T_FrameScriptGoto
	{
		private static function ends(stage:Stage, script:Function):int
		{
			var shown:int = 0;
			var c:MovieClip = new MovieClip();
			c.setSwfTimeline(6, ["open"], [4], function(frame:int):void { shown = frame; });
			c.addFrameScript(1, function():void { script(c); }, 5, function():void { c.stop(); });
			stage.addChild(c);
			for (var i:int = 0; i < 12; i++)
				stage.enterFrame();
			stage.removeChild(c);
			if (shown != c.currentFrame)
				trace("shows", shown, "says", c.currentFrame);
			return c.currentFrame;
		}

		public static function run():void
		{
			var stage:Stage = new Stage(320, 200);
			trace("stop", ends(stage, function(c:MovieClip):void { c.stop(); }));
			trace("gotoAndPlay, stop", ends(stage, function(c:MovieClip):void { c.gotoAndPlay(4); c.stop(); }));
			trace("gotoAndStop, play", ends(stage, function(c:MovieClip):void { c.gotoAndStop(4); c.play(); }));
			trace("stop, gotoAndPlay", ends(stage, function(c:MovieClip):void { c.stop(); c.gotoAndPlay(4); }));
			trace("gotoAndPlay the same, stop", ends(stage, function(c:MovieClip):void { c.gotoAndPlay(2); c.stop(); }));
			trace("the frame in between", ends(stage, function(c:MovieClip):void { c.gotoAndPlay(4); c.gotoAndStop(c.currentFrame + 1); }));
			trace("gotoAndStop, nextFrame", ends(stage, function(c:MovieClip):void { c.gotoAndStop(4); c.nextFrame(); }));
			trace("nextFrame, play", ends(stage, function(c:MovieClip):void { c.nextFrame(); c.play(); }));
			trace("gotoAndStop the same, play", ends(stage, function(c:MovieClip):void { c.gotoAndStop(2); c.play(); }));
			// the game's own way: a listener of the clip
			trace("a listener", ends(stage, function(c:MovieClip):void {
				c.addEventListener("closed", function(e:Event):void { c.stop(); c.gotoAndPlay("open"); });
				c.dispatchEvent(new Event("closed"));
				c.stop();
			}));
			// outside a frame script it is there at once
			var d:MovieClip = new MovieClip();
			d.setSwfTimeline(6, null, null, function(frame:int):void {});
			d.gotoAndPlay(4);
			d.stop();
			stage.addChild(d);
			stage.enterFrame();
			trace("no script", d.currentFrame);
		}
	}
}
