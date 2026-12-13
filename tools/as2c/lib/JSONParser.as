// JSON.parse's reader (lib/JSON.as)
package
{
	public class JSONParser
	{
		public var text:String;
		public var at:int = 0;

		public function JSONParser(text:String)
		{
			this.text = text == null ? "null" : text;
		}

		public function fail():void
		{
			throw new SyntaxError("Error #1132: Invalid JSON parse input.", 1132);
		}

		public function space():void
		{
			while (at < text.length) {
				var c:String = text.charAt(at);
				if (c != " " && c != "\t" && c != "\n" && c != "\r")
					return;
				at++;
			}
		}

		public function value():*
		{
			space();
			var c:String = text.charAt(at);
			if (c == "{")
				return object();
			if (c == "[")
				return array();
			if (c == "\"")
				return string();
			if (c == "-" || (c >= "0" && c <= "9"))
				return number();
			if (text.substr(at, 4) == "true") {
				at += 4;
				return true;
			}
			if (text.substr(at, 5) == "false") {
				at += 5;
				return false;
			}
			if (text.substr(at, 4) == "null") {
				at += 4;
				return null;
			}
			fail();
			return null;
		}

		private function object():Object
		{
			var o:Object = {};
			at++;
			space();
			if (text.charAt(at) == "}") {
				at++;
				return o;
			}
			while (true) {
				space();
				if (text.charAt(at) != "\"")
					fail();
				var k:String = string();
				space();
				if (text.charAt(at) != ":")
					fail();
				at++;
				o[k] = value();
				space();
				var c:String = text.charAt(at++);
				if (c == "}")
					return o;
				if (c != ",")
					fail();
			}
			return o;
		}

		private function array():Array
		{
			var a:Array = [];
			at++;
			space();
			if (text.charAt(at) == "]") {
				at++;
				return a;
			}
			while (true) {
				a.push(value());
				space();
				var c:String = text.charAt(at++);
				if (c == "]")
					return a;
				if (c != ",")
					fail();
			}
			return a;
		}

		private function string():String
		{
			var out:String = "";
			at++;
			while (at < text.length) {
				var c:String = text.charAt(at++);
				if (c == "\"")
					return out;
				if (c != "\\") {
					out += c;
					continue;
				}
				c = text.charAt(at++);
				if (c == "n")
					out += "\n";
				else if (c == "r")
					out += "\r";
				else if (c == "t")
					out += "\t";
				else if (c == "b")
					out += "\b";
				else if (c == "f")
					out += "\f";
				else if (c == "u") {
					var hex:String = text.substr(at, 4);
					if (hex.length != 4)
						fail();
					for (var h:int = 0; h < 4; h++)
						if ("0123456789abcdefABCDEF".indexOf(hex.charAt(h)) < 0)
							fail();
					out += String.fromCharCode(parseInt(hex, 16));
					at += 4;
				} else if (c == "\"" || c == "\\" || c == "/")
					out += c;
				else
					fail(); // only these escapes: "\q" is a SyntaxError (it was read as "q": audit, T_AuditLib)
			}
			fail();
			return out;
		}

		private function digits():int
		{
			var from:int = at;
			while (at < text.length && text.charAt(at) >= "0" && text.charAt(at) <= "9")
				at++;
			return at - from;
		}

		private function number():Number
		{
			// JSON's grammar: -? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?; "01", "1." and "1e" are
			// SyntaxErrors (they were read as numbers: audit, T_AuditLib)
			var start:int = at;
			if (text.charAt(at) == "-")
				at++;
			if (text.charAt(at) == "0")
				at++;
			else if (digits() == 0)
				fail();
			if (text.charAt(at) == ".") {
				at++;
				if (digits() == 0)
					fail();
			}
			if (text.charAt(at) == "e" || text.charAt(at) == "E") {
				at++;
				if (text.charAt(at) == "+" || text.charAt(at) == "-")
					at++;
				if (digits() == 0)
					fail();
			}
			var n:Number = Number(text.substring(start, at));
			if (isNaN(n))
				fail();
			return n;
		}
	}
}
