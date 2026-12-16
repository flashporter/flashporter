package
{
	// 2026-12-16, found by reading the translator (no game showed it yet): parentheses around an expression whose
	// translation carries its origin: a setter assignment used as a value (`r = (o.p = 5)`: the value set is read
	// after the setter call), a dynamic member called (`(d.f)()`) and an XML child list indexed (`(x.item)[1]`).
	// The parentheses kept the expression's kind but dropped the origin, and the translator crashed on the whole
	// class ("'NoneType' object has no attribute 'ct'", "cannot unpack non-iterable NoneType object"). In AS3 the
	// value of an assignment is the value assigned, not what the getter reads afterwards. A method in parentheses
	// (`f = (o.m)`) gave C that did not compile, and its call (`(o.m)()`) was left untranslated (undefined).
	public class T_ParenValue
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

		private var k:String = "k";

		public function m():String
		{
			return "m" + k;
		}

		public static function run():void
		{
			var o:T_ParenValue = new T_ParenValue();
			var r:int = (o.p = 5);
			trace(r, o.p);
			var t:String = (s = "a") + "!";
			trace(t, s);
			trace((o.p = 7) + 1, o.p);
			var d:Object = {f: function():String { return "called"; }};
			trace((d.f)());
			var x:XML = <r><item>a</item><item>b</item></r>;
			trace((x.item)[1], (x.item).length());
			trace((o.m)(), ((o.m))());
			var f:Function = (o.m);
			trace(f());
		}
	}
}
