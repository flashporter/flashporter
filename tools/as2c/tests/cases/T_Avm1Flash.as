// 2026-12-23: Flash 8's classes for ActionScript 2 movies (flash/display/Avm1Flash.as): there were none, and 26 of 62 Hall of Fame games of
// that time ask for something of them (tools/gamescan). The player's side: the check @avm1_extra.
package {
	import flash.display.Avm1Flash;
	import flash.display.BitmapData;
	import flash.display.Sprite;
	import flash.text.TextField;
	import flash.text.TextFormat;

	public class T_Avm1Flash {
		public static function run():void {
			var b:BitmapData = Avm1Flash.make("BitmapData", [4, 3, false, 0x102030]) as BitmapData;
			trace(b.width, b.height, b.transparent, b.getPixel(1, 1).toString(16));
			trace(Avm1Flash.make("BitmapData", [0, 3]), Avm1Flash.make("BitmapData", []), Avm1Flash.make("Nothing", [1]));
			var d:Sprite = new Sprite();
			Avm1Flash.setOf(d, "matrix", [2, 0, 0, 3, 40, 50]);
			Avm1Flash.setOf(d, "colorTransform", [1, 0.5, 1, 1, 7, 0, 0, 0]);
			trace(d.x, d.scaleY, Avm1Flash.getOf(d, "matrix"), Avm1Flash.getOf(d, "colorTransform"), Avm1Flash.getOf(d, "scrollRect"));
			Avm1Flash.setOf(d, "scrollRect", [1, 2, 30, 40]);
			trace(Avm1Flash.getOf(d, "scrollRect"));
			trace(Avm1Flash.bitmapCall(b, "getPixel32", [1, 1]), Avm1Flash.bitmapCall(b, "loadBitmap", ["x"]));
			Avm1Flash.bitmapCall(b, "fillRect", [[0, 0, 2, 2], 0xFFABCDEF]);
			trace(b.getPixel(1, 1).toString(16), b.getPixel(2, 2).toString(16), Avm1Flash.bitmapGet(b, "rectangle"));
			var s:Sprite = new Sprite();
			Avm1Flash.attach(s, b, null, true);
			trace(s.numChildren, s.width, s.height);
			Avm1Flash.gradient(s.graphics, false, "linear", [0xFF0000, 0x0000FF], [100, 50], [0, 255], [0, 0, 20, 10, 0], null);
			s.graphics.drawRect(0, 0, 20, 10);
			s.graphics.endFill();
			trace(s.width, s.height);
			var t:TextField = new TextField();
			t.text = "abcd";
			Avm1Flash.format(t, [1, 3, Avm1Flash.make("TextFormat", [null, 20, 0xFF0000])]);
			Avm1Flash.format(t, [3, new TextFormat(null, 9)]);
			trace(t.getTextFormat(1, 2).size, t.getTextFormat(2, 3).color.toString(16), t.getTextFormat(3, 4).size, t.getTextFormat(0, 1).size);
			Avm1Flash.newFormat(t, new TextFormat(null, 30));
			t.text = "x";
			trace(t.getTextFormat().size);
		}
	}
}
