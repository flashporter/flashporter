// flash.display.GraphicsGradientFill: a gradient fill for Graphics.drawGraphicsData, with beginGradientFill's parameters.
package flash.display
{
	import flash.geom.Matrix;

	public final class GraphicsGradientFill implements IGraphicsFill
	{
		public var colors:Array;
		public var alphas:Array;
		public var ratios:Array;
		public var matrix:Matrix;
		public var focalPointRatio:Number;
		private var _type:String;
		private var _spreadMethod:String;
		private var _interpolationMethod:String;

		public function GraphicsGradientFill(type:String = "linear", colors:Array = null, alphas:Array = null, ratios:Array = null,
		                                     matrix:* = null, spreadMethod:* = "pad", interpolationMethod:String = "rgb",
		                                     focalPointRatio:Number = 0)
		{
			this.type = type;
			this.colors = colors;
			this.alphas = alphas;
			this.ratios = ratios;
			this.matrix = matrix as Matrix;
			this.spreadMethod = spreadMethod;
			this.interpolationMethod = interpolationMethod;
			this.focalPointRatio = focalPointRatio;
		}

		private static function wrong(name:String):void
		{
			throw new ArgumentError("Error #2008: Parameter " + name + " must be one of the accepted values.", 2008);
		}

		public function get type():String { return _type; }
		public function set type(value:String):void
		{
			if (value != GradientType.LINEAR && value != GradientType.RADIAL)
				wrong("type");
			_type = value;
		}

		public function get spreadMethod():String { return _spreadMethod; }
		public function set spreadMethod(value:String):void
		{
			if (value != SpreadMethod.PAD && value != SpreadMethod.REFLECT && value != SpreadMethod.REPEAT)
				wrong("spreadMethod");
			_spreadMethod = value;
		}

		public function get interpolationMethod():String { return _interpolationMethod; }
		public function set interpolationMethod(value:String):void
		{
			if (value != InterpolationMethod.RGB && value != InterpolationMethod.LINEAR_RGB)
				wrong("interpolationMethod");
			_interpolationMethod = value;
		}
	}
}
