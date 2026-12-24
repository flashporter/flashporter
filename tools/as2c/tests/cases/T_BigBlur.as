package
{
	import flash.display.*;
	import flash.filters.*;
	import flash.geom.*;

	// 2026-12-24: an object larger than the filters' limit (about 400 x 400) was drawn without its blur. The title of Brackenwood's
	// "the YuYu" is a dark shape that fills the 720x480 stage under a blur of 88: Flash (pictures of the real player) shows a soft
	// cloud, we had sharp edges. The numbers here are those of a box blur: half the colour at the edge, all of it one reach inside
	public class T_BigBlur
	{
		private static function at(b:BitmapData, x:int, y:int, want:int, by:int):String
		{
			var a:int = b.getPixel(x, y) & 255;
			return Math.abs(a - want) <= by ? "ok" : String(a) + " not " + want;
		}

		public static function run():void
		{
			for (var turn:int = 0; turn < 3; turn++) {
				var s:Sprite = new Sprite();
				var holder:Sprite = new Sprite();
				holder.addChild(s);
				s.graphics.beginFill(0x0000FF);
				s.graphics.drawRect(100, 80, 520, 320);
				s.graphics.endFill();
				s.filters = turn == 0 ? [new BlurFilter(80, 80, 1)] : turn == 1 ? [new BlurFilter(40, 40, 3)] : [new BlurFilter(80, 0, 1)];
				var pic:BitmapData = new BitmapData(720, 480, false, 0);
				for (var again:int = 0; again < 3; again++) { // (the same again: out of the kept picture)
					pic.fillRect(pic.rect, 0);
					pic.draw(holder);
				}
				trace(turn, at(pic, 360, 240, 255, 1), at(pic, 100, 240, 128, 8), at(pic, 620, 240, 128, 8), at(pic, 360, 80, turn == 2 ? 255 : 128, turn == 2 ? 130 : 8),
					at(pic, 20, 240, 0, 1), at(pic, 165, 240, 255, 4), at(pic, 80, 240, turn == 1 ? 38 : 64, 10));
				// moved half out of the picture: its edge there is not the picture's
				holder.getChildAt(0).x = -300;
				pic.fillRect(pic.rect, 0);
				pic.draw(holder);
				trace(at(pic, 0, 240, 255, 2), at(pic, 320, 240, 128, 8));
			}
			// a small blur stays as it was: the object is drawn sharp, not coarse
			var t:Sprite = new Sprite();
			var over:Sprite = new Sprite();
			over.addChild(t);
			t.graphics.beginFill(0x0000FF);
			t.graphics.drawRect(100, 80, 520, 320);
			t.filters = [new BlurFilter(2, 2, 1)];
			var small:BitmapData = new BitmapData(720, 480, false, 0);
			small.draw(over);
			trace(at(small, 104, 240, 255, 0), at(small, 95, 240, 0, 0));
			// a colour matrix, alone and after a blur (The Last of the Dashkin: scenes that fill the stage were bright, 2026-12-24): blue
			// becomes a quarter of it plus 20; a line of one pixel stays one where nothing blurs it
			var dark:ColorMatrixFilter = new ColorMatrixFilter([1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0.25, 0, 20, 0, 0, 0, 1, 0]);
			t.graphics.beginFill(0);
			t.graphics.drawRect(300, 80, 1, 320);
			t.graphics.endFill();
			for (var both:int = 0; both < 2; both++) {
				t.filters = both == 1 ? [new BlurFilter(80, 80, 1), dark] : [dark];
				for (again = 0; again < 3; again++) {
					small.fillRect(small.rect, 0);
					small.draw(over);
				}
				trace(at(small, 200, 240, 84, 2), at(small, 300, 240, both == 1 ? 84 : 20, 2), at(small, 301, 240, 84, 2), at(small, 20, 240, 0, 1),
					at(small, 101, 240, both == 1 ? 42 : 84, 6));
			}
		}
	}
}
