// flash.display.GraphicsGradientFill, and beginGradientFill's spreadMethod, interpolationMethod and focalPointRatio
// (2026-12-23): the class was not there (a program that names it did not translate) and the three parameters were read
// and forgotten, every gradient was "pad", "rgb" and centred. What they do is from the ActionScript reference
// (Graphics.beginGradientFill, SpreadMethod): pad ends with the last colour, reflect goes back, repeat starts again; a
// focal point ratio of 1 or -1 puts the centre at the edge of the circle.
package {
	import flash.display.BitmapData;
	import flash.display.GradientType;
	import flash.display.GraphicsGradientFill;
	import flash.display.GraphicsPath;
	import flash.display.IGraphicsData;
	import flash.display.IGraphicsFill;
	import flash.display.InterpolationMethod;
	import flash.display.Shape;
	import flash.display.SpreadMethod;
	import flash.geom.Matrix;

	public class T_GraphicsGradientFill {
		private static function box(w:Number, h:Number):Matrix {
			var m:Matrix = new Matrix();
			m.createGradientBox(w, h, 0, 0, 0);
			return m;
		}

		private static function drawn(fill:GraphicsGradientFill, w:int = 40, h:int = 20):BitmapData {
			var path:GraphicsPath = new GraphicsPath(new <int>[1, 2, 2, 2, 2], new <Number>[0, 0, w, 0, w, h, 0, h, 0, 0]);
			var s:Shape = new Shape();
			s.graphics.drawGraphicsData(new <IGraphicsData>[fill, path]);
			var b:BitmapData = new BitmapData(w, h, true, 0);
			b.draw(s);
			return b;
		}

		// the blue of some pixels of a row, in hex
		private static function row(b:BitmapData, y:int, ...xs):String {
			var out:Array = [];
			for each (var x:int in xs) {
				out.push((b.getPixel(x, y) & 255).toString(16));
			}
			return out.join(" ");
		}

		private static function wrong(what:Function):void {
			try {
				what();
				trace("no error");
			} catch (e:ArgumentError) {
				trace(e.errorID);
			}
		}

		public static function run():void {
			var f:GraphicsGradientFill = new GraphicsGradientFill();
			trace(f is IGraphicsFill, f.type, f.colors, f.alphas, f.ratios, f.matrix, f.spreadMethod, f.interpolationMethod, f.focalPointRatio);
			wrong(function():void { new GraphicsGradientFill("round"); });
			wrong(function():void { f.spreadMethod = "mirror"; });
			wrong(function():void { f.interpolationMethod = "hsv"; });
			wrong(function():void { new Shape().graphics.beginGradientFill("round", [0], [1], [0]); });

			// black to white over 10 pixels: pixels 2 and 7, then 12 and 17 beyond the box, then 22
			var spreads:Array = [SpreadMethod.PAD, SpreadMethod.REFLECT, SpreadMethod.REPEAT];
			for each (var how:String in spreads) {
				trace(how, row(drawn(new GraphicsGradientFill(GradientType.LINEAR, [0x000000, 0xFFFFFF], [1, 1], [0, 255], box(10, 10), how)), 3, 2, 7, 12, 17, 22));
			}
			// the same with the path turned into a slanted gradient: the scan lines, not a strip
			var turned:Matrix = new Matrix();
			turned.createGradientBox(10, 10, Math.PI / 4, 0, 0);
			var b:BitmapData = drawn(new GraphicsGradientFill("linear", [0, 0xFFFFFF], [1, 1], [0, 255], turned, "reflect"));
			trace("slanted", b.getPixel(5, 5) == b.getPixel(6, 4), row(b, 4, 0) != row(b, 4, 39));

			// the middle of a linear ramp: 128 of 255 in "rgb", half the light in "linearRGB" is brighter
			trace("rgb", row(drawn(new GraphicsGradientFill("linear", [0, 0xFFFFFF], [1, 1], [0, 255], box(41, 10), "pad", "rgb"), 41), 3, 20));
			trace("linearRGB", row(drawn(new GraphicsGradientFill("linear", [0, 0xFFFFFF], [1, 1], [0, 255], box(41, 10), "pad", InterpolationMethod.LINEAR_RGB), 41), 3, 20));

			// a radial one: the darkest pixel of the middle row is at the centre, or moved half the radius to the right
			for each (var focal:Number in [0, 0.5, -0.5, 1]) {
				b = drawn(new GraphicsGradientFill(GradientType.RADIAL, [0, 0xFFFFFF], [1, 1], [0, 255], box(41, 41), "pad", "rgb", focal), 41, 41);
				var darkest:int = 0;
				for (var x:int = 0; x < 41; x++) {
					if ((b.getPixel(x, 20) & 255) < (b.getPixel(darkest, 20) & 255)) {
						darkest = x;
					}
				}
				trace("focal", focal, "darkest at", darkest, "corner", row(b, 0, 0));
			}

			// no alphas and ratios: opaque and evenly spread
			b = drawn(new GraphicsGradientFill("linear", [0x0000FF, 0x000000, 0x0000FF], null, null, box(41, 10)), 41);
			trace("defaults", b.getPixel32(20, 3) >>> 24, b.getPixel(20, 3) < 8, b.getPixel(0, 3) > 240, b.getPixel(40, 3) > 240);
		}
	}
}
