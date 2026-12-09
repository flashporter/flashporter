package
{
	import flash.geom.Matrix3D;
	import flash.geom.Utils3D;

	// Utils3D.projectVectors: the projected x/y of every vertex and its t (1/w) in the uvts vector,
	// which Flash fills: a 3D engine passes an empty Vector.<Number> (Away3D's uvt store) and reads
	// t back per vertex (Basic_Swf's RangeError #1125 came from a uvts that stayed empty)
	public class T_Utils3D
	{
		public static function run():void
		{
			// translation 10, 20 and w = 2: projected = (v + (10, 20)) / 2, t = 1 / 2
			var m:Matrix3D = new Matrix3D();
			m.rawData = new <Number>[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 10, 20, 0, 2];
			var verts:Vector.<Number> = new <Number>[0, 0, 0, 5, 5, 5];

			var projected:Vector.<Number> = new Vector.<Number>();
			var uvts:Vector.<Number> = new Vector.<Number>();
			Utils3D.projectVectors(m, verts, projected, uvts);
			trace(projected.length, uvts.length);
			trace(projected[0], projected[1], projected[2], projected[3]);
			trace(uvts[2], uvts[5]);

			// a uvts the caller already sized keeps its u and v entries
			uvts = new <Number>[9, 9, 9, 9, 9, 9];
			projected = new Vector.<Number>();
			Utils3D.projectVectors(m, verts, projected, uvts);
			trace(uvts[0], uvts[1], uvts[2], uvts[3], uvts[4], uvts[5]);

			// no uvts (null): only the projected coordinates
			projected = new Vector.<Number>();
			Utils3D.projectVectors(m, verts, projected, null);
			trace(projected.length, projected[2]);
		}
	}
}
