// flash.filters.BitmapFilter written in AS3: the base of the filters of this library. A filter is
// applied by BitmapData.applyFilter (emit.py routes it to applyTo) and by DisplayObject.filters
// (DisplayObject.renderFiltered).
package flash.filters
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class BitmapFilter
	{
		// a value as a filter keeps it: within its range, NaN as the lowest
		protected static function within(value:Number, least:Number, most:Number):Number
		{
			return value > least ? (value < most ? value : most) : least;
		}

		public function clone():BitmapFilter
		{
			return new BitmapFilter();
		}

		// Flash 32: a filter that works on the alpha channel (glow, drop shadow, bevel and their gradient
		// forms) cannot be applied into an opaque BitmapData (Error #2077, a plain Error as in Flash)
		internal static function needAlpha(target:BitmapData):void
		{
			if (!target.transparent)
				throw new Error("Error #2077: This filter operation cannot be performed with the specified input parameters.", 2077);
		}

		// the filtered rectangle of source into target at destPoint (the base: a plain copy)
		public function applyTo(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			target.copyPixels(source, sourceRect, destPoint, null, null, false);
		}

		// what a filter that changes nothing still does when it is given another bitmap, or another place, to write to
		protected static function copyUnfiltered(target:BitmapData, source:BitmapData, sourceRect:Rectangle, destPoint:Point):void
		{
			if (target != source || sourceRect.x != destPoint.x || sourceRect.y != destPoint.y)
				target.copyPixels(source, sourceRect, destPoint, null, null, false);
		}

		// a blur width in a filterKey, in steps of half a pixel (ADAPTATION: every width has its own picture, but a smoothly animated
		// blur would be made again every frame; between two steps the object keeps the picture it has)
		protected static function blurKey(blur:Number):Number
		{
			return blur > 1 ? Math.round(blur * 2) * 0.25 : 0;
		}

		// true when applyTo leaves its target as it found it: renderFiltered draws the object without a layer for it
		public function isNoOp():Boolean
		{
			return false;
		}

		// margin in pixels the filter can paint outside the object's bounds. (At most 64 until 2026-12-25: the glow of the Dashkin's sun,
		// blur 86 three times, ended in a square)
		public static const REACH_MOST:int = 192;
		public function padX():int
		{
			return 0;
		}

		public function padY():int
		{
			return 0;
		}

		// how far a blurred copy `distance` away can reach
		protected static function reachOf(blur:Number, distance:Number, quality:int):int
		{
			return Math.min(REACH_MOST, Math.ceil(blur * 0.5) * Math.max(1, Math.min(3, quality)) + Math.ceil(Math.abs(distance)) + 1);
		}

		// mixes the filter's current parameters into h for DisplayObject's filter cache; NaN: the filter does not say them, nothing
		// is kept (a constant here kept the old picture when a setting changed, T_BigShadow, 2026-12-25)
		public function filterKey(h:Number):Number
		{
			return NaN;
		}

		// mixes everything the filter paints into h, for a cached picture that holds this filter as a child
		// (DisplayObject.sigBase); NaN: not one of the library's filters, or not all its parameters are in
		// filterKey, so the picture cannot be cached while it has one
		public function sigKey(h:Number):Number
		{
			return NaN;
		}

		// GPU surface path of DisplayObject.renderFiltered (flash/gpu.h Gpu_filterLayer): how many scratch GPU
		// surfaces applyTo needs (0, 1 or 2); -1: no GPU path for this filter, the object is drawn on the CPU
		public function gpuScratch():int
		{
			return -1;
		}

		// what this filter adds to the object, alone and for a picture `r` times as large; null: it changes the object
		// itself (DisplayObject.bigShadow). aloneAt: where that belongs
		public function shadowAlone(r:Number):BitmapFilter
		{
			return null;
		}

		public static const BELOW:int = 0, ABOVE:int = 1, INSTEAD:int = 2; // INSTEAD: the object is not seen (knockout)
		public function aloneAt():int
		{
			return BELOW;
		}

		// all that a gradient filter is made of, into h (filterKey)
		public static function gradientKey(h:Number, of:Array, colors:Array, alphas:Array, ratios:Array, type:String, knockout:Boolean):Number
		{
			for each (var v:Number in of)
				h = h * 0.97 + v * 3.1;
			for each (var list:Array in [colors, alphas, ratios]) {
				for (var i:int = 0; list != null && i < list.length; i++)
					h = h * 0.97 + Number(list[i]) * (list == colors ? 0.00013 : 2.3);
				h = h * 0.97 + 7.0;
			}
			return (h * 0.97 + (type == "inner" ? 11.0 : type == "outer" ? 13.0 : 17.0)) * 0.97 + (knockout ? 19.0 : 0.0);
		}

		// (of a bevel and the gradient filters: the outer part below the object is none of what it covers)
		public static function typeAt(type:String, knockout:Boolean):int
		{
			return knockout ? INSTEAD : type == "outer" ? BELOW : ABOVE;
		}

		// ---- helpers for the filters ---------------------------------------------------------------
		public static function read(source:BitmapData, r:Rectangle):Vector.<uint>
		{
			var w:int = r.width, h:int = r.height;
			var px:Vector.<uint> = new Vector.<uint>(w * h);
			for (var y:int = 0; y < h; y++)
				for (var x:int = 0; x < w; x++)
					px[y * w + x] = source.getPixel32(r.x + x, r.y + y);
			return px;
		}

		public static function write(target:BitmapData, px:Vector.<uint>, w:int, h:int, p:Point):void
		{
			for (var y:int = 0; y < h; y++)
				for (var x:int = 0; x < w; x++)
					target.setPixel32(p.x + x, p.y + y, px[y * w + x]);
		}

		// a shadow / glow: the source's alpha, blurred, in one colour, `dx` `dy` away, under the source
		public static function shadow(target:BitmapData, source:BitmapData, r:Rectangle, p:Point, color:uint, alpha:Number,
			blurX:Number, blurY:Number, strength:Number, quality:int, dx:Number, dy:Number, inner:Boolean, knockout:Boolean, hideObject:Boolean):void
		{
			FilterNative.shadow(target, source, r, p, color, alpha, blurX, blurY, strength, quality, dx, dy, inner, knockout, hideObject);
		}
	}
}
