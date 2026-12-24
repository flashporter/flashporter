// hitTestPoint(x, y, true) at an edge: Flash asks for a whole Stage pixel, and a point on an edge is in at the right and top ones,
// out at the left and bottom ones; without the shape both edges of the box are in. Every expected value was read from Adobe's
// Flash Player 32 (2026-12-24): a square with a hole, a Bitmap, a scaled drawing, a line.
package
{
	import flash.display.Bitmap;
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.display.Sprite;

	public class T_HitHoleEdge
	{
		public static function run():void
		{
			var hole:Sprite = new Sprite();
			hole.graphics.beginFill(255);
			hole.graphics.drawRect(0, 0, 100, 100);
			hole.graphics.drawRect(20, 20, 60, 60);
			hole.graphics.endFill();
			trace("hole", hole.hitTestPoint(20, 50, true), hole.hitTestPoint(80, 50, true), hole.hitTestPoint(50, 20, true),
				hole.hitTestPoint(50, 80, true),
				hole.hitTestPoint(0, 50, true), hole.hitTestPoint(100, 50, true), hole.hitTestPoint(50, 0, true),
				hole.hitTestPoint(50, 100, true));

			var bitmap:Bitmap = new Bitmap(new BitmapData(100, 100, true, 0xFFFF0000));
			ask("bitmap", bitmap, true);

			var small:Sprite = new Sprite();
			small.graphics.beginFill(255);
			small.graphics.drawRect(0, 0, 10, 10);
			small.scaleX = small.scaleY = 10;
			ask("scaled", small, true);
			ask("box", small, false);

			var line:Sprite = new Sprite();
			line.graphics.lineStyle(10, 0);
			line.graphics.moveTo(0, 50);
			line.graphics.lineTo(100, 50);
			trace("line", line.hitTestPoint(50, 44, true), line.hitTestPoint(50, 45, true), line.hitTestPoint(50, 50, true),
				line.hitTestPoint(50, 54, true), line.hitTestPoint(50, 55, true));
		}

		private static function ask(name:String, o:DisplayObject, shape:Boolean):void
		{
			var at:Array = [-0.6, -0.4, 0, 0.4, 0.6, 1, 99.4, 99.6, 100, 100.4, 100.6];
			var x:String = "", y:String = "";
			for (var i:int = 0; i < at.length; i++) {
				x += o.hitTestPoint(at[i], 50, shape) ? "1" : "0";
				y += o.hitTestPoint(50, at[i], shape) ? "1" : "0";
			}
			trace(name, x, y);
		}
	}
}
