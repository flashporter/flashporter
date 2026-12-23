// flash.globalization.DateTimeFormatter: dates and times as a country writes them (LocaleData), or by a pattern of letters:
// G era, y year, M month, d day, E weekday, D day of the year, Q quarter, a am/pm, h H K k hour, m minute, s second, S millisecond,
// z Z zone; text between ' stays as it is.
package flash.globalization
{
	public final class DateTimeFormatter
	{
		private var _dateStyle:String;
		private var _timeStyle:String;
		private var _pattern:String;
		private var _requested:String;
		private var _data:Array;
		private var _status:String;

		public function get requestedLocaleIDName():String { return _requested; }
		public function get actualLocaleIDName():String { return _data[0]; }
		public function get lastOperationStatus():String { return _status; }
		public static function getAvailableLocaleIDNames():Vector.<String> { return LocaleData.names(); }

		private function open(name:String):void
		{
			if (name == null)
				throw new TypeError("Error #2007: Parameter requestedLocaleIDName must be non-null.", 2007);
			_requested = name;
			_data = LocaleData.find(name);
			_status = LocaleData.status(name, _data);
		}

		public function DateTimeFormatter(requestedLocaleIDName:String, dateStyle:String = "long", timeStyle:String = "long")
		{
			open(requestedLocaleIDName);
			var was:String = _status;
			setDateTimeStyles(dateStyle, timeStyle);
			_status = was;
		}

		public function getDateStyle():String { return _dateStyle; }
		public function getTimeStyle():String { return _timeStyle; }
		public function getDateTimePattern():String { return _pattern; }
		public function getFirstWeekday():int { return _data[10]; }

		// long, medium, short or none each
		public function setDateTimeStyles(dateStyle:String, timeStyle:String):void
		{
			var d:int = [DateTimeStyle.LONG, DateTimeStyle.MEDIUM, DateTimeStyle.SHORT, DateTimeStyle.NONE].indexOf(dateStyle);
			var t:int = [DateTimeStyle.LONG, DateTimeStyle.MEDIUM, DateTimeStyle.SHORT, DateTimeStyle.NONE].indexOf(timeStyle);
			if (d < 0 || t < 0)
				throw new ArgumentError("Error #2008: Parameter " + (d < 0 ? "dateStyle" : "timeStyle") + " must be one of the accepted values.", 2008);
			_dateStyle = dateStyle;
			_timeStyle = timeStyle;
			_pattern = (d < 3 ? _data[3 + d] : "") + (d < 3 && t < 3 ? " " : "") + (t < 3 ? _data[t == 0 ? 6 : 7] : "");
			_status = LastOperationStatus.NO_ERROR;
		}

		public function setDateTimePattern(pattern:String):void
		{
			if (pattern == null)
				throw new TypeError("Error #2007: Parameter pattern must be non-null.", 2007);
			_dateStyle = _timeStyle = DateTimeStyle.CUSTOM;
			_pattern = pattern;
			_status = LastOperationStatus.NO_ERROR;
		}

		private static function list(words:Array):Vector.<String>
		{
			var out:Vector.<String> = new Vector.<String>();
			for each (var w:String in words)
				out.push(w);
			return out;
		}

		public function getMonthNames(nameStyle:String = "full", context:String = "standalone"):Vector.<String>
		{
			return list(LocaleData.words(_data, nameStyle != DateTimeNameStyle.FULL ? 1 : context == DateTimeNameContext.FORMAT ? 4 : 0));
		}

		public function getWeekdayNames(nameStyle:String = "full", context:String = "standalone"):Vector.<String>
		{
			return list(LocaleData.words(_data, nameStyle != DateTimeNameStyle.FULL ? 3 : 2));
		}

		public function format(dateTime:Date):String { return write(dateTime, false); }
		public function formatUTC(dateTime:Date):String { return write(dateTime, true); }

		private static function wide(value:int, digits:int):String
		{
			var out:String = String(value);
			while (out.length < digits)
				out = "0" + out;
			return out;
		}

		private function write(d:Date, utc:Boolean):String
		{
			var out:String = "";
			for (var i:int = 0; i < _pattern.length;) {
				var c:String = _pattern.charAt(i), n:int = 1;
				if (c == "'") {
					// ('' is a ' itself, in such a text too)
					if (_pattern.charAt(i + 1) == "'") {
						out += "'";
						i += 2;
						continue;
					}
					for (i++; i < _pattern.length && (_pattern.charAt(i) != "'" || _pattern.charAt(i + 1) == "'"); i++) {
						out += _pattern.charAt(i);
						if (_pattern.charAt(i) == "'")
							i++;
					}
					i++;
					continue;
				}
				while (_pattern.charAt(i + n) == c)
					n++;
				out += "GyMdEDQahHKkmsSzZ".indexOf(c) >= 0 ? field(d, utc, c, n) : _pattern.substr(i, n);
				i += n;
			}
			return out;
		}

		private function field(d:Date, utc:Boolean, c:String, n:int):String
		{
			var year:int = utc ? d.fullYearUTC : d.fullYear, month:int = utc ? d.monthUTC : d.month, hours:int = utc ? d.hoursUTC : d.hours;
			switch (c) {
			case "G": return year > 0 ? "AD" : "BC";
			case "y": return n == 2 ? wide(year % 100, 2) : wide(year, n);
			case "M": return n > 2 ? LocaleData.words(_data, n == 3 ? 1 : 4)[month] : wide(month + 1, n);
			case "d": return wide(utc ? d.dateUTC : d.date, n);
			case "E": return LocaleData.words(_data, n > 3 ? 2 : 3)[utc ? d.dayUTC : d.day];
			case "D": return wide(1 + Math.round((Date.UTC(year, month, utc ? d.dateUTC : d.date) - Date.UTC(year, 0, 1)) / 86400000), n);
			case "Q": return n > 2 ? "Q" + (int(month / 3) + 1) : wide(month / 3 + 1, n);
			case "a": return _data[hours < 12 ? 8 : 9];
			case "h": return wide(hours % 12 == 0 ? 12 : hours % 12, n);
			case "H": return wide(hours, n);
			case "K": return wide(hours % 12, n);
			case "k": return wide(hours == 0 ? 24 : hours, n);
			case "m": return wide(utc ? d.minutesUTC : d.minutes, n);
			case "s": return wide(utc ? d.secondsUTC : d.seconds, n);
			case "S": return wide(utc ? d.millisecondsUTC : d.milliseconds, n);
			default: // z, Z
				var east:int = utc ? 0 : -d.timezoneOffset, by:int = Math.abs(east);
				var zone:String = (east < 0 ? "-" : "+") + wide(by / 60, 2) + (c == "z" ? ":" : "") + wide(by % 60, 2);
				return c == "z" ? (east == 0 ? "GMT" : "GMT" + zone) : zone;
			}
		}
	}
}
