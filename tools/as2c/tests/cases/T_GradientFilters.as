package {
	import flash.display.BitmapData;
	import flash.display.Sprite;
	import flash.filters.BevelFilter;
	import flash.filters.BitmapFilter;
	import flash.filters.GradientBevelFilter;
	import flash.filters.GradientGlowFilter;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	/** 2026-12-25: the gradient filters and the bevels against the real Flash Player 32: the pixels x = 2..37 of the row through the
	 * middle of a red square of 20 in a picture of 40. An inner gradient glow had its colours the other way round, an outer or a
	 * full bevel its light on the wrong side, both a blur that was too wide, and none reached out of an object on the stage. */
	public class T_GradientFilters {
		private static const G2C:Array = [0x0000FF, 0x00FF00], G3C:Array = [0xFFFFFF, 0x808080, 0x000000];

		// the largest difference of a channel as it is seen (its colour times its alpha), and of the alpha
		private static function apart(a:uint, b:uint):int {
			var aa:int = a >>> 24, ba:int = b >>> 24, most:int = Math.abs(aa - ba);
			for (var s:int = 0; s < 24; s += 8)
				most = Math.max(most, Math.abs(((a >>> s) & 255) * aa / 255 - ((b >>> s) & 255) * ba / 255));
			return most;
		}

		public static function run():void {
			var of:Array = [
				["glow_inner_0", new GradientGlowFilter(0, 0, G2C, [0, 1], [0, 255], 8, 8, 1, 1, "inner", false),
					"0 0 0 0 0 0 0 0 ff70503f ff507837 ff30a827 ff10e00f ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff10e00f ff30a827 ff507837 ff70503f 0 0 0 0 0 0 0 0"],
				["gbevel_inner_0", new GradientBevelFilter(4, 0, G3C, [1, 0, 1], [0, 128, 255], 4, 4, 1, 1, "inner", false),
					"0 0 0 0 0 0 0 0 ff000000 ff000000 ff2c0d0d ff7c1d1d ffbc1d1d ffed0e0e ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 fff11111 ffe14141 ffe18181 fff1d1d1 ffffffff ffffffff 0 0 0 0 0 0 0 0"],
				["bevel_inner_0", new BevelFilter(4, 0, 0xFFFFFF, 1, 0, 1, 4, 4, 1, 1, "inner", false),
					"0 0 0 0 0 0 0 0 ffffffff ffffffff ffffe0e0 ffffa0a0 ffff6060 ffff2020 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffdf0000 ff9f0000 ff5f0000 ff1f0000 ff000000 ff000000 0 0 0 0 0 0 0 0"],
				["glow_inner_1", new GradientGlowFilter(0, 0, G2C, [0, 1], [0, 255], 8, 8, 1, 1, "inner", true),
					"0 0 0 0 0 0 0 0 8f008e70 af00af50 cf00cf30 ef00ef10 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ef00ef10 cf00cf30 af00af50 8f008e70 0 0 0 0 0 0 0 0"],
				["gbevel_inner_1", new GradientBevelFilter(4, 0, G3C, [1, 0, 1], [0, 128, 255], 4, 4, 1, 1, "inner", true),
					"0 0 0 0 0 0 0 0 ff000000 ff000000 e00f0f0f a02e2e2e 604d4d4d 20707070 0 0 0 0 0 0 0 0 1f8c8c8c 5faeaeae 9fcfcfcf dfeeeeee ffffffff ffffffff 0 0 0 0 0 0 0 0"],
				["bevel_inner_1", new BevelFilter(4, 0, 0xFFFFFF, 1, 0, 1, 4, 4, 1, 1, "inner", true),
					"0 0 0 0 0 0 0 0 ffffffff ffffffff e0ffffff a0ffffff 60ffffff 20ffffff 0 0 0 0 0 0 0 0 20000000 60000000 a0000000 e0000000 ff000000 ff000000 0 0 0 0 0 0 0 0"],
				["glow_outer_0", new GradientGlowFilter(0, 0, G2C, [0, 1], [0, 255], 8, 8, 1, 1, "outer", false),
					"0 0 0 0 f0000ff 2f002bd3 4f004db1 6f006e91 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 6f006e91 4f004db1 2f002bd3 f0000ff 0 0 0 0"],
				["gbevel_outer_0", new GradientBevelFilter(4, 0, G3C, [1, 0, 1], [0, 128, 255], 4, 4, 1, 1, "outer", false),
					"0 0 1e6e6e6e 5e4f4f4f 9e2f2f2f de0f0f0f ff000000 ff000000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffffffff ffffffff dfeeeeee 9fcfcfcf 5faeaeae 1f8c8c8c 0 0"],
				["bevel_outer_0", new BevelFilter(4, 0, 0xFFFFFF, 1, 0, 1, 4, 4, 1, 1, "outer", false),
					"0 0 1fffffff 5fffffff 9fffffff dffefefe ffffffff ffffffff ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ff000000 ff000000 df000000 9f000000 5f000000 1f000000 0 0"],
				["glow_outer_1", new GradientGlowFilter(0, 0, G2C, [0, 1], [0, 255], 8, 8, 1, 1, "outer", true),
					"0 0 0 0 f0000ff 2f002bd3 4f004db1 6f006e91 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 6f006e91 4f004db1 2f002bd3 f0000ff 0 0 0 0"],
				["gbevel_outer_1", new GradientBevelFilter(4, 0, G3C, [1, 0, 1], [0, 128, 255], 4, 4, 1, 1, "outer", true),
					"0 0 1e6e6e6e 5e4f4f4f 9e2f2f2f de0f0f0f ff000000 ff000000 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 ffffffff ffffffff dfeeeeee 9fcfcfcf 5faeaeae 1f8c8c8c 0 0"],
				["bevel_outer_1", new BevelFilter(4, 0, 0xFFFFFF, 1, 0, 1, 4, 4, 1, 1, "outer", true),
					"0 0 1fffffff 5fffffff 9fffffff dffefefe ffffffff ffffffff 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 ff000000 ff000000 df000000 9f000000 5f000000 1f000000 0 0"],
				["glow_full_0", new GradientGlowFilter(0, 0, G2C, [0, 1], [0, 255], 8, 8, 1, 1, "full", false),
					"0 0 0 0 f0000ff 2f002bd3 4f004db1 6f006e91 ff70503f ff507837 ff30a827 ff10e00f ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff10e00f ff30a827 ff507837 ff70503f 6f006e91 4f004db1 2f002bd3 f0000ff 0 0 0 0"],
				["gbevel_full_0", new GradientBevelFilter(4, 0, G3C, [1, 0, 1], [0, 128, 255], 4, 4, 1, 1, "full", false),
					"0 0 1e6e6e6e 5e4f4f4f 9e2f2f2f de0f0f0f ff000000 ff000000 ff000000 ff000000 ff2c0d0d ff7c1d1d ffbc1d1d ffed0e0e ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 fff11111 ffe14141 ffe18181 fff1d1d1 ffffffff ffffffff ffffffff ffffffff dfeeeeee 9fcfcfcf 5faeaeae 1f8c8c8c 0 0"],
				["bevel_full_0", new BevelFilter(4, 0, 0xFFFFFF, 1, 0, 1, 4, 4, 1, 1, "full", false),
					"0 0 1fffffff 5fffffff 9fffffff dffefefe ffffffff ffffffff ffffffff ffffffff ffffe0e0 ffffa0a0 ffff6060 ffff2020 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffdf0000 ff9f0000 ff5f0000 ff1f0000 ff000000 ff000000 ff000000 ff000000 df000000 9f000000 5f000000 1f000000 0 0"],
				["glow_full_1", new GradientGlowFilter(0, 0, G2C, [0, 1], [0, 255], 8, 8, 1, 1, "full", true),
					"0 0 0 0 f0000ff 2f002bd3 4f004db1 6f006e91 8f008e70 af00af50 cf00cf30 ef00ef10 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ff00ff00 ef00ef10 cf00cf30 af00af50 8f008e70 6f006e91 4f004db1 2f002bd3 f0000ff 0 0 0 0"],
				["gbevel_full_1", new GradientBevelFilter(4, 0, G3C, [1, 0, 1], [0, 128, 255], 4, 4, 1, 1, "full", true),
					"0 0 1e6e6e6e 5e4f4f4f 9e2f2f2f de0f0f0f ff000000 ff000000 ff000000 ff000000 e00f0f0f a02e2e2e 604d4d4d 20707070 0 0 0 0 0 0 0 0 1f8c8c8c 5faeaeae 9fcfcfcf dfeeeeee ffffffff ffffffff ffffffff ffffffff dfeeeeee 9fcfcfcf 5faeaeae 1f8c8c8c 0 0"],
				["bevel_full_1", new BevelFilter(4, 0, 0xFFFFFF, 1, 0, 1, 4, 4, 1, 1, "full", true),
					"0 0 1fffffff 5fffffff 9fffffff dffefefe ffffffff ffffffff ffffffff ffffffff e0ffffff a0ffffff 60ffffff 20ffffff 0 0 0 0 0 0 0 0 20000000 60000000 a0000000 e0000000 ff000000 ff000000 ff000000 ff000000 df000000 9f000000 5f000000 1f000000 0 0"],
				["glow_shift", new GradientGlowFilter(3, 0, G2C, [0, 1], [0, 255], 6, 6, 2, 2, "outer", false),
					"0 0 0 0 0 20000ff 100010ef 2c0029d6 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ffff0000 ff00ff00 ff00ff00 ff00ff00 d600d529 90008f6e 580057a8 2c0029d6 100010ef"],
				["gbevel_strong", new GradientBevelFilter(4, 0, G3C, [1, 0, 1], [0, 128, 255], 8, 8, 3, 1, "full", false),
					"2c686868 8c383838 ec090909 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff150606 ff8e1f1f ffe21313 ffff0000 ffff0000 ffff0000 ffff0000 ffec1c1c ffdf6f6f fff7e7e7 ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff edf5f5f5 8dc5c5c5 2d939393"],
				["gbevel_near", new GradientBevelFilter(1, 0, G3C, [1, 0, 1], [0, 128, 255], 8, 8, 1, 2, "full", true),
					"47f7f7f c7f7f7f 14737373 1c6d6d6d 246a6a6a 2c686868 34626262 3a616161 3a616161 34626262 2c686868 246a6a6a 1c6d6d6d 14737373 c7f7f7f 47f7f7f 0 0 0 1ffffff 5999999 b8b8b8b 13868686 1b8e8e8e 23929292 2b949494 339b9b9b 399d9d9d 399d9d9d 339b9b9b 2b949494 23929292 1b8e8e8e 13868686 b8b8b8b 3aaaaaa"],
				["bevel_strong", new BevelFilter(4, 0, 0xFFFFFF, 1, 0, 1, 8, 8, 3, 1, "full", false),
					"2dffffff 8dfefefe edffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff ffffffff fffff0f0 ffff9090 ffff3030 ffff0000 ffff0000 ffff0000 ffff0000 ffcf0000 ff6f0000 ff0f0000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ff000000 ed000000 8d000000 2d000000"]];
			for each (var one:Array in of) {
				var bd:BitmapData = new BitmapData(40, 40, true, 0);
				bd.fillRect(new Rectangle(10, 10, 20, 20), 0xFFFF0000);
				bd.applyFilter(bd, bd.rect, new Point(), one[1] as BitmapFilter);
				var want:Array = String(one[2]).split(" "), most:int = 0, at:int = 0;
				for (var x:int = 2; x < 38; x++) {
					var d:int = apart(bd.getPixel32(x, 20), parseInt(want[x - 2], 16));
					if (d > most) {
						most = d;
						at = x;
					}
				}
				trace(one[0], most <= 3 ? "as Flash" : "off by " + most + " at " + at + ": " + bd.getPixel32(at, 20).toString(16) + " " + want[at - 2]);
			}
			// on the stage they reach out of the object
			for each (var f:BitmapFilter in [of[2][1], new GradientGlowFilter(0, 0, G2C, [0, 1], [0, 255], 8, 8, 1, 1, "outer"),
					new GradientBevelFilter(4, 0, G3C, [1, 0, 1], [0, 128, 255], 4, 4, 1, 1, "outer")]) {
				var parent:Sprite = new Sprite(), s:Sprite = new Sprite();
				s.graphics.beginFill(0xFF0000);
				s.graphics.drawRect(10, 10, 20, 20);
				s.filters = [f];
				parent.addChild(s);
				var to:BitmapData = new BitmapData(40, 40, true, 0);
				to.draw(parent);
				trace(to.getPixel32(9, 20) >>> 24 > 80, to.getPixel32(20, 20).toString(16));
			}
		}
	}
}
