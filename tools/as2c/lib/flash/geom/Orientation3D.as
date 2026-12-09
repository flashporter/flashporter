package flash.geom
{
	/* flash.geom.Matrix3D's orientation constants: the style a decompose() or recompose()
	   reads or writes (three Vector3D values: translation, rotation, scale). */
	public final class Orientation3D
	{
		public static const EULER_ANGLES:String = "eulerAngles";
		public static const AXIS_ANGLE:String = "axisAngle";
		public static const QUATERNION:String = "quaternion";
	}
}
