// flash.display.GraphicsPath's own methods (moveTo, lineTo, curveTo, cubicCurveTo, wideMoveTo, wideLineTo) and the winding
// rule of drawPath (2026-12-23). They were not there: a class using them did not translate, and "nonZero" was filled as
// "evenOdd". The rules are the ones of the ActionScript reference (GraphicsPath, GraphicsPathWinding): non-zero fills what is
// gone round once or more in one direction, even-odd what is gone round an odd number of times.
package {
	import flash.display.BitmapData;
	import flash.display.GraphicsPath;
	import flash.display.GraphicsPathCommand;
	import flash.display.GraphicsPathWinding;
	import flash.display.GraphicsSolidFill;
	import flash.display.IGraphicsData;
	import flash.display.IGraphicsPath;
	import flash.display.Shape;

	public class T_GraphicsPathMethods {
		// two squares, one inside the other; the inner one drawn the same way round or the other way
		private static function squares(winding:String, sameWay:Boolean):GraphicsPath {
			var p:GraphicsPath = new GraphicsPath(null, null, winding);
			p.moveTo(0, 0);
			p.lineTo(30, 0);
			p.lineTo(30, 30);
			p.lineTo(0, 30);
			p.lineTo(0, 0);
			p.wideMoveTo(10, 10);
			if (sameWay) {
				p.wideLineTo(20, 10);
				p.lineTo(20, 20);
				p.lineTo(10, 20);
			} else {
				p.wideLineTo(10, 20);
				p.lineTo(20, 20);
				p.lineTo(20, 10);
			}
			p.lineTo(10, 10);
			return p;
		}

		private static function look(p:GraphicsPath):String {
			var s:Shape = new Shape();
			s.graphics.drawGraphicsData(new <IGraphicsData>[new GraphicsSolidFill(0x00FF00), p]);
			var b:BitmapData = new BitmapData(32, 32, true, 0);
			b.draw(s);
			return b.getPixel32(5, 5).toString(16) + " " + b.getPixel32(15, 15).toString(16) + " " + b.getPixel32(25, 15).toString(16) +
				" " + s.hitTestPoint(5, 5, true) + " " + s.hitTestPoint(15, 15, true);
		}

		public static function run():void {
			var p:GraphicsPath = new GraphicsPath();
			trace(p.commands, p.data, p.winding, p is IGraphicsPath);
			p.moveTo(1, 2);
			p.lineTo(3, 4);
			p.curveTo(5, 6, 7, 8);
			p.cubicCurveTo(9, 10, 11, 12, 13, 14);
			p.wideMoveTo(15, 16);
			p.wideLineTo(17, 18);
			trace(p.commands);
			trace(p.data);
			trace(GraphicsPathCommand.CUBIC_CURVE_TO, GraphicsPathWinding.EVEN_ODD, GraphicsPathWinding.NON_ZERO);

			trace("evenOdd, same way:", look(squares(GraphicsPathWinding.EVEN_ODD, true)));
			trace("nonZero, same way:", look(squares(GraphicsPathWinding.NON_ZERO, true)));
			trace("nonZero, other way:", look(squares(GraphicsPathWinding.NON_ZERO, false)));

			// a five-pointed star drawn in one go: its middle is gone round twice
			var star:Vector.<Number> = new Vector.<Number>();
			var steps:Vector.<int> = new Vector.<int>();
			for (var i:int = 0; i < 5; i++) {
				var a:Number = -Math.PI / 2 + i * 4 * Math.PI / 5;
				star.push(16 + 15 * Math.cos(a), 16 + 15 * Math.sin(a));
				steps.push(i == 0 ? GraphicsPathCommand.MOVE_TO : GraphicsPathCommand.LINE_TO);
			}
			trace("star:", look(new GraphicsPath(steps, star, "evenOdd")).split(" ")[1], look(new GraphicsPath(steps, star, "nonZero")).split(" ")[1]);

			// the next path without a winding is even-odd again
			var s:Shape = new Shape();
			s.graphics.beginFill(0xFF0000);
			s.graphics.drawPath(squares("nonZero", true).commands, squares("nonZero", true).data, "nonZero");
			s.graphics.beginFill(0x0000FF);
			s.graphics.drawRect(32, 0, 30, 30);
			s.graphics.drawRect(42, 10, 10, 10);
			s.graphics.endFill();
			var b:BitmapData = new BitmapData(64, 32, true, 0);
			b.draw(s);
			trace(b.getPixel32(15, 15).toString(16), b.getPixel32(47, 15).toString(16), b.getPixel32(35, 5).toString(16));

			// a line that begins inside such a path lies where it was drawn
			s = new Shape();
			s.graphics.beginFill(0xFF0000);
			s.graphics.drawPath(squares("nonZero", true).commands, squares("nonZero", true).data, "nonZero");
			s.graphics.moveTo(40, 4);
			s.graphics.lineStyle(4, 0x00FF00);
			s.graphics.lineTo(60, 4);
			s.graphics.lineStyle();
			s.graphics.lineTo(60, 30);
			s.graphics.lineTo(40, 30);
			s.graphics.endFill();
			b = new BitmapData(64, 32, true, 0);
			b.draw(s);
			trace("line:", b.getPixel32(50, 4).toString(16), b.getPixel32(50, 20).toString(16), b.getPixel32(60, 20).toString(16), b.getPixel32(15, 15).toString(16));
		}
	}
}
