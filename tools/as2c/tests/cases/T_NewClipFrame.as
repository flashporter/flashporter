package {
	import flash.display.MovieClip;

	/** 2026-12-24: new MovieClip().currentFrame was 1. OpenFL's MovieClipTest (tests/movieclip/src/MovieClipTest.hx, MIT) has 0 for
	 * Flash, and OpenFL's CI runs in Adobe AIR as well. It stays 0 after gotoAndStop(1) (Flash Player 32). */
	public class T_NewClipFrame {
		public static function run():void {
			var c:MovieClip = new MovieClip();
			trace(c.currentFrame, c.totalFrames, c.currentLabels.length);
			c.gotoAndStop(1);
			trace(c.currentFrame);
			c = new MovieClip();
			c.play();
			trace(c.currentFrame);
			trace(new NewClipFrameOwn().currentFrame); // (a class of the program's own can be a symbol's: 1 as before)
		}
	}
}
