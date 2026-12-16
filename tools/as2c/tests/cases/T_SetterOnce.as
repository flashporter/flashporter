package
{
	// 2026-12-16: a setter assignment used as a value: `r = o.p = next()`, `a.p = b.p = next()`, `r = ++o.p`,
	// `r = s += 1`. The setter returns nothing in C, so the value of the assignment was the assigned expression
	// written out a second time after the call: next() ran twice (`a.x = b.x = new Thing()` made two objects), and
	// `++o.p` / `o.p += 5` read the getter again after the setter had changed the value. AS3 evaluates the right
	// side once, and the value of the assignment is that value before the setter's coercion (ASC: dup, setproperty):
	// `n = o.p = 2.5` with an int setter gives 2.5. Found by reading the translator (no game showed it yet).
	public class T_SetterOnce
	{
		private var _p:int = 1;

		public function get p():int
		{
			return _p;
		}

		public function set p(v:int):void
		{
			_p = v * 2;
		}

		private static var _s:String = "";

		public static function get s():String
		{
			return _s;
		}

		public static function set s(v:String):void
		{
			_s = "[" + v + "]";
		}

		private static var _n:int = 3;

		public static function get n():int
		{
			return _n;
		}

		public static function set n(v:int):void
		{
			_n = v + 100;
		}

		private var _cb:Function;

		public function get cb():Function
		{
			return _cb;
		}

		public function set cb(v:Function):void
		{
			_cb = v;
		}

		public function handler():String
		{
			return "h" + _p;
		}

		private static var calls:int = 0;

		private static function next():int
		{
			calls++;
			return 10 * calls;
		}

		private static function word():String
		{
			calls++;
			return "w" + calls;
		}

		public static function run():void
		{
			var o:T_SetterOnce = new T_SetterOnce();
			var r:int = o.p = next();
			trace(r, o.p, calls);
			var o2:T_SetterOnce = new T_SetterOnce();
			o2.p = o.p = next();
			trace(o2.p, o.p, calls);
			var t:String = s = word();
			trace(t, s, calls);
			var v:T_SetterOnce = new T_SetterOnceSub();
			var r2:int = v.p = next(); // a virtual setter (overridden)
			trace(r2, v.p, calls);
			o.p = next(); // a statement: its value is not used
			trace(o.p, calls);
			o.p = 5;
			var pre:int = ++o.p; // 11 set: _p is 22
			trace(pre, o.p);
			var add:int = o.p += 5; // 27 set: _p is 54
			trace(add, o.p);
			var post:int = o.p++; // the old value
			trace(post, o.p);
			var sn:int = n += 1; // 4 set: _n is 104
			trace(sn, n);
			var num:Number = o.p = 2.5; // the value before the int setter's coercion
			trace(num, o.p);
			var fn:Function = o.cb = o.handler; // one closure: fn is the Function stored
			trace(fn == o.cb, fn());
			o.p += 1; // statements
			++o.p;
			o.p--;
			trace(o.p);
		}
	}
}

class T_SetterOnceSub extends T_SetterOnce
{
	override public function set p(v:int):void
	{
		super.p = v + 1;
	}
}
