package {
	import flash.display.MovieClip;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.geom.Point;

	/** 2026-12-24: DisplayObjectContainer.stopAllMovieClips (Flash Player 11.8) and areInaccessibleObjectsUnderPoint (three games of
	 * the Decision series ask it) were missing. Adobe's reference: the first stops every MovieClip below the object and the
	 * object itself; the second says whether another site's SWF hides something there: nothing does here. */
	public class T_StopAllClips {
		private static function clip(parent:Sprite):MovieClip {
			var c:MovieClip = new MovieClip();
			c.setSwfTimeline(6, null, null, function(frame:int):void {});
			parent.addChild(c);
			return c;
		}

		public static function run():void {
			var stage:Stage = new Stage(320, 200);
			var root:Sprite = new Sprite();
			stage.addChild(root);
			root.addChild(new Shape());
			var a:MovieClip = clip(root), inside:MovieClip = clip(a), other:MovieClip = clip(root), deep:Sprite = new Sprite();
			other.addChild(deep);
			var deepest:MovieClip = clip(deep);
			stage.enterFrame();
			trace(a.isPlaying, inside.isPlaying, other.isPlaying, deepest.isPlaying);
			a.stopAllMovieClips();
			trace(a.isPlaying, inside.isPlaying, other.isPlaying, deepest.isPlaying);
			var at:int = a.currentFrame, was:int = deepest.currentFrame;
			stage.enterFrame();
			trace(a.currentFrame == at, inside.currentFrame == at, deepest.currentFrame == was + 1);
			var any:Object = root;
			any.stopAllMovieClips();
			trace(a.isPlaying, inside.isPlaying, other.isPlaying, deepest.isPlaying);
			deepest.play();
			trace(deepest.isPlaying);
			stage.stopAllMovieClips();
			trace(deepest.isPlaying);
			trace(stage.areInaccessibleObjectsUnderPoint(new Point(5, 5)), any.areInaccessibleObjectsUnderPoint(new Point(100, 100)));
		}
	}
}
