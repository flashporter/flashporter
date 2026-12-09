// flash.display.GraphicsSolidFill: one colour and alpha, for Graphics.drawGraphicsData.
package flash.display
{
	public class GraphicsSolidFill implements IGraphicsFill
	{
		public var color:uint;
		public var alpha:Number;

		public function GraphicsSolidFill(color:uint = 0, alpha:Number = 1)
		{
			this.color = color;
			this.alpha = alpha;
		}
	}
}
