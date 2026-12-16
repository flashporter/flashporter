package
{
	// Number.toPrecision and Number.toExponential were not translated (2026-12-16): a typed call failed as
	// "method call on null" and stopped the program, an untyped one gave undefined. Then (review of the same
	// day) they followed ECMA-262 with printf, where Flash Player does not. Expected: Flash Player's own output.
	// Its Number.as (avmplus core/Number.as) gives both a default of 0, so toExponential() is toExponential(0)
	// (Tamarin bug 478804) and toPrecision() throws RangeError #1002; only toPrecision(undefined) or (null)
	// gives String(n). NumberClass::_convert checks the count (1..21, 0..20) before NaN and Infinity.
	// MathUtils::convertDoubleToString writes the digits: toExponential cuts them, toPrecision rounds half up,
	// no exponent below 1 or for an exponent of 0, 0 is "1e-15" / "0.00e-16" / "0.0". Most lines are values
	// recorded from Flash Player in Ruffle's tests (number_toprecision, number_toexponential, int_toexponential,
	// number_convert_edge_cases, avmplus e15_7_4_6_1: (77.1234).toExponential() is "7e+1"); the carries
	// (99.99).toPrecision(3) "100.0" and (999995).toPrecision(5) "0.e+9" rest on the avmplus source (the
	// second also on Tamarin bug 442974), and the ties 2.5 / 0.125 on its "next digit > 4" rounding.
	public class T_NumberPrecision
	{
		private static function prec(n:Number, p:int):String
		{
			try {
				return n.toPrecision(p);
			} catch (e:RangeError) {
				return "RangeError " + e.errorID;
			}
			return "none";
		}

		private static function expo(n:Number, d:int):String
		{
			try {
				return n.toExponential(d);
			} catch (e:RangeError) {
				return "RangeError " + e.errorID;
			}
			return "none";
		}

		public static function run():void
		{
			trace((1234.5678).toPrecision(6), (0.00012345).toPrecision(2), (123456).toPrecision(2), (0.0000001234).toPrecision(2));
			trace((1.5).toPrecision(5), (99.99).toPrecision(3), (-0).toPrecision(3), (5.123456).toPrecision(21));
			trace((123.456).toExponential(2), (0.0002468).toExponential(1), (5).toExponential(), (123456).toExponential());
			trace((0.1).toExponential(), (-1.5e300).toExponential(3), (1 / 0).toPrecision(3), (0 / 0).toExponential(2));
			trace((77.1234).toExponential(), (123.15).toExponential(3), (0).toExponential(), (0).toExponential(2), (1).toExponential(1));
			trace((2.5).toPrecision(1), (0.125).toPrecision(2), (-2.5).toPrecision(1), (999995).toPrecision(5), (0).toPrecision(1));
			var i:int = 1234;
			var n:Number = -98.7654;
			trace(i.toPrecision(2), n.toPrecision(4), n.toExponential(0));
			trace(prec(42, 0), prec(42, 22), prec(0 / 0, 0), prec(1 / 0, 21), prec(42, 21));
			trace(expo(42, -1), expo(42, 21), expo(0 / 0, 21), expo(42, 20));
			try {
				trace(n.toPrecision());
			} catch (e:RangeError) {
				trace("RangeError", e.errorID, e.message.substr(0, 11));
			}
			var u:* = 3.14159;
			var none:* = null;
			trace(u.toPrecision(3), u.toExponential(1), u.toPrecision(undefined), u.toPrecision(null), n.toPrecision(none));
			trace(u.toExponential(), u.toExponential(undefined), (123456).toExponential());
			try {
				trace(u.toPrecision());
			} catch (e:Error) {
				trace(e is RangeError, e.errorID);
			}
		}
	}
}
