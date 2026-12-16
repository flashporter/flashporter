package
{
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// Rectangle.size, topLeft and bottomRight are setters too (RUFFLE_COMPARISON RF-23): the translation
	// assigned to the getter's result, which is not C. topLeft keeps the bottom-right corner where it is,
	// bottomRight and size change the width and height; a null Point is TypeError #1009 (Flash reads its x).
	public class T_RectPointSet
	{
		public static function run():void
		{
			var r:Rectangle = new Rectangle(1, 2, 3, 4);
			r.size = new Point(10, 20);
			trace(r);
			r.topLeft = new Point(0, 0);
			trace(r);
			r.bottomRight = new Point(50, 60);
			trace(r);
			var s:Rectangle = new Rectangle(10, 10, 20, 20);
			s.topLeft = new Point(5, 15);
			trace(s, s.bottomRight);
			// the getters give a copy: changing it leaves the rectangle alone
			var p:Point = s.size;
			p.x = 99;
			trace(s.size, p);
			trace("size " + s.size, String(s.topLeft));
			var none:Point = null;
			try {
				s.size = none;
			} catch (e:TypeError) {
				trace(e.errorID);
			}
			trace(s);
		}
	}
}
