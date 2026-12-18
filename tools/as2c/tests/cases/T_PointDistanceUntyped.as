package {
	import flash.geom.Point;

	/** 2026-12-18, Big Pixel Racing's Vehicle.setPathInfo: `Point.distance(path[i], here)` with `path` an Array: the element
	 * is an untyped value, and the translator took the Point parameter for a C array of points (List_c_points on a Point)
	 * and read memory that was not there: the game crashed on the first drone car. */
	public class T_PointDistanceUntyped {
		public static function run():void {
			var path:Array = [new Point(0, 0), new Point(3, 4), new Point(6, 8)];
			var here:Point = new Point(0, 0);
			var best:Number = NaN;
			for (var i:int = 0; i < path.length; i++) {
				var d:Number = Point.distance(path[i], here);
				if (isNaN(best) || d > best)
					best = d;
				trace(i, d);
			}
			trace(best);
		}
	}
}
