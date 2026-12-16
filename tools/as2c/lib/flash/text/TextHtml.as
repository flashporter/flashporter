// The htmlText of a TextField: its text as HTML, and an HTML text as plain text. Moved out of TextField.as
// unchanged (audit SM1, 2026-12-16).
package flash.text
{
	public class TextHtml
	{
		// as Flash: each line a paragraph (TextField.htmlText says when this is used)
		public static function toHtml(text:String, formatAlign:Object):String
		{
			var align:String = formatAlign == null ? "LEFT" : String(formatAlign).toUpperCase();
			var lines:Array = text.split("\r");
			var out:String = "";
			for (var i:int = 0; i < lines.length; i++) {
				var line:String = String(lines[i]).split("&").join("&amp;").split("<").join("&lt;").split(">").join("&gt;");
				out += "<P ALIGN=\"" + align + "\">" + line + "</P>";
			}
			return out;
		}

		// the text of the HTML without its tags; <br> and </p> end a line; the usual entities
		public static function toText(value:String):String
		{
			var out:String = "";
			var i:int = 0;
			while (i < value.length) {
				var ch:String = value.charAt(i);
				if (ch == "<") {
					var end:int = value.indexOf(">", i);
					if (end < 0)
						break;
					var tag:String = value.substring(i + 1, end).toLowerCase();
					if (tag == "br" || tag == "br/" || tag == "br /" || tag == "/p" ||
						tag == "sbr" || tag == "sbr/" || tag == "sbr /")
						out += "\r";
					i = end + 1;
				} else if (ch == "&") {
					var semi:int = value.indexOf(";", i);
					var ent:String = semi > i ? value.substring(i + 1, semi) : "";
					var rep:String = ent == "lt" ? "<" : ent == "gt" ? ">" : ent == "amp" ? "&" : ent == "quot" ? "\"" : ent == "apos" ? "'" : ent == "nbsp" ? " " : null;
					if (rep != null) {
						out += rep;
						i = semi + 1;
					} else {
						out += ch;
						i++;
					}
				} else {
					out += ch;
					i++;
				}
			}
			if (out.length > 0 && out.charAt(out.length - 1) == "\r")
				out = out.substring(0, out.length - 1);
			return out;
		}
	}
}
