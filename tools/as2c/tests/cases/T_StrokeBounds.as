package {
	import flash.display.Shape;
	import flash.display.Sprite;

	/** 2026-12-24: getBounds, width and height took half of a line's thickness as it is. Flash rounds the thickness first: the seven
	 * thicknesses and their numbers are OpenFL's test_getBoundsStroke (tests/graphics/src/GraphicsTest.hx, MIT), which its CI runs in
	 * Adobe AIR as well. */
	public class T_StrokeBounds {
		public static function run():void {
			for each (var t:Number in [2.5, 4, 1, 0.5, 2.75, 0, 3.5, 7]) {
				var s:Shape = new Shape();
				s.graphics.lineStyle(t);
				s.graphics.moveTo(10, 20);
				s.graphics.lineTo(110, 20);
				s.graphics.lineTo(110, 80);
				s.graphics.lineTo(10, 80);
				s.graphics.lineTo(10, 20);
				trace(t, s.getBounds(s), s.width, s.height);
			}
			var p:Sprite = new Sprite();
			s.scaleX = 2;
			p.addChild(s);
			trace(p.width, p.height, p.getBounds(p));
			p.width = 428;
			trace(p.scaleX, p.width);
			s.graphics.lineStyle(0, 0xFF0000);
			s.graphics.lineTo(0, 0);
			trace(s.width);
		}
	}
}
