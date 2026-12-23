// 2026-12-23: BitmapData.hitTest(firstPoint, firstAlphaThreshold, secondObject, secondPoint, secondAlphaThreshold): only a Point was taken as the
// second object. Against another BitmapData or a Rectangle the C did not compile (17 of 64 Hall of Fame games name the method). Flash: a pixel
// counts when its alpha is at least the threshold; a picture without alpha is solid.
package {
	import flash.display.Bitmap;
	import flash.display.BitmapData;
	import flash.filters.ColorMatrixFilter;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class T_BitmapHitTest {
		public static function run():void {
			var a:BitmapData = new BitmapData(10, 10, true, 0);
			a.setPixel32(5, 5, 0x80FFFFFF);
			var b:BitmapData = new BitmapData(4, 4, true, 0);
			b.setPixel32(0, 0, 0xFFFFFFFF);
			var o:Point = new Point(0, 0);
			// a point, as before
			trace(a.hitTest(o, 1, new Point(5, 5)), a.hitTest(o, 0x81, new Point(5, 5)), a.hitTest(o, 1, new Point(4, 5)), a.hitTest(new Point(2, 2), 1, new Point(7, 7)));
			// a picture: b's one dot over a's one dot
			trace(a.hitTest(o, 1, b, new Point(5, 5)), a.hitTest(o, 1, b, new Point(4, 5)), a.hitTest(o, 0x81, b, new Point(5, 5)));
			trace(a.hitTest(o, 1, b, new Point(5, 5), 0xFF), a.hitTest(new Point(-5, -5), 1, b, o), a.hitTest(o, 1, b, new Point(50, 50)));
			trace(a.hitTest(o, 1, new Bitmap(b), new Point(5, 5)));
			// a rectangle
			trace(a.hitTest(o, 1, new Rectangle(3, 3, 3, 3)), a.hitTest(o, 1, new Rectangle(0, 0, 5, 5)), a.hitTest(o, 1, new Rectangle(-20, -20, 100, 100)));
			// a solid picture; an untyped one
			var c:BitmapData = new BitmapData(2, 2, false, 0);
			trace(c.hitTest(o, 0xFF, a, new Point(-4, -4)), c.hitTest(o, 0xFF, a, new Point(-3, -3)));
			var any:* = a;
			trace(any.hitTest(o, 1, b, new Point(5, 5)), any.hitTest(o, 1, new Point(5, 5)), any.hitTest(o, 1, new Rectangle(0, 0, 5, 5)));
			// the others that an untyped picture did not know (2026-12-23)
			any = new BitmapData(4, 4, true, 0xFF102030);
			any.lock();
			any.applyFilter(any, any.rect, o, new ColorMatrixFilter([0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0]));
			any.unlock();
			trace(any.getPixel32(1, 1).toString(16));
			any.noise(1, 7, 7, 7, true);
			trace(any.getPixel32(2, 2).toString(16));
		}
	}
}
