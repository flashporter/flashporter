// flash.filters.ColorMatrixFilter in AS3. The work is C: flash/filters.c FilterNative_colorMatrix, the
// same as BitmapData_applyColorMatrixFilter (and its GPU recording on the 3DS).
package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public final class ColorMatrixFilter extends BitmapFilter
	{
		private var _matrix:Array;

		public function ColorMatrixFilter(matrix:Array = null)
		{
			this.matrix = matrix;
		}

		// Flash keeps 20 numbers: a shorter array is filled with 0, the getter returns a copy
		public function get matrix():Array
		{
			return _matrix.slice();
		}

		public function set matrix(value:Array):void
		{
			if (value == null) {
				_matrix = [1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0];
				return;
			}
			_matrix = [];
			for (var i:int = 0; i < 20; i++)
				_matrix.push(i < value.length ? Number(value[i]) : 0);
		}

		override public function clone():BitmapFilter
		{
			return new ColorMatrixFilter(_matrix);
		}

		override public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			FilterNative.colorMatrix(target, source, sourceRect, destPoint, _matrix);
		}

		override public function filterKey(h:Number):Number
		{
			h = h * 0.97 + 6.0;
			for (var i:int = 0; i < 20; i++)
				h = h * 0.97 + _matrix[i] * (2.3 + i * 0.37);
			return h;
		}
	}
}
