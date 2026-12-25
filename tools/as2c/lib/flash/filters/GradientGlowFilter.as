// flash.filters.GradientGlowFilter: a glow whose colour comes from a gradient. The blurred alpha of
// the object (0 far away, 255 deep inside) picks the colour and alpha of the gradient at that ratio.
// ADAPTATION: a box blur as in GlowFilter, offsets are rounded to whole pixels, and the Flash
// Player's exact kernel is not reproduced (pixels may differ slightly from Flash).
package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class GradientGlowFilter extends BitmapFilter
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

		public function GradientGlowFilter(distance:Number = 4, angle:Number = 45, colors:Array = null, alphas:Array = null,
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
			return gradientKey(h * 0.97 + 29.0, [distance, angle, blurX, blurY, strength, quality], colors, alphas, ratios, type, knockout);
		}

		override public function sigKey(h:Number):Number
		{
			return filterKey(h);
		}

		override public function shadowAlone(r:Number):BitmapFilter
		{
			return new GradientGlowFilter(distance * r, angle, colors, alphas, ratios, blurX * r, blurY * r, strength, quality, type, true);
		}

		override public function aloneAt():int
		{
			return typeAt(type, knockout);
		}

		override public function clone():BitmapFilter
		{
			return new GradientGlowFilter(distance, angle, colors == null ? null : colors.concat(),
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
				Math.cos(a) * distance, Math.sin(a) * distance, false, type == "inner" ? 0 : type == "outer" ? 1 : 2, knockout);
		}
	}
}
