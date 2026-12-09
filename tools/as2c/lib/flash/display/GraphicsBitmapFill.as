// flash.display.GraphicsBitmapFill: one bitmap fill, for Graphics.drawGraphicsData.
package flash.display
{
	import flash.geom.Matrix;

	public class GraphicsBitmapFill implements IGraphicsFill
	{
		public var bitmapData:BitmapData;
		public var matrix:Matrix;
		public var repeat:Boolean;
		public var smooth:Boolean;

		public function GraphicsBitmapFill(bitmapData:BitmapData = null, matrix:Matrix = null, repeat:Boolean = true, smooth:Boolean = false)
		{
			this.bitmapData = bitmapData;
			this.matrix = matrix;
			this.repeat = repeat;
			this.smooth = smooth;
		}
	}
}
