package
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// 2026-12-31: a Point, Rectangle, Matrix or ColorTransform nobody keeps is a C variable (emit_opt.py stack_locals,
	// stack_arguments); one that something keeps stays an object of its own
	public class T_StackStructs
	{
		private static var kept:Point;
		private static var made:int = 0;

		private static function n():int
		{
			return ++made;
		}

		private static function fields(a:Number):Number
		{
			var p:Point = new Point(a, 2);
			p.x += 3;
			p.y++;
			return p.x * p.y;
		}

		private static function again(a:Number):String
		{
			var s:String = "", p:Point = new Point(a, 0), i:int;
			for (i = 0; i < 3; i++)
			{
				p = new Point(p.y + 1, p.x);
				p = p.add(new Point(i, i));
				s += p.x + "/" + p.y + " ";
			}
			return s;
		}

		private static function matrix(a:Number):String
		{
			var m:Matrix = new Matrix(1, 0, 0, 1, n(), n());
			m.scale(a, a + 1);
			var c:Matrix = m.clone();
			c.invert();
			c.concat(m);
			return m.transformPoint(new Point(1, 1)).x + " " + m.deltaTransformPoint(new Point(1, 1)).y + " " + c.a + " " + c.tx;
		}

		private static function rects():String
		{
			var r:Rectangle = new Rectangle(0, 0, 10, 10), s:Rectangle = r.clone(), u:Rectangle;
			s.offset(5, 5);
			u = r.union(s);
			return r.intersection(s).width + " " + u.right + " " + r.width + " " + r.containsPoint(new Point(9, 9)) + " " +
				s.intersects(new Rectangle(0, 0, 5, 5)) + " " + s.x;
		}

		// these stay objects
		private static function returned():Point
		{
			var p:Point = new Point(1, 2);
			p.x = 7;
			return p;
		}

		private static function stored():void
		{
			var p:Point = new Point(3, 4);
			kept = p;
			p.x = 30;
		}

		private static function listed():Array
		{
			var a:Array = [], i:int, p:Point;
			for (i = 0; i < 3; i++)
			{
				p = new Point(i, i * 2);
				a.push(p);
				p.x += 10;
			}
			return a;
		}

		private static function twoNames():String
		{
			var p:Point = new Point(1, 1), q:Point = p;
			q.x = 5;
			p = new Point(2, 2);
			return p.x + " " + q.x + " " + (p == q);
		}

		private static function closed():Function
		{
			var p:Point = new Point(1, 1);
			return function():Number
			{
				p.x++;
				return p.x;
			};
		}

		private static function maybe(yes:Boolean):String
		{
			var p:Point;
			if (yes)
			{
				p = new Point(4, 5);
			}
			return p == null ? "none" : p.x + "," + p.y;
		}

		private static function tried():String
		{
			var q:Point = new Point(1, 1);
			try
			{
				q = new Point(8, 9);
				q.x++;
				throw new Error("out");
			}
			catch (e:Error)
			{
				return e.message + " " + q.x;
			}
			return "";
		}

		private static function deep(k:int):Number
		{
			var p:Point = new Point(k, k);
			var below:Number = k > 0 ? deep(k - 1) : 0;
			return p.x + below;
		}

		private static function colour():String
		{
			var c:ColorTransform = new ColorTransform(1, 0.5, 1, 1, 10);
			c.concat(new ColorTransform(0.5, 1, 1, 1, 4));
			return c.redMultiplier + " " + c.greenMultiplier + " " + c.redOffset;
		}

		public static function run():void
		{
			trace(fields(1), again(1), matrix(2));
			trace(rects(), colour(), maybe(true), maybe(false), tried(), deep(4));
			var p:Point = returned(), q:Point = returned();
			q.x = 1;
			trace(p, q);
			stored();
			trace(kept);
			var a:Array = listed();
			trace(a[0], a[1], a[2]);
			var f:Function = closed(), g:Function = closed();
			f();
			trace(f(), g(), twoNames());
			trace(Point.distance(new Point(n(), n()), new Point(n(), n())), Point.interpolate(new Point(1, 1), new Point(3, 5), 0.5).y,
				Point.polar(2, 0).x);
		}
	}
}
