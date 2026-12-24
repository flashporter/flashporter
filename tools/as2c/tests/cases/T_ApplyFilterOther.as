package {
	import flash.display.BitmapData;
	import flash.filters.BevelFilter;
	import flash.filters.BitmapFilter;
	import flash.filters.BlurFilter;
	import flash.filters.ColorMatrixFilter;
	import flash.filters.ConvolutionFilter;
	import flash.filters.DropShadowFilter;
	import flash.filters.GlowFilter;
	import flash.filters.GradientBevelFilter;
	import flash.filters.GradientGlowFilter;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	/** 2026-12-24: out.applyFilter(picture, ...) with a glow or a drop shadow left out every opaque pixel of the picture: only the
	 * glow round it came into `out`, the picture itself was a hole. (In place, picture.applyFilter(picture, ...), they are there
	 * already.) Found with OpenFL's test_applyFilter (tests/bitmapdata/src/BitmapDataTest.hx, MIT: a glow on an opaque red
	 * picture is red). A filter's result is the same whichever bitmap it is written into, so each is compared with the one in place. */
	public class T_ApplyFilterOther {
		private static function same(a:BitmapData, b:BitmapData, dx:int = 0, dy:int = 0):Boolean {
			for (var y:int = 0; y < a.height; y++)
				for (var x:int = 0; x < a.width; x++)
					if (a.getPixel32(x, y) != b.getPixel32(x + dx, y + dy))
						return false;
			return true;
		}

		// a disc with a hole and a half transparent corner
		private static function picture():BitmapData {
			var b:BitmapData = new BitmapData(40, 40, true, 0);
			b.fillRect(new Rectangle(8, 8, 24, 24), 0xFF3366CC);
			b.fillRect(new Rectangle(14, 14, 6, 6), 0);
			b.fillRect(new Rectangle(24, 24, 8, 8), 0x80FFCC00);
			return b;
		}

		public static function run():void {
			var src:BitmapData = new BitmapData(100, 100, true, 0xFFFF0000);
			var out:BitmapData = new BitmapData(100, 100, true, 0xFFFFFFFF);
			out.applyFilter(src, src.rect, new Point(), new GlowFilter(0xFF0000, 1, 10, 10, 100));
			trace(out.getPixel32(1, 1).toString(16), out.getPixel32(50, 50).toString(16));

			var filters:Array = [
				["glow", new GlowFilter(0xFF0000, 1, 6, 6, 2)], ["inner glow", new GlowFilter(0xFF0000, 1, 6, 6, 2, 1, true)],
				["knockout", new GlowFilter(0xFF0000, 1, 6, 6, 2, 1, false, true)], ["glow, no blur", new GlowFilter(0x00FF00, 1, 0, 0, 1)],
				["glow of nothing", new GlowFilter(0xFF0000, 0, 6, 6, 2)],
				["shadow", new DropShadowFilter(4, 45, 0, 1, 4, 4)], ["inner shadow", new DropShadowFilter(4, 45, 0, 1, 4, 4, 1, 1, true)],
				["shadow alone", new DropShadowFilter(4, 45, 0, 1, 4, 4, 1, 1, false, false, true)],
				["bevel", new BevelFilter(4, 45, 0xFFFFFF, 1, 0, 1, 4, 4)], ["bevel of nothing", new BevelFilter(4, 45, 0xFFFFFF, 0, 0, 0, 4, 4)],
				["gradient glow", new GradientGlowFilter(0, 45, [0xFFFFFF, 0xFF0000], [0, 1], [0, 255], 6, 6)],
				["gradient bevel", new GradientBevelFilter(4, 45, [0xFFFFFF, 0x888888, 0], [1, 0, 1], [0, 128, 255], 4, 4)],
				["blur", new BlurFilter(4, 4)], ["blur of nothing", new BlurFilter(0, 0)],
				["matrix", new ColorMatrixFilter([0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0])],
				["convolution", new ConvolutionFilter(3, 3, [0, 1, 0, 1, 1, 1, 0, 1, 0], 5)]];
			for each (var one:Array in filters) {
				var f:BitmapFilter = one[1];
				var a:BitmapData = picture(), b:BitmapData = picture(), c:BitmapData = new BitmapData(40, 40, true, 0xFF00FF00),
					d:BitmapData = new BitmapData(60, 60, true, 0xFF00FF00);
				a.applyFilter(a, a.rect, new Point(), f);
				c.applyFilter(b, b.rect, new Point(), f);
				d.applyFilter(b, b.rect, new Point(12, 9), f);
				trace(one[0], same(a, c), same(a, d, 12, 9), d.getPixel32(5, 5).toString(16), same(b, picture()));
			}
		}
	}
}
