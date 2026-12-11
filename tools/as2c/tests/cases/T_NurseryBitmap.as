package
{
	import flash.display.BitmapData;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// 2026-11-27 (as3gc.c the nursery, flash.c): bitmaps and their pixels are young. An OLD bitmap gets new
	// (young) pixels later: when it is first written (its pixels are made then), when a copy of it is
	// unshared, when it is cloned. The engine stores the block through as3_store_ptr; without the note the
	// next minor collection frees pixels the old bitmap still uses (GC VERIFY stops the [nursery] runs).
	// 2026-12-11: `old[4].setPixel32(...)` is a call on an untyped value; the engine had no BitmapData methods
	// by name then and the call did nothing. The expected line was recorded so (26992 / 4608: the 0x77 pixel
	// missing from old[4], [5] and [6], 3 x 114 a round). Flash writes the pixel: 31096 / 4950.
	public class T_NurseryBitmap
	{
		public static var old:Array;
		public var id:int;

		public function T_NurseryBitmap(id:int = 0)
		{
			this.id = id;
		}

		private static function junk(n:int):int
		{
			var sum:int = 0;
			for (var i:int = 0; i < n; i++)
				sum += new T_NurseryBitmap(i).id + deep(8);
			return sum;
		}

		private static function deep(n:int):int
		{
			var a:int = n, b:int = n * 2, c:int = n * 3, d:int = n * 4;
			return n <= 0 ? 0 : deep(n - 1) + a + b - c - d + n * 2;
		}

		private static function write(round:int):void
		{
			for (var k:int = 0; k < 4; k++) {
				var b:BitmapData = old[k];
				b.setPixel32(round % 8, k, 0xFF000000 | (round * 16 + k)); // pixels made now (young), b is old
			}
			var src:BitmapData = old[4];
			old[5] = src.clone(); // a young copy into an old Array
			var into:BitmapData = old[6];
			into.copyPixels(src, new Rectangle(0, 0, 8, 4), new Point(0, 0)); // into an old bitmap
		}

		private static function sum():int
		{
			var s:int = 0;
			for (var k:int = 0; k < 7; k++) {
				var b:BitmapData = old[k];
				for (var y:int = 0; y < 4; y++)
					for (var x:int = 0; x < 8; x++)
						s += b.getPixel32(x, y) & 255;
			}
			return s;
		}

		public static function run():void
		{
			old = [];
			for (var k:int = 0; k < 7; k++)
				old.push(new BitmapData(8, 4, true, 0xFF000000 | (k + 1))); // one colour: no pixels yet
			old[4].setPixel32(3, 2, 0xFF000077);
			junk(50);
			NativeGc.frameEnd(); // the bitmaps are old now
			var total:int = 0;
			for (var round:int = 0; round < 12; round++) {
				write(round);
				junk(40);
				NativeGc.frameEnd();
				junk(20);
				total += sum();
			}
			trace("total", total, "last", sum());
		}
	}
}
