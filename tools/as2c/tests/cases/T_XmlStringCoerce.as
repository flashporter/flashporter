package
{
	// a String given where XML is wanted, with both types known (XML_AUDIT X-19): AVM2's coerce XML parses the
	// text. The translation was a cast of the String's memory to As3Xml *.
	public class T_XmlStringCoerce
	{
		private static function first(x:XML):String
		{
			return x == null ? "null" : x.a + " " + x.a.@n;
		}

		private static function made(text:String):XML
		{
			return text;
		}

		public static function run():void
		{
			var s:String = "<r><a n=\"7\">1</a></r>";
			var x:XML = s;
			trace(x.a);
			trace(first(s));
			trace(first(made("<r><a n=\"8\">2</a></r>")));
			var none:String = null;
			var y:XML = none;
			trace(y == null);
			trace(first(none));
		}
	}
}
