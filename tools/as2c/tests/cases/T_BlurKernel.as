package {
	import flash.display.BitmapData;
	import flash.filters.BitmapFilter;
	import flash.filters.BlurFilter;
	import flash.filters.DropShadowFilter;
	import flash.filters.GlowFilter;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// The window of a blur: blurX 4 weighs its two end taps by half (31 63 63 63 31), it was five equal ones (51 51 51 51 51), so
	// every even blur, glow and shadow was wider and dimmer than Flash's (2026-12-24). From swf2es's
	// tests/player/scripts/ApplyFilter.as (bebcb2eb0, Apache-2.0), with the output its reference recorded in Adobe AIR.
	public class T_BlurKernel {
		private static function row(label:String, filter:BitmapFilter):void {
			var src:BitmapData = new BitmapData(40, 40, true, 0);
			src.fillRect(new Rectangle(15, 15, 10, 10), 0xff00ff00);
			src.applyFilter(src, src.rect, new Point(0, 0), filter); // (in place, there into another bitmap)
			var out:Array = [];
			for (var x:int = 8; x <= 31; x++) {
				out.push(src.getPixel32(x, 20).toString(16));
			}
			trace(label, out.join(" "));
		}

		public static function run():void {
			var cases:Array = [[1, 1], [2, 1], [3, 1], [4, 1], [5, 1], [8, 1], [4, 2], [4, 3], [6, 3], [2.5, 1], [10, 1], [16, 2]];
			for each (var c:Array in cases) {
				var src:BitmapData = new BitmapData(80, 3, true, 0);
				src.setPixel32(40, 1, 0xffffffff);
				var dst:BitmapData = new BitmapData(80, 3, true, 0);
				dst.applyFilter(src, src.rect, new Point(0, 0), new BlurFilter(c[0], 0, c[1]));
				var line:Array = [];
				for (var x:int = 20; x <= 60; x++) {
					var a:uint = dst.getPixel32(x, 1) >>> 24;
					if (a) {
						line.push((x - 40) + ":" + a);
					}
				}
				trace("blurX", c[0], "q", c[1], line.join(" "));
			}
			var wide:BitmapData = new BitmapData(80, 3, true, 0);
			wide.fillRect(new Rectangle(30, 1, 20, 1), 0xffffffff);
			var out:BitmapData = new BitmapData(80, 3, true, 0);
			out.applyFilter(wide, wide.rect, new Point(0, 0), new BlurFilter(4, 0, 1));
			var r:Array = [];
			for (var i:int = 24; i <= 56; i++) {
				r.push(out.getPixel32(i, 1) >>> 24);
			}
			trace("wide 4 q1", r.join(" "));
			row("glow", new GlowFilter(0xff0000, 1, 4, 4, 2, 1));
			row("glow a.5 s1", new GlowFilter(0xff0000, 0.5, 4, 4, 1, 1));
			row("glow s8", new GlowFilter(0xff0000, 1, 6, 6, 8, 1));
			row("glow inner", new GlowFilter(0xff0000, 1, 4, 4, 2, 1, true));
			row("glow knockout", new GlowFilter(0xff0000, 1, 4, 4, 2, 1, false, true));
			row("glow inner knockout", new GlowFilter(0xff0000, 1, 4, 4, 2, 1, true, true));
			row("shadow hide", new DropShadowFilter(4, 0, 0, 1, 2, 2, 1, 1, false, false, true));
			row("shadow inner", new DropShadowFilter(4, 0, 0, 1, 2, 2, 1, 1, true));
		}
	}
}
