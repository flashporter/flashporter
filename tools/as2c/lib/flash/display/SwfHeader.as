// The frame count of a SWF header, for Loader.loadBytes (and Loader.swfFrames, kept for callers). Moved
// out of Loader.as unchanged (audit SM4, 2026-12-16).
package flash.display
{
	import flash.utils.ByteArray;

	public class SwfHeader
	{
		// The character of the game's timeline that is this SWF's document, or -1. ADAPTATION: the console cannot run a SWF's
		// code, so a SWF embedded in the game's code is translated with it and in its place is one of the same header
		// whose only tag says which character that is (tools/swftimeline/export_timeline.py stub)
		public static function character(b:ByteArray):int
		{
			var n:int = b == null ? 0 : b.length;
			if (n < 20 || n > 48 || b[0] != 0x46 || b[1] != 0x57 || b[2] != 0x53) // "FWS"
				return -1;
			if (b[n - 8] != 0x84 || b[n - 7] != 0xFF || b[n - 6] != 0x46 || b[n - 5] != 0x50) // tag 1022 of 4 bytes, "FP"
				return -1;
			return (b[n - 4] << 8) | b[n - 3];
		}

		// the stage's width and height in pixels, or null
		public static function size(b:ByteArray):Array
		{
			var body:ByteArray = unpacked(b);
			if (body == null || body.length < 1)
				return null;
			var nbits:int = body[0] >> 3;
			var at:int = 5;
			var v:Array = [];
			if (body.length < int((5 + 4 * nbits + 7) / 8))
				return null;
			for (var k:int = 0; k < 4; k++) {
				var n:int = 0;
				for (var i:int = 0; i < nbits; i++, at++)
					n = (n << 1) | ((body[at >> 3] >> (7 - (at & 7))) & 1);
				v.push(nbits > 0 && nbits < 32 ? (n << (32 - nbits)) >> (32 - nbits) : n);
			}
			return [int((v[1] - v[0]) / 20), int((v[3] - v[2]) / 20)];
		}

		// the frame count in a SWF header: "FWS" (plain) or "CWS" (zlib after the 8 header bytes), then a
		// RECT (5 bits of size, 4 values), frame rate (2 bytes), frame count (2 bytes, little endian).
		// "ZWS" (LZMA) or anything else: 1.
		public static function frames(b:ByteArray):int
		{
			var body:ByteArray = unpacked(b);
			if (body == null || body.length < 1)
				return 1;
			var nbits:int = body[0] >> 3;
			var at:int = int((5 + 4 * nbits + 7) / 8) + 2;
			if (body.length < at + 2)
				return 1;
			var n:int = body[at] | (body[at + 1] << 8);
			return n > 0 ? n : 1;
		}

		// what follows the 8 header bytes, unpacked (of a plain SWF its start alone); null: not a SWF that can be read
		private static function unpacked(b:ByteArray):ByteArray
		{
			if (b == null || b.length < 9)
				return null;
			var sig:String = String.fromCharCode(b[0], b[1], b[2]);
			var body:ByteArray = new ByteArray();
			if (sig == "CWS") {
				body.writeBytes(b, 8);
				try {
					body.uncompress();
				} catch (e:Error) {
					return null;
				}
			} else if (sig == "FWS") {
				body.writeBytes(b, 8, Math.min(64, b.length - 8)); // the header alone (a SWF around a song: 5 MB)
			} else {
				return null;
			}
			return body;
		}
	}
}
