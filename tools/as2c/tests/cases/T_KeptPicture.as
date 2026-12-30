// 2026-12-28, found by reading: an object with a filter or a mask keeps its picture while nothing in it changes (DisplayObject.sigOf).
// The number for "nothing changed" held how often a picture, a drawing or a text had been changed, not which one it was: another one
// of the same size, changed as often, was taken for the one before, and the old picture stayed.
package
{
	import flash.display.*;
	import flash.filters.GlowFilter;
	import flash.text.TextField;

	public class T_KeptPicture
	{
		private static function picture(color:uint):BitmapData
		{
			var b:BitmapData = new BitmapData(20, 20, true, 0);
			b.fillRect(b.rect, color);
			return b;
		}

		private static function shape(color:uint, s:Object):DisplayObject
		{
			s.graphics.beginFill(color);
			s.graphics.drawRect(0, 0, 20, 20);
			s.graphics.endFill();
			return s as DisplayObject;
		}

		private static function text(color:uint):TextField
		{
			var t:TextField = new TextField();
			t.width = t.height = 20;
			t.background = true;
			t.backgroundColor = color;
			return t;
		}

		// what is in the middle of the object, drawn often enough for its picture to be kept
		private static function shown(s:Sprite):String
		{
			var t:BitmapData;
			for (var i:int = 0; i < 12; i++) {
				t = new BitmapData(40, 40, true, 0);
				t.draw(s);
			}
			return t.getPixel32(10, 10).toString(16);
		}

		private static function holder(filtered:Boolean, child:DisplayObject):Sprite
		{
			var top:Sprite = new Sprite(), inner:Sprite = new Sprite();
			top.addChild(inner);
			inner.addChild(child);
			if (filtered) {
				inner.filters = [new GlowFilter(0x00FF00, 1, 2, 2, 1, 1)];
			} else {
				var cut:Shape = new Shape();
				cut.graphics.beginFill(0);
				cut.graphics.drawCircle(10, 10, 9);
				cut.graphics.endFill();
				top.addChild(cut);
				inner.mask = cut;
			}
			return top;
		}

		private static function replaced(name:String, filtered:Boolean, a:DisplayObject, b:DisplayObject):void
		{
			var top:Sprite = holder(filtered, a), inner:Sprite = top.getChildAt(0) as Sprite;
			var before:String = shown(top);
			inner.removeChild(a);
			inner.addChild(b);
			trace(name, filtered ? "filter" : "mask", before, shown(top));
		}

		public static function run():void
		{
			for (var k:int = 0; k < 2; k++) {
				var filtered:Boolean = k == 0;
				var red:BitmapData = picture(0xFFFF0000), blue:BitmapData = picture(0xFF0000FF);
				var b:Bitmap = new Bitmap(red);
				var top:Sprite = holder(filtered, b);
				var one:String = shown(top);
				b.bitmapData = blue;
				var two:String = shown(top);
				b.bitmapData = red;
				trace("bitmap", filtered ? "filter" : "mask", one, two, shown(top));
				replaced("shape", filtered, shape(0xFF0000, new Shape()), shape(0x0000FF, new Shape()));
				replaced("sprite", filtered, shape(0xFF0000, new Sprite()), shape(0x0000FF, new Sprite()));
				replaced("text", filtered, text(0xFF0000), text(0x0000FF));
			}
		}
	}
}
