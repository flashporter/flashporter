package
{
	import flash.display.BitmapData;
	import flash.display.Graphics;
	import flash.display.GraphicsPath;
	import flash.display.GraphicsPathCommand;
	import flash.display.GraphicsSolidFill;
	import flash.display.GraphicsStroke;
	import flash.display.IGraphicsData;
	import flash.display.Shape;

	// the Graphics data classes and drawPath / drawGraphicsData: fields as Flash keeps them, the
	// path drawn (a triangle and a square filled, a line stroked) and read back from a BitmapData.
	public class T_GraphicsData
	{
		public static function run():void
		{
			var f:GraphicsSolidFill = new GraphicsSolidFill(0x123456, 0.5);
			trace(f.color.toString(16), f.alpha);
			var p:GraphicsPath = new GraphicsPath(new <int>[GraphicsPathCommand.MOVE_TO], new <Number>[1, 2], "nonZero");
			trace(p.commands.length, p.data[1], p.winding, GraphicsPathCommand.CURVE_TO);

			var shape:Shape = new Shape();
			var g:Graphics = shape.graphics;
			g.beginFill(0xFF0000);
			g.drawPath(new <int>[GraphicsPathCommand.MOVE_TO, GraphicsPathCommand.LINE_TO, GraphicsPathCommand.LINE_TO],
			           new <Number>[0, 0, 20, 0, 20, 20]);
			g.endFill();
			var b:BitmapData = new BitmapData(32, 32, true, 0);
			b.draw(shape);
			trace(b.getPixel32(10, 2).toString(16), b.getPixel32(2, 10).toString(16));

			var shape2:Shape = new Shape();
			var g2:Graphics = shape2.graphics;
			var items:Vector.<IGraphicsData> = new <IGraphicsData>[
				new GraphicsSolidFill(0x00FF00),
				new GraphicsPath(new <int>[GraphicsPathCommand.MOVE_TO, GraphicsPathCommand.LINE_TO,
				                             GraphicsPathCommand.LINE_TO, GraphicsPathCommand.LINE_TO],
				                 new <Number>[0, 0, 10, 0, 10, 10, 0, 10])
			];
			g2.drawGraphicsData(items);
			var b2:BitmapData = new BitmapData(16, 16, true, 0);
			b2.draw(shape2);
			trace(b2.getPixel32(5, 5).toString(16), b2.getPixel32(15, 0).toString(16));

			var shape3:Shape = new Shape();
			var g3:Graphics = shape3.graphics;
			var strokeItems:Vector.<IGraphicsData> = new <IGraphicsData>[
				new GraphicsStroke(2, false, "normal", "none", "round", 3, new GraphicsSolidFill(0x0000FF)),
				new GraphicsPath(new <int>[GraphicsPathCommand.MOVE_TO, GraphicsPathCommand.LINE_TO], new <Number>[0, 5, 20, 5])
			];
			g3.drawGraphicsData(strokeItems);
			var b3:BitmapData = new BitmapData(24, 12, true, 0);
			b3.draw(shape3);
			trace(b3.getPixel32(10, 5) != 0);
		}
	}
}
