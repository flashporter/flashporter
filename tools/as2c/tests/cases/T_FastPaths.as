// 2026-12-17 (Naya's Quest's speed): an Array's item at an untyped index is read at once when the index is a whole
// number in the Array (as3rt.h List_index_in), a getter read by name is kept at its place in the program
// (As3DynSite.get), and an upright or level line is one rectangle (Graphics.strokeRuns). What must not change.
package {
	import flash.display.BitmapData;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class T_FastPaths {
		private static var map:Array = [10, 20, 30, 40];
		private static var rows:Array = [0, 2, 0.5, -1, 9, "1", "x", NaN, null];

		private static function widthOf(o:*):* {
			return o.width;
		}

		private static function bar(target:BitmapData, thickness:Number, x0:int, y0:int, x1:int, y1:int):void {
			var s:Shape = new Shape();
			s.graphics.lineStyle(thickness, 0xFF0000);
			s.graphics.lineTo(x1 - x0, y1 - y0);
			target.draw(s, new Matrix(1, 0, 0, 1, x0, y0));
		}

		public static function run():void {
			for (var i:int = 0; i < rows.length; i++)
				trace(i, map[rows[i]], map[1 + rows[i]]);
			map[rows[6]] = "named";
			trace(map.length, map[rows[6]], map.x);

			var calls:Array = [function():int { return this.length; }, 5, 6];
			trace(calls[rows[0]]());

			// one place, several classes: a getter (BitmapData, Sprite), a plain value (Object), a Rectangle's field
			var sprite:Sprite = new Sprite();
			sprite.graphics.beginFill(0);
			sprite.graphics.drawRect(0, 0, 7, 3);
			sprite.graphics.endFill();
			var things:Array = [new BitmapData(4, 5, true, 0), new BitmapData(6, 5, true, 0), sprite, {width: "w"}, new Rectangle(0, 0, 8, 2), new BitmapData(9, 1, true, 0), {}];
			for (var round:int = 0; round < 2; round++)
				for (i = 0; i < things.length; i++)
					trace(widthOf(things[i]));
			sprite.width = 14; // asked again each time, not remembered
			trace(widthOf(sprite));

			// the points of two calls are their own
			var from:BitmapData = new BitmapData(2, 2, true, 0xFF00FF00), to:BitmapData = new BitmapData(8, 3, true, 0);
			to.copyPixels(from, new Rectangle(0, 0, 1, 1), new Point(1, 1));
			to.copyPixels(from, new Rectangle(0, 0, 1, 1), new Point(i, 2));
			var kept:Point = new Point(3, 4), other:Point = kept;
			other.x = 5;
			trace(to.getPixel32(1, 1).toString(16), to.getPixel32(7, 2).toString(16), kept.x);

			var b:BitmapData = new BitmapData(20, 12, false, 0);
			bar(b, 4, 4, 3, 4, 9);
			bar(b, 3, 9, 8, 17, 8);
			bar(b, 1, 18, 2, 10, 2);
			for (var y:int = 0; y < b.height; y++) {
				var row:String = "";
				for (var x:int = 0; x < b.width; x++)
					row += b.getPixel(x, y) == 0 ? "." : "#";
				trace(row);
			}
		}
	}
}
