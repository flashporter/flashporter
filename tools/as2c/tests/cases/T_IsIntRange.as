package
{
	// `is int` and `as int` on Numbers outside int's range (audit CODE_REVIEW_AS3_2026-12-08 L3). The engine cast them
	// to int32_t before checking the range, which C leaves undefined; the answers here are Flash's.
	public class T_IsIntRange
	{
		public static function run():void
		{
			var values:Array = [NaN, Infinity, -Infinity, 3e9, -3e9, 2147483648, -2147483649, 2147483647, -2147483648, 1.5, 7];
			var isLine:Array = [];
			var asLine:Array = [];
			for each (var v:* in values) {
				isLine.push(v is int);
				asLine.push(String(v as int));
			}
			trace(isLine.join(" "));
			trace(asLine.join(" "));
			var t:Class = int;
			var big:* = 1e300;
			trace(big is t, Infinity is t, 12 is t);
		}
	}
}
