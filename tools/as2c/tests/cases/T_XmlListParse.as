package {
	/** XMLList(text) and new XMLList(text): a text of several roots (XML_AUDIT, PR #111) */
	public class T_XmlListParse {
		public static function run():void {
			var s:String = "<a/><b/>";
			trace(XMLList(s).length());
			var l:XMLList = new XMLList(s);
			trace(l.length(), l[0].name(), l[1].name(), l[0].parent() == null);
			trace(XMLList("<a>1</a><!-- c --><b x='2'>3</b>").toXMLString());
			trace(new XMLList("").length(), new XMLList().length(), XMLList("<a/>").length());
			// text between them, and CDATA, are items too
			trace(new XMLList(" hi <a/> <![CDATA[<raw>]]>").length());
			// an XMLList is itself; new XMLList copies the list
			var x:XML = <r><i>1</i><i>2</i></r>;
			var kids:XMLList = x.i;
			trace(XMLList(kids) == kids, new XMLList(kids).length(), new XMLList(x).length());
			// untyped
			var u:* = "<p/><q/><r/>";
			trace(XMLList(u).length(), new XMLList(u)[2].name());
			// the faults of XML(text), but not a second root
			try {
				XMLList("<a><b></a>");
				trace("no error");
			} catch (e:TypeError) {
				trace("TypeError", e.errorID);
			}
		}
	}
}
