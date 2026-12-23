// The values of DropShadowFilter, GlowFilter and ConvolutionFilter (2026-12-23): any number was kept, where Flash holds each in its
// range; a convolution matrix of the wrong length gave NaN sums, a null one a crash.
package {
	import flash.display.BitmapData;
	import flash.filters.ConvolutionFilter;
	import flash.filters.DropShadowFilter;
	import flash.filters.GlowFilter;
	import flash.geom.Point;

	public class T_FilterValues {
		public static function run():void {
			var s:DropShadowFilter = new DropShadowFilter(5, 405, 0xFF112233, 3, 300, -2, 999, 40);
			trace(s.distance, s.angle, s.color.toString(16), s.alpha, s.blurX, s.blurY, s.strength, s.quality);
			s.alpha = -1;
			s.blurX = NaN;
			s.quality = -3;
			s.strength = 2.5;
			s.angle = 90;
			trace(s.alpha, s.blurX, s.quality, s.strength, s.angle);
			var g:GlowFilter = new GlowFilter(0x80FFFFFF, 0.5, 6, 1000, -1, 16);
			trace(g.color.toString(16), g.alpha, g.blurX, g.blurY, g.strength, g.quality, (g.clone() as GlowFilter).blurY);

			var c:ConvolutionFilter = new ConvolutionFilter(3, 2, [1, 2]);
			trace(c.matrixX, c.matrixY, c.matrix);
			c.matrix[0] = 9;
			trace(c.matrix[0]);
			c.matrix = [1, 2, 3, 4, 5, 6, 7, 8];
			c.matrixY = 1.9;
			trace(c.matrixY, c.matrix);
			c.matrixX = 99;
			trace(c.matrixX, c.matrix.length);
			c.alpha = 2;
			c.color = 0xFF00FF00;
			trace(c.alpha, c.color.toString(16));
			try {
				c.matrix = null;
			} catch (e:TypeError) {
				trace(e.errorID);
			}

			// only the first number given: the pixel to the left, the others count as 0
			var b:BitmapData = new BitmapData(3, 1, true, 0);
			b.setPixel32(0, 0, 0xFF102030);
			b.setPixel32(1, 0, 0xFF405060);
			b.setPixel32(2, 0, 0xFF708090);
			b.applyFilter(b, b.rect, new Point(), new ConvolutionFilter(3, 1, [1]));
			trace(b.getPixel32(1, 0).toString(16), b.getPixel32(2, 0).toString(16));
		}
	}
}
