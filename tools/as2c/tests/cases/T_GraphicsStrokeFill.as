// A line painted with a gradient or a bitmap (2026-12-23): Graphics.lineGradientStyle drew the whole line in the first
// colour, lineBitmapStyle was not there, and a GraphicsStroke whose fill was one of the two came out black. From the
// ActionScript reference: the gradient or bitmap is laid over the shape's own coordinates and seen where the line is.
package {
	import flash.display.BitmapData;
	import flash.display.GraphicsBitmapFill;
	import flash.display.GraphicsGradientFill;
	import flash.display.GraphicsPath;
	import flash.display.GraphicsStroke;
	import flash.display.IGraphicsData;
	import flash.display.IGraphicsStroke;
	import flash.display.Shape;
	import flash.geom.Matrix;

	public class T_GraphicsStrokeFill {
		private static function drawn(s:Shape):BitmapData {
			var b:BitmapData = new BitmapData(40, 40, true, 0);
			b.draw(s);
			return b;
		}

		private static function look(b:BitmapData):String {
			return [b.getPixel32(5, 10), b.getPixel32(35, 10), b.getPixel32(20, 10), b.getPixel32(20, 20)].map(
				function(c:uint, i:int, a:Array):String { return c.toString(16); }).join(" ");
		}

		public static function run():void {
			// red to blue at the middle, without a soft change
			var m:Matrix = new Matrix();
			m.createGradientBox(40, 40, 0, 0, 0);
			var s:Shape = new Shape();
			s.graphics.lineStyle(6, 0x00FF00);
			s.graphics.lineGradientStyle("linear", [0xFF0000, 0xFF0000, 0x0000FF, 0x0000FF], [1, 1, 1, 1], [0, 127, 128, 255], m);
			s.graphics.moveTo(2, 10);
			s.graphics.lineTo(38, 10);
			trace("gradient", look(drawn(s)), s.width, s.height);

			// a bitmap of 2 x 2: left column yellow, right column cyan
			var bmp:BitmapData = new BitmapData(2, 2, false, 0xFFFF00);
			bmp.setPixel(1, 0, 0x00FFFF);
			bmp.setPixel(1, 1, 0x00FFFF);
			s = new Shape();
			s.graphics.lineStyle(6);
			s.graphics.lineBitmapStyle(bmp, new Matrix(20, 0, 0, 20, 0, 0));
			s.graphics.moveTo(2, 10);
			s.graphics.lineTo(38, 10);
			trace("bitmap", look(drawn(s)));
			// the bitmap changes, the shape is drawn again
			bmp.setPixel(0, 0, 0xFF00FF);
			trace("bitmap changed", look(drawn(s)));

			// a translucent line with a corner: every pixel once
			s = new Shape();
			s.graphics.lineStyle(8);
			s.graphics.lineGradientStyle("linear", [0xFF0000, 0xFF0000], [0.5, 0.5], [0, 255], m);
			s.graphics.moveTo(5, 10);
			s.graphics.lineTo(20, 10);
			s.graphics.lineTo(20, 35);
			trace("corner", look(drawn(s)));

			// through drawGraphicsData
			var path:GraphicsPath = new GraphicsPath(new <int>[1, 2], new <Number>[2, 10, 38, 10]);
			var stroke:GraphicsStroke = new GraphicsStroke(6);
			trace(stroke is IGraphicsStroke);
			stroke.fill = new GraphicsGradientFill("linear", [0xFF0000, 0xFF0000, 0x0000FF, 0x0000FF], [1, 1, 1, 1], [0, 127, 128, 255], m);
			s = new Shape();
			s.graphics.drawGraphicsData(new <IGraphicsData>[stroke, path]);
			trace("data, gradient", look(drawn(s)));
			stroke.fill = new GraphicsBitmapFill(bmp, new Matrix(20, 0, 0, 20, 0, 0));
			s = new Shape();
			s.graphics.drawGraphicsData(new <IGraphicsData>[stroke, path]);
			trace("data, bitmap", look(drawn(s)));

			// without a line style there is no line; a new line style is a plain colour again
			s = new Shape();
			s.graphics.lineGradientStyle("linear", [0xFF0000, 0x0000FF], [1, 1], [0, 255], m);
			s.graphics.moveTo(2, 10);
			s.graphics.lineTo(38, 10);
			trace("no line", look(drawn(s)));
			s.graphics.lineStyle(6, 0x00FF00);
			s.graphics.moveTo(2, 10);
			s.graphics.lineTo(38, 10);
			trace("plain", look(drawn(s)));

			// set inside a fill it is the line from there on, and the fill goes on (as with lineStyle: T_LineStyleInFill)
			s = new Shape();
			s.graphics.beginFill(0x00FF00);
			s.graphics.moveTo(5, 5);
			s.graphics.lineTo(35, 5);
			s.graphics.lineStyle(6);
			s.graphics.lineGradientStyle("linear", [0xFF0000, 0xFF0000], [1, 1], [0, 255], m);
			s.graphics.lineTo(35, 35);
			s.graphics.lineStyle();
			s.graphics.lineTo(5, 35);
			s.graphics.endFill();
			var b:BitmapData = drawn(s);
			trace("inside a fill:", b.getPixel(20, 20).toString(16), b.getPixel(8, 30).toString(16), b.getPixel(35, 20).toString(16), b.getPixel(20, 5).toString(16));
		}
	}
}
