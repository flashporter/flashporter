package {
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.geom.Rectangle;

	/** 2026-12-24: scale9Grid was kept and never used: a panel drawn by code got its corners and frame stretched with it. The first
	 * picture is OpenFL's own test (tests/displayobject/src/DisplayObjectTest.hx, test_scale9Grid, MIT, docs/OPENFL_LICENSE.txt),
	 * which its CI also runs on Adobe AIR: nine squares of 2 x 2 at 12 x 12. */
	public class T_Scale9Grid {
		private static const COLOURS:Array = [0xFF0000, 0x00FF00, 0x0000FF, 0xFF00FF, 0xFFFF00, 0x00FFFF, 0x000000, 0xFFFFFF, 0x888888];

		private static function nine(s:Object):void {
			for (var i:int = 0; i < 9; i++) {
				s.graphics.beginFill(COLOURS[i]);
				s.graphics.drawRect(i % 3 * 2, int(i / 3) * 2, 2, 2);
				s.graphics.endFill();
			}
		}

		// a picture as letters: a..i are the nine squares
		private static function show(b:BitmapData):void {
			for (var y:int = 0; y < b.height; y++) {
				var row:String = "";
				for (var x:int = 0; x < b.width; x++) {
					var k:int = b.getPixel32(x, y) == 0 ? -1 : COLOURS.indexOf(b.getPixel(x, y));
					row += k < 0 ? "." : String.fromCharCode(97 + k);
				}
				trace(row);
			}
		}

		private static function picture(o:Sprite, w:int, h:int):BitmapData {
			var b:BitmapData = new BitmapData(w, h, true, 0);
			b.draw(o);
			return b;
		}

		public static function run():void {
			var box:Sprite = new Sprite(), s:Sprite = new Sprite();
			nine(s);
			s.scale9Grid = new Rectangle(2, 2, 2, 2);
			box.addChild(s);
			s.width = 12;
			s.height = 12;
			show(picture(box, 12, 12));
			trace(s.width, s.height, s.scaleX, s.hitTestPoint(11, 11, true), s.hitTestPoint(12.6, 11, true)); // (12.5 is pixel 12, whose right edge is in)

			// one way only, another grid, no grid
			s.height = 6;
			show(picture(box, 12, 6));
			s.scale9Grid = new Rectangle(1, 2, 4, 2);
			show(picture(box, 12, 6));
			s.scale9Grid = null;
			show(picture(box, 12, 6));

			// no room for the corners: they shrink, the middle goes
			var shape:Shape = new Shape();
			nine(shape);
			box = new Sprite();
			box.addChild(shape);
			shape.scale9Grid = new Rectangle(2, 2, 2, 2);
			shape.scaleX = 1 / 3;
			shape.scaleY = 2;
			show(picture(box, 3, 12));

			// the drawing changed after it was shown; turned: as without a grid; its parent's scale counts for the corners
			shape.scaleX = 2;
			shape.scaleY = 1;
			picture(box, 12, 6);
			shape.graphics.clear();
			shape.graphics.beginFill(0x00FF00);
			shape.graphics.drawRect(0, 0, 6, 6);
			shape.graphics.beginFill(0xFF0000);
			shape.graphics.drawRect(0, 0, 1, 1);
			show(picture(box, 12, 3));
			shape.rotation = 180;
			shape.x = 12;
			shape.y = 6;
			show(picture(box, 12, 6));
			shape.rotation = 0;
			shape.x = shape.y = 0;
			box.scaleX = box.scaleY = 2;
			var outer:Sprite = new Sprite();
			outer.addChild(box);
			show(picture(outer, 24, 3));
		}
	}
}
