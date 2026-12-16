package {
	/** new XML of plain text is a text node, as in Flash (XML_AUDIT X-07) */
	public class T_XmlPlainText {
		public static function run():void {
			var t:XML = new XML("hello");
			trace(t.toString(), t.toXMLString(), t.children().length());
			// whitespace around it goes (ignoreWhitespace), entities are read
			var u:XML = new XML("  a &lt; b &amp; c \n");
			trace("[" + u.toString() + "]", "[" + u.toXMLString() + "]");
			// an empty text is an empty text node, not "</>"
			trace("[" + new XML("").toXMLString() + "]", "[" + new XML("").toString() + "]");
			// after a prolog
			trace(new XML("<?xml version='1.0'?> after").toString());
			// a text node appended to an element becomes its text
			var e:XML = <e/>;
			e.appendChild(new XML("in"));
			trace(e.toXMLString(), e.toString()); // children() leaves text out here (X-03)
			// markup still reads as before
			trace(new XML(" <k a='1'>v</k> ").@a, new XML(" <k a='1'>v</k> ").toString());
		}
	}
}
