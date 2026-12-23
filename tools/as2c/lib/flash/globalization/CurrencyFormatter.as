// flash.globalization.CurrencyFormatter: money as a country writes it (LocaleData).
package flash.globalization
{
	public final class CurrencyFormatter
	{
		// n: the number, s: the currency's sign or code
		private static const POSITIVE:Array = ["sn", "ns", "s n", "n s"];
		private static const NEGATIVE:Array = ["(sn)", "-sn", "s-n", "sn-", "(ns)", "-ns", "n-s", "ns-", "-n s", "-s n", "n s-", "s n-", "s -n", "n- s", "(s n)", "(n s)"];

		public var decimalSeparator:String;
		public var groupingSeparator:String;
		public var groupingPattern:String = "3;*";
		public var digitsType:uint = NationalDigitsType.EUROPEAN;
		public var fractionalDigits:int = 2;
		public var leadingZero:Boolean = true;
		public var trailingZeros:Boolean = true;
		public var useGrouping:Boolean = true;
		public var negativeSymbol:String = "-";
		private var _iso:String;
		private var _symbol:String;
		private var _positive:uint;
		private var _negative:uint;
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

		public function CurrencyFormatter(requestedLocaleIDName:String)
		{
			open(requestedLocaleIDName);
			decimalSeparator = _data[1];
			groupingSeparator = _data[2];
			_iso = _data[11];
			_symbol = _data[12];
			_positive = _data[13];
			_negative = _data[14];
			if (_iso == "JPY")
				fractionalDigits = 0;
		}

		public function get currencyISOCode():String { return _iso; }
		public function get currencySymbol():String { return _symbol; }
		public function setCurrency(currencyISOCode:String, currencySymbol:String):void
		{
			_iso = currencyISOCode;
			_symbol = currencySymbol;
			_status = LastOperationStatus.NO_ERROR;
		}

		public function get positiveCurrencyFormat():uint { return _positive; }
		public function set positiveCurrencyFormat(value:uint):void { _positive = value < POSITIVE.length ? value : _positive; }
		public function get negativeCurrencyFormat():uint { return _negative; }
		public function set negativeCurrencyFormat(value:uint):void { _negative = value < NEGATIVE.length ? value : _negative; }

		// is the sign this locale writes that currency's own: "$" is not enough for a price in Canadian dollars
		public function formattingWithCurrencySymbolIsSafe(requestedISOCode:String):Boolean { return requestedISOCode == _iso; }

		public function format(value:Number, withCurrencySymbol:Boolean = false):String
		{
			var number:String = LocaleData.digits(value, fractionalDigits, decimalSeparator, useGrouping ? groupingSeparator : "", groupingPattern,
				leadingZero, trailingZeros, digitsType);
			var form:String = value < 0 ? NEGATIVE[_negative] : POSITIVE[_positive], out:String = "";
			for (var i:int = 0; i < form.length; i++) {
				var c:String = form.charAt(i);
				out += c == "n" ? number : c == "s" ? (withCurrencySymbol ? _symbol : _iso) : c == "-" ? negativeSymbol : c;
			}
			_status = LastOperationStatus.NO_ERROR;
			return out;
		}

		// "$1,000.50" -> 1000.5 and "$"
		public function parse(inputString:String):CurrencyParseResult
		{
			for (var i:int = 0; i < inputString.length; i++) {
				var got:Array = LocaleData.read(inputString, i, decimalSeparator, groupingSeparator, digitsType);
				if (got == null)
					continue;
				var around:String = inputString.substring(0, i) + inputString.substring(got[1]);
				var minus:Boolean = around.indexOf(negativeSymbol) >= 0 || around.indexOf("(") >= 0;
				around = around.split(negativeSymbol).join("").split("(").join("").split(")").join("").split(" ").join("").split("\u00A0").join("");
				_status = LastOperationStatus.NO_ERROR;
				return new CurrencyParseResult(minus ? -got[0] : got[0], around);
			}
			_status = LastOperationStatus.PARSE_ERROR;
			return new CurrencyParseResult();
		}
	}
}
