package {
	/** 2026-12-18, Big Pixel Racing: its texts are one XML literal, every text a CDATA section with apostrophes, quotes,
	 * "<" and a line break inside ("I've got..."); the lexer read those as strings and tags and the file did not parse. */
	public class T_XmlLiteralCdata {
		public static var data:XML = <gameText>
<help><![CDATA[Listen, things aren't good. I've "lost" <it> & more]]></help>
<leave><![CDATA[LEAVE
SHOP]]></leave>
<plain>text</plain>
</gameText>;

		public static function run():void {
			trace(data.help.toString());
			trace(data.leave.toString().length, data.leave.toString().indexOf("\n"));
			trace(data.plain, data.children().length());
			// in a function, with an expression next to the section
			var n:int = 3;
			var x:XML = <t><a><![CDATA[it's]]></a><b>{n}</b></t>;
			trace(x.a, x.b);
		}
	}
}
