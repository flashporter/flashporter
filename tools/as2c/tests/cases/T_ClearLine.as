// 2026-12-24: a translucent line wider than a pixel was put down as a square at every step along it, one over the other: at 8
// pixels wide an alpha of 0.25 came out as 0.9, and an 8 x 300 line was 19200 blends. Flash paints a line's outline once, also
// where the line crosses itself or turns.
package {
	import flash.display.BitmapData;
	import flash.display.Shape;

	public class T_ClearLine {
		private static function colours(b:BitmapData):String {
			var seen:Object = {}, list:Array = [];
			for (var y:int = 0; y < b.height; y++)
				for (var x:int = 0; x < b.width; x++) {
					var c:String = b.getPixel32(x, y).toString(16);
					if (!seen[c]) {
						seen[c] = 1;
						list.push(c);
					}
				}
			list.sort();
			return list.join(" ");
		}

		public static function run():void {
			var s:Shape = new Shape();
			s.graphics.lineStyle(8, 0xFFFFFF, 0.2);
			s.graphics.moveTo(10, 10);
			s.graphics.lineTo(50, 10);
			s.graphics.lineTo(10, 40);
			s.graphics.lineTo(50, 40);
			s.graphics.lineTo(20, 5);
			var b:BitmapData = new BitmapData(64, 50, false, 0);
			b.draw(s);
			trace(colours(b));
			trace(b.getPixel(30, 10).toString(16), b.getPixel(30, 13).toString(16), b.getPixel(30, 3).toString(16));
			var clear:BitmapData = new BitmapData(64, 50, true, 0);
			clear.draw(s);
			trace(colours(clear));
			// curves, whose steps are shorter than the line is wide
			s.graphics.clear();
			s.graphics.lineStyle(10, 0x00FF00, 0.4);
			s.graphics.moveTo(12, 25);
			s.graphics.curveTo(32, -10, 52, 25);
			s.graphics.curveTo(32, 60, 12, 25);
			b.fillRect(b.rect, 0);
			b.draw(s);
			trace(colours(b));
		}
	}
}
