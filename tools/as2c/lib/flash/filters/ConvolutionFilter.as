package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class ConvolutionFilter extends BitmapFilter
	{
		private var _matrixX:int = 0;
		private var _matrixY:int = 0;
		private var _matrix:Array = [];
		public var divisor:Number;
		public var bias:Number;
		public var preserveAlpha:Boolean;
		public var clamp:Boolean;
		private var _color:uint;
		private var _alpha:Number;

		public function ConvolutionFilter(matrixX:Number = 0, matrixY:Number = 0, matrix:Array = null, divisor:Number = 1, bias:Number = 0,
			preserveAlpha:Boolean = true, clamp:Boolean = true, color:uint = 0, alpha:Number = 0)
		{
			this.matrixX = matrixX;
			this.matrixY = matrixY;
			if (matrix != null)
				this.matrix = matrix;
			this.divisor = divisor;
			this.bias = bias;
			this.preserveAlpha = preserveAlpha;
			this.clamp = clamp;
			this.color = color;
			this.alpha = alpha;
		}

		// the matrix has matrixX * matrixY numbers, whatever was given: 0 for the missing ones
		private function fit():void
		{
			var n:int = _matrixX * _matrixY;
			if (_matrix.length > n)
				_matrix.length = n;
			while (_matrix.length < n)
				_matrix.push(0);
		}

		public function get matrixX():Number { return _matrixX; }
		public function set matrixX(value:Number):void
		{
			_matrixX = int(within(value, 0, 15));
			fit();
		}

		public function get matrixY():Number { return _matrixY; }
		public function set matrixY(value:Number):void
		{
			_matrixY = int(within(value, 0, 15));
			fit();
		}

		// a copy, as from Flash: a change to it has to be set
		public function get matrix():Array { return _matrix.slice(); }
		public function set matrix(value:Array):void
		{
			if (value == null)
				throw new TypeError("Error #2007: Parameter matrix must be non-null.", 2007);
			_matrix = [];
			for (var i:int = 0; i < value.length; i++)
				_matrix.push(Number(value[i]));
			fit();
		}

		public function get color():uint { return _color; }
		public function set color(value:uint):void { _color = value & 0xFFFFFF; }
		public function get alpha():Number { return _alpha; }
		public function set alpha(value:Number):void { _alpha = within(value, 0, 1); }

		override public function clone():BitmapFilter
		{
			return new ConvolutionFilter(matrixX, matrixY, _matrix, divisor, bias, preserveAlpha, clamp, color, alpha);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			var w:int = sourceRect.width, h:int = sourceRect.height;
			var src:Vector.<uint> = read(source, sourceRect);
			var out:Vector.<uint> = new Vector.<uint>(w * h);
			var mx:int = _matrixX, my:int = _matrixY;
			var div:Number = divisor == 0 ? 1 : divisor;
			var edge:uint = (uint(alpha * 255) << 24) | (color & 0xFFFFFF);
			for (var y:int = 0; y < h; y++)
				for (var x:int = 0; x < w; x++) {
					var sa:Number = 0, sr:Number = 0, sg:Number = 0, sb:Number = 0;
					for (var j:int = 0; j < my; j++)
						for (var i:int = 0; i < mx; i++) {
							var px:int = x + i - int(mx / 2), py:int = y + j - int(my / 2);
							var c:uint;
							if (px < 0 || py < 0 || px >= w || py >= h)
								c = clamp ? src[Math.max(0, Math.min(h - 1, py)) * w + Math.max(0, Math.min(w - 1, px))] : edge;
							else
								c = src[py * w + px];
							var k:Number = Number(_matrix[j * mx + i]);
							sa += (c >>> 24) * k;
							sr += ((c >> 16) & 255) * k;
							sg += ((c >> 8) & 255) * k;
							sb += (c & 255) * k;
						}
					var a:uint = preserveAlpha ? src[y * w + x] >>> 24 : uint(Math.max(0, Math.min(255, sa / div + bias)));
					out[y * w + x] = (a << 24) | (uint(Math.max(0, Math.min(255, sr / div + bias))) << 16)
						| (uint(Math.max(0, Math.min(255, sg / div + bias))) << 8) | uint(Math.max(0, Math.min(255, sb / div + bias)));
				}
			write(target, out, w, h, destPoint);
		}
	}
}
