package {
	import flash.display.BitmapData;
	import flash.geom.Rectangle;

	/** 2026-12-24: BitmapData.compare, histogram and floodFill were missing ("no such method"; Dead Zed asks for histogram).
	 * The first eight lines are OpenFL's own test (tests/bitmapdata/src/BitmapDataTest.hx, test_compare, MIT: docs/OPENFL_LICENSE.txt),
	 * which its CI also runs on Adobe AIR. The rest follows Adobe's reference: a difference is this picture's channel minus the
	 * other's, a histogram is red, green, blue, alpha, a fill spreads left, right, up and down. */
	public class T_BitmapCompare {
		private static function hex(v:uint):String { return v.toString(16); }

		private static function show(b:BitmapData):void {
			for (var y:int = 0; y < b.height; y++) {
				var s:String = "";
				for (var x:int = 0; x < b.width; x++)
					s += b.getPixel(x, y) == 0xFF0000 ? "#" : b.getPixel(x, y) == 0 ? "." : "o";
				trace(s);
			}
		}

		public static function run():void {
			var a:BitmapData = new BitmapData(50, 50, true, 0xFFFF8800);
			var b:BitmapData = new BitmapData(50, 50, true, 0xFFCC6600);
			var d:BitmapData = a.compare(b) as BitmapData;
			trace(hex(d.getPixel(0, 0)), d.width, d.height, d.transparent);
			a = new BitmapData(50, 50, true, 0xFFFFAA00);
			b = new BitmapData(50, 50, true, 0xCCFFAA00);
			d = a.compare(b) as BitmapData;
			trace(hex(d.getPixel32(0, 0)));
			a = new BitmapData(50, 50, false, 0xFFFF0000);
			b = new BitmapData(50, 50, false, 0xFFFF0000);
			trace(a.compare(a), a.compare(b));
			trace(new BitmapData(50, 50).compare(new BitmapData(60, 50)), new BitmapData(50, 50).compare(new BitmapData(60, 60)),
				new BitmapData(50, 50).compare(new BitmapData(50, 60)));

			// one pixel of another colour, one of another alpha; the first difference is below zero: 0x10 - 0x20 in 8 bits
			a = new BitmapData(3, 2, true, 0xFF102030);
			b = a.clone();
			b.setPixel32(1, 0, 0xFF202030);
			b.setPixel32(2, 1, 0x7F102030);
			var any:Object = a;
			d = any.compare(b);
			trace(hex(d.getPixel32(0, 0)), hex(d.getPixel32(1, 0)), hex(d.getPixel32(2, 1)));
			try {
				a.compare(null);
			} catch (e:TypeError) {
				trace(e.errorID);
			}

			// histogram: of all of it, of a part, of a part that reaches outside
			a = new BitmapData(4, 3, true, 0xFF102030);
			a.setPixel32(0, 0, 0x80FF2000);
			var h:Vector.<Vector.<Number>> = a.histogram();
			trace(h.length, h[0].length, h[0][0x10], h[0][0xFF], h[1][0x20], h[2][0x30], h[2][0], h[3][255], h[3][0x80]);
			h = a.histogram(new Rectangle(1, 0, 2, 2));
			trace(h[0][0x10], h[0][0xFF], h[3][255]);
			any = a;
			trace(any.histogram(new Rectangle(1, 1, 10, 10))[0][0x10]);

			// floodFill: not through a corner, round a wall, and nothing where the colour is there already
			a = new BitmapData(9, 6, false, 0);
			a.fillRect(new Rectangle(2, 0, 1, 5), 0x00FF00);
			a.fillRect(new Rectangle(5, 1, 1, 5), 0x00FF00);
			a.setPixel(7, 1, 0x00FF00);
			a.setPixel(8, 2, 0x00FF00);
			a.setPixel(6, 0, 0x00FF00);
			a.floodFill(0, 0, 0xFF0000);
			show(a);
			a.floodFill(0, 0, 0xFF0000);
			a.floodFill(-1, 0, 0xFF0000);
			a.floodFill(9, 0, 0xFF0000);
			any = a;
			any.floodFill(8, 5, 0xFF0000);
			show(a);
			// a chessboard: no pixel has a neighbour of its colour; then all of a large picture through a comb
			b = new BitmapData(64, 64, true, 0xFF000000);
			for (var i:int = 0; i < 64; i += 2)
				b.fillRect(new Rectangle(i, 1, 1, 63), 0xFF00FF00);
			b.floodFill(1, 63, 0x00123456);
			trace(hex(b.getPixel32(63, 63)), hex(b.getPixel32(0, 0)), hex(b.getPixel32(0, 1)), b.histogram()[3][0]);
		}
	}
}
