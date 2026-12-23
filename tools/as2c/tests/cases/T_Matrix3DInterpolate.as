// Matrix3D.interpolate, interpolateTo and copyToMatrix3D were missing, Utils3D.pointTowards gave the matrix back as it was, and
// PerspectiveProjection took any angle (2026-12-23).
package {
	import flash.geom.Matrix3D;
	import flash.geom.PerspectiveProjection;
	import flash.geom.Utils3D;
	import flash.geom.Vector3D;

	public class T_Matrix3DInterpolate {
		private static function show(what:String, v:Vector3D):void {
			trace(what, (v.x + 0.0001).toFixed(2), (v.y + 0.0001).toFixed(2), (v.z + 0.0001).toFixed(2));
		}

		public static function run():void {
			var a:Matrix3D = new Matrix3D();
			a.appendScale(3, 3, 3);
			a.appendTranslation(10, 0, 0);
			var b:Matrix3D = new Matrix3D();
			b.appendRotation(90, Vector3D.Z_AXIS);
			b.appendTranslation(20, 40, 0);
			var half:Matrix3D = Matrix3D.interpolate(a, b, 0.5);
			show("place", half.position);
			show("x axis at 45 degrees", half.deltaTransformVector(Vector3D.X_AXIS));
			show("start", Matrix3D.interpolate(a, b, 0).deltaTransformVector(Vector3D.X_AXIS));
			show("end", Matrix3D.interpolate(a, b, 1).deltaTransformVector(Vector3D.X_AXIS));

			// 170 and -170 degrees: over 180, not back through 0
			var c:Matrix3D = new Matrix3D(), d:Matrix3D = new Matrix3D();
			c.appendRotation(170, Vector3D.Y_AXIS);
			d.appendRotation(-170, Vector3D.Y_AXIS);
			c.interpolateTo(d, 0.5);
			show("the short way", c.deltaTransformVector(Vector3D.X_AXIS));
			var e:Matrix3D = new Matrix3D();
			b.copyToMatrix3D(e);
			show("copy", e.position);

			// its front (-z) towards something on its right
			var m:Matrix3D = new Matrix3D();
			m.appendScale(2, 2, 2);
			m.appendTranslation(5, 5, 5);
			var to:Vector3D = new Vector3D(105, 5, 5);
			var front:Vector3D = new Vector3D(0, 0, -1), top:Vector3D = new Vector3D(0, -1, 0);
			show("front", Utils3D.pointTowards(1, m, to).deltaTransformVector(front));
			show("top", Utils3D.pointTowards(1, m, to).deltaTransformVector(top));
			show("half", Utils3D.pointTowards(0.5, m, to).deltaTransformVector(front));
			show("none", Utils3D.pointTowards(0, m, to).deltaTransformVector(front));
			show("place kept", Utils3D.pointTowards(1, m, to).position);
			show("own front", Utils3D.pointTowards(1, m, to, new Vector3D(0, 0, 1), top).deltaTransformVector(new Vector3D(0, 0, 1)));
			show("above", Utils3D.pointTowards(1, m, new Vector3D(5, -95, 5)).deltaTransformVector(front));

			var p:PerspectiveProjection = new PerspectiveProjection();
			trace(p.fieldOfView, p.focalLength.toFixed(2));
			p.focalLength = 250;
			trace(p.fieldOfView.toFixed(2));
			for each (var wrong:Number in [0, 180, -5]) {
				try {
					p.fieldOfView = wrong;
				} catch (err:ArgumentError) {
					trace(err.errorID);
				}
			}
			try {
				p.focalLength = 0;
			} catch (err:ArgumentError) {
				trace(err.errorID, p.fieldOfView.toFixed(2));
			}
		}
	}
}
