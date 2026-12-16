package
{
	// Number.toString(radix) with a fraction (2026-12-16, review R16-4): the fraction made it print in base 10,
	// so (3.75).toString(2) gave "3.75". The digits after the point are now written in the radix too.
	// UNSURE: the fractional digits follow ECMA-262 / JavaScript engines; not checked in a Flash Player. Only
	// fractions that end in the radix are traced (a radix like 3 stops at the Number's precision).
	public class T_RadixFraction
	{
		public static function run():void
		{
			var n:Number = 3.75;
			trace(n.toString(2), (0.5).toString(2), (-255.5).toString(16), (10.125).toString(8), (0.75).toString(4));
			var u:* = 1.0625;
			trace(u.toString(2), u.toString(16), (255).toString(16), (-8).toString(2), (2.5).toString(10));
			trace((0.1).toString(3).length > 3, (1 / 0).toString(2), (0 / 0).toString(16), (1e21 + 0.5).toString(2).length);
		}
	}
}
