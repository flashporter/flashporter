package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class DropShadowFilter extends BitmapFilter
	{
		public var distance:Number;
		public var angle:Number;
		public var color:uint;
		public var alpha:Number;
		public var blurX:Number;
		public var blurY:Number;
		public var strength:Number;
		public var quality:int;
		public var inner:Boolean;
		public var knockout:Boolean;
		public var hideObject:Boolean;

		public function DropShadowFilter(distance:Number = 4, angle:Number = 45, color:uint = 0, alpha:Number = 1, blurX:Number = 4,
			blurY:Number = 4, strength:Number = 1, quality:int = 1, inner:Boolean = false, knockout:Boolean = false, hideObject:Boolean = false)
		{
			this.distance = distance;
			this.angle = angle;
			this.color = color;
			this.alpha = alpha;
			this.blurX = blurX;
			this.blurY = blurY;
			this.strength = strength;
			this.quality = quality;
			this.inner = inner;
			this.knockout = knockout;
			this.hideObject = hideObject;
		}

		override public function clone():BitmapFilter
		{
			return new DropShadowFilter(distance, angle, color, alpha, blurX, blurY, strength, quality, inner, knockout, hideObject);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			needAlpha(target);
			var a:Number = angle * Math.PI / 180;
			shadow(target, source, sourceRect, destPoint, color, alpha, blurX, blurY, strength, quality,
				Math.cos(a) * distance, Math.sin(a) * distance, inner, knockout, hideObject);
		}

		override public function padX():int
		{
			if (inner)
				return 0;
			var d:Number = Math.abs(Math.cos(angle * Math.PI / 180) * distance);
			return Math.min(64, Math.ceil(blurX * 0.5) * Math.max(1, Math.min(3, quality)) + Math.ceil(d) + 1);
		}

		override public function padY():int
		{
			if (inner)
				return 0;
			var d:Number = Math.abs(Math.sin(angle * Math.PI / 180) * distance);
			return Math.min(64, Math.ceil(blurY * 0.5) * Math.max(1, Math.min(3, quality)) + Math.ceil(d) + 1);
		}

		override public function filterKey(h:Number):Number
		{
			return ((((h * 0.97 + 4.0) * 0.97 + distance * 2.3 + angle * 2.9 + color * 0.0001 + alpha * 11.3) * 0.97 +
				blurX * 3.1 + blurY * 5.3 + strength * 7.1 + quality * 13.7) * 0.97 +
				(inner ? 17.0 : 0.0) + (knockout ? 19.0 : 0.0) + (hideObject ? 23.0 : 0.0));
		}
	}
}
