package
{
	import flash.geom.Matrix3D;
	import flash.geom.Orientation3D;
	import flash.geom.Vector3D;

	// Tests Matrix3D copyColumnTo/From, copyRowTo/From, decompose, and recompose.
	public class T_Matrix3DExt
	{
		private static function near(a:Number, b:Number):Boolean
		{
			return Math.abs(a - b) < 1e-4;
		}

		public static function run():void
		{
			var m:Matrix3D = new Matrix3D();
			var c3:Vector3D = new Vector3D(10, 20, 30, 1);
			m.copyColumnFrom(3, c3);
			var outC:Vector3D = new Vector3D();
			m.copyColumnTo(3, outC);
			trace("col:", near(outC.x, 10), near(outC.y, 20), near(outC.z, 30), near(outC.w, 1));

			var r0:Vector3D = new Vector3D(2, 0, 0, 10);
			m.copyRowFrom(0, r0);
			var outR:Vector3D = new Vector3D();
			m.copyRowTo(0, outR);
			trace("row:", near(outR.x, 2), near(outR.y, 0), near(outR.z, 0), near(outR.w, 10));

			var comps:Vector.<Vector3D> = new Vector.<Vector3D>(3);
			comps[0] = new Vector3D(5, -6, 7);
			comps[1] = new Vector3D(0.3, -0.4, 0.5);
			comps[2] = new Vector3D(2, 3, 4);
			var m2:Matrix3D = new Matrix3D();
			trace("recompose:", m2.recompose(comps, Orientation3D.EULER_ANGLES));
			var dec:Vector.<Vector3D> = m2.decompose(Orientation3D.EULER_ANGLES);
			trace("pos:", near(dec[0].x, 5), near(dec[0].y, -6), near(dec[0].z, 7));
			trace("rot:", near(dec[1].x, 0.3), near(dec[1].y, -0.4), near(dec[1].z, 0.5));
			trace("scl:", near(dec[2].x, 2), near(dec[2].y, 3), near(dec[2].z, 4));
		}
	}
}
