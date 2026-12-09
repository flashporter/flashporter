package
{
	// Date written in AS3 (tools/as2c/lib/Date.as). Expected values: ECMA-262 day arithmetic (checked
	// with Python's calendar), Flash's toString form, with the console's time zone UTC.
	public class T_Date
	{
		public static function run():void
		{
			var d:Date = new Date(2026, 10, 19, 12, 30, 5, 7);
			trace(d.getTime(), d.getDay(), d.fullYear, d.month, d.date, d.hours, d.minutes, d.seconds, d.milliseconds);
			trace(Date.UTC(2000, 0, 1), new Date(0).toString(), new Date(0).toUTCString());
			var o:Date = new Date(2026, 12, 1);
			trace(o.getFullYear(), o.getMonth(), new Date(2024, 1, 29).getDate(), new Date(2023, 1, 29).getMonth());
			trace(Date.parse("2026/11/19 12:30:05"), Date.parse("Nov 19 2026 12:30:05"), isNaN(Date.parse("nonsense")));
			var j:Date = new Date(2026, 0, 31);
			j.setDate(32);
			trace(j.getMonth(), j.getDate(), j.setHours(25), j.getDay());
			var now:Date = new Date();
			trace(now.fullYear >= 2024, now.getTimezoneOffset(), new Date(99, 0).getFullYear(), new Date(NaN).toString());
			trace(new Date(NaN).toDateString(), new Date(NaN).toTimeString());
			// ISO 8601 dates
			trace(Date.parse("1970-01-01T00:00:00Z"), Date.parse("1970-01-01T01:00:00+01:00"), Date.parse("2000-01-01") == Date.UTC(2000, 0, 1));
			// the UTC property setters
			var utc:Date = new Date(0);
			utc.fullYearUTC = 1990;
			trace(utc.fullYearUTC, utc.getUTCFullYear());
			trace(new Date(5) < new Date(6), new Date(7).valueOf() + 1);
		}
	}
}
