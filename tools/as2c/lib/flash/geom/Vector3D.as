package flash.geom
{
	public class Vector3D
	{
		public static const X_AXIS:Vector3D = new Vector3D(1, 0, 0);
		public static const Y_AXIS:Vector3D = new Vector3D(0, 1, 0);
		public static const Z_AXIS:Vector3D = new Vector3D(0, 0, 1);

		public var x:Number;
		public var y:Number;
		public var z:Number;
		public var w:Number;

		public function Vector3D(x:Number = 0, y:Number = 0, z:Number = 0, w:Number = 0)
		{
			this.x = x;
			this.y = y;
			this.z = z;
			this.w = w;
		}

		public function get length():Number { return Math.sqrt(x * x + y * y + z * z); }
		public function get lengthSquared():Number { return x * x + y * y + z * z; }

		public function add(a:Vector3D):Vector3D { return new Vector3D(x + a.x, y + a.y, z + a.z); }
		public function subtract(a:Vector3D):Vector3D { return new Vector3D(x - a.x, y - a.y, z - a.z); }
		public function dotProduct(a:Vector3D):Number { return x * a.x + y * a.y + z * a.z; }
		public function crossProduct(a:Vector3D):Vector3D
		{
			return new Vector3D(y * a.z - z * a.y, z * a.x - x * a.z, x * a.y - y * a.x, 1);
		}
		public function clone():Vector3D { return new Vector3D(x, y, z, w); }
		public function copyFrom(a:Vector3D):void { x = a.x; y = a.y; z = a.z; } // (not w: OpenFL's test, which Adobe AIR runs as well)
		public function setTo(x:Number, y:Number, z:Number):void { this.x = x; this.y = y; this.z = z; }
		public function equals(a:Vector3D, allFour:Boolean = false):Boolean
		{
			return x == a.x && y == a.y && z == a.z && (!allFour || w == a.w);
		}
		public function nearEquals(a:Vector3D, tolerance:Number, allFour:Boolean = false):Boolean
		{
			return Math.abs(x - a.x) < tolerance && Math.abs(y - a.y) < tolerance && Math.abs(z - a.z) < tolerance &&
				(!allFour || Math.abs(w - a.w) < tolerance);
		}
		public function incrementBy(a:Vector3D):void { x += a.x; y += a.y; z += a.z; }
		public function decrementBy(a:Vector3D):void { x -= a.x; y -= a.y; z -= a.z; }
		public function negate():void { x = -x; y = -y; z = -z; }
		public function scaleBy(s:Number):void { x *= s; y *= s; z *= s; }
		public function normalize():Number
		{
			var l:Number = length;
			if (l != 0) {
				x /= l;
				y /= l;
				z /= l;
			}
			return l;
		}
		public function project():void { x /= w; y /= w; z /= w; }
		public static function angleBetween(a:Vector3D, b:Vector3D):Number
		{
			return Math.acos(a.dotProduct(b) / (a.length * b.length));
		}
		public static function distance(a:Vector3D, b:Vector3D):Number { return a.subtract(b).length; }
		public function toString():String { return "Vector3D(" + x + ", " + y + ", " + z + ")"; }
	}
}
