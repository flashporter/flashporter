// flash.globalization.Collator: the order of texts in a dictionary: letters first, then their marks (e before \u00E9), then their case (a
// before A). ADAPTATION: the order of the Latin letters, with Turkish's and Spanish's own; other scripts go by their code.
package flash.globalization
{
	public final class Collator
	{
		private static const MARKED:String = "ÀÁÂÃÄÅÇÈÉÊËÌÍÎÏÑÒÓÔÕÖÙÚÛÜÝàáâãäåçèéêëìíîïñòóôõöùúûüýÿĀāĂăĄąĆćĈĉĊċČčĎďĒēĔĕĖėĘęĚěĜĝĞğĠġĢģĤĥĨĩĪīĬĭĮįİĴĵĶķĹĺĻļĽľŃńŅņŇňŌōŎŏŐőŔŕŖŗŘřŚśŜŝŞşŠšŢţŤťŨũŪūŬŭŮůŰűŲųŴŵŶŷŸŹźŻżŽžıøØłŁđĐ";
		private static const PLAIN:String  = "AAAAAACEEEEIIIINOOOOOUUUUYaaaaaaceeeeiiiinooooouuuuyyAaAaAaCcCcCcCcDdEeEeEeEeEeGgGgGgGgHhIiIiIiIiIJjKkLlLlLlNnNnNnOoOoOoRrRrRrSsSsSsSsTtTtUuUuUuUuUuUuWwYyYZzZzZzioOlLdD";
		// letters that a language counts as letters of their own: each after the one in front of it
		private static const OWN:Object = {tr: "c\u00E7g\u011Fh\u0131o\u00F6s\u015Fu\u00FC", es: "n\u00F1"};

		public var ignoreCase:Boolean;
		public var ignoreDiacritics:Boolean;
		public var ignoreKanaType:Boolean;
		public var ignoreCharacterWidth:Boolean;
		public var ignoreSymbols:Boolean;
		public var numericComparison:Boolean = false;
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

		// "matching" (is it the same word) looks over case, marks, width and kana; "sorting" does not
		public function Collator(requestedLocaleIDName:String, initialMode:String = "sorting")
		{
			open(requestedLocaleIDName);
			if (initialMode != CollatorMode.SORTING && initialMode != CollatorMode.MATCHING)
				throw new ArgumentError("Error #2008: Parameter initialMode must be one of the accepted values.", 2008);
			ignoreCase = ignoreDiacritics = ignoreKanaType = ignoreCharacterWidth = initialMode == CollatorMode.MATCHING;
		}

		// a character's three places: its letter, its mark, its case
		private function places(char:String):Array
		{
			var c:int = char.charCodeAt(0);
			if (ignoreCharacterWidth && c >= 0xFF01 && c <= 0xFF5E)
				char = String.fromCharCode(c -= 0xFEE0);
			if (ignoreKanaType && c >= 0x30A1 && c <= 0x30F6)
				char = String.fromCharCode(c -= 0x60);
			var turkish:Boolean = _data[0] == "tr-TR";
			var small:String = turkish && char == "I" ? "\u0131" : turkish && char == "\u0130" ? "i" : char.toLowerCase();
			var upper:int = small != char ? 1 : 0, own:String = OWN[_data[0].substr(0, 2)];
			var at:int = own == null || ignoreDiacritics ? -1 : own.indexOf(small);
			if (at >= 0 && at % 2 == 1)
				return [own.charCodeAt(at - 1) + 0.5, 0, upper];
			var m:int = MARKED.indexOf(small);
			return m >= 0 ? [PLAIN.charCodeAt(m), small.charCodeAt(0), upper] : [small.charCodeAt(0), 0, upper];
		}

		private static function isLetter(c:Number):Boolean
		{
			return c >= 48 && c < 58 || c >= 97 && c < 123 || c > 0xBF;
		}

		public function compare(string1:String, string2:String):int
		{
			var i:int = 0, j:int = 0, marks:int = 0, cases:int = 0;
			_status = LastOperationStatus.NO_ERROR;
			while (true) {
				var a:Array = i < string1.length ? places(string1.charAt(i)) : null, b:Array = j < string2.length ? places(string2.charAt(j)) : null;
				if (ignoreSymbols && a != null && !isLetter(a[0])) {
					i++;
					continue;
				}
				if (ignoreSymbols && b != null && !isLetter(b[0])) {
					j++;
					continue;
				}
				if (a == null || b == null) {
					if (a != b)
						return a == null ? -1 : 1;
					return !ignoreDiacritics && marks != 0 ? marks : ignoreCase ? 0 : cases;
				}
				if (numericComparison && a[0] >= 48 && a[0] < 58 && b[0] >= 48 && b[0] < 58) {
					var m:Number = 0, n:Number = 0;
					for (; i < string1.length && string1.charCodeAt(i) >= 48 && string1.charCodeAt(i) < 58; i++)
						m = m * 10 + string1.charCodeAt(i) - 48;
					for (; j < string2.length && string2.charCodeAt(j) >= 48 && string2.charCodeAt(j) < 58; j++)
						n = n * 10 + string2.charCodeAt(j) - 48;
					if (m != n)
						return m < n ? -1 : 1;
					continue;
				}
				if (a[0] != b[0]) // (a sign before a letter)
					return isLetter(a[0]) != isLetter(b[0]) ? (isLetter(b[0]) ? -1 : 1) : a[0] < b[0] ? -1 : 1;
				if (marks == 0 && a[1] != b[1])
					marks = a[1] < b[1] ? -1 : 1;
				if (cases == 0 && a[2] != b[2])
					cases = a[2] < b[2] ? -1 : 1;
				i++;
				j++;
			}
			return 0;
		}

		public function equals(string1:String, string2:String):Boolean { return compare(string1, string2) == 0; }
	}
}
