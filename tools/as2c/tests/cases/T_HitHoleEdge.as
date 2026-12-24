package {
	import flash.display.Sprite;

	/** 2026-12-24: a point on the outline of a hole was not on the shape. The first three are OpenFL's test_rectangleOverAnotherInOneFill
	 * (tests/graphics/src/GraphicsHitTestTest.hx, MIT), which OpenFL's CI runs in Adobe AIR as well. */
	public class T_HitHoleEdge {
		public static function run():void {
			var s:Sprite = new Sprite();
			s.graphics.beginFill(0xFF0000);
			s.graphics.drawRect(0, 0, 100, 100);
			s.graphics.drawRect(25, 25, 50, 50);
			s.graphics.endFill();
			trace(s.hitTestPoint(10, 10, true), s.hitTestPoint(50, 50, true), s.hitTestPoint(25, 50, true));
			trace(s.hitTestPoint(75, 50, true), s.hitTestPoint(50, 25, true), s.hitTestPoint(50, 75, true), s.hitTestPoint(26, 50, true));
			trace(s.hitTestPoint(0, 50, true), s.hitTestPoint(100, 50, true), s.hitTestPoint(-1, 50, true));
			var t:Sprite = new Sprite();
			t.graphics.beginFill(0);
			t.graphics.moveTo(0, 0);
			t.graphics.lineTo(40, 40);
			t.graphics.lineTo(0, 40);
			t.graphics.endFill();
			trace(t.hitTestPoint(20, 20, true), t.hitTestPoint(21, 20, true), t.hitTestPoint(19, 20, true));
		}
	}
}
