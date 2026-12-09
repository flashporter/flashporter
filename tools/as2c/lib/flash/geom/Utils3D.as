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

		public static function pointTowards(percent:Number, mat:Matrix3D, pos:Vector3D, at:Vector3D = null, up:Vector3D = null):Matrix3D
		{
			return mat.clone();
		}
	}
}
