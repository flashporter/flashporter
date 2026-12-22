package
{
	import flash.system.IME;
	import flash.system.IMEConversionMode;

	// 2026-12-19: flash.system.IME / IMEConversionMode (Flixel's fl.core.UIComponent.setIMEMode; Relic of War):
	// the console has no IME, the mode's constants and the static fields are there for the component
	public class T_IME
	{
		public static function run():void
		{
			trace(IME.enabled, IME.conversionMode == IMEConversionMode.UNKNOWN);
			IME.enabled = true;
			IME.conversionMode = IMEConversionMode.ALPHANUMERIC_HALF;
			trace(IME.enabled, IME.conversionMode == IMEConversionMode.ALPHANUMERIC_HALF);
			trace(IMEConversionMode.JAPANESE_HIRAGANA, IMEConversionMode.KOREAN, IMEConversionMode.CHINESE);
		}
	}
}
