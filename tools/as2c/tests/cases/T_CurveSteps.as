package
{
	import flash.display.Shape;
	import flash.geom.Rectangle;

	// 2026-12-24: how many straight pieces a curve goes into follows its bend (Graphics.pieces); 8 for every curve before. A quarter of a
	// circle is asked beside its rim: the points that lie half a unit inside are in the shape, however large it is. The shape is shown
	// 16 times as large, because hitTestPoint asks for whole Stage pixels (T_HitHoleEdge).
	public class T_CurveSteps
	{
		// how many of the points half a pixel inside (or outside) the curve the shape has. The curve itself: the quadratic one's own formula
		private static function rim(r:Number, cubic:Boolean, off:Number):int
		{
			var s:Shape = new Shape();
			s.graphics.beginFill(0xff0000);
			s.graphics.moveTo(0, 0);
			s.graphics.lineTo(r, 0);
			if (cubic) { // the same curve
				s.graphics.cubicCurveTo(r, r * 2 / 3, r * 2 / 3, r, 0, r);
			} else {
				s.graphics.curveTo(r, r, 0, r);
			}
			s.graphics.endFill();
			s.scaleX = s.scaleY = 16;
			var n:int = 0;
			for (var i:int = 1; i < 40; i++) {
				var t:Number = i / 40, u:Number = 1 - t;
				var x:Number = u * u * r + 2 * u * t * r, y:Number = 2 * u * t * r + t * t * r;
				var nx:Number = u, ny:Number = t; // away from the corner at 0, 0: across the curve
				var l:Number = Math.sqrt(nx * nx + ny * ny);
				if (s.hitTestPoint((x + off * nx / l) * 16, (y + off * ny / l) * 16, true)) {
					n++;
				}
			}
			return n;
		}

		public static function run():void
		{
			for each (var r:Number in [6, 20, 60, 150, 300]) {
				trace(r, "inside", rim(r, false, -0.5), rim(r, true, -0.5), "outside", rim(r, false, 0.5), rim(r, true, 0.5));
			}
			// a curve that is a straight line, one of no length and one that goes nowhere finite keep their end
			var s:Shape = new Shape();
			s.graphics.beginFill(0xff0000);
			s.graphics.moveTo(0, 0);
			s.graphics.curveTo(10, 0, 20, 0);
			s.graphics.curveTo(20, 0, 20, 0);
			s.graphics.lineTo(20, 10);
			s.graphics.lineTo(0, 10);
			s.graphics.endFill();
			var b:Rectangle = s.getBounds(s);
			trace(b.x, b.y, b.width, b.height);
			s.graphics.clear();
			s.graphics.beginFill(0xff0000);
			s.graphics.drawRoundRect(0, 0, 30, 20, 8, 8);
			s.graphics.endFill();
			b = s.getBounds(s);
			trace(b.x, b.y, b.width, b.height, s.hitTestPoint(0.5, 0.5, true), s.hitTestPoint(1.5, 1.5, true), s.hitTestPoint(15, 0.5, true));
		}
	}
}
