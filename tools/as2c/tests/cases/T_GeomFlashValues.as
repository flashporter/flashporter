package {
	import flash.geom.Matrix3D;
	import flash.geom.Rectangle;
	import flash.geom.Vector3D;

	/** 2026-12-24: three values that OpenFL's tests/geom (MIT) has from Flash, its tests run in Adobe AIR as well: an empty rectangle
	 * inside another is contained (it never was), Vector3D.copyFrom leaves w alone, deltaTransformVector has the last row in w. */
	public class T_GeomFlashValues {
		public static function run():void {
			var rect:Rectangle = new Rectangle(0, 0, 100, 100);
			trace(rect.containsRect(new Rectangle(0, 0, 100, 100)), rect.containsRect(new Rectangle()),
				rect.containsRect(new Rectangle(0, 0, 1, 0)), rect.containsRect(new Rectangle(0, 0, 1, 1)),
				rect.containsRect(new Rectangle(1, 1)), rect.containsRect(new Rectangle(-1, 0, 100, 100)),
				rect.containsRect(new Rectangle(0, 0, 100, 101)));
			rect = new Rectangle(-100, -100, 200, 200);
			trace(rect.containsRect(new Rectangle(-100, -100, 200, 200)), rect.containsRect(new Rectangle()),
				rect.containsRect(new Rectangle(-100, -100)), rect.containsRect(new Rectangle(100, 100)),
				rect.containsRect(new Rectangle(99, 99)), rect.containsRect(new Rectangle(-101, -100, 200, 200)),
				rect.containsRect(new Rectangle(-100, -100, 201, 201)));
			var any:* = rect;
			trace(any.containsRect(new Rectangle(5, 5)));

			var v:Vector3D = new Vector3D(2, 2, 2, 2);
			v.copyFrom(new Vector3D(1, 3, 5, 7));
			trace(v.x, v.y, v.z, v.w);

			var m:Matrix3D = new Matrix3D(Vector.<Number>([1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16]));
			v = m.deltaTransformVector(new Vector3D(1, 2, 3));
			trace(v.x, v.y, v.z, v.w);
			v = new Matrix3D().deltaTransformVector(new Vector3D(1, 2, 3, 9));
			trace(v.x, v.y, v.z, v.w);
		}
	}
}
