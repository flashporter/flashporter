// flash.geom.PerspectiveProjection: the view of a 3D scene as an angle or a distance, for its matrix (Utils3D.projectVectors).
// ADAPTATION: the display list here draws in 2D: one set on a Transform is kept and changes no picture.
package flash.geom
{
	public class PerspectiveProjection
	{
		private var _fieldOfView:Number = 55;
		public var projectionCenter:Point = new Point(250, 200);

		public function PerspectiveProjection()
		{
		}

		public function get fieldOfView():Number { return _fieldOfView; }
		public function set fieldOfView(value:Number):void
		{
			if (!(value > 0 && value < 180))
				throw new ArgumentError("Error #2182: Invalid fieldOfView value.  The value must be greater than 0 and less than 180.", 2182);
			_fieldOfView = value;
		}

		public function get focalLength():Number
		{
			return 250 / Math.tan(fieldOfView * Math.PI / 360);
		}

		public function set focalLength(value:Number):void
		{
			if (!(value > 0))
				throw new ArgumentError("Error #2186: Invalid focalLength " + value + ".", 2186);
			fieldOfView = Math.atan(250 / value) * 360 / Math.PI;
		}

		public function toMatrix3D():Matrix3D
		{
			var m:Matrix3D = new Matrix3D();
			var raw:Vector.<Number> = m.rawData;
			var f:Number = focalLength;
			raw[0] = f;
			raw[5] = f;
			raw[11] = 1;
			raw[15] = 0;
			m.rawData = raw;
			return m;
		}
	}
}
