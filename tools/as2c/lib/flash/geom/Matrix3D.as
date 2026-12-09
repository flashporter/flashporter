// flash.geom.Matrix3D: a 4x4 matrix, column-major rawData as in Flash (rawData[12..14] = translation).
// The maths of the class; the console's display list draws in 2D (a DisplayObject's matrix3D is kept,
// not drawn in perspective).
package flash.geom
{
	public class Matrix3D
	{
		private var m:Vector.<Number>;

		public function Matrix3D(v:Vector.<Number> = null)
		{
			m = new Vector.<Number>(16);
			if (v != null && v.length >= 16) {
				for (var i:int = 0; i < 16; i++)
					m[i] = v[i];
			} else
				identity();
		}

		public function get rawData():Vector.<Number>
		{
			var out:Vector.<Number> = new Vector.<Number>(16);
			for (var i:int = 0; i < 16; i++)
				out[i] = m[i];
			return out;
		}

		public function set rawData(v:Vector.<Number>):void
		{
			for (var i:int = 0; i < 16; i++)
				m[i] = v[i];
		}

		public function get position():Vector3D { return new Vector3D(m[12], m[13], m[14]); }
		public function set position(p:Vector3D):void { m[12] = p.x; m[13] = p.y; m[14] = p.z; }

		public function get determinant():Number
		{
			return (m[0] * m[5] - m[4] * m[1]) * (m[10] * m[15] - m[14] * m[11]) -
				(m[0] * m[9] - m[8] * m[1]) * (m[6] * m[15] - m[14] * m[7]) +
				(m[0] * m[13] - m[12] * m[1]) * (m[6] * m[11] - m[10] * m[7]) +
				(m[4] * m[9] - m[8] * m[5]) * (m[2] * m[15] - m[14] * m[3]) -
				(m[4] * m[13] - m[12] * m[5]) * (m[2] * m[11] - m[10] * m[3]) +
				(m[8] * m[13] - m[12] * m[9]) * (m[2] * m[7] - m[6] * m[3]);
		}

		public function identity():void
		{
			for (var i:int = 0; i < 16; i++)
				m[i] = (i % 5 == 0) ? 1 : 0;
		}

		public function clone():Matrix3D { return new Matrix3D(m); }
		public function copyFrom(a:Matrix3D):void { rawData = a.rawData; }
		public function copyRawDataFrom(v:Vector.<Number>, index:uint = 0, transpose:Boolean = false):void
		{
			for (var i:int = 0; i < 16; i++)
				m[transpose ? (i % 4) * 4 + int(i / 4) : i] = v[index + i];
		}
		public function copyRawDataTo(v:Vector.<Number>, index:uint = 0, transpose:Boolean = false):void
		{
			for (var i:int = 0; i < 16; i++)
				v[index + i] = m[transpose ? (i % 4) * 4 + int(i / 4) : i];
		}

		/* this = a * b (column-major: apply b, then a) */
		private static function mul(a:Vector.<Number>, b:Vector.<Number>):Vector.<Number>
		{
			var out:Vector.<Number> = new Vector.<Number>(16);
			for (var c:int = 0; c < 4; c++)
				for (var r:int = 0; r < 4; r++)
					out[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
			return out;
		}

		public function append(lhs:Matrix3D):void { m = mul(lhs.m, m); }
		public function prepend(rhs:Matrix3D):void { m = mul(m, rhs.m); }

		private static function translation(x:Number, y:Number, z:Number):Matrix3D
		{
			var t:Matrix3D = new Matrix3D();
			t.m[12] = x;
			t.m[13] = y;
			t.m[14] = z;
			return t;
		}

		private static function scaling(x:Number, y:Number, z:Number):Matrix3D
		{
			var t:Matrix3D = new Matrix3D();
			t.m[0] = x;
			t.m[5] = y;
			t.m[10] = z;
			return t;
		}

		private static function rotation(degrees:Number, axis:Vector3D, pivot:Vector3D):Matrix3D
		{
			var a:Vector3D = axis.clone();
			a.normalize();
			var r:Number = degrees * Math.PI / 180;
			var c:Number = Math.cos(r), s:Number = Math.sin(r), t:Number = 1 - c;
			var x:Number = a.x, y:Number = a.y, z:Number = a.z;
			var out:Matrix3D = new Matrix3D();
			var v:Array = [t * x * x + c, t * x * y + s * z, t * x * z - s * y, 0,
				t * x * y - s * z, t * y * y + c, t * y * z + s * x, 0,
				t * x * z + s * y, t * y * z - s * x, t * z * z + c, 0,
				0, 0, 0, 1];
			for (var i:int = 0; i < 16; i++)
				out.m[i] = v[i];
			if (pivot != null) {
				out.prepend(translation(-pivot.x, -pivot.y, -pivot.z));
				out.append(translation(pivot.x, pivot.y, pivot.z));
			}
			return out;
		}

		public function appendTranslation(x:Number, y:Number, z:Number):void { append(translation(x, y, z)); }
		public function prependTranslation(x:Number, y:Number, z:Number):void { prepend(translation(x, y, z)); }
		public function appendScale(x:Number, y:Number, z:Number):void { append(scaling(x, y, z)); }
		public function prependScale(x:Number, y:Number, z:Number):void { prepend(scaling(x, y, z)); }
		public function appendRotation(degrees:Number, axis:Vector3D, pivot:Vector3D = null):void { append(rotation(degrees, axis, pivot)); }
		public function prependRotation(degrees:Number, axis:Vector3D, pivot:Vector3D = null):void { prepend(rotation(degrees, axis, pivot)); }

		// the matrix that puts pos at the origin of a frame whose +z axis points to at
		// (rawData is column-major: the first column is the x axis)
		public function pointAt(pos:Vector3D, at:Vector3D, up:Vector3D = null):void
		{
			var dir:Vector3D = at.subtract(pos);
			dir.normalize();
			var upAxis:Vector3D = up != null ? up : new Vector3D(0, 1, 0);
			var right:Vector3D = upAxis.crossProduct(dir);
			right.normalize();
			var trueUp:Vector3D = dir.crossProduct(right);
			m[0] = right.x; m[1] = right.y; m[2] = right.z; m[3] = 0;
			m[4] = trueUp.x; m[5] = trueUp.y; m[6] = trueUp.z; m[7] = 0;
			m[8] = dir.x; m[9] = dir.y; m[10] = dir.z; m[11] = 0;
			m[12] = pos.x; m[13] = pos.y; m[14] = pos.z; m[15] = 1;
		}

		public function transformVector(v:Vector3D):Vector3D
		{
			return new Vector3D(m[0] * v.x + m[4] * v.y + m[8] * v.z + m[12],
				m[1] * v.x + m[5] * v.y + m[9] * v.z + m[13],
				m[2] * v.x + m[6] * v.y + m[10] * v.z + m[14],
				m[3] * v.x + m[7] * v.y + m[11] * v.z + m[15]);
		}

		public function deltaTransformVector(v:Vector3D):Vector3D
		{
			return new Vector3D(m[0] * v.x + m[4] * v.y + m[8] * v.z, m[1] * v.x + m[5] * v.y + m[9] * v.z,
				m[2] * v.x + m[6] * v.y + m[10] * v.z, 0);
		}

		public function transformVectors(vin:Vector.<Number>, vout:Vector.<Number>):void
		{
			for (var i:int = 0; i + 2 < vin.length; i += 3) {
				var p:Vector3D = transformVector(new Vector3D(vin[i], vin[i + 1], vin[i + 2]));
				vout[i] = p.x;
				vout[i + 1] = p.y;
				vout[i + 2] = p.z;
			}
		}

		public function transpose():void
		{
			var t:Vector.<Number> = rawData;
			for (var i:int = 0; i < 16; i++)
				m[i] = t[(i % 4) * 4 + int(i / 4)];
		}

		public function invert():Boolean
		{
			var d:Number = determinant;
			if (Math.abs(d) < 1e-12)
				return false;
			var a:Vector.<Number> = rawData;
			var inv:Vector.<Number> = new Vector.<Number>(16);
			inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
			inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
			inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
			inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
			inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
			inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
			inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
			inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
			inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
			inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
			inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
			inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
			inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
			inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
			inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
			inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
			var det:Number = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
			for (var i:int = 0; i < 16; i++)
				m[i] = inv[i] / det;
			return true;
		}
	}
}
