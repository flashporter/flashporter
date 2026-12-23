// flash.text.engine.TextJustifier: how a TextBlock makes its lines as wide as asked for (SpaceJustifier, EastAsianJustifier).
package flash.text.engine
{
	public class TextJustifier
	{
		private var _locale:String;
		public var lineJustification:String;

		public function TextJustifier(locale:String, lineJustification:String)
		{
			_locale = locale;
			this.lineJustification = lineJustification;
		}

		public function get locale():String { return _locale; }
		public function clone():TextJustifier { return null; }

		// between letters too, not at the spaces only
		public function get everywhere():Boolean { return false; }

		public static function getJustifierForLocale(locale:String):TextJustifier
		{
			var language:String = locale == null ? "" : locale.substr(0, 2);
			return language == "ja" || language == "zh" || language == "ko" ? new EastAsianJustifier(locale) : new SpaceJustifier(locale);
		}
	}
}
