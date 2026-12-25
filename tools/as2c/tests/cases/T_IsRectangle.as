package
{
	import flash.display.Sprite;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// 2026-12-25, Doodle God: `if (!(by is Rectangle)) by = by.getBounds(by)` took every object for a Rectangle, so the toolbar's place was
	// made of Main.bottom, which there is not: NaN, and the game had no buttons for its hints, its help and its menu
	public class T_IsRectangle
	{
		private static function place(by:*):Number
		{
			if (!(by is Rectangle))
				by = by.getBounds(by);
			return by.bottom;
		}

		public static function run():void
		{
			var box:Sprite = new Sprite();
			box.graphics.beginFill(0xFF0000);
			box.graphics.drawRect(5, 6, 30, 40);
			box.graphics.endFill();
			trace(place(box), place(new Rectangle(1, 2, 3, 4)));
			var all:Array = [box, new Rectangle(1, 2, 3, 4), new Point(5, 6), new Matrix(), new ColorTransform(), {x: 1}, [1], "text", 7, true, null, undefined, T_IsRectangle,
				new PointWithAngle(1, 2, 3)];
			for (var i:int = 0; i < all.length; i++) {
				var v:* = all[i];
				trace(i, v is Rectangle, v is Point, (v as Rectangle) != null, (v as Point) != null);
			}
			trace(all[3] is Matrix, all[4] is ColorTransform, all[0] is Matrix, all[0] is ColorTransform, all[1] is Matrix, all[2] is ColorTransform, all[5] is Matrix);
			trace((all[3] as Matrix).a, (all[4] as ColorTransform).redMultiplier, all[0] as Matrix, all[0] as ColorTransform);
			// of a declared type
			var o:Object = box, r:Rectangle = new Rectangle(1, 2, 3, 4), none:Rectangle = null;
			trace(o is Rectangle, r is Rectangle, none is Rectangle, (r as Rectangle).width, (all[13] as Point).y);
		}
	}
}
