package {
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.geom.Matrix;
	import flash.geom.Rectangle;

	/** 2026-12-24: BitmapData.draw(object) drew all of the object, also what the object's own scrollRect cuts away, and not moved by
	 * it (a child's scrollRect was honoured). And a mask given to a second object went on masking the first. The first two pictures
	 * and the masks are OpenFL's test_scrollRect and test_mask (tests/displayobject/src/DisplayObjectTest.hx, MIT), which OpenFL
	 * runs in Adobe AIR as well. */
	public class T_DrawScrollRect {
		private static function row(b:BitmapData, y:int, n:int):String {
			var s:Array = [];
			for (var x:int = 0; x < n; x++)
				s.push(b.getPixel(x, y).toString(16));
			return s.join(" ");
		}

		private static function four():Sprite {
			var s:Sprite = new Sprite();
			var colors:Array = [0xff0000, 0x0000ff, 0x00ff00, 0xff00ff];
			for (var i:int = 0; i < 4; i++) {
				s.graphics.beginFill(colors[i]);
				s.graphics.drawRect((i & 1) * 2, (i >> 1) * 2, 2, 2);
				s.graphics.endFill();
			}
			return s;
		}

		private static function show(what:String, b:BitmapData, w:int, h:int):void {
			trace(what);
			for (var y:int = 0; y < h; y++)
				trace("  " + row(b, y, w));
		}

		public static function run():void {
			var s:Sprite = four();
			s.scrollRect = new Rectangle(0, 0, 3, 2);
			var b:BitmapData = new BitmapData(4, 4);
			b.draw(s);
			show("top left 3 x 2", b, 4, 4);
			s.scrollRect = new Rectangle(2, 2, 3, 2);
			b = new BitmapData(4, 4);
			b.draw(s);
			show("from (2, 2)", b, 4, 4);

			b = new BitmapData(8, 6);
			b.draw(s, new Matrix(2, 0, 0, 2, 3, 1));
			show("twice as large at (3, 1)", b, 8, 6);
			b = new BitmapData(4, 4);
			b.draw(s, null, null, null, new Rectangle(1, 0, 3, 4));
			show("with a clipRect", b, 4, 3);
			b = new BitmapData(4, 4, false, 0x808080);
			b.draw(s, null, null, "multiply");
			show("multiplied", b, 4, 3);

			// in a parent it is the same picture
			var p:Sprite = new Sprite();
			p.addChild(s);
			b = new BitmapData(4, 4);
			b.draw(p);
			show("as a child", b, 4, 3);
			s.scrollRect = null;
			b = new BitmapData(4, 4);
			b.draw(s);
			show("no scrollRect", b, 4, 4);

			var one:Sprite = new Sprite(), two:Sprite = new Sprite(), m:Shape = new Shape();
			one.mask = m;
			trace(one.mask == m, two.mask);
			two.mask = m;
			trace(one.mask, two.mask == m);
			two.mask = m;
			trace(one.mask, two.mask == m);
			one.mask = null; // it has none: the other's stays
			trace(two.mask == m);
			two.mask = null;
			one.mask = m;
			trace(one.mask == m, two.mask);
		}
	}
}
