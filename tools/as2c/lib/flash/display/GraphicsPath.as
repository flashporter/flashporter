// flash.display.GraphicsPath: a path as commands (GraphicsPathCommand) and their numbers.
package flash.display
{
	public class GraphicsPath implements IGraphicsPath
	{
		public var commands:Vector.<int>;
		public var data:Vector.<Number>;
		public var winding:String;

		public function GraphicsPath(commands:Vector.<int> = null, data:Vector.<Number> = null, winding:String = "evenOdd")
		{
			this.commands = commands;
			this.data = data;
			this.winding = winding;
		}

		// each of these adds one command and its numbers at the end; the lists are made when there are none
		private function add(command:int, ...numbers):void
		{
			if (commands == null)
				commands = new Vector.<int>();
			if (data == null)
				data = new Vector.<Number>();
			commands.push(command);
			for (var i:int = 0; i < numbers.length; i++)
				data.push(Number(numbers[i]));
		}

		public function moveTo(x:Number, y:Number):void { add(GraphicsPathCommand.MOVE_TO, x, y); }
		public function lineTo(x:Number, y:Number):void { add(GraphicsPathCommand.LINE_TO, x, y); }
		public function wideMoveTo(x:Number, y:Number):void { add(GraphicsPathCommand.WIDE_MOVE_TO, 0, 0, x, y); }
		public function wideLineTo(x:Number, y:Number):void { add(GraphicsPathCommand.WIDE_LINE_TO, 0, 0, x, y); }

		public function curveTo(controlX:Number, controlY:Number, anchorX:Number, anchorY:Number):void
		{
			add(GraphicsPathCommand.CURVE_TO, controlX, controlY, anchorX, anchorY);
		}

		public function cubicCurveTo(controlX1:Number, controlY1:Number, controlX2:Number, controlY2:Number,
		                             anchorX:Number, anchorY:Number):void
		{
			add(GraphicsPathCommand.CUBIC_CURVE_TO, controlX1, controlY1, controlX2, controlY2, anchorX, anchorY);
		}
	}
}
