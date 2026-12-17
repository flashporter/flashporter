package {
	// Date.parse of the word form, as Flash reads it (the cases of Ruffle's avm2/date_parse): a GMT zone, a two-digit
	// year, words in any order, "Apr/03/1988", AM / PM, and NaN for an unknown word or a part given twice
	public class T_DateParseWords {
		private static function show(s:String):void {
			var t:Number = Date.parse(s);
			if (isNaN(t)) {
				trace(s, "-> NaN");
				return;
			}
			var d:Date = new Date(t);
			trace(s, "->", d.fullYearUTC, d.monthUTC, d.dateUTC, d.dayUTC, d.hoursUTC, d.minutesUTC, d.secondsUTC);
		}

		public static function run():void {
			show("Wed Apr 12 15:30:17 2006 GMT-0700");
			show("Wed Apr 12 15:30:17 2006 GMT+0700");
			show("Sat Apr 30 1974");
			show("1999 Mon Sun Sat Apr 30 15:30:17");
			show("Apr/03/1988 15:30:17");
			show("15:30:17    Apr/03/1988   ");
			show("Sat Apr 30 77");
			show("Sat Jan Oct 30 77");
			show("Mar 5 2010 3:04 PM");
			show("Mar 5 2010 12:04 AM");
			show("12/25/2009");
			show("2009/12/25 10:00");
			show("Wed Apr 12 15:30:17 GMT-0700");
			show("Wed 12 15:30:17 GMT-0700 2006");
			show("Sat Jan 30");
			show("Sat Jan 70 77");
			show("Sat Jan 30 random 77");
			show("Sat Jan 30 77 Apr/03/1988");
			show("Sat Jan 30 77 GMT-0700 GMT-0800");
			var back:Date = new Date(Date.UTC(2004, 6, 9, 8, 7, 6));
			trace(Date.parse(back.toString()) == back.time, Date.parse(back.toUTCString()) == back.time);
		}
	}
}
