package
{
	// Strings. Expected output: T_Strings.expected (what Flash Player prints).
	public class T_Strings
	{
		public static function run():void
		{
			var s:String = "abc’123"; // ’ is ONE character (3 bytes in UTF-8)
			trace(s.length);
			trace(s.charAt(4));
			trace(s.charCodeAt(3));
			trace(s.indexOf("1"));
			trace(s.substr(2, 3));
			trace(s.substring(4));
			trace(s.slice(-2));
			trace("a,b,,c".split(",").length);
			trace("x" + null);
			trace("v" + 1.5 + 2);
			trace(1.5 + 2 + "v");
			trace("Hello".toUpperCase(), "Hello".toLowerCase());
			trace("a-b-c".replace("-", "+"));
			trace("abc" < "abd", "10" == 10);
			var n:Number = 0.1 + 0.2;
			trace(n);
			trace(1 / 3);
			trace(String(5) + String(true));
			trace((255).toString(16), (3.14159).toFixed(2));
			trace(String.fromCharCode(65));
			var built:String = "";
			for (var i:int = 0; i < 3; i++) built += i;
			trace(built);
			trace("abc".lastIndexOf("c"), "".length);
			// case beyond ASCII (Unicode's data)
			trace("Ğ".toLowerCase(), "σ".toUpperCase(), "ж".toUpperCase(), "AbC".toLowerCase());
			trace("".split("").length); // Flash: [""]
		}
	}
}
