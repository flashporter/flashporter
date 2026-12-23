package flash.globalization
{
	public final class NumberParseResult
	{
		private var _value:Number;
		private var _start:int;
		private var _end:int;

		public function NumberParseResult(value:Number = NaN, startIndex:int = 0x7fffffff, endIndex:int = 0x7fffffff)
		{
			_value = value;
			_start = startIndex;
			_end = endIndex;
		}

		public function get value():Number { return _value; }
		public function get startIndex():int { return _start; }
		public function get endIndex():int { return _end; }
	}
}
