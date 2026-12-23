// flash.globalization.NumberFormatter: numbers as a country writes them (LocaleData).
package flash.globalization
{
	public final class NumberFormatter
	{
		public var decimalSeparator:String;
		public var groupingSeparator:String;
		public var groupingPattern:String = "3;*";
		public var digitsType:uint = NationalDigitsType.EUROPEAN;
		public var fractionalDigits:int = 2;
		public var leadingZero:Boolean = true;
		public var trailingZeros:Boolean = true;
		public var useGrouping:Boolean = true;
		public var negativeSymbol:String = "-";
		public var negativeNumberFormat:uint = 1; // 0 "(n)", 1 "-n", 2 "- n", 3 "n-", 4 "n -"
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

		public function NumberFormatter(requestedLocaleIDName:String)
		{
			open(requestedLocaleIDName);
			decimalSeparator = _data[1];
			groupingSeparator = _data[2];
		}

		private function write(value:Number, fraction:int):String
		{
			_status = LastOperationStatus.NO_ERROR;
			if (isNaN(value) || !isFinite(value))
				return String(value);
			var text:String = LocaleData.digits(value, fraction, decimalSeparator, useGrouping ? groupingSeparator : "", groupingPattern, leadingZero,
				trailingZeros, digitsType);
			// (-0.001 with two digits is 0.00, not -0.00)
			if (!(value < 0) || Number(value.toFixed(Math.max(0, Math.min(20, fraction)))) == 0)
				return text;
			return negativeNumberFormat == 0 ? "(" + text + ")" : negativeNumberFormat == 2 ? negativeSymbol + " " + text :
				negativeNumberFormat == 3 ? text + negativeSymbol : negativeNumberFormat == 4 ? text + " " + negativeSymbol : negativeSymbol + text;
		}

		public function formatNumber(value:Number):String { return write(value, fractionalDigits); }
		public function formatInt(value:int):String { return write(value, 0); }
		public function formatUint(value:uint):String { return write(value, 0); }

		// the first number in the text and where it is
		public function parse(parseString:String):NumberParseResult
		{
			for (var i:int = 0; i < parseString.length; i++) {
				var got:Array = LocaleData.read(parseString, i, decimalSeparator, groupingSeparator, digitsType);
				if (got == null)
					continue;
				var from:int = i, to:int = got[1], value:Number = got[0];
				while (from > 0 && parseString.charAt(from - 1) == " ")
					from--;
				if (from > 0 && parseString.charAt(from - 1) == negativeSymbol) {
					value = -value;
					from--;
				} else if (from > 0 && parseString.charAt(from - 1) == "(" && parseString.charAt(to) == ")") {
					value = -value;
					from--;
					to++;
				} else {
					from = i;
					if (parseString.substr(to).replace(" ", "").charAt(0) == negativeSymbol) {
						value = -value;
						to = parseString.indexOf(negativeSymbol, to) + 1;
					}
				}
				_status = LastOperationStatus.NO_ERROR;
				return new NumberParseResult(value, from, to);
			}
			_status = LastOperationStatus.PARSE_ERROR;
			return new NumberParseResult();
		}

		// the text is one number and nothing else, spaces aside
		public function parseNumber(parseString:String):Number
		{
			var got:NumberParseResult = parse(parseString);
			if (isNaN(got.value))
				return NaN;
			var around:String = parseString.substring(0, got.startIndex) + parseString.substring(got.endIndex);
			if (around.split(" ").join("") != "") {
				_status = LastOperationStatus.PARSE_ERROR;
				return NaN;
			}
			return got.value;
		}
	}
}
