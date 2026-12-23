// The AS3 top-level Date written in AS3 (ECMA-262 15.9 day / time arithmetic). The clock comes from
// the engine (NativeClock.now: milliseconds since 1970 UTC). ADAPTATION: the console has no time zone;
// local time is UTC (getTimezoneOffset() is 0).
package
{
	public dynamic class Date
	{
		private static const MS_PER_DAY:Number = 86400000;
		private static const DAYS:Array = ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"];
		private static const MONTHS:Array = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];

		private var _t:Number;

		public function Date(yearOrTimevalue:* = undefined, month:* = undefined, date:Number = 1, hour:Number = 0, minute:Number = 0,
			second:Number = 0, millisecond:Number = 0)
		{
			// a month left out is undefined, so a month given as NaN (new Date(2020, NaN, 1)) makes an invalid
			// date, and new Date(null) is the time 0, as in Flash (ECMA-262 15.9.3); both were taken for the
			// arguments left out: the time 2020 and now (DATE_AUDIT D-01, D-02). ADAPTATION: new Date(undefined)
			// is still now (Flash: an invalid date). (By the values: reading arguments.length here exposed an
			// as3_argc quirk in a compound expression.)
			if (yearOrTimevalue === undefined && month === undefined)
				_t = NativeClock.now();
			else if (month === undefined) {
				if (yearOrTimevalue is String)
					_t = parse(String(yearOrTimevalue));
				else
					_t = timeClip(Number(yearOrTimevalue));
			} else {
				var y:Number = Number(yearOrTimevalue);
				if (y >= 0 && y <= 99 && y == Math.floor(y))
					y += 1900;
				_t = timeClip(makeDate(makeDay(y, Number(month), date), makeTime(hour, minute, second, millisecond)));
			}
		}

		// ---- ECMA-262 15.9.1 ------------------------------------------------------------------------
		private static function floorDiv(a:Number, b:Number):Number { return Math.floor(a / b); }
		private static function dayNumber(t:Number):Number { return floorDiv(t, MS_PER_DAY); }
		private static function timeWithinDay(t:Number):Number { var r:Number = t % MS_PER_DAY; return r < 0 ? r + MS_PER_DAY : r; }
		private static function daysInYear(y:Number):Number { return (y % 4 != 0) ? 365 : (y % 100 != 0) ? 366 : (y % 400 != 0) ? 365 : 366; }
		private static function dayFromYear(y:Number):Number { return 365 * (y - 1970) + floorDiv(y - 1969, 4) - floorDiv(y - 1901, 100) + floorDiv(y - 1601, 400); }
		private static function timeFromYear(y:Number):Number { return MS_PER_DAY * dayFromYear(y); }

		private static function yearFromTime(t:Number):Number
		{
			var y:Number = Math.floor(t / (MS_PER_DAY * 365.2425)) + 1970;
			while (timeFromYear(y) > t) y--;
			while (timeFromYear(y + 1) <= t) y++;
			return y;
		}

		private static function inLeapYear(t:Number):Boolean { return daysInYear(yearFromTime(t)) == 366; }
		private static function dayWithinYear(t:Number):Number { return dayNumber(t) - dayFromYear(yearFromTime(t)); }

		private static function monthStart(m:int, leap:Boolean):int
		{
			var starts:Array = [0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365];
			return starts[m] + (leap && m >= 2 ? 1 : 0);
		}

		private static function monthFromTime(t:Number):Number
		{
			var d:Number = dayWithinYear(t);
			var leap:Boolean = inLeapYear(t);
			for (var m:int = 0; m < 11; m++)
				if (d < monthStart(m + 1, leap))
					return m;
			return 11;
		}

		private static function dateFromTime(t:Number):Number { return dayWithinYear(t) - monthStart(monthFromTime(t), inLeapYear(t)) + 1; }
		private static function weekDay(t:Number):Number { var w:Number = (dayNumber(t) + 4) % 7; return w < 0 ? w + 7 : w; }
		private static function hourFromTime(t:Number):Number { return Math.floor(timeWithinDay(t) / 3600000); }
		private static function minFromTime(t:Number):Number { return Math.floor(timeWithinDay(t) / 60000) % 60; }
		private static function secFromTime(t:Number):Number { return Math.floor(timeWithinDay(t) / 1000) % 60; }
		private static function msFromTime(t:Number):Number { return timeWithinDay(t) % 1000; }

		private static function makeTime(h:Number, m:Number, s:Number, ms:Number):Number
		{
			if (!isFinite(h) || !isFinite(m) || !isFinite(s) || !isFinite(ms))
				return NaN;
			return int(h) * 3600000 + int(m) * 60000 + int(s) * 1000 + int(ms);
		}

		private static function makeDay(year:Number, month:Number, date:Number):Number
		{
			if (!isFinite(year) || !isFinite(month) || !isFinite(date))
				return NaN;
			year = Math.floor(year);
			month = Math.floor(month);
			var y:Number = year + floorDiv(month, 12);
			var mn:Number = month % 12;
			if (mn < 0)
				mn += 12;
			return dayFromYear(y) + monthStart(mn, daysInYear(y) == 366) + Math.floor(date) - 1;
		}

		private static function makeDate(d:Number, time:Number):Number { return d * MS_PER_DAY + time; }

		private static function timeClip(t:Number):Number
		{
			if (!isFinite(t) || Math.abs(t) > 8.64e15)
				return NaN;
			return t < 0 ? Math.ceil(t) : Math.floor(t);
		}

		// ---- static ----------------------------------------------------------------------------------
		public static function UTC(year:Number, month:Number, date:Number = 1, hour:Number = 0, minute:Number = 0, second:Number = 0, millisecond:Number = 0):Number
		{
			if (year >= 0 && year <= 99 && year == Math.floor(year))
				year += 1900;
			return timeClip(makeDate(makeDay(year, month, date), makeTime(hour, minute, second, millisecond)));
		}

		// the forms toString / toUTCString write, "YYYY/MM/DD [HH:MM[:SS]]" and "Mon DD YYYY [HH:MM:SS]"
		public static function parse(s:String):Number
		{
			// ISO 8601 too: "YYYY-MM-DD", "YYYY-MM-DDThh:mm[:ss[.mmm]]", a "Z" or +hh:mm / -hh:mm zone
			if (s.length >= 10 && s.charAt(4) == "-" && s.charAt(7) == "-") {
				var yy:Number = Number(s.substring(0, 4)), mo:Number = Number(s.substring(5, 7)) - 1, dd:Number = Number(s.substring(8, 10));
				var hh:Number = 0, mm:Number = 0, ss:Number = 0, ms:Number = 0, zone:Number = 0;
				var rest:String = s.substring(10);
				if (rest.charAt(0) == "T" || rest.charAt(0) == " ")
					rest = rest.substring(1);
				if (rest.length > 0) {
					var plus:int = rest.lastIndexOf("+"), minus:int = rest.lastIndexOf("-"), zAt:int = rest.indexOf("Z");
					var zoneAt:int = zAt >= 0 ? zAt : plus > 0 ? plus : minus > 0 ? minus : -1;
					var timePart:String = zoneAt >= 0 ? rest.substring(0, zoneAt) : rest;
					if (zoneAt >= 0 && rest.charAt(zoneAt) != "Z") {
						var zp:Array = rest.substring(zoneAt + 1).split(":");
						zone = (Number(zp[0]) * 60 + (zp.length > 1 ? Number(zp[1]) : 0)) * (rest.charAt(zoneAt) == "-" ? -1 : 1);
					}
					var tp:Array = timePart.split(":");
					hh = Number(tp[0]);
					mm = tp.length > 1 ? Number(tp[1]) : 0;
					ss = tp.length > 2 ? Number(tp[2]) : 0;
					ms = Math.round((ss - Math.floor(ss)) * 1000);
					ss = Math.floor(ss);
				}
				return timeClip(makeDate(makeDay(yy, mo, dd), makeTime(hh, mm, ss, ms)) - zone * 60000);
			}
			// the other form, as Flash reads it (Ruffle's avm2/date_parse): words in any order. A month's name
			// (a later one wins), a day's name (left out), a day and a year (the first number up to 31 is the day,
			// a year under 100 is 19xx), "h:m[:s]", "m/d/y" or "y/m/d" (or "Apr/03/1988"), AM / PM, and
			// "GMT" or "UTC" with a zone "+hhmm" / "-hhmm" (the time is then that zone's). Any other word, a second
			// day, year, time or zone, or no month, day or year: NaN. The zone was left out, "77" was the year
			// 77, and a word such as "random" was skipped
			var words:Array = s.split(",").join(" ").split("\t").join(" ").split(" ");
			var y:Number = NaN, m:Number = NaN, d:Number = NaN, h:Number = NaN, mi:Number = 0, se:Number = 0;
			var zone:Number = NaN, half:int = 0;
			for (var i:int = 0; i < words.length; i++) {
				var w:String = words[i];
				if (w.length == 0)
					continue;
				if (w.indexOf("/") > 0) {
					var p:Array = w.split("/");
					var allNumbers:Boolean = true;
					for (var j:int = 0; j < p.length; j++)
						if (p[j].length == 0 || isNaN(Number(p[j])))
							allNumbers = false;
					if (!allNumbers) {
						// "Apr/03/1988": its parts are words
						for (j = p.length - 1; j >= 0; j--)
							words.splice(i + 1, 0, p[j]);
						continue;
					}
					if (p.length != 3 || !isNaN(y) || !isNaN(d))
						return NaN;
					if (Number(p[0]) > 31) { y = Number(p[0]); m = Number(p[1]) - 1; d = Number(p[2]); }
					else { m = Number(p[0]) - 1; d = Number(p[1]); y = Number(p[2]); }
					continue;
				}
				if (w.indexOf(":") > 0) {
					if (!isNaN(h))
						return NaN;
					var tp:Array = w.split(":");
					h = Number(tp[0]);
					mi = Number(tp[1]);
					se = tp.length > 2 ? Number(tp[2]) : 0;
					if (tp.length > 3 || isNaN(h) || isNaN(mi) || isNaN(se))
						return NaN;
					continue;
				}
				var num:Number = Number(w);
				if (!isNaN(num)) {
					if (isNaN(d) && num <= 31)
						d = num;
					else if (isNaN(y))
						y = num;
					else
						return NaN;
					continue;
				}
				var up:String = w.toUpperCase();
				if (up.substr(0, 3) == "GMT" || up.substr(0, 3) == "UTC") {
					if (!isNaN(zone))
						return NaN;
					var z:String = w.substring(3);
					if (z.length == 0) {
						zone = 0;
					} else {
						var sign:String = z.charAt(0), digits:String = z.substring(1).split(":").join("");
						if ((sign != "+" && sign != "-") || digits.length == 0 || digits.length > 4 || isNaN(Number(digits)))
							return NaN;
						var zn:Number = Number(digits);
						zone = (digits.length <= 2 ? zn * 60 : Math.floor(zn / 100) * 60 + zn % 100) * (sign == "-" ? -1 : 1);
					}
					continue;
				}
				if (up == "AM" || up == "PM") {
					half = up == "AM" ? 1 : 2;
					continue;
				}
				var name:String = up.charAt(0) + w.substr(1, 2).toLowerCase();
				var mon:int = MONTHS.indexOf(name);
				if (mon >= 0) {
					m = mon;
					continue;
				}
				if (DAYS.indexOf(name) >= 0)
					continue;
				return NaN;
			}
			if (isNaN(y) || isNaN(m) || isNaN(d))
				return NaN;
			if (y >= 0 && y < 100)
				y += 1900;
			if (isNaN(h))
				h = 0;
			if (half != 0) {
				if (h < 1 || h > 12)
					return NaN;
				h = h % 12 + (half == 2 ? 12 : 0);
			}
			return timeClip(makeDate(makeDay(y, m, d), makeTime(h, mi, se, 0)) - (isNaN(zone) ? 0 : zone * 60000));
		}

		// ---- reading ---------------------------------------------------------------------------------
		public function getTime():Number { return _t; }
		public function valueOf():Number { return _t; }
		public function getTimezoneOffset():Number { return 0; }
		public function getFullYear():Number { return isNaN(_t) ? NaN : yearFromTime(_t); }
		public function getMonth():Number { return isNaN(_t) ? NaN : monthFromTime(_t); }
		public function getDate():Number { return isNaN(_t) ? NaN : dateFromTime(_t); }
		public function getDay():Number { return isNaN(_t) ? NaN : weekDay(_t); }
		public function getHours():Number { return isNaN(_t) ? NaN : hourFromTime(_t); }
		public function getMinutes():Number { return isNaN(_t) ? NaN : minFromTime(_t); }
		public function getSeconds():Number { return isNaN(_t) ? NaN : secFromTime(_t); }
		public function getMilliseconds():Number { return isNaN(_t) ? NaN : msFromTime(_t); }
		public function getUTCFullYear():Number { return getFullYear(); }
		public function getUTCMonth():Number { return getMonth(); }
		public function getUTCDate():Number { return getDate(); }
		public function getUTCDay():Number { return getDay(); }
		public function getUTCHours():Number { return getHours(); }
		public function getUTCMinutes():Number { return getMinutes(); }
		public function getUTCSeconds():Number { return getSeconds(); }
		public function getUTCMilliseconds():Number { return getMilliseconds(); }

		// ---- writing (each returns the new time) -----------------------------------------------------
		public function setTime(t:Number):Number { return _t = timeClip(t); }

		private function setParts(y:Number, mo:Number, d:Number, h:Number, mi:Number, s:Number, ms:Number):Number
		{
			return _t = timeClip(makeDate(makeDay(y, mo, d), makeTime(h, mi, s, ms)));
		}

		public function setFullYear(year:Number, month:Number = NaN, day:Number = NaN):Number
		{
			var t:Number = isNaN(_t) ? 0 : _t;
			return setParts(year, isNaN(month) ? monthFromTime(t) : month, isNaN(day) ? dateFromTime(t) : day,
				hourFromTime(t), minFromTime(t), secFromTime(t), msFromTime(t));
		}

		public function setMonth(month:Number, day:Number = NaN):Number
		{
			return setParts(yearFromTime(_t), month, isNaN(day) ? dateFromTime(_t) : day, hourFromTime(_t), minFromTime(_t), secFromTime(_t), msFromTime(_t));
		}

		public function setDate(day:Number):Number
		{
			return setParts(yearFromTime(_t), monthFromTime(_t), day, hourFromTime(_t), minFromTime(_t), secFromTime(_t), msFromTime(_t));
		}

		public function setHours(hour:Number, minute:Number = NaN, second:Number = NaN, millisecond:Number = NaN):Number
		{
			return setParts(yearFromTime(_t), monthFromTime(_t), dateFromTime(_t), hour, isNaN(minute) ? minFromTime(_t) : minute,
				isNaN(second) ? secFromTime(_t) : second, isNaN(millisecond) ? msFromTime(_t) : millisecond);
		}

		public function setMinutes(minute:Number, second:Number = NaN, millisecond:Number = NaN):Number
		{
			return setHours(hourFromTime(_t), minute, second, millisecond);
		}

		public function setSeconds(second:Number, millisecond:Number = NaN):Number
		{
			return setHours(hourFromTime(_t), minFromTime(_t), second, millisecond);
		}

		public function setMilliseconds(millisecond:Number):Number
		{
			return setHours(hourFromTime(_t), minFromTime(_t), secFromTime(_t), millisecond);
		}

		public function setUTCFullYear(year:Number, month:Number = NaN, day:Number = NaN):Number { return setFullYear(year, month, day); }
		public function setUTCMonth(month:Number, day:Number = NaN):Number { return setMonth(month, day); }
		public function setUTCDate(day:Number):Number { return setDate(day); }
		public function setUTCHours(hour:Number, minute:Number = NaN, second:Number = NaN, millisecond:Number = NaN):Number { return setHours(hour, minute, second, millisecond); }
		public function setUTCMinutes(minute:Number, second:Number = NaN, millisecond:Number = NaN):Number { return setMinutes(minute, second, millisecond); }
		public function setUTCSeconds(second:Number, millisecond:Number = NaN):Number { return setSeconds(second, millisecond); }
		public function setUTCMilliseconds(millisecond:Number):Number { return setMilliseconds(millisecond); }

		// ---- properties --------------------------------------------------------------------------------
		public function get time():Number { return _t; }
		public function set time(v:Number):void { setTime(v); }
		public function get fullYear():Number { return getFullYear(); }
		public function set fullYear(v:Number):void { setFullYear(v); }
		public function get month():Number { return getMonth(); }
		public function set month(v:Number):void { setMonth(v); }
		public function get date():Number { return getDate(); }
		public function set date(v:Number):void { setDate(v); }
		public function get day():Number { return getDay(); }
		public function get hours():Number { return getHours(); }
		public function set hours(v:Number):void { setHours(v); }
		public function get minutes():Number { return getMinutes(); }
		public function set minutes(v:Number):void { setMinutes(v); }
		public function get seconds():Number { return getSeconds(); }
		public function set seconds(v:Number):void { setSeconds(v); }
		public function get milliseconds():Number { return getMilliseconds(); }
		public function set milliseconds(v:Number):void { setMilliseconds(v); }
		public function get timezoneOffset():Number { return 0; }
		public function get fullYearUTC():Number { return getFullYear(); }
		public function set fullYearUTC(v:Number):void { setUTCFullYear(v); }
		public function get monthUTC():Number { return getMonth(); }
		public function set monthUTC(v:Number):void { setUTCMonth(v); }
		public function get dateUTC():Number { return getDate(); }
		public function set dateUTC(v:Number):void { setUTCDate(v); }
		public function get dayUTC():Number { return getDay(); }
		public function get hoursUTC():Number { return getHours(); }
		public function set hoursUTC(v:Number):void { setUTCHours(v); }
		public function get minutesUTC():Number { return getMinutes(); }
		public function set minutesUTC(v:Number):void { setUTCMinutes(v); }
		public function get secondsUTC():Number { return getSeconds(); }
		public function set secondsUTC(v:Number):void { setUTCSeconds(v); }
		public function get millisecondsUTC():Number { return getMilliseconds(); }
		public function set millisecondsUTC(v:Number):void { setUTCMilliseconds(v); }

		// ---- text (the forms Flash Player writes) ------------------------------------------------------
		private static function two(n:Number):String { return n < 10 ? "0" + n : String(n); }

		public function toTimeString():String
		{
			if (isNaN(_t))
				return "Invalid Date";
			return two(getHours()) + ":" + two(getMinutes()) + ":" + two(getSeconds()) + " GMT+0000";
		}

		public function toDateString():String
		{
			if (isNaN(_t))
				return "Invalid Date";
			return DAYS[getDay()] + " " + MONTHS[getMonth()] + " " + getDate() + " " + getFullYear();
		}

		public function toString():String
		{
			if (isNaN(_t))
				return "Invalid Date";
			return DAYS[getDay()] + " " + MONTHS[getMonth()] + " " + getDate() + " " + two(getHours()) + ":" + two(getMinutes()) + ":" +
				two(getSeconds()) + " GMT+0000 " + getFullYear();
		}

		public function toUTCString():String
		{
			if (isNaN(_t))
				return "Invalid Date";
			return DAYS[getDay()] + " " + MONTHS[getMonth()] + " " + getDate() + " " + two(getHours()) + ":" + two(getMinutes()) + ":" +
				two(getSeconds()) + " " + getFullYear() + " UTC";
		}

		public function toLocaleString():String { return toString(); }
		// JSON.stringify writes a Date as its toString() text (AS3 Date.toJSON; there is no toISOString in AS3)
		public function toJSON(k:String):* { return toString(); }
		public function toLocaleDateString():String { return toDateString(); }
		public function toLocaleTimeString():String { return two(getHours()) + ":" + two(getMinutes()) + ":" + two(getSeconds()); }
	}
}
