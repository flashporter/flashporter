// The PNG decoder of Loader.loadBytes (and of Loader.decodePng, kept for callers). Moved out of
// Loader.as unchanged (audit SM4, 2026-12-16): Loader keeps the loading and its events.
package flash.display
{
	import flash.utils.ByteArray;

	public class PngDecoder
	{
		// A PNG file -> BitmapData (null: not a PNG, or one this cannot read). Bit depths 1, 2, 4, 8, 16;
		// grey, RGB, palette (with tRNS), grey + alpha, RGBA; the five row filters; not interlaced (Adam7).
		public static function decode(b:ByteArray):BitmapData
		{
			if (b == null || b.length < 33 || b[0] != 0x89 || b[1] != 0x50 || b[2] != 0x4E || b[3] != 0x47)
				return null;
			var keep:String = b.endian;
			var keepPos:uint = b.position;
			b.endian = "bigEndian";
			b.position = 8;
			var w:int = 0, h:int = 0, depth:int = 0, ctype:int = 0, interlace:int = 0;
			var palette:Array = [];
			var alphas:Array = [];
			var trnsGrey:int = -1;
			var data:ByteArray = new ByteArray();
			while (b.position + 8 <= b.length) {
				var len:uint = b.readUnsignedInt();
				var type:String = b.readUTFBytes(4);
				var start:uint = b.position;
				if (start + len > b.length)
					break;
				if (type == "IHDR") {
					w = b.readInt();
					h = b.readInt();
					depth = b.readUnsignedByte();
					ctype = b.readUnsignedByte();
					b.readUnsignedByte();
					b.readUnsignedByte();
					interlace = b.readUnsignedByte();
				} else if (type == "PLTE") {
					for (var p:uint = 0; p + 3 <= len; p += 3)
						palette.push((b[start + p] << 16) | (b[start + p + 1] << 8) | b[start + p + 2]);
				} else if (type == "tRNS") {
					if (ctype == 3)
						for (var t:uint = 0; t < len; t++)
							alphas.push(b[start + t]);
					else if (ctype == 0 && len >= 2)
						trnsGrey = (b[start] << 8) | b[start + 1];
				} else if (type == "IDAT") {
					if (len > 0)
						data.writeBytes(b, start, len);
				} else if (type == "IEND") {
					break;
				}
				b.position = start + len + 4; // the chunk's CRC is not checked
			}
			b.endian = keep;
			b.position = keepPos;
			if (w <= 0 || h <= 0 || interlace != 0 || data.length == 0)
				return null;
			var channels:int = ctype == 2 ? 3 : ctype == 4 ? 2 : ctype == 6 ? 4 : 1;
			if (ctype != 0 && ctype != 2 && ctype != 3 && ctype != 4 && ctype != 6)
				return null;
			try {
				data.uncompress();
			} catch (e:Error) {
				return null;
			}
			var bpp:int = Math.max(1, (channels * depth) >> 3); // bytes per pixel for the filters
			var stride:int = (w * channels * depth + 7) >> 3;
			if (data.length < (stride + 1) * h)
				return null;
			var bd:BitmapData = new BitmapData(w, h, true, 0);
			var prev:Array = new Array(stride);
			var row:Array = new Array(stride);
			var i:int;
			for (i = 0; i < stride; i++)
				prev[i] = 0;
			var at:uint = 0;
			for (var y:int = 0; y < h; y++) {
				var filter:int = data[at++];
				for (i = 0; i < stride; i++) {
					var x0:int = data[at++];
					var a:int = i >= bpp ? row[i - bpp] : 0;
					var up:int = prev[i];
					var c:int = i >= bpp ? prev[i - bpp] : 0;
					if (filter == 1)
						x0 += a;
					else if (filter == 2)
						x0 += up;
					else if (filter == 3)
						x0 += (a + up) >> 1;
					else if (filter == 4) {
						var pp:int = a + up - c;
						var pa:int = Math.abs(pp - a), pb:int = Math.abs(pp - up), pc:int = Math.abs(pp - c);
						x0 += (pa <= pb && pa <= pc) ? a : (pb <= pc ? up : c);
					}
					row[i] = x0 & 255;
				}
				for (var x:int = 0; x < w; x++)
					bd.setPixel32(x, y, pngPixel(row, x, ctype, depth, palette, alphas, trnsGrey));
				var swap:Array = prev;
				prev = row;
				row = swap;
			}
			return bd;
		}

		// sample number n of a row (depth bits each; 16 bits: the high byte)
		private static function pngSample(row:Array, n:int, depth:int):int
		{
			if (depth == 8)
				return row[n];
			if (depth == 16)
				return row[n * 2];
			var bit:int = n * depth;
			var v:int = (row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
			return ctypeScale(v, depth);
		}

		private static function ctypeScale(v:int, depth:int):int
		{
			return depth == 1 ? v * 255 : depth == 2 ? v * 85 : depth == 4 ? v * 17 : v;
		}

		private static function pngPixel(row:Array, x:int, ctype:int, depth:int, palette:Array, alphas:Array, trnsGrey:int):uint
		{
			if (ctype == 3) {
				var bit:int = x * depth;
				var index:int = depth == 8 ? row[x] : (row[bit >> 3] >> (8 - depth - (bit & 7))) & ((1 << depth) - 1);
				var rgb:uint = index < palette.length ? palette[index] : 0;
				var al:uint = index < alphas.length ? alphas[index] : 255;
				return (al << 24) | rgb;
			}
			if (ctype == 0) {
				var gb:int = x * depth;
				var raw:int = depth == 16 ? (row[x * 2] << 8) | row[x * 2 + 1] : depth == 8 ? row[x] :
					(row[gb >> 3] >> (8 - depth - (gb & 7))) & ((1 << depth) - 1);
				var g:int = depth == 16 ? row[x * 2] : depth == 8 ? raw : ctypeScale(raw, depth);
				var ga:uint = (trnsGrey >= 0 && raw == trnsGrey) ? 0 : 255;
				return (ga << 24) | (g << 16) | (g << 8) | g;
			}
			var n:int = ctype == 2 ? 3 : ctype == 4 ? 2 : 4;
			var s0:int = pngSample(row, x * n, depth), s1:int = pngSample(row, x * n + 1, depth);
			if (ctype == 4)
				return (uint(s1) << 24) | (s0 << 16) | (s0 << 8) | s0;
			var s2:int = pngSample(row, x * n + 2, depth);
			var s3:int = ctype == 6 ? pngSample(row, x * n + 3, depth) : 255;
			return (uint(s3) << 24) | (s0 << 16) | (s1 << 8) | s2;
		}
	}
}
