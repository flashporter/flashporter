// 2026-12-16: the playing clips that are not on the stage are held weakly (audit OK11: a looping clip the game had
// let go played, and stayed in memory, for ever). One that something holds still plays, off the stage, after it
// leaves it and after it comes back, as before.
package
{
	import flash.display.MovieClip;
	import flash.display.Sprite;
	import flash.display.Stage;

	public class T_ClipOffStage
	{
		public static function run():void
		{
			var stage:Stage = new Stage();
			var shown:Array = [];
			var on:MovieClip = new MovieClip();
			on.setTimeline(10);
			stage.addChild(on);
			var off:MovieClip = new MovieClip();
			off.setTimeline(10);
			var inner:MovieClip = new MovieClip(); // in a Sprite that is not on the stage
			inner.setSwfTimeline(3, [], [], function(f:int):void { shown.push(f); });
			var box:Sprite = new Sprite();
			box.addChild(inner);
			stage.enterFrame();
			stage.enterFrame();
			trace(on.currentFrame, off.currentFrame, inner.currentFrame);
			stage.removeChild(on);
			stage.enterFrame();
			trace(on.currentFrame, off.currentFrame, inner.currentFrame);
			stage.addChild(on);
			stage.addChild(off);
			stage.addChild(box);
			stage.enterFrame();
			trace(on.currentFrame, off.currentFrame, inner.currentFrame);
			off.stop();
			stage.removeChild(box);
			inner.stop();
			stage.enterFrame();
			trace(on.currentFrame, off.currentFrame, inner.currentFrame, off.isPlaying, inner.isPlaying);
			for (var i:int = 0; i < 8; i++)
				stage.enterFrame();
			trace(on.currentFrame, on.isPlaying, shown.join(","));
		}
	}
}
