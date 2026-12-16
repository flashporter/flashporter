// 2026-12-16: DisplayObject worked out its own 2x2 matrix in four places and a matrix inverse in three
// (audit DR1); now localNow and invertInto hold them. The same numbers on every path that read them:
// localMatrix, width / height, getBounds into a rotated space, globalToLocal and invertMatrix, for a
// scaled, a rotated and a skewed object, and a matrix with no inverse. The expected lines are the output
// before the change.
package
{
	import flash.display.DisplayObject;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class T_MatrixPaths
	{
		private static function r(n:Number):Number
		{
			return Math.round(n * 1000) / 1000;
		}

		private static function show(o:DisplayObject, space:DisplayObject):void
		{
			var m:Array = o.localMatrix();
			var b:Rectangle = o.getBounds(space);
			var p:Point = o.globalToLocal(new Point(50, 40));
			trace(r(m[0]), r(m[1]), r(m[2]), r(m[3]), r(m[4]), r(m[5]), "|", r(o.width), r(o.height), "|",
				r(b.x), r(b.y), r(b.width), r(b.height), "|", r(p.x), r(p.y));
		}

		public static function run():void
		{
			var root:Sprite = new Sprite();
			var turned:Sprite = new Sprite();
			turned.rotation = 30;
			turned.x = 7;
			root.addChild(turned);
			var shapes:Array = [];
			for (var i:int = 0; i < 3; i++) {
				var s:Shape = new Shape();
				s.graphics.beginFill(0xFF0000);
				s.graphics.drawRect(-5, -3, 20, 10);
				s.graphics.endFill();
				s.x = 10 + i;
				s.y = 4;
				root.addChild(s);
				shapes.push(s);
			}
			shapes[0].scaleX = 2;
			shapes[0].scaleY = -0.5;
			shapes[1].rotation = 45;
			shapes[1].scaleX = 1.5;
			shapes[2].transform.matrix = new Matrix(1, 0.3, 0.6, 1, 12, 4);
			for each (var o:Shape in shapes)
				show(o, turned);
			var inv:Array = DisplayObject.invertMatrix([2, 0, 0, 2, 4, 6]);
			var none:Array = DisplayObject.invertMatrix([1, 2, 2, 4, 4, 6]);
			trace(inv.join(","), none.join(","));
			trace(r(root.width), r(root.height));
		}
	}
}
