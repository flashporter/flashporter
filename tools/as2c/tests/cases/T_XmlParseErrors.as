package {
	/** malformed markup given to new XML or XML() is a TypeError, as in Flash; nothing half-read comes back (XML_AUDIT X-06) */
	public class T_XmlParseErrors {
		private static function tryNew(s:String):void {
			try {
				var x:XML = new XML(s);
				trace("ok", x.toXMLString());
			} catch (e:TypeError) {
				trace(e.errorID, e.message);
			}
		}

		public static function run():void {
			tryNew("<a><b></a>");
			tryNew("<a/><b/>");
			tryNew("<a b>t</a>");
			tryNew("<a b='1' b='2'/>");
			tryNew("<a>open");
			tryNew("<a x='1'");
			tryNew("<a/>tail");
			tryNew("<a><!-- c </a>");
			tryNew("<a><![CDATA[x</a>");
			// well-formed, with what Flash also takes: a space or a slash in the end tag, comments and spaces after the root
			tryNew("<a><b></b ></a/>");
			tryNew("<?xml version='1.0'?>\n<a k=\"v\"/> <!-- c --> \n");
			// XML(string) is checked the same way
			var s:String = "<r><s></r>";
			try {
				trace(XML(s).toXMLString());
			} catch (e:TypeError) {
				trace("XML()", e.errorID);
			}
		}
	}
}
