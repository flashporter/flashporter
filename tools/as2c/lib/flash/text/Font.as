// flash.text.Font: the fonts the program has. The console's text is drawn with the game's embedded
// fonts and one built-in face; enumerateFonts lists the fonts registered with registerFont.
package flash.text
{
	public class Font
	{
		private static var registered:Array = [];

		public var fontName:String;
		public var fontStyle:String;
		public var fontType:String;

		public function Font()
		{
			// a font of the program's own (a class that extends Font); a plain new Font() is no font: both are null
			if (Object(this).constructor != Font) {
				fontStyle = "regular";
				fontType = "embedded";
			}
		}

		public static function enumerateFonts(enumerateDeviceFonts:Boolean = false):Array
		{
			return registered.slice();
		}

		public static function registerFont(font:Class):void
		{
			var f:Font = new font() as Font;
			if (f != null)
				registered.push(f);
		}

		public function hasGlyphs(str:String):Boolean { return true; }
	}
}
