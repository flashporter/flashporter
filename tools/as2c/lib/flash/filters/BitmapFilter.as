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

		// margin in pixels the filter can paint outside the object's bounds
		public function padX():int
		{
			return 0;
		}

		public function padY():int
		{
			return 0;
		}

		// mixes the filter's current parameters into h for DisplayObject's filter cache
		public function filterKey(h:Number):Number
		{
			return h * 0.97 + 1.0;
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

		// what this filter adds below the object, alone and for a picture `r` times as large; null: it changes the object
		// itself (DisplayObject.bigShadow)
		public function shadowAlone(r:Number):BitmapFilter
		{
			return null;
		}

		// ---- helpers for the filters ---------------------------------------------------------------
		// a box blur of the 4 channels of `px` (w x h, ARGB), radius rx / ry, `passes` times
		public static function boxBlur(px:Vector.<uint>, w:int, h:int, rx:int, ry:int, passes:int):void
		{
			var tmp:Vector.<uint> = new Vector.<uint>(w * h);
			for (var p:int = 0; p < passes; p++) {
				if (rx > 0) blurLine(px, tmp, w, h, rx, true);
				if (ry > 0) blurLine(px, tmp, w, h, ry, false);
			}
		}

		private static function blurLine(px:Vector.<uint>, tmp:Vector.<uint>, w:int, h:int, r:int, horizontal:Boolean):void
		{
			var lines:int = horizontal ? h : w;
			var len:int = horizontal ? w : h;
			var div:Number = 2 * r + 1;
			for (var l:int = 0; l < lines; l++) {
				var sa:Number = 0, sr:Number = 0, sg:Number = 0, sb:Number = 0;
				var k:int;
				for (k = -r; k <= r; k++) {
					var c:uint = px[index(l, Math.max(0, Math.min(len - 1, k)), w, horizontal)];
					sa += c >>> 24; sr += (c >> 16) & 255; sg += (c >> 8) & 255; sb += c & 255;
				}
				for (var i:int = 0; i < len; i++) {
					tmp[index(l, i, w, horizontal)] = (uint(sa / div) << 24) | (uint(sr / div) << 16) | (uint(sg / div) << 8) | uint(sb / div);
					var out:uint = px[index(l, Math.max(0, i - r), w, horizontal)];
					var inn:uint = px[index(l, Math.min(len - 1, i + r + 1), w, horizontal)];
					sa += (inn >>> 24) - (out >>> 24);
					sr += ((inn >> 16) & 255) - ((out >> 16) & 255);
					sg += ((inn >> 8) & 255) - ((out >> 8) & 255);
					sb += (inn & 255) - (out & 255);
				}
				for (i = 0; i < len; i++)
					px[index(l, i, w, horizontal)] = tmp[index(l, i, w, horizontal)];
			}
		}

		private static function index(line:int, i:int, w:int, horizontal:Boolean):int
		{
			return horizontal ? line * w + i : i * w + line;
		}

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

		// src over dst (both ARGB, not premultiplied)
		public static function over(src:uint, dst:uint):uint
		{
			var sa:Number = (src >>> 24) / 255, da:Number = (dst >>> 24) / 255;
			var oa:Number = sa + da * (1 - sa);
			if (oa <= 0)
				return 0;
			var r:uint = Math.round((((src >> 16) & 255) * sa + ((dst >> 16) & 255) * da * (1 - sa)) / oa);
			var g:uint = Math.round((((src >> 8) & 255) * sa + ((dst >> 8) & 255) * da * (1 - sa)) / oa);
			var b:uint = Math.round(((src & 255) * sa + (dst & 255) * da * (1 - sa)) / oa);
			return (uint(Math.round(oa * 255)) << 24) | (r << 16) | (g << 8) | b;
		}

		// the source's alpha (inverted for an inner glow), blurred, as 0..255 per pixel (gradient filters)
		public static function alphaPlane(src:Vector.<uint>, w:int, h:int, invert:Boolean, blurX:Number, blurY:Number,
			quality:int):Vector.<uint>
		{
			var plane:Vector.<uint> = new Vector.<uint>(w * h);
			for (var i:int = 0; i < w * h; i++) {
				var a:uint = src[i] >>> 24;
				plane[i] = (invert ? 255 - a : a) << 24;
			}
			boxBlur(plane, w, h, int(blurX / 2), int(blurY / 2), Math.max(1, quality));
			for (i = 0; i < w * h; i++)
				plane[i] = plane[i] >>> 24;
			return plane;
		}

		// a plane's value at x, y (`outside` past its edges)
		public static function planeAt(plane:Vector.<uint>, w:int, h:int, x:int, y:int, outside:uint):uint
		{
			return (x >= 0 && y >= 0 && x < w && y < h) ? plane[y * w + x] : outside;
		}

		// the colour of a gradient (colors, alphas 0..1, ratios 0..255) at position v (0..255), as ARGB
		public static function gradientAt(colors:Array, alphas:Array, ratios:Array, v:Number):uint
		{
			var n:int = colors == null ? 0 : colors.length;
			if (n == 0)
				return 0;
			var r0:Number = ratio(ratios, 0, n);
			if (n == 1 || v <= r0)
				return stop(colors, alphas, 0);
			for (var i:int = 1; i < n; i++) {
				var r1:Number = ratio(ratios, i, n);
				if (v <= r1) {
					var t:Number = r1 > r0 ? (v - r0) / (r1 - r0) : 1;
					var c0:uint = stop(colors, alphas, i - 1), c1:uint = stop(colors, alphas, i);
					return (mix(c0 >>> 24, c1 >>> 24, t) << 24) | (mix((c0 >> 16) & 255, (c1 >> 16) & 255, t) << 16) |
						(mix((c0 >> 8) & 255, (c1 >> 8) & 255, t) << 8) | mix(c0 & 255, c1 & 255, t);
				}
				r0 = r1;
			}
			return stop(colors, alphas, n - 1);
		}

		private static function ratio(ratios:Array, i:int, n:int):Number
		{
			return ratios != null && i < ratios.length ? Number(ratios[i]) : (n > 1 ? i * 255 / (n - 1) : 0);
		}

		private static function stop(colors:Array, alphas:Array, i:int):uint
		{
			var a:Number = alphas != null && i < alphas.length ? Number(alphas[i]) : 1;
			return (uint(Math.round(Math.max(0, Math.min(1, a)) * 255)) << 24) | (uint(colors[i]) & 0xFFFFFF);
		}

		private static function mix(a:uint, b:uint, t:Number):uint
		{
			return uint(Math.round(a + (Number(b) - Number(a)) * t));
		}

		// ARGB with its alpha scaled by k (0..1)
		public static function fade(c:uint, k:Number):uint
		{
			return (uint(Math.round((c >>> 24) * Math.max(0, Math.min(1, k)))) << 24) | (c & 0xFFFFFF);
		}

		// a gradient filter's colour g put with the source pixel s: inner tints the object (its alpha
		// stays), outer goes under it, full over it; knockout leaves the object out
		public static function gradientPut(s:uint, g:uint, type:String, knockout:Boolean):uint
		{
			var sa:Number = (s >>> 24) / 255;
			if (type == "inner") {
				if (knockout)
					return fade(g, sa);
				var k:Number = (g >>> 24) / 255;
				return (s & 0xFF000000) | (mix((s >> 16) & 255, (g >> 16) & 255, k) << 16) |
					(mix((s >> 8) & 255, (g >> 8) & 255, k) << 8) | mix(s & 255, g & 255, k);
			}
			if (type == "outer")
				return knockout ? fade(g, 1 - sa) : over(s, g);
			return knockout ? g : over(g, s);
		}

		// a shadow / glow: the source's alpha, blurred, in one colour, `dx` `dy` away, under the source
		public static function shadow(target:BitmapData, source:BitmapData, r:Rectangle, p:Point, color:uint, alpha:Number,
			blurX:Number, blurY:Number, strength:Number, quality:int, dx:Number, dy:Number, inner:Boolean, knockout:Boolean, hideObject:Boolean):void
		{
			FilterNative.shadow(target, source, r, p, color, alpha, blurX, blurY, strength, quality, dx, dy, inner, knockout, hideObject);
		}
	}
}
