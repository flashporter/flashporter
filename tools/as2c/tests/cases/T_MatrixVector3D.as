package {
	import flash.geom.Matrix;
	import flash.geom.Vector3D;

	/** 2026-12-24: Matrix.copyRowTo, copyRowFrom, copyColumnTo and copyColumnFrom were missing. The values are OpenFL's
	 * tests/geom/src/MatrixTest.hx (MIT, docs/OPENFL_LICENSE.txt); copyColumnFrom writes the row, and a line above 2 does
	 * nothing and throws nothing: both read from Flash Player 32. */
	public class T_MatrixVector3D {
		public static function run():void {
			var m:Matrix = new Matrix(1, 2, 3, 4, 5, 6), v:Vector3D, i:int;
			for (i = 0; i < 3; i++) {
				v = new Vector3D(10, 11, 12, 13);
				m.copyRowTo(i, v);
				trace("row to", i, v.x, v.y, v.z, v.w);
			}
			for (i = 0; i < 3; i++) {
				v = new Vector3D(10, 11, 12, 13);
				m.copyColumnTo(i, v);
				trace("column to", i, v.x, v.y, v.z, v.w);
			}
			for (i = 0; i < 3; i++) {
				m.setTo(1, 2, 3, 4, 5, 6);
				m.copyRowFrom(i, new Vector3D(10, 11, 12, 13));
				trace("row from", i, m);
			}
			for (i = 0; i < 3; i++) {
				m.setTo(1, 2, 3, 4, 5, 6);
				m.copyColumnFrom(i, new Vector3D(10, 11, 12, 13));
				trace("column from", i, m);
			}
			try {
				m.copyRowTo(3, v);
				trace("(nothing)");
			} catch (e:ArgumentError) {
				trace(e.errorID);
			}
			try {
				m.copyRowTo(0, null);
			} catch (n:TypeError) {
				trace(n.errorID);
			}
		}
	}
}
