// 2026-12-23, Hack Slash Crawl: a playing clip off the stage that nothing holds is played until the collector finds it
// dead. While an incremental collection marked, being played marked it (the list it is in was read, and its new children
// point to it): it never died, made new children at every frame, and memory ran out in the dungeon. A clip that something
// holds is at the right frame after the marking.
package
{
	import flash.display.MovieClip;
	import flash.display.Stage;

	public class T_ClipOffStageDead
	{
		private static var shown:int = 0;
		private static var held:MovieClip;

		// a clip that shows a new playing child at every frame, as a timeline does
		private static function make(stage:Stage):MovieClip
		{
			var c:MovieClip = new MovieClip();
			c.setSwfTimeline(5, [], [], function(f:int):void {
				shown++;
				while (c.numChildren > 0)
					c.removeChildAt(0);
				var child:MovieClip = new MovieClip();
				child.setTimeline(50);
				c.addChild(child);
			});
			stage.addChild(c);
			return c;
		}

		// five at a time, with a frame after each: the lists of clips stay short. A list that grew to 40 left its old memory with
		// 32 clips in it, and one pointer to that on WebAssembly's stack kept them all (33 were still playing there)
		private static function letGo(stage:Stage):void
		{
			for (var i:int = 0; i < 40; i++) {
				make(stage);
				if (i % 5 == 4) {
					while (stage.numChildren > 0)
						stage.removeChildAt(0);
					stage.enterFrame();
				}
			}
		}

		private static function frames(stage:Stage, n:int):void
		{
			for (var i:int = 0; i < n; i++)
				stage.enterFrame();
		}

		public static function run():void
		{
			var stage:Stage = new Stage();
			held = make(stage);
			stage.removeChild(held);
			letGo(stage);
			for (var cycle:int = 0; cycle < 3; cycle++) {
				NativeGc.markBegin();
				frames(stage, 4);
				NativeGc.markEnd();
				frames(stage, 3);
			}
			shown = 0;
			frames(stage, 1);
			// 41 when nothing dies. The one that is held, and a few whose pointers were left on the C stack (WebAssembly's
			// collector reads every spilled pointer: 4 there)
			trace("let go and still playing:", shown > 10 ? shown : "none");
			var before:int = held.currentFrame;
			frames(stage, 2);
			trace((held.currentFrame - before + 5) % 5);
			trace("frames since the start:", (held.currentFrame - 1) == (8 + 3 * 7 + 3) % 5);
		}
	}
}
