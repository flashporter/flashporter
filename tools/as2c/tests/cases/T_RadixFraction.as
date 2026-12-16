package
{
	// Number.toString(radix) with a fraction (2026-12-16, review R16-4): the fraction made it print in base 10,
	// so (3.75).toString(2) gave "3.75". Flash writes only the whole part in a radix other than 10 and drops the
	// fraction, and a Number between -1 and 1 is "0" without a sign: avmplus MathUtils::convertDoubleToStringRadix
	// ("It will not handle the fractional part"), and Ruffle's avm2/number_tostring test, whose output was
	// recorded in Flash Player, has (123.15).toString(2) "1111011", (123.15).toString(16) "7b" and
	// (1.2315e-8).toString(2) "0".
	public class T_RadixFraction
	{
		public static function run():void
		{
			var n:Number = 3.75;
			trace(n.toString(2), (0.5).toString(2), (-255.5).toString(16), (10.125).toString(8), (0.75).toString(4));
			var u:* = 1.0625;
			trace(u.toString(2), u.toString(16), (255).toString(16), (-8).toString(2), (2.5).toString(10));
			trace((123.15).toString(2), (123.15).toString(16), (-0.5).toString(16), (1.2315e-8).toString(2));
			trace((1 / 0).toString(2), (0 / 0).toString(16), (1e21 + 0.5).toString(2).length);
		}
	}
}
