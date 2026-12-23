// flash.globalization.StringTools: upper and lower case as the language has them (Turkish: i and \u0130, \u0131 and I).
package flash.globalization
{
	public final class StringTools
	{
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

		public function StringTools(requestedLocaleIDName:String)
		{
			open(requestedLocaleIDName);
		}

		private function get turkish():Boolean { return _data[0] == "tr-TR" || _requested.substr(0, 2) == "az"; }

		public function toLowerCase(s:String):String
		{
			return (turkish ? s.split("I").join("\u0131").split("\u0130").join("i") : s).toLowerCase();
		}

		public function toUpperCase(s:String):String
		{
			return (turkish ? s.split("i").join("\u0130").split("\u0131").join("I") : s).toUpperCase();
		}
	}
}
