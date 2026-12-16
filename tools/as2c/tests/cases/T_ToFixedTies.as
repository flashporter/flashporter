package
{
	// toFixed on an exact tie (2026-12-16): printf rounds it to the even digit, so (2.5).toFixed(0) gave "2" and
	// (0.125).toFixed(2) gave "0.12". ECMA-262 15.7.4.5 picks the larger n ("3", "0.13"), and -0.5 gives "-1".
	// 1.005 is no tie (its double is 1.00499...), so it stays "1.00".
	public class T_ToFixedTies
	{
		public static function run():void
		{
			trace((0.5).toFixed(0), (1.5).toFixed(0), (2.5).toFixed(0), (-0.5).toFixed(0), (-2.5).toFixed(0));
			trace((0.125).toFixed(2), (0.375).toFixed(2), (9.5).toFixed(0), (0.25).toFixed(1), (1.005).toFixed(2));
			var n:Number = 99.5;
			var u:* = -0.125;
			trace(n.toFixed(0), u.toFixed(2), (1000000000000000.25).toFixed(1), (0.4).toFixed(0), (3.25).toFixed(3));
		}
	}
}
