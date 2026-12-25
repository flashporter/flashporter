// flash.filters.BevelFilter: the highlight on the edge the light comes from (angle 0: from the left), the shadow on the one
// across from it (ADAPTATION: the bevel profile of the Flash Player is not reproduced exactly). An "outer" and a "full" one are
// a GradientBevelFilter of the two colours.
package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class BevelFilter extends BitmapFilter
	{
		public var distance:Number;
		public var angle:Number;
		public var highlightColor:uint;
		public var highlightAlpha:Number;
		public var shadowColor:uint;
		public var shadowAlpha:Number;
		public var blurX:Number;
		public var blurY:Number;
		public var strength:Number;
		public var quality:int;
		public var type:String;
		public var knockout:Boolean;

		public function BevelFilter(distance:Number = 4, angle:Number = 45, highlightColor:uint = 0xFFFFFF, highlightAlpha:Number = 1,
			shadowColor:uint = 0, shadowAlpha:Number = 1, blurX:Number = 4, blurY:Number = 4, strength:Number = 1, quality:int = 1,
			type:String = "inner", knockout:Boolean = false)
		{
			this.distance = distance;
			this.angle = angle;
			this.highlightColor = highlightColor;
			this.highlightAlpha = highlightAlpha;
			this.shadowColor = shadowColor;
			this.shadowAlpha = shadowAlpha;
			this.blurX = blurX;
			this.blurY = blurY;
			this.strength = strength;
			this.quality = quality;
			this.type = type;
			this.knockout = knockout;
		}

		override public function shadowAlone(r:Number):BitmapFilter
		{
			return new BevelFilter(distance * r, angle, highlightColor, highlightAlpha, shadowColor, shadowAlpha, blurX * r, blurY * r, strength, quality, type, true);
		}

		override public function aloneAt():int
		{
			return typeAt(type, knockout);
		}

		override public function clone():BitmapFilter
		{
			return new BevelFilter(distance, angle, highlightColor, highlightAlpha, shadowColor, shadowAlpha, blurX, blurY, strength, quality, type, knockout);
		}

		private function noOp():Boolean
		{
			if (knockout)
				return false;
			return !(strength > 0) || (!(strength * shadowAlpha > 0) && !(strength * highlightAlpha > 0));
		}

		override public function isNoOp():Boolean
		{
			return noOp();
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			needAlpha(target);
			if (noOp()) {
				copyUnfiltered(target, source, sourceRect, destPoint);
				return;
			}
			if (type != "inner" || knockout) {
				new GradientBevelFilter(distance, angle, [shadowColor, shadowColor, highlightColor, highlightColor], [shadowAlpha, 0, 0, highlightAlpha],
					[0, 128, 128, 255], blurX, blurY, strength, quality, type, knockout).applyTo(target, source, sourceRect, destPoint);
				return;
			}
			var a:Number = angle * Math.PI / 180;
			var dx:Number = Math.cos(a) * distance, dy:Number = Math.sin(a) * distance;
			// an inner shadow of (dx, dy) lies on the edge at -(dx, dy): the highlight takes the filter's own offset (they were the
			// other way round until 2026-12-24; Flash Player 32: angle 45 lights the upper left edge)
			if (strength * shadowAlpha > 0)
				shadow(target, source, sourceRect, destPoint, shadowColor, shadowAlpha, blurX, blurY, strength, quality, -dx, -dy, true, false, false);
			else
				copyUnfiltered(target, source, sourceRect, destPoint);
			if (strength * highlightAlpha > 0)
				shadow(target, target, new Rectangle(destPoint.x, destPoint.y, sourceRect.width, sourceRect.height),
					destPoint, highlightColor, highlightAlpha, blurX, blurY, strength, quality, dx, dy, true, false, false);
		}

		override public function padX():int
		{
			if (type == "inner" || noOp())
				return 0;
			return reachOf(blurX, distance, quality);
		}

		override public function padY():int
		{
			if (type == "inner" || noOp())
				return 0;
			return reachOf(blurY, distance, quality);
		}

		// FilterNative.shadow uses the blur widths, passes, scales and rounded dx, dy of both inner shadows
		override public function filterKey(h:Number):Number
		{
			if (noOp())
				return h * 0.97 + 781.0;
			var a:Number = angle * Math.PI / 180;
			var cx:Number = Math.cos(a) * distance, cy:Number = Math.sin(a) * distance;
			var ox:Number = Math.floor(cx + 0.5), oy:Number = Math.floor(cy + 0.5);
			var hx:Number = Math.floor(-cx + 0.5), hy:Number = Math.floor(-cy + 0.5);
			var rx:Number = blurKey(blurX);
			var ry:Number = blurKey(blurY);
			var passes:int = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
			var ss:Number = strength * shadowAlpha, hs:Number = strength * highlightAlpha;
			if (!(ss > 0))
				ss = 0;
			if (!(hs > 0))
				hs = 0;
			h = h * 0.97 + 5.0;
			h = h * 0.97 + ox * 2.3;
			h = h * 0.97 + oy * 2.9;
			h = h * 0.97 + hx * 3.1;
			h = h * 0.97 + hy * 3.7;
			h = h * 0.97 + shadowColor * 0.00013;
			h = h * 0.97 + ss * 11.3;
			h = h * 0.97 + highlightColor * 0.00013;
			h = h * 0.97 + hs * 13.7;
			h = h * 0.97 + rx * 3.1;
			h = h * 0.97 + ry * 5.3;
			h = h * 0.97 + passes * 17.0;
			h = h * 0.97 + (type == "inner" ? 11.0 : type == "outer" ? 13.0 : 17.0);
			return h * 0.97 + (knockout ? 19.0 : 0.0);
		}

		// a filter with a complete filterKey can stand inside a cached picture (DisplayObject.sigBase)
		override public function sigKey(h:Number):Number
		{
			return filterKey(h) * 0.97 + 19.0;
		}

		override public function gpuScratch():int
		{
			return type == "inner" ? 2 : -1;
		}
	}
}
