package
{
	import flash.display.*;

	// 2026-12-24: hitTestPoint(x, y, true) of what is in no display list, and of the Stage itself, is false; the box alone is asked anywhere.
	// Read from Flash Player 32 (the recording stage-hits of swf2es, pull request 294, showed it).
	public class T_HitOffStage
	{
		public static function run():void
		{
			var s:Sprite = new Sprite(), h:Sprite = new Sprite(), st:Stage = new Stage(200, 100);
			s.graphics.beginFill(255);
			s.graphics.drawRect(0, 0, 100, 100);
			trace(s.hitTestPoint(50, 50, true), s.hitTestPoint(50, 50, false));
			h.addChild(s);
			trace(s.hitTestPoint(50, 50, true), h.hitTestPoint(50, 50, true));
			st.addChild(h);
			trace(s.hitTestPoint(50, 50, true), h.hitTestPoint(50, 50, true), st.hitTestPoint(50, 50, true), st.hitTestPoint(50, 50, false));
		}
	}
}
