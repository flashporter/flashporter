// flash.filters.GradientBevelFilter: a bevel whose colours come from a gradient. The blurred alpha is
// read `distance` along `angle` and against it; the difference picks the gradient's ratio: 128 where
// both are equal, toward 0 (the first colour, the highlight) where the alpha against the angle is
// higher, toward 255 (the last colour, the shadow) where the alpha along it is higher.
// ADAPTATION: offsets are rounded to whole pixels. The pixels are those of Flash Player 32 (T_GradientFilters).
package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class GradientBevelFilter extends BitmapFilter
	{
		public var distance:Number;
		public var angle:Number;
		public var colors:Array;
		public var alphas:Array;
		public var ratios:Array;
		public var blurX:Number;
		public var blurY:Number;
		public var strength:Number;
		public var quality:int;
		public var type:String;
		public var knockout:Boolean;

		public function GradientBevelFilter(distance:Number = 4, angle:Number = 45, colors:Array = null, alphas:Array = null,
			ratios:Array = null, blurX:Number = 4, blurY:Number = 4, strength:Number = 1, quality:int = 1,
			type:String = "inner", knockout:Boolean = false)
		{
			this.distance = distance;
			this.angle = angle;
			this.colors = colors;
			this.alphas = alphas;
			this.ratios = ratios;
			this.blurX = blurX;
			this.blurY = blurY;
			this.strength = strength;
			this.quality = quality;
			this.type = type;
			this.knockout = knockout;
		}

		override public function filterKey(h:Number):Number
		{
			return gradientKey(h * 0.97 + 23.0, [distance, angle, blurX, blurY, strength, quality], colors, alphas, ratios, type, knockout);
		}

		override public function sigKey(h:Number):Number
		{
			return filterKey(h);
		}

		override public function shadowAlone(r:Number):BitmapFilter
		{
			return new GradientBevelFilter(distance * r, angle, colors, alphas, ratios, blurX * r, blurY * r, strength, quality, type, true);
		}

		override public function aloneAt():int
		{
			return typeAt(type, knockout);
		}

		override public function clone():BitmapFilter
		{
			return new GradientBevelFilter(distance, angle, colors == null ? null : colors.concat(),
				alphas == null ? null : alphas.concat(), ratios == null ? null : ratios.concat(),
				blurX, blurY, strength, quality, type, knockout);
		}

		override public function padX():int
		{
			return type == "inner" ? 0 : reachOf(blurX, distance, quality);
		}

		override public function padY():int
		{
			return type == "inner" ? 0 : reachOf(blurY, distance, quality);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			needAlpha(target);
			var a:Number = angle * Math.PI / 180;
			FilterNative.gradient(target, source, sourceRect, destPoint, colors, alphas, ratios, blurX, blurY, strength, quality,
				Math.cos(a) * distance, Math.sin(a) * distance, true, type == "inner" ? 0 : type == "outer" ? 1 : 2, knockout);
		}
	}
}
