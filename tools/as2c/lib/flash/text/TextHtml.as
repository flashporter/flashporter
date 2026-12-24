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
				var line:String = escape(String(lines[i]));
				out += "<P ALIGN=\"" + align + "\">" + line + "</P>";
			}
			return out;
		}

		// what stands for < > & in text that is shown as HTML
		public static function escape(s:String):String
		{
			return s.split("&").join("&amp;").split("<").join("&lt;").split(">").join("&gt;");
		}

		// the character an entity (without its & and ;) stands for: a name, #38 or #x26; null: it is none
		public static function entity(name:String):String
		{
			if (name.charAt(0) != "#")
				return name == "lt" ? "<" : name == "gt" ? ">" : name == "amp" ? "&" : name == "quot" ? "\"" : name == "apos" ? "'" : name == "nbsp" ? " " : null;
			var hex:Boolean = name.charAt(1) == "x" || name.charAt(1) == "X";
			var digits:String = name.substring(hex ? 2 : 1);
			if (digits.length == 0 || digits.length > 7 || digits.search(hex ? /[^0-9A-Fa-f]/ : /[^0-9]/) >= 0)
				return null;
			var code:int = parseInt(digits, hex ? 16 : 10);
			return code > 0 && code <= 0xFFFF ? String.fromCharCode(code) : null;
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
					var rep:String = entity(ent);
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
