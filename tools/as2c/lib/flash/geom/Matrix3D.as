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

		public function copyToMatrix3D(dest:Matrix3D):void { dest.copyFrom(this); }

		// between the two: the place on the line from one to the other, the turn on the shortest way (as quaternions, so without
		// the detours of angles). The scale is 1, as Flash's reference says ("the scaling value of the matrix will reset")
		public static function interpolate(thisMat:Matrix3D, toMat:Matrix3D, percent:Number):Matrix3D
		{
			var a:Vector.<Vector3D> = thisMat.decompose(Orientation3D.QUATERNION);
			var b:Vector.<Vector3D> = toMat.decompose(Orientation3D.QUATERNION);
			var out:Vector.<Vector3D> = new Vector.<Vector3D>(3);
			out[0] = new Vector3D(a[0].x + (b[0].x - a[0].x) * percent, a[0].y + (b[0].y - a[0].y) * percent,
				a[0].z + (b[0].z - a[0].z) * percent);
			out[1] = turn(a[1], b[1], percent);
			out[2] = new Vector3D(1, 1, 1);
			var m:Matrix3D = new Matrix3D();
			m.recompose(out, Orientation3D.QUATERNION);
			return m;
		}

		public function interpolateTo(toMat:Matrix3D, percent:Number):void
		{
			copyFrom(interpolate(this, toMat, percent));
		}

		// a quaternion between two on the shorter way around (Utils3D.pointTowards too)
		public static function turn(a:Vector3D, b:Vector3D, percent:Number):Vector3D
		{
			var dot:Number = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
			var sign:Number = dot < 0 ? -1 : 1;
			dot = Math.min(1, dot * sign);
			var p:Number = 1 - percent, q:Number = percent;
			if (dot < 0.9999) { // (nearly the same: the straight line, no division by nearly 0)
				var angle:Number = Math.acos(dot);
				p = Math.sin(p * angle) / Math.sin(angle);
				q = Math.sin(q * angle) / Math.sin(angle);
			}
			q *= sign;
			var out:Vector3D = new Vector3D(a.x * p + b.x * q, a.y * p + b.y * q, a.z * p + b.z * q, a.w * p + b.w * q);
			var len:Number = Math.sqrt(out.x * out.x + out.y * out.y + out.z * out.z + out.w * out.w);
			if (len > 0) {
				out.x /= len;
				out.y /= len;
				out.z /= len;
				out.w /= len;
			}
			return out;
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

		public function copyColumnFrom(column:uint, vector3D:Vector3D):void
		{
			if (column > 3 || vector3D == null)
				return;
			var o:int = int(column) * 4;
			m[o] = vector3D.x;
			m[o + 1] = vector3D.y;
			m[o + 2] = vector3D.z;
			m[o + 3] = vector3D.w;
		}

		public function copyColumnTo(column:uint, vector3D:Vector3D):void
		{
			if (column > 3 || vector3D == null)
				return;
			var o:int = int(column) * 4;
			vector3D.x = m[o];
			vector3D.y = m[o + 1];
			vector3D.z = m[o + 2];
			vector3D.w = m[o + 3];
		}

		public function copyRowFrom(row:uint, vector3D:Vector3D):void
		{
			if (row > 3 || vector3D == null)
				return;
			var r:int = int(row);
			m[r] = vector3D.x;
			m[4 + r] = vector3D.y;
			m[8 + r] = vector3D.z;
			m[12 + r] = vector3D.w;
		}

		public function copyRowTo(row:uint, vector3D:Vector3D):void
		{
			if (row > 3 || vector3D == null)
				return;
			var r:int = int(row);
			vector3D.x = m[r];
			vector3D.y = m[4 + r];
			vector3D.z = m[8 + r];
			vector3D.w = m[12 + r];
		}

		public function decompose(orientationStyle:String = "eulerAngles"):Vector.<Vector3D>
		{
			var pos:Vector3D = new Vector3D(m[12], m[13], m[14], 0);
			var sx:Number = Math.sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
			var sy:Number = Math.sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
			var sz:Number = Math.sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]);
			var det3:Number = m[0] * (m[5] * m[10] - m[9] * m[6]) -
				m[4] * (m[1] * m[10] - m[9] * m[2]) +
				m[8] * (m[1] * m[6] - m[5] * m[2]);
			if (det3 < 0)
				sx = -sx;
			var isx:Number = sx != 0 ? 1 / sx : 0;
			var isy:Number = sy != 0 ? 1 / sy : 0;
			var isz:Number = sz != 0 ? 1 / sz : 0;
			var m00:Number = m[0] * isx, m10:Number = m[1] * isx, m20:Number = m[2] * isx;
			var m01:Number = m[4] * isy, m11:Number = m[5] * isy, m21:Number = m[6] * isy;
			var m02:Number = m[8] * isz, m12:Number = m[9] * isz, m22:Number = m[10] * isz;
			var rot:Vector3D = new Vector3D();
			if (orientationStyle == Orientation3D.QUATERNION) {
				var trace:Number = m00 + m11 + m22;
				var s:Number;
				if (trace > 0) {
					s = 0.5 / Math.sqrt(trace + 1.0);
					rot.w = 0.25 / s;
					rot.x = (m21 - m12) * s;
					rot.y = (m02 - m20) * s;
					rot.z = (m10 - m01) * s;
				} else if (m00 > m11 && m00 > m22) {
					s = 2.0 * Math.sqrt(1.0 + m00 - m11 - m22);
					rot.w = (m21 - m12) / s;
					rot.x = 0.25 * s;
					rot.y = (m01 + m10) / s;
					rot.z = (m02 + m20) / s;
				} else if (m11 > m22) {
					s = 2.0 * Math.sqrt(1.0 + m11 - m00 - m22);
					rot.w = (m02 - m20) / s;
					rot.x = (m01 + m10) / s;
					rot.y = 0.25 * s;
					rot.z = (m12 + m21) / s;
				} else {
					s = 2.0 * Math.sqrt(1.0 + m22 - m00 - m11);
					rot.w = (m10 - m01) / s;
					rot.x = (m02 + m20) / s;
					rot.y = (m12 + m21) / s;
					rot.z = 0.25 * s;
				}
			} else if (orientationStyle == Orientation3D.AXIS_ANGLE) {
				var cosA:Number = (m00 + m11 + m22 - 1) * 0.5;
				if (cosA > 1) cosA = 1;
				if (cosA < -1) cosA = -1;
				var angle:Number = Math.acos(cosA);
				var ax:Number = m21 - m12;
				var ay:Number = m02 - m20;
				var az:Number = m10 - m01;
				var alen:Number = Math.sqrt(ax * ax + ay * ay + az * az);
				if (alen > 1e-6) {
					rot.x = ax / alen;
					rot.y = ay / alen;
					rot.z = az / alen;
				} else {
					rot.x = 0; rot.y = 1; rot.z = 0;
				}
				rot.w = angle;
			} else {
				// Euler angles (XYZ order matching Flash's Matrix3D.decompose)
				var sinY:Number = -m20;
				if (sinY > 1) sinY = 1;
				if (sinY < -1) sinY = -1;
				rot.y = Math.asin(sinY);
				if (Math.abs(sinY) < 0.999999) {
					rot.x = Math.atan2(m21, m22);
					rot.z = Math.atan2(m10, m00);
				} else {
					rot.x = Math.atan2(-m12, m11);
					rot.z = 0;
				}
			}
			var out:Vector.<Vector3D> = new Vector.<Vector3D>(3);
			out[0] = pos;
			out[1] = rot;
			out[2] = new Vector3D(sx, sy, sz, 0);
			return out;
		}

		public function recompose(components:Vector.<Vector3D>, orientationStyle:String = "eulerAngles"):Boolean
		{
			if (components == null || components.length < 3 ||
				components[0] == null || components[1] == null || components[2] == null)
				return false;
			var pos:Vector3D = components[0];
			var rot:Vector3D = components[1];
			var scl:Vector3D = components[2];
			if (scl.x == 0 || scl.y == 0 || scl.z == 0)
				return false;
			if (orientationStyle == Orientation3D.QUATERNION) {
				var qx:Number = rot.x, qy:Number = rot.y, qz:Number = rot.z, qw:Number = rot.w;
				var xx:Number = qx * qx, yy:Number = qy * qy, zz:Number = qz * qz;
				var xy:Number = qx * qy, xz:Number = qx * qz, yz:Number = qy * qz;
				var wx:Number = qw * qx, wy:Number = qw * qy, wz:Number = qw * qz;
				m[0] = (1 - 2 * (yy + zz)) * scl.x;
				m[1] = (2 * (xy + wz)) * scl.x;
				m[2] = (2 * (xz - wy)) * scl.x;
				m[4] = (2 * (xy - wz)) * scl.y;
				m[5] = (1 - 2 * (xx + zz)) * scl.y;
				m[6] = (2 * (yz + wx)) * scl.y;
				m[8] = (2 * (xz + wy)) * scl.z;
				m[9] = (2 * (yz - wx)) * scl.z;
				m[10] = (1 - 2 * (xx + yy)) * scl.z;
			} else if (orientationStyle == Orientation3D.AXIS_ANGLE) {
				var len:Number = Math.sqrt(rot.x * rot.x + rot.y * rot.y + rot.z * rot.z);
				var ax:Number = len > 0 ? rot.x / len : 0;
				var ay:Number = len > 0 ? rot.y / len : 1;
				var az:Number = len > 0 ? rot.z / len : 0;
				var ca:Number = Math.cos(rot.w), sa:Number = Math.sin(rot.w), t:Number = 1 - ca;
				m[0] = (t * ax * ax + ca) * scl.x;
				m[1] = (t * ax * ay + sa * az) * scl.x;
				m[2] = (t * ax * az - sa * ay) * scl.x;
				m[4] = (t * ax * ay - sa * az) * scl.y;
				m[5] = (t * ay * ay + ca) * scl.y;
				m[6] = (t * ay * az + sa * ax) * scl.y;
				m[8] = (t * ax * az + sa * ay) * scl.z;
				m[9] = (t * ay * az - sa * ax) * scl.z;
				m[10] = (t * az * az + ca) * scl.z;
			} else {
				var cx:Number = Math.cos(rot.x), sx:Number = Math.sin(rot.x);
				var cy:Number = Math.cos(rot.y), sy:Number = Math.sin(rot.y);
				var cz:Number = Math.cos(rot.z), sz:Number = Math.sin(rot.z);
				m[0] = cy * cz * scl.x;
				m[1] = cy * sz * scl.x;
				m[2] = -sy * scl.x;
				m[4] = (sx * sy * cz - cx * sz) * scl.y;
				m[5] = (sx * sy * sz + cx * cz) * scl.y;
				m[6] = sx * cy * scl.y;
				m[8] = (cx * sy * cz + sx * sz) * scl.z;
				m[9] = (cx * sy * sz - sx * cz) * scl.z;
				m[10] = cx * cy * scl.z;
			}
			m[3] = 0; m[7] = 0; m[11] = 0;
			m[12] = pos.x; m[13] = pos.y; m[14] = pos.z; m[15] = 1;
			return true;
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
				m[2] * v.x + m[6] * v.y + m[10] * v.z, m[3] * v.x + m[7] * v.y + m[11] * v.z);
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
