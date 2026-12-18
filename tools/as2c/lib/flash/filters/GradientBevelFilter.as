// flash.filters.GradientBevelFilter: a bevel whose colours come from a gradient. The blurred alpha is
// read `distance` along `angle` and against it; the difference picks the gradient's ratio: 128 where
// both are equal, toward 0 (the first colour, the highlight) where the alpha against the angle is
// higher, toward 255 (the last colour, the shadow) where the alpha along it is higher.
// ADAPTATION: a box blur as in BevelFilter, offsets are rounded to whole pixels, and the Flash
// Player's exact kernel is not reproduced (pixels may differ slightly from Flash).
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

		override public function clone():BitmapFilter
		{
			return new GradientBevelFilter(distance, angle, colors == null ? null : colors.concat(),
				alphas == null ? null : alphas.concat(), ratios == null ? null : ratios.concat(),
				blurX, blurY, strength, quality, type, knockout);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			needAlpha(target);
			var w:int = sourceRect.width, h:int = sourceRect.height;
			var src:Vector.<uint> = read(source, sourceRect);
			var plane:Vector.<uint> = alphaPlane(src, w, h, false, blurX, blurY, quality);
			var a:Number = angle * Math.PI / 180;
			var ox:int = Math.round(Math.cos(a) * distance), oy:int = Math.round(Math.sin(a) * distance);
			var out:Vector.<uint> = new Vector.<uint>(w * h);
			for (var y:int = 0; y < h; y++)
				for (var x:int = 0; x < w; x++) {
					var i:int = y * w + x;
					var against:Number = planeAt(plane, w, h, x - ox, y - oy, 0);
					var along:Number = planeAt(plane, w, h, x + ox, y + oy, 0);
					var v:Number = Math.max(0, Math.min(255, 128 + (along - against) * strength / 2));
					var g:uint = gradientAt(colors, alphas, ratios, v);
					out[i] = gradientPut(src[i], g, type, knockout);
				}
			write(target, out, w, h, destPoint);
		}
	}
}
