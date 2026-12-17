package {
	// an XML literal with a comment, a CDATA section or a processing instruction in it (Ruffle's avm2/xml_text,
	// xml_tostring, xml_nodekind, xml_simple_complex_content): the parser stopped at `!` or `?`
	public class T_XmlLiteralSpecial {
		public static function run():void {
			var x:XML = <a><!-- a note, with "quotes" and 'more' --><b>1</b><![CDATA[x < y & 'z']]><?app some data?></a>;
			trace(x.b, x.b.length());
			trace(x.text());
			var doc:XML = <?xml version="1.0" encoding="utf-8"?><root><c id="2"/></root>;
			trace(doc.name(), doc.c.@id);
			var multi:XML = <list>
				<![CDATA[line one
line two]]>
			</list>;
			trace(String(multi.text()).split("\n").length);
			var comment:XML = <!-- just a comment -->;
			var cdata:XML = <![CDATA[<not a tag>]]>;
			var lessThan:Boolean = 1 < 2;
			trace(lessThan);
		}
	}
}
