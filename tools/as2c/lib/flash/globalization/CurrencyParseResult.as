package flash.globalization
{
	public final class CurrencyParseResult
	{
		private var _value:Number;
		private var _currency:String;

		public function CurrencyParseResult(value:Number = NaN, symbol:String = "")
		{
			_value = value;
			_currency = symbol;
		}

		public function get value():Number { return _value; }
		public function get currencyString():String { return _currency; }
	}
}
