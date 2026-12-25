// flash.geom.Transform: the matrix and colour transform of a DisplayObject (DisplayObject.transform).
// matrix reads x, y, scaleX, scaleY, rotation; writing it sets them (a skewed matrix keeps only scale
// and rotation: ADAPTATION, the display list has no skew).
package flash.geom
{
	import flash.display.DisplayObject;

	public class Transform
	{
		private var _o:DisplayObject;

		private var _m3:Matrix3D;
		private var _pp:PerspectiveProjection;

		public function Transform(displayObject:DisplayObject)
		{
			_o = displayObject;
		}

		/* 3D: kept, not drawn in perspective (the display list draws in 2D) */
		public function get matrix3D():Matrix3D { return _m3; }
		public function set matrix3D(value:Matrix3D):void { _m3 = value; }
		public function get perspectiveProjection():PerspectiveProjection { return _pp; }
		public function set perspectiveProjection(value:PerspectiveProjection):void { _pp = value; }
		public function getRelativeMatrix3D(relativeTo:DisplayObject):Matrix3D { return _m3 != null ? _m3.clone() : null; }

		public function get matrix():Matrix
		{
			var m:Array = _o.localMatrix();
			return new Matrix(m[0], m[1], m[2], m[3], m[4], m[5]);
		}

		// null puts the object into 3D as it stands, and matrix then reads null (ADAPTATION: the display list has no 3D, so null
		// changes nothing and matrix goes on giving the 2D matrix)
		public function set matrix(value:Matrix):void
		{
			if (value == null)
				return;
			_o.x = value.tx;
			_o.y = value.ty;
			_o.scaleX = Math.sqrt(value.a * value.a + value.b * value.b);
			_o.scaleY = Math.sqrt(value.c * value.c + value.d * value.d);
			if (value.a * value.d - value.b * value.c < 0)
				_o.scaleY = -_o.scaleY;
			_o.rotation = Math.atan2(value.b, value.a) * 180 / Math.PI;
		}

		public function get colorTransform():ColorTransform
		{
			var ct:Array = _o.ownColorTransform();
			return new ColorTransform(ct[0], ct[1], ct[2], ct[3], ct[4], ct[5], ct[6], ct[7]);
		}

		public function set colorTransform(value:ColorTransform):void
		{
			if (value == null)
				throw new TypeError("Error #2007: Parameter colorTransform must be non-null.", 2007);
			_o.setOwnColorTransform([value.redMultiplier, value.greenMultiplier, value.blueMultiplier, value.alphaMultiplier,
				value.redOffset, value.greenOffset, value.blueOffset, value.alphaOffset]);
		}

		public function get concatenatedMatrix():Matrix
		{
			var m:Array = _o.concatenatedMatrix();
			return new Matrix(m[0], m[1], m[2], m[3], m[4], m[5]);
		}

		public function get concatenatedColorTransform():ColorTransform
		{
			var ct:Array = [1, 1, 1, 1, 0, 0, 0, 0];
			for (var d:DisplayObject = _o; d != null; d = d.parent)
				ct = DisplayObject.composeCT(ct, d.ownColorTransform());
			return new ColorTransform(ct[0], ct[1], ct[2], ct[3], ct[4], ct[5], ct[6], ct[7]);
		}

		public function get pixelBounds():Rectangle
		{
			return _o.getBounds(_o.nativeStage());
		}
	}
}
