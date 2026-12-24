package {
	import flash.display.BitmapData;
	import flash.filters.BevelFilter;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// The side the light comes from: angle 0 puts the highlight on the left edge and the shadow on the right one, it was the other
	// way round (2026-12-24). The cases without a blur of swf2es's tests/player/scripts/Bevel.as (bebcb2eb0, Apache-2.0), with
	// the output its reference recorded in Adobe AIR.
	public class T_BevelLight {
		private static function hex(p:uint):String {
			return p == 0 ? "0" : p.toString(16);
		}

		private static function line(label:String, f:BevelFilter):void {
			var src:BitmapData = new BitmapData(30, 30, true, 0);
			src.fillRect(new Rectangle(10, 10, 10, 10), 0xff00aa00);
			var dst:BitmapData = new BitmapData(30, 30, true, 0);
			dst.applyFilter(src, src.rect, new Point(0, 0), f);
			var row:Array = [], col:Array = [];
			for (var x:int = 9; x <= 20; x++) {
				row.push(hex(dst.getPixel32(x, 14)));
				col.push(hex(dst.getPixel32(16, x)));
			}
			trace(label);
			trace(" row", row.join(" "));
			trace(" col", col.join(" "));
		}

		public static function run():void {
			line("sharp d1 a0", new BevelFilter(1, 0, 0xffffff, 1, 0, 1, 0, 0, 1, 1));
			line("sharp d2 a90", new BevelFilter(2, 90, 0xff0000, 1, 0x0000ff, 1, 0, 0, 1, 1));
			line("sharp d1 a180", new BevelFilter(1, 180, 0xffffff, 1, 0, 1, 0, 0, 1, 1));
			line("sharp d0", new BevelFilter(0, 0, 0xffffff, 1, 0, 1, 0, 0, 1, 1));
			line("sharp d-2", new BevelFilter(-2, 90, 0xffffff, 1, 0, 1, 0, 0, 1, 1));
		}
	}
}
