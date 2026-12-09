package
{
	// A comma expression's value is its last part, but every part runs: (f(), o.g)() calls f, then
	// o.g. A call through a comma must not be read as a plain o.g() (emit x_Comma passes the last
	// part's kind on, and the call took the dynamic site or method from it alone).
	public class T_CommaCall
	{
		public static var n:int = 0;

		public static function bump():int
		{
			n++;
			return n;
		}

		public function hit():int
		{
			return 7;
		}

		public static function run():void
		{
			var o:Object = {f: function():int { return 5; }};
			var c:T_CommaCall = new T_CommaCall();
			trace((bump(), o.f)());
			trace((bump(), c.hit)());
			trace(n);
		}
	}
}
