package flash.geom
{
	public class Utils3D
	{
		public static function projectVector(m:Matrix3D, v:Vector3D):Vector3D
		{
			var p:Vector3D = m.transformVector(v);
			if (p.w != 0) {
				p.x /= p.w;
				p.y /= p.w;
				p.z /= p.w;
			}
			return p;
		}

		public static function projectVectors(m:Matrix3D, verts:Vector.<Number>, projectedVerts:Vector.<Number>, uvts:Vector.<Number>):void
		{
			for (var i:int = 0; i + 2 < verts.length; i += 3) {
				var p:Vector3D = projectVector(m, new Vector3D(verts[i], verts[i + 1], verts[i + 2], 1));
				projectedVerts[(i / 3) * 2] = p.x;
				projectedVerts[(i / 3) * 2 + 1] = p.y;
				if (uvts != null) {
					// the t value of the vertex: a Vector grows only at its end, and a 3D engine
					// passes an empty one (Away3D's screen uvt store) - Flash fills it too
					while (uvts.length < i + 3)
						uvts.push(0);
					uvts[i + 2] = 1 / p.w;
				}
			}
		}

		// mat turned towards the place pos, so far of the way (0: as it is, 1: it faces it), its place and scale kept. at: which
		// way of the object's own is its front, up: which is its top (Flash's defaults: the front is -z, the top -y)
		public static function pointTowards(percent:Number, mat:Matrix3D, pos:Vector3D, at:Vector3D = null, up:Vector3D = null):Matrix3D
		{
			if (at == null)
				at = new Vector3D(0, 0, -1);
			if (up == null)
				up = new Vector3D(0, -1, 0);
			var out:Matrix3D = mat.clone();
			var now:Vector.<Vector3D> = mat.decompose(Orientation3D.QUATERNION);
			var way:Vector3D = pos.subtract(now[0]);
			if (way.length == 0 || at.length == 0)
				return out; // it is there: no direction to turn to
			var from:Matrix3D = frame(at, up);
			from.transpose(); // (of a turn: the inverse)
			var to:Matrix3D = frame(way, up);
			to.prepend(from);
			now[1] = Matrix3D.turn(now[1], to.decompose(Orientation3D.QUATERNION)[1], percent);
			out.recompose(now, Orientation3D.QUATERNION);
			return out;
		}

		// the turn that takes the z axis to `front` and the y axis as near to `top` as that allows
		private static function frame(front:Vector3D, top:Vector3D):Matrix3D
		{
			var z:Vector3D = front.clone();
			z.normalize();
			var x:Vector3D = top.crossProduct(z);
			if (x.length < 1e-6) // (straight up or down: any side will do)
				x = Math.abs(z.x) < 0.9 ? new Vector3D(1, 0, 0).crossProduct(z) : new Vector3D(0, 1, 0).crossProduct(z);
			x.normalize();
			var y:Vector3D = z.crossProduct(x);
			return new Matrix3D(Vector.<Number>([x.x, x.y, x.z, 0, y.x, y.y, y.z, 0, z.x, z.y, z.z, 0, 0, 0, 0, 1]));
		}
	}
}
