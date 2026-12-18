package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class GlowFilter extends BitmapFilter
	{
		public var color:uint;
		public var alpha:Number;
		public var blurX:Number;
		public var blurY:Number;
		public var strength:Number;
		public var quality:int;
		public var inner:Boolean;
		public var knockout:Boolean;

		public function GlowFilter(color:uint = 0xFF0000, alpha:Number = 1, blurX:Number = 6, blurY:Number = 6, strength:Number = 2,
			quality:int = 1, inner:Boolean = false, knockout:Boolean = false)
		{
			this.color = color;
			this.alpha = alpha;
			this.blurX = blurX;
			this.blurY = blurY;
			this.strength = strength;
			this.quality = quality;
			this.inner = inner;
			this.knockout = knockout;
		}

		override public function clone():BitmapFilter
		{
			return new GlowFilter(color, alpha, blurX, blurY, strength, quality, inner, knockout);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			needAlpha(target);
			shadow(target, source, sourceRect, destPoint, color, alpha, blurX, blurY, strength, quality, 0, 0, inner, knockout, false);
		}

		override public function padX():int
		{
			if (inner)
				return 0;
			return blurX > 0 ? Math.min(64, Math.ceil(blurX * 0.5) * Math.max(1, Math.min(3, quality)) + 1) : 0;
		}

		override public function padY():int
		{
			if (inner)
				return 0;
			return blurY > 0 ? Math.min(64, Math.ceil(blurY * 0.5) * Math.max(1, Math.min(3, quality)) + 1) : 0;
		}

		override public function filterKey(h:Number):Number
		{
			return (((h * 0.97 + 3.0) * 0.97 + color * 0.0001 + alpha * 11.3 + blurX * 3.1 + blurY * 5.3) * 0.97 +
				strength * 7.1 + quality * 13.7 + (inner ? 17.0 : 0.0) + (knockout ? 19.0 : 0.0));
		}
	}
}
