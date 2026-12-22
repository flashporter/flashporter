package
{
	import flash.text.StyleSheet;
	import flash.text.TextFormat;

	// 2026-12-19: flash.text.StyleSheet (Bite Jacker's net.hires.debug.Stats: new StyleSheet, setStyle,
	// text.styleSheet); the styles are kept as objects, CSS selectors lower-cased as in Flash
	public class T_StyleSheet
	{
		public static function run():void
		{
			var s:StyleSheet = new StyleSheet();
			s.setStyle(".a", {color: "#ff0000"});
			s.setStyle(".B", {fontSize: "12px", fontWeight: "bold"});
			var names:Array = s.styleNames;
			trace(names.length, names.indexOf(".a") >= 0, names.indexOf(".b") >= 0);
			var a:Object = s.getStyle(".A");
			trace(a.color, s.getStyle(".b").fontSize, s.getStyle(".none") == null);
			var tf:TextFormat = s.transform({color: "#00ff00", fontSize: "14px", fontWeight: "bold", fontStyle: "italic"});
			trace(tf.color == 0x00ff00, tf.size, tf.bold, tf.italic);
			s.clear();
			trace(s.styleNames.length, s.getStyle(".a") == null);
		}
	}
}
