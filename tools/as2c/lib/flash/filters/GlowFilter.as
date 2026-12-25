package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class GlowFilter extends BitmapFilter
	{
		private var _color:uint;
		private var _alpha:Number;
		private var _blurX:Number;
		private var _blurY:Number;
		private var _strength:Number;
		private var _quality:int;
		public var inner:Boolean;
		public var knockout:Boolean;

		// Flash keeps each value within its range: alpha 0 to 1, blur and strength 0 to 255, quality 0 to 15, a color without alpha
		public function get alpha():Number { return _alpha; }
		public function set alpha(value:Number):void { _alpha = within(value, 0, 1); }
		public function get color():uint { return _color; }
		public function set color(value:uint):void { _color = value & 0xFFFFFF; }
		public function get blurX():Number { return _blurX; }
		public function set blurX(value:Number):void { _blurX = within(value, 0, 255); }
		public function get blurY():Number { return _blurY; }
		public function set blurY(value:Number):void { _blurY = within(value, 0, 255); }
		public function get strength():Number { return _strength; }
		public function set strength(value:Number):void { _strength = within(value, 0, 255); }
		public function get quality():int { return _quality; }
		public function set quality(value:int):void { _quality = value < 0 ? 0 : value > 15 ? 15 : value; }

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

		// an outer glow with no strength or alpha leaves the picture as it is (FilterNative.shadow's scale is 0)
		private function noOp():Boolean
		{
			return !inner && !knockout && !(strength * alpha > 0);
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
			shadow(target, source, sourceRect, destPoint, color, alpha, blurX, blurY, strength, quality, 0, 0, inner, knockout, false);
		}

		override public function padX():int
		{
			if (inner || noOp())
				return 0;
			return blurX > 0 ? Math.min(REACH_MOST, Math.ceil(blurX * 0.5) * Math.max(1, Math.min(3, quality)) + 1) : 0;
		}

		override public function padY():int
		{
			if (inner || noOp())
				return 0;
			return blurY > 0 ? Math.min(REACH_MOST, Math.ceil(blurY * 0.5) * Math.max(1, Math.min(3, quality)) + 1) : 0;
		}

		// FilterNative.shadow uses the blur widths, passes and scale = strength * alpha
		override public function filterKey(h:Number):Number
		{
			if (noOp())
				return h * 0.97 + 777.0;
			var rx:Number = blurKey(blurX);
			var ry:Number = blurKey(blurY);
			var passes:int = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
			var sc:Number = strength * alpha;
			if (!(sc > 0))
				sc = 0;
			h = h * 0.97 + 3.0;
			h = h * 0.97 + color * 0.00013;
			h = h * 0.97 + sc * 11.3;
			h = h * 0.97 + rx * 3.1;
			h = h * 0.97 + ry * 5.3;
			h = h * 0.97 + passes * 7.1;
			h = h * 0.97 + (inner ? 17.0 : 0.0);
			return h * 0.97 + (knockout ? 19.0 : 0.0);
		}

		// a filter with a complete filterKey can stand inside a cached picture (DisplayObject.sigBase)
		override public function sigKey(h:Number):Number
		{
			return filterKey(h) * 0.97 + 17.0;
		}

		override public function shadowAlone(r:Number):BitmapFilter
		{
			var hole:Boolean = inner || knockout;
			return new DropShadowFilter(0, 0, color, alpha, blurX * r, blurY * r, strength, quality, inner, hole, !hole);
		}

		override public function aloneAt():int
		{
			return knockout ? INSTEAD : inner ? ABOVE : BELOW;
		}

		override public function gpuScratch():int
		{
			return !inner && knockout ? -1 : 2;
		}
	}
}
