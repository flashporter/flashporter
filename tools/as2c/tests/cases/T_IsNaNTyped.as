package
{
	// 2026-12-16, found by reading the translator (no game showed it yet): isNaN / isFinite of an int or null. The
	// argument was converted to Number by leaving it as it was (an int stays an int in C, null became 0), and C's
	// isnan / isfinite take only a floating-point value: gcc refused the generated C ("non-floating-point argument
	// in call to function '__builtin_isnan'"). uint and Boolean were already cast. Flash converts the argument with
	// Number(): null is 0, true is 1, undefined and "abc" are NaN.
	public class T_IsNaNTyped
	{
		public static function run():void
		{
			var i:int = 3;
			var u:uint = 4;
			var b:Boolean = true;
			var n:Number = 2.5;
			var str:* = "abc"; // untyped: a String literal is a compile error for a Number parameter in strict mode
			trace(isNaN(null), isNaN(5), isNaN(i), isNaN(u), isNaN(b), isNaN(n), isNaN(undefined), isNaN(str));
			trace(isFinite(null), isFinite(5), isFinite(i), isFinite(u), isFinite(b), isFinite(n), isFinite(1 / 0));
		}
	}
}
