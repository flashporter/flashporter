// flash.system.IME: the input method editor's state. The console has no IME: the fields are kept for the code
// that reads them (Flixel's UIComponent.setIMEMode), the composition is always empty.
package flash.system
{
	public final class IME
	{
		public static var enabled:Boolean = false;
		public static var conversionMode:String = IMEConversionMode.UNKNOWN;
		public static var compositionString:String = "";
		public static var compositionSelection:int = 0;

		public static function doConversion():void
		{
		}

		public static function setCompositionString(composition:String, selection:int):void
		{
			compositionString = composition;
			compositionSelection = selection;
		}
	}
}
