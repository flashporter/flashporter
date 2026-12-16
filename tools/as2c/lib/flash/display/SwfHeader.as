// The frame count of a SWF header, for Loader.loadBytes (and Loader.swfFrames, kept for callers). Moved
// out of Loader.as unchanged (audit SM4, 2026-12-16).
package flash.display
{
	import flash.utils.ByteArray;

	public class SwfHeader
	{
		// the frame count in a SWF header: "FWS" (plain) or "CWS" (zlib after the 8 header bytes), then a
		// RECT (5 bits of size, 4 values), frame rate (2 bytes), frame count (2 bytes, little endian).
		// "ZWS" (LZMA) or anything else: 1.
		public static function frames(b:ByteArray):int
		{
			if (b == null || b.length < 9)
				return 1;
			var sig:String = String.fromCharCode(b[0], b[1], b[2]);
			var body:ByteArray = new ByteArray();
			if (sig == "CWS") {
				body.writeBytes(b, 8);
				try {
					body.uncompress();
				} catch (e:Error) {
					return 1;
				}
			} else if (sig == "FWS") {
				body.writeBytes(b, 8, Math.min(64, b.length - 8)); // the header alone (a SWF around a song: 5 MB)
			} else {
				return 1;
			}
			if (body.length < 1)
				return 1;
			var nbits:int = body[0] >> 3;
			var at:int = int((5 + 4 * nbits + 7) / 8) + 2;
			if (body.length < at + 2)
				return 1;
			var n:int = body[at] | (body[at + 1] << 8);
			return n > 0 ? n : 1;
		}
	}
}
