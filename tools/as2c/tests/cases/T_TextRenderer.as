// flash.text.TextRenderer, CSMSettings, TextDisplayMode and TextColorType (2026-12-23): a program that names one of them did not
// translate. The accepted values are the ActionScript reference's.
package {
	import flash.text.CSMSettings;
	import flash.text.FontStyle;
	import flash.text.TextColorType;
	import flash.text.TextDisplayMode;
	import flash.text.TextRenderer;

	public class T_TextRenderer {
		private static function wrong(what:Function):void {
			try {
				what();
				trace("no error");
			} catch (e:ArgumentError) {
				trace(e.errorID);
			}
		}

		public static function run():void {
			trace(TextRenderer.maxLevel, TextRenderer.displayMode);
			TextRenderer.maxLevel = 7;
			TextRenderer.displayMode = TextDisplayMode.LCD;
			TextRenderer.antiAliasType = "normal";
			trace(TextRenderer.maxLevel, TextRenderer.displayMode, TextRenderer.antiAliasType);
			wrong(function():void { TextRenderer.maxLevel = 5; });
			wrong(function():void { TextRenderer.displayMode = "tv"; });
			trace(TextRenderer.maxLevel, TextRenderer.displayMode);
			var s:CSMSettings = new CSMSettings(10, 0.5, -0.5);
			trace(s.fontSize, s.insideCutoff, s.outsideCutoff);
			wrong(function():void { TextRenderer.setAdvancedAntiAliasingTable("Arial", FontStyle.ITALIC, TextColorType.DARK_COLOR, [s]); });
			wrong(function():void { TextRenderer.setAdvancedAntiAliasingTable("Arial", FontStyle.ITALIC, "grey", [s]); });
		}
	}
}
