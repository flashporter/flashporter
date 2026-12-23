package
{
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// 2026-12-23, Demons vs Fairyland: its Vector2D extends Point, and `Trigo.getAngle(this, p)` takes two Points. An object
	// that extends Point has its class before x and y in C, a Point has not: the angle was read from the wrong place and
	// every enemy walked away from the road.
	public class T_PointSubclass
	{
		private static function gap(a:Point, b:Point):Number
		{
			return Math.abs(a.x - b.x) + Math.abs(a.y - b.y);
		}

		private static function move(p:Point, by:Number):void
		{
			p.x += by;
		}

		private static function area(r:Rectangle):Number
		{
			return r.width * r.height;
		}

		public static function run():void
		{
			var v:PointWithAngle = new PointWithAngle(3, 4, 90);
			trace(v.x, v.y, v.angle, v.length, v is Point);
			// given as a Point: read and written there
			trace(gap(v, new Point(10, 10)), gap(new Point(1, 1), v), v.gapTo(new Point(0, 0)));
			move(v, 5);
			trace(v.x, v.y, v.angle);
			// kept as a Point
			var p:Point = v;
			p.y = 40;
			trace(v.y, p.x, p.y);
			var kept:Array = [];
			for (var i:int = 0; i < 50; i++)
				kept.push(new PointKeeper(new PointWithAngle(i, -i, 0)));
			trace(kept[49].at.x, kept[7].at.y);
			// Point's own functions
			trace(v.add(new Point(1, 1)), v.subtract(new Point(8, 40)), v.equals(new Point(8, 40)), new Point(8, 40).equals(v));
			trace(Point.distance(v, new Point(8, 43)), Point.interpolate(v, new Point(0, 0), 0.5));
			v.offset(2, 2);
			trace(v.x, v.y, v.clone(), v);
			// through a value without a type
			var any:* = v;
			trace(any.x, any.angle, gap(any, new Point(0, 0)), gap(any as Point, new Point(0, 0)));
			var none:PointWithAngle = null;
			p = none;
			trace(p);
			var r:RectWithName = new RectWithName(1, 2, 30, 40, "box");
			trace(area(r), r.right, r.contains(5, 5), r.containsPoint(new PointWithAngle(500, 5, 0)), r.name);
		}
	}
}

import flash.geom.Point;
import flash.geom.Rectangle;

class PointWithAngle extends Point
{
	public var angle:Number;

	public function PointWithAngle(x:Number, y:Number, angle:Number)
	{
		super(x, y);
		this.angle = angle;
	}

	public function gapTo(p:Point):Number
	{
		return Point.distance(this, p);
	}
}

class PointKeeper
{
	public var at:Point;

	public function PointKeeper(at:Point)
	{
		this.at = at;
	}
}

class RectWithName extends Rectangle
{
	public var name:String;

	public function RectWithName(x:Number, y:Number, w:Number, h:Number, name:String)
	{
		super(x, y, w, h);
		this.name = name;
	}
}
