package
{
	// toFixed with fewer than 0 or more than 20 digits (2026-12-16, review CODE_REVIEW_AS3 L4): the count was
	// clamped to 0 .. 20, so (1.5).toFixed(25) printed 20 decimals. Flash throws RangeError #1002 (ECMA-262
	// 15.7.4.5), before it looks at the number, so NaN.toFixed(21) throws too.
	public class T_ToFixedRange
	{
		private static function fixed(n:Number, d:int):String
		{
			try {
				return n.toFixed(d);
			} catch (e:RangeError) {
				return "RangeError " + e.errorID;
			}
			return "none";
		}

		public static function run():void
		{
			trace(fixed(1.5, 21), fixed(1.5, -1), fixed(0 / 0, 21), fixed(1e21, 30));
			trace(fixed(1.5, 0), fixed(0.25, 20), fixed(0 / 0, 2));
			var u:* = 2.5;
			try {
				trace(u.toFixed(99));
			} catch (e:Error) {
				trace(e is RangeError, e.message.substr(0, 11));
			}
		}
	}
}
