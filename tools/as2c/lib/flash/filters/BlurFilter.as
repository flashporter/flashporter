package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class BlurFilter extends BitmapFilter
	{
		public var blurX:Number;
		public var blurY:Number;
		public var quality:int;

		public function BlurFilter(blurX:Number = 4, blurY:Number = 4, quality:int = 1)
		{
			this.blurX = blurX;
			this.blurY = blurY;
			this.quality = quality;
		}

		override public function clone():BitmapFilter
		{
			return new BlurFilter(blurX, blurY, quality);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			FilterNative.blur(target, source, sourceRect, destPoint, blurX, blurY, quality);
		}

		override public function padX():int
		{
			return blurX > 0 ? Math.min(64, Math.ceil(blurX * 0.5) * Math.max(1, Math.min(3, quality))) : 0;
		}

		override public function padY():int
		{
			return blurY > 0 ? Math.min(64, Math.ceil(blurY * 0.5) * Math.max(1, Math.min(3, quality))) : 0;
		}

		override public function filterKey(h:Number):Number
		{
			return ((h * 0.97 + 2.0) * 0.97 + blurX * 3.1 + blurY * 5.3) * 0.97 + quality * 7.1;
		}
	}
}
