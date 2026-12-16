package
{
	// XML text with spaces around it (2026-12-16): the parser kept the trailing spaces and line breaks of a text
	// node, so <a>  hi  </a> read as "hi  ". With XML.ignoreWhitespace (true by default) Flash trims each text
	// node (ECMA-357 10.3.1). UNSURE: from the E4X spec and the repo audit (XML_AUDIT_2026-12-08 X-08), not checked in a Flash Player.
	public class T_XmlTrimText
	{
		public static function run():void
		{
			var x:XML = new XML("<r><a>  hi  </a><b>\n\tline\n</b><c> two words </c><d>x</d></r>");
			trace("[" + x.a + "]", "[" + x.b + "]", "[" + x.c + "]", "[" + x.d + "]");
			trace(String(x.a).length, String(x.b).length, String(x.c).length);
		}
	}
}
