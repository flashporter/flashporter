package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class DropShadowFilter extends BitmapFilter
	{
		public var distance:Number;
		private var _angle:Number;
		private var _color:uint;
		private var _alpha:Number;
		private var _blurX:Number;
		private var _blurY:Number;
		private var _strength:Number;
		private var _quality:int;
		public var inner:Boolean;
		public var knockout:Boolean;
		public var hideObject:Boolean;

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
		public function get angle():Number { return _angle; }
		public function set angle(value:Number):void { _angle = value % 360; }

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

		private function noOp():Boolean
		{
			return !inner && !knockout && !hideObject && !(strength * alpha > 0);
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
			var a:Number = angle * Math.PI / 180;
			shadow(target, source, sourceRect, destPoint, color, alpha, blurX, blurY, strength, quality,
				Math.cos(a) * distance, Math.sin(a) * distance, inner, knockout, hideObject);
		}

		override public function padX():int
		{
			if (inner || noOp())
				return 0;
			var d:Number = Math.abs(Math.cos(angle * Math.PI / 180) * distance);
			return Math.min(REACH_MOST, Math.ceil(blurX * 0.5) * Math.max(1, Math.min(3, quality)) + Math.ceil(d) + 1);
		}

		override public function padY():int
		{
			if (inner || noOp())
				return 0;
			var d:Number = Math.abs(Math.sin(angle * Math.PI / 180) * distance);
			return Math.min(REACH_MOST, Math.ceil(blurY * 0.5) * Math.max(1, Math.min(3, quality)) + Math.ceil(d) + 1);
		}

		// FilterNative.shadow uses the blur widths, passes, scale and rounded dx, dy
		override public function filterKey(h:Number):Number
		{
			if (noOp())
				return h * 0.97 + 779.0;
			var a:Number = angle * Math.PI / 180;
			var ox:Number = Math.floor(Math.cos(a) * distance + 0.5);
			var oy:Number = Math.floor(Math.sin(a) * distance + 0.5);
			var rx:Number = blurKey(blurX);
			var ry:Number = blurKey(blurY);
			var passes:int = quality < 1 ? 1 : (quality > 15 ? 15 : quality);
			var sc:Number = strength * alpha;
			if (!(sc > 0))
				sc = 0;
			h = h * 0.97 + 4.0;
			h = h * 0.97 + ox * 2.3;
			h = h * 0.97 + oy * 2.9;
			h = h * 0.97 + color * 0.00013;
			h = h * 0.97 + sc * 11.3;
			h = h * 0.97 + rx * 3.1;
			h = h * 0.97 + ry * 5.3;
			h = h * 0.97 + passes * 7.1;
			h = h * 0.97 + (inner ? 17.0 : 0.0);
			h = h * 0.97 + (knockout ? 19.0 : 0.0);
			return h * 0.97 + (hideObject ? 23.0 : 0.0);
		}

		// a filter with a complete filterKey can stand inside a cached picture (DisplayObject.sigBase)
		override public function sigKey(h:Number):Number
		{
			return filterKey(h) * 0.97 + 13.0;
		}

		override public function shadowAlone(r:Number):BitmapFilter
		{
			// (an outer shadow below the object is whole, one instead of it has its hole)
			var hole:Boolean = inner || knockout;
			return new DropShadowFilter(distance * r, angle, color, alpha, blurX * r, blurY * r, strength, quality, inner, hole, !hole);
		}

		override public function aloneAt():int
		{
			return knockout || hideObject ? INSTEAD : inner ? ABOVE : BELOW;
		}

		override public function gpuScratch():int
		{
			return !inner && knockout ? -1 : 2;
		}
	}
}
