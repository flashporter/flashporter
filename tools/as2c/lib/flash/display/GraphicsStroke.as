// flash.display.GraphicsStroke: a line style for Graphics.drawGraphicsData, with the fill of
// the line (a GraphicsSolidFill, GraphicsGradientFill or GraphicsBitmapFill).
package flash.display
{
	public class GraphicsStroke implements IGraphicsStroke
	{
		public var thickness:Number;
		public var pixelHinting:Boolean;
		public var scaleMode:String;
		public var caps:String;
		public var joints:String;
		public var miterLimit:Number;
		public var fill:IGraphicsFill;

		public function GraphicsStroke(thickness:Number = NaN, pixelHinting:Boolean = false,
		                               scaleMode:String = "normal", caps:String = "none",
		                               joints:String = "round", miterLimit:Number = 3,
		                               fill:IGraphicsFill = null)
		{
			this.thickness = thickness;
			this.pixelHinting = pixelHinting;
			this.scaleMode = scaleMode;
			this.caps = caps;
			this.joints = joints;
			this.miterLimit = miterLimit;
			this.fill = fill;
		}
	}
}
