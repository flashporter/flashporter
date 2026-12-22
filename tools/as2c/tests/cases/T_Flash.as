package
{
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.filters.DisplacementMapFilter;
	import flash.filters.DisplacementMapFilterMode;
	import flash.filters.ColorMatrixFilter;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// flash.* drawing that Kingdom uses (2026-11-14), translated onto the engine's flash/filters.h:
	//  - an Array given where the C function takes a C array and its count: perlinNoise(..., [offset])
	//    went to C as `(const Point *)LIST(...), 0` (the offsets were never used)
	//  - Shape + graphics.beginGradientFill + BitmapData.draw(shape) (Utils.gradientOverlay)
	//  - DisplacementMapFilter + BitmapData.applyFilter (Water)
	public class T_Flash
	{
		private static function noRedFilter():ColorMatrixFilter
		{
			return new ColorMatrixFilter([0, 0, 0, 0, 0,  0, 1, 0, 0, 0,  0, 0, 1, 0, 0,  0, 0, 0, 1, 0]);
		}

		public static function run():void
		{
			// perlinNoise: other offsets give another picture
			var a:BitmapData = new BitmapData(32, 8, false, 0);
			var b:BitmapData = new BitmapData(32, 8, false, 0);
			a.perlinNoise(16, 4, 1, 7, false, false, 1 | 2, true, [new Point(0, 0)]);
			b.perlinNoise(16, 4, 1, 7, false, false, 1 | 2, true, [new Point(40, 0)]);
			var same:Boolean = true;
			for (var x:int = 0; x < 32; x++)
				if (a.getPixel(x, 4) != b.getPixel(x, 4))
					same = false;
			trace(same);
			// 2026-12-19: null offsets (Happy Wheels Demo): the C call is List_c_points(NULL), 0; the count
			// expression was `((NULL) ? (NULL)->length : 0)`, which C will not compile
			a.perlinNoise(16, 4, 1, 7, false, false, 1 | 2, true, null);
			trace(a.width == 32);

			// a gradient from red (left) to blue (right)
			var g:BitmapData = new BitmapData(64, 4, true, 0);
			var m:Matrix = new Matrix();
			m.createGradientBox(64, 4, 0);
			var s:Shape = new Shape();
			s.graphics.beginGradientFill("linear", [0xFFFF0000, 0xFF0000FF], [1, 1], [0, 255], m, "pad", "rgb");
			s.graphics.drawRect(0, 0, 64, 4);
			g.draw(s);
			var left:uint = g.getPixel(0, 2), right:uint = g.getPixel(63, 2);
			trace((left >> 16) > 200, (left & 0xFF) < 50, (right >> 16) < 50, (right & 0xFF) > 200);

			// a map with red 0xFF moves every pixel about 4 to the right (scaleX 8: (255-128)*8/256)
			var src:BitmapData = new BitmapData(8, 8, false, 0x111111);
			src.fillRect(new Rectangle(4, 0, 4, 8), 0x999999);
			var dst:BitmapData = new BitmapData(8, 8, false, 0);
			var map:BitmapData = new BitmapData(8, 8, false, 0xFF8080);
			var f:DisplacementMapFilter = new DisplacementMapFilter(map, new Point(0, 0), 1, 2, 8, 0, DisplacementMapFilterMode.COLOR, 0, 0);
			f.color = 0x654321;
			dst.applyFilter(src, new Rectangle(0, 0, 8, 8), new Point(0, 0), f);
			trace(dst.getPixel(2, 3) == 0x999999, f.color == 0x654321);

			// ColorMatrixFilter (Kingdom's ColorMatrix.applyFilter): this one takes the red away
			var c:BitmapData = new BitmapData(4, 4, false, 0xFF8040);
			var noRed:ColorMatrixFilter = new ColorMatrixFilter([0, 0, 0, 0, 0,  0, 1, 0, 0, 0,  0, 0, 1, 0, 0,  0, 0, 0, 1, 0]);
			c.applyFilter(c, new Rectangle(0, 0, 4, 4), new Point(0, 0), noRed);
			trace(c.getPixel(1, 1) == 0x008040);
			// the filter returned by a function (Kingdom: bitmapData.applyFilter(..., filter) with a getter)
			var d:BitmapData = new BitmapData(4, 4, false, 0xFF8040);
			d.applyFilter(d, new Rectangle(0, 0, 4, 4), new Point(0, 0), noRedFilter());
			trace(d.getPixel(1, 1) == 0x008040);
		}
	}
}
