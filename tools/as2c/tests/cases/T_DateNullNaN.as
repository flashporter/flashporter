package
{
	// new Date(null) is the time 0 (ECMA-262 15.9.3.2: null is the number 0), and a month given as NaN makes
	// an invalid date (DATE_AUDIT D-01, D-02). Both were read as arguments left out: now, and the time 2020.
	public class T_DateNullNaN
	{
		public static function run():void
		{
			trace(new Date(null).getTime());
			trace(new Date(2020, NaN, 1).getTime(), new Date(2020, 0, NaN).getTime());
			var m:Number = NaN;
			trace(isNaN(new Date(2020, m).time));
			trace(new Date(2020, 1, 29).date, new Date(0).getTime(), new Date("Thu Jan 1 00:00:00 GMT+0000 1970").getTime());
			var now:Number = new Date().getTime();
			trace(now > 1e12, new Date(99, 0).getFullYear());
		}
	}
}
