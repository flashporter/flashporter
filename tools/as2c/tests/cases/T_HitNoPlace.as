package {
	import flash.display.Sprite;

	// hitTestPoint with a place that is not a number, or not finite: Flash says false. A movie of AS2 asks where a clip that is not
	// there is (undefined: NaN); Super Mario 63's title screen collected the Star Coins of the courses it shows (2026-12-22)
	public class T_HitNoPlace {
		public static function run():void
		{
			var s:Sprite = new Sprite();
			s.graphics.beginFill(0xFF0000);
			s.graphics.drawRect(-50, -50, 100, 100);
			s.graphics.endFill();
			var c:Sprite = new Sprite(); // a container asks its children
			c.addChild(s);
			new Stage(200, 100).addChild(c); // (the shapes of what is on no stage are never hit: T_HitOffStage)
			var places:Array = [0, NaN, Infinity, -Infinity];
			for (var i:int = 0; i < places.length; i++) {
				trace(places[i], s.hitTestPoint(places[i], 0, false), s.hitTestPoint(0, places[i], false),
					s.hitTestPoint(places[i], 0, true), s.hitTestPoint(0, places[i], true),
					c.hitTestPoint(places[i], 0, true), c.hitTestPoint(0, places[i], false));
			}
		}
	}
}
