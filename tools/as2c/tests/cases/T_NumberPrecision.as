package
{
	// Number.toPrecision and Number.toExponential were not translated (2026-12-16): a typed call failed as
	// "method call on null" and stopped the program, an untyped one gave undefined. Expected: ECMA-262
	// 15.7.4.6 / 15.7.4.7, as Flash Player. No value here is an exact tie (printf and Flash round those
	// differently). toExponential() with no argument is toExponential(0) in Flash Player: its Number.as has
	// 0 as the default, not ECMA's undefined (Tamarin bug 478804: (77.1234).toExponential() is not 7.71234e+1).
	public class T_NumberPrecision
	{
		public static function run():void
		{
			trace((1234.5678).toPrecision(6), (0.00012345).toPrecision(2), (123456).toPrecision(2), (0.0000001234).toPrecision(2));
			trace((1.5).toPrecision(5), (99.99).toPrecision(3), (-0).toPrecision(3), (42).toPrecision());
			trace((123.456).toExponential(2), (0.0002468).toExponential(1), (5).toExponential(), (123456).toExponential());
			trace((0.1).toExponential(), (-1.5e300).toExponential(3), (1 / 0).toPrecision(3), (0 / 0).toExponential(2));
			var i:int = 1234;
			var n:Number = -98.7654;
			trace(i.toPrecision(2), n.toPrecision(4), n.toExponential(0));
			var u:* = 3.14159;
			trace(u.toPrecision(3), u.toExponential(1), u.toPrecision());
			trace(u.toExponential(), (123456).toExponential());
		}
	}
}
