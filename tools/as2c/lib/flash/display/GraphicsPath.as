// flash.display.GraphicsPath: a path as commands (GraphicsPathCommand) and their numbers.
package flash.display
{
	public class GraphicsPath implements IGraphicsData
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
	}
}
