// flash.globalization.LocaleID: the parts of a locale's name, "language-Script-REGION-variant@key=value;key=value".
package flash.globalization
{
	public final class LocaleID
	{
		public static const DEFAULT:String = "i-default";

		private var _name:String;
		private var _language:String = "";
		private var _script:String = "";
		private var _region:String = "";
		private var _variant:String = "";
		private var _keys:Object = {};
		private var _status:String = "noError";

		public function LocaleID(name:String)
		{
			if (name == null)
				throw new TypeError("Error #2007: Parameter name must be non-null.", 2007);
			var halves:Array = name.split("@"), parts:Array = halves[0].split("_").join("-").split("-");
			for (var i:int = 0; i < parts.length; i++) {
				var p:String = parts[i];
				if (i == 0)
					_language = p.toLowerCase();
				else if (p.length == 4 && isNaN(Number(p.charAt(0))) && _script == "" && _region == "" && _variant == "")
					_script = p.charAt(0).toUpperCase() + p.substr(1).toLowerCase();
				else if ((p.length == 2 || p.length == 3 && !isNaN(Number(p))) && _region == "" && _variant == "")
					_region = p.toUpperCase();
				else
					_variant += (_variant == "" ? "" : "-") + p;
			}
			for each (var pair:String in halves.length > 1 ? halves[1].split(";") : [])
				if (pair.indexOf("=") > 0)
					_keys[pair.split("=")[0]] = pair.split("=")[1];
			if (_language == "")
				_status = LastOperationStatus.ILLEGAL_ARGUMENT_ERROR;
			_name = name == DEFAULT ? name : [_language, _script, _region, _variant].filter(function(part:String, at:int, all:Array):Boolean { return part != ""; }).join("-") +
				(halves.length > 1 ? "@" + halves[1] : "");
		}

		public function get name():String { return _name; }
		public function get lastOperationStatus():String { return _status; }
		public function getLanguage():String { return _language; }
		public function getScript():String { return _script; }
		public function getRegion():String { return _region; }
		public function getVariant():String { return _variant; }
		public function getKeysAndValues():Object { return _keys; }

		public function isRightToLeft():Boolean
		{
			return _script == "Arab" || _script == "Hebr" || _script == "" && ["ar", "he", "iw", "fa", "ur", "yi", "ps", "dv", "ug", "sd"].indexOf(_language) >= 0;
		}

		// of `have` those a user who reads `want` can read, the best first: the same name, then the same language
		public static function determinePreferredLocales(want:Vector.<String>, have:Vector.<String>, keyword:String = "userinterface"):Vector.<String>
		{
			var out:Vector.<String> = new Vector.<String>();
			for (var w:int = 0; w < want.length; w++) {
				var a:LocaleID = new LocaleID(want[w]);
				for (var level:int = 0; level < 2; level++)
					for (var h:int = 0; h < have.length; h++) {
						var b:LocaleID = new LocaleID(have[h]);
						if (a.getLanguage() == b.getLanguage() && a.getScript() == b.getScript() && (level == 1 || a.getRegion() == b.getRegion()) &&
							out.indexOf(have[h]) < 0)
							out.push(have[h]);
					}
			}
			return out;
		}
	}
}
