// flash.text.TextRenderer: how good Flash's own font renderer draws embedded text (its distance fields and their cutoffs).
// ADAPTATION: the letters here come ready made at their size (flash/text.c, port.py's fonts), there is nothing of it to tune:
// the values are checked and kept, and change no picture.
package flash.text
{
	public final class TextRenderer
	{
		private static var _displayMode:String = "default";
		private static var _maxLevel:int = 4;
		private static var _antiAliasType:String = "advanced";

		private static function accepted(name:String, ok:Boolean):void
		{
			if (!ok)
				throw new ArgumentError("Error #2008: Parameter " + name + " must be one of the accepted values.", 2008);
		}

		public static function get antiAliasType():String { return _antiAliasType; }
		public static function set antiAliasType(value:String):void
		{
			accepted("antiAliasType", value == AntiAliasType.NORMAL || value == AntiAliasType.ADVANCED);
			_antiAliasType = value;
		}

		public static function get displayMode():String { return _displayMode; }
		public static function set displayMode(value:String):void
		{
			accepted("displayMode", value == TextDisplayMode.CRT || value == TextDisplayMode.DEFAULT || value == TextDisplayMode.LCD);
			_displayMode = value;
		}

		// the finest distance fields: 3, 4 or 7
		public static function get maxLevel():int { return _maxLevel; }
		public static function set maxLevel(value:int):void
		{
			accepted("maxLevel", value == 3 || value == 4 || value == 7);
			_maxLevel = value;
		}

		public static function setAdvancedAntiAliasingTable(fontName:String, fontStyle:String, colorType:String, advancedAntiAliasingTable:Array):void
		{
			accepted("fontStyle", fontStyle == FontStyle.REGULAR || fontStyle == FontStyle.BOLD || fontStyle == FontStyle.ITALIC ||
				fontStyle == FontStyle.BOLD_ITALIC);
			accepted("colorType", colorType == TextColorType.DARK_COLOR || colorType == TextColorType.LIGHT_COLOR);
		}
	}
}
