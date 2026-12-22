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

		// FilterNative.blur works on whole pixel radii and passes only: a smoothly animated blur that stays between
		// two whole radii filters once, not every frame (the same picture, the same key)
		override public function filterKey(h:Number):Number
		{
			var rx:int = blurX > 0 ? int(blurX * 0.5) : 0;
			var ry:int = blurY > 0 ? int(blurY * 0.5) : 0;
			var passes:int = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
			return ((((h * 0.97 + 2.0) * 0.97 + rx * 3.1) * 0.97 + ry * 5.3) * 0.97 + passes * 7.1);
		}

		// a filter with a complete filterKey can stand inside a cached picture (DisplayObject.sigBase)
		override public function sigKey(h:Number):Number
		{
			return filterKey(h) * 0.97 + 11.0;
		}

		override public function gpuScratch():int
		{
			return 1;
		}
	}
}
