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
			var palette:ByteArray = new ByteArray();
			var alphas:ByteArray = new ByteArray();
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
					if (len > 0)
						palette.writeBytes(b, start, len);
				} else if (type == "tRNS") {
					if (len > 0)
						alphas.writeBytes(b, start, len);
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
			// the rows inflated, their filters and the pixels: C (flash/png_rows.inc)
			var bd:BitmapData = new BitmapData(w, h, true, 0);
			if (NativePicture.pngDeflated(bd, data, depth, ctype, palette, alphas))
				return bd;
			// more or fewer bytes than the rows need
			try {
				data.uncompress();
			} catch (e:Error) {
				return null;
			}
			if (!NativePicture.pngRows(bd, data, depth, ctype, palette, alphas))
				return null;
			return bd;
		}
	}
}
