package
{
	import flash.utils.ByteArray;

	// ByteArray.compress() and deflate() make repeating data smaller, as Flash's do. They wrote stored
	// blocks only, a few bytes larger than the data. Each case is read back with uncompress() / inflate().
	public class T_ByteArrayCompressSize
	{
		private static function same(a:ByteArray, b:ByteArray):Boolean
		{
			if (a.length != b.length) {
				return false;
			}
			for (var i:int = 0; i < a.length; i++) {
				if (a[i] != b[i]) {
					return false;
				}
			}
			return true;
		}

		private static function copy(a:ByteArray):ByteArray
		{
			var c:ByteArray = new ByteArray();
			c.writeBytes(a);
			return c;
		}

		private static function check(name:String, data:ByteArray, zlib:Boolean):void
		{
			var z:ByteArray = copy(data);
			if (zlib) {
				z.compress();
			} else {
				z.deflate();
			}
			var size:uint = z.length;
			var atEnd:Boolean = z.position == z.length;
			if (zlib) {
				z.uncompress();
			} else {
				z.inflate();
			}
			trace(name, data.length, size < data.length, atEnd, same(z, data));
		}

		public static function run():void
		{
			var a:ByteArray = new ByteArray();
			for (var i:int = 0; i < 1000; i++) {
				a.writeByte(65);
			}
			var z:ByteArray = copy(a);
			z.compress();
			trace("A x1000 under 40 bytes", z.length < 40);
			check("same byte", a, true);

			var t:ByteArray = new ByteArray();
			for (i = 0; i < 50; i++) {
				t.writeUTFBytes("hello world, " + (i % 7) + " ");
			}
			check("text", t, true);
			check("text raw", t, false);

			// 40000 bytes that do not repeat, then 30000 of them again: matches up to 32 KB back
			var r:ByteArray = new ByteArray();
			var seed:uint = 12345;
			for (i = 0; i < 40000; i++) {
				seed = (seed * 1103515245 + 12345) & 0x7FFFFFFF;
				r.writeByte(seed >> 16);
			}
			r.writeBytes(r, 10000, 30000);
			check("far matches", r, true);

			// data that does not repeat: still read back, and no larger than stored blocks (5 + 6 bytes more)
			var u:ByteArray = new ByteArray();
			for (i = 0; i < 256; i++) {
				u.writeByte(i);
			}
			var uz:ByteArray = copy(u);
			uz.compress();
			trace("no repeats", uz.length <= 256 + 11);
			check("no repeats", u, true);

			var e:ByteArray = new ByteArray();
			e.compress();
			e.uncompress();
			trace("empty", e.length);
		}
	}
}
