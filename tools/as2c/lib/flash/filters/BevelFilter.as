// flash.filters.BevelFilter: a dark inner shadow away from the light and a light one toward it
// (ADAPTATION: the bevel profile of the Flash Player is not reproduced exactly).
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

		override public function clone():BitmapFilter
		{
			return new BevelFilter(distance, angle, highlightColor, highlightAlpha, shadowColor, shadowAlpha, blurX, blurY, strength, quality, type, knockout);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			needAlpha(target);
			var a:Number = angle * Math.PI / 180;
			var dx:Number = Math.cos(a) * distance, dy:Number = Math.sin(a) * distance;
			shadow(target, source, sourceRect, destPoint, shadowColor, shadowAlpha, blurX, blurY, strength, quality, dx, dy, true, knockout, false);
			shadow(target, target, new Rectangle(destPoint.x, destPoint.y, sourceRect.width, sourceRect.height),
				destPoint, highlightColor, highlightAlpha, blurX, blurY, strength, quality, -dx, -dy, true, false, false);
		}

		override public function padX():int
		{
			if (type == "inner")
				return 0;
			return Math.min(64, Math.ceil(blurX * 0.5) * Math.max(1, Math.min(3, quality)) + Math.ceil(Math.abs(distance)) + 1);
		}

		override public function padY():int
		{
			if (type == "inner")
				return 0;
			return Math.min(64, Math.ceil(blurY * 0.5) * Math.max(1, Math.min(3, quality)) + Math.ceil(Math.abs(distance)) + 1);
		}

		override public function filterKey(h:Number):Number
		{
			return ((((h * 0.97 + 5.0) * 0.97 + distance * 2.3 + angle * 2.9 + highlightColor * 0.0001 + highlightAlpha * 11.3) * 0.97 +
				shadowColor * 0.00013 + shadowAlpha * 13.7 + blurX * 3.1 + blurY * 5.3) * 0.97 +
				strength * 7.1 + quality * 17.0 + (knockout ? 19.0 : 0.0));
		}
	}
}
