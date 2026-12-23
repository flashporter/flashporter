// flash.xml.XMLDocument: a whole document of XMLNodes (the AS2 XML class), read from a text by parseXML.
// ADAPTATION: a text that is no XML throws the error E4X gives for the same mistake (#1085, #1088, #1090...).
package flash.xml
{
	public class XMLDocument extends XMLNode
	{
		public var xmlDecl:Object = null;     // the "<?xml ... ?>"
		public var docTypeDecl:Object = null; // the "<!DOCTYPE ...>"
		public var idMap:Object = {};         // the elements by their "id"
		public var ignoreWhite:Boolean = false;

		public function XMLDocument(source:String = null)
		{
			super(XMLNodeType.ELEMENT_NODE, null);
			if (source != null)
				parseXML(source);
		}

		public function createElement(name:String):XMLNode { return new XMLNode(XMLNodeType.ELEMENT_NODE, name); }
		public function createTextNode(text:String):XMLNode { return new XMLNode(XMLNodeType.TEXT_NODE, text); }

		private static function wrong(id:int, message:String):void
		{
			throw new TypeError("Error #" + id + ": " + message, id);
		}

		private static function blank(text:String):Boolean
		{
			for (var i:int = 0; i < text.length; i++)
				if (text.charCodeAt(i) > 32)
					return false;
			return true;
		}

		// what follows the mark that ends at `from`, up to `mark`
		private static function until(source:String, from:int, mark:String, id:int, what:String):int
		{
			var at:int = source.indexOf(mark, from);
			if (at < 0)
				wrong(id, "XML parser failure: Unterminated " + what + ".");
			return at;
		}

		public function parseXML(source:String):void
		{
			while (childNodes.length > 0)
				(childNodes[0] as XMLNode).removeNode();
			xmlDecl = docTypeDecl = null;
			idMap = {};
			var into:XMLNode = this, i:int = 0, end:int, node:XMLNode;
			while (i < source.length) {
				if (source.charAt(i) != "<") {
					end = source.indexOf("<", i);
					if (end < 0)
						end = source.length;
					var text:String = source.substring(i, end);
					if (!ignoreWhite || !blank(text))
						into.appendChild(createTextNode(plain(text)));
					i = end;
				} else if (source.substr(i, 4) == "<!--") {
					i = until(source, i + 4, "-->", 1094, "comment") + 3;
				} else if (source.substr(i, 9) == "<![CDATA[") {
					end = until(source, i + 9, "]]>", 1091, "CDATA section");
					into.appendChild(createTextNode(source.substring(i + 9, end)));
					i = end + 3;
				} else if (source.substr(i, 2) == "<?") {
					end = until(source, i + 2, "?>", 1092, "XML declaration") + 2;
					if (source.substr(i, 5) == "<?xml")
						xmlDecl = source.substring(i, end);
					i = end;
				} else if (source.substr(i, 2) == "<!") {
					// (its own part in square brackets has ">"s)
					var open:int = source.indexOf("[", i), close:int = until(source, i, ">", 1093, "DOCTYPE declaration");
					if (open >= 0 && open < close)
						close = until(source, until(source, open, "]", 1093, "DOCTYPE declaration"), ">", 1093, "DOCTYPE declaration");
					docTypeDecl = source.substring(i, close + 1);
					i = close + 1;
				} else if (source.charAt(i + 1) == "/") {
					end = until(source, i, ">", 1090, "element");
					var name:String = source.substring(i + 2, end).split(" ")[0];
					if (into == this || into.nodeName != name)
						wrong(1085, "The element type \"" + (into == this ? name : into.nodeName) + "\" must be terminated by the matching end-tag \"</" +
							(into == this ? name : into.nodeName) + ">\".");
					into = into.parentNode;
					i = end + 1;
				} else {
					node = createElement(null);
					i = element(source, i + 1, node);
					into.appendChild(node);
					if (source.charAt(i - 2) != "/")
						into = node;
				}
			}
			if (into != this)
				wrong(1085, "The element type \"" + into.nodeName + "\" must be terminated by the matching end-tag \"</" + into.nodeName + ">\".");
		}

		private static function nameEnd(source:String, i:int):int
		{
			while (i < source.length && source.charCodeAt(i) > 32 && "/>=".indexOf(source.charAt(i)) < 0)
				i++;
			return i;
		}

		// the name and the attributes of a tag from i on; the place after its ">"
		private function element(source:String, i:int, node:XMLNode):int
		{
			var end:int = nameEnd(source, i);
			node.nodeName = source.substring(i, end);
			if (node.nodeName == "")
				wrong(1090, "XML parser failure: element is malformed.");
			i = end;
			while (true) {
				while (i < source.length && source.charCodeAt(i) <= 32)
					i++;
				if (source.charAt(i) == ">")
					return i + 1;
				if (source.substr(i, 2) == "/>")
					return i + 2;
				end = nameEnd(source, i);
				var name:String = source.substring(i, end);
				i = end;
				while (i < source.length && source.charCodeAt(i) <= 32)
					i++;
				if (name == "" || source.charAt(i) != "=")
					wrong(1090, "XML parser failure: element is malformed.");
				i++;
				while (i < source.length && source.charCodeAt(i) <= 32)
					i++;
				var quote:String = source.charAt(i);
				if (quote != "\"" && quote != "'")
					wrong(1095, "XML parser failure: Unterminated attribute.");
				end = until(source, i + 1, quote, 1095, "attribute");
				node.attributes[name] = plain(source.substring(i + 1, end));
				if (name == "id")
					idMap[node.attributes[name]] = node;
				i = end + 1;
			}
			return i;
		}

		// the characters behind &lt; &gt; &amp; &quot; &apos; &#65; &#x41;
		private static function plain(text:String):String
		{
			var part:Array = text.split("&");
			for (var i:int = 1; i < part.length; i++) {
				var end:int = String(part[i]).indexOf(";");
				var code:String = end < 0 ? "" : String(part[i]).substring(0, end);
				var of:String = code == "lt" ? "<" : code == "gt" ? ">" : code == "amp" ? "&" : code == "quot" ? "\"" : code == "apos" ? "'" :
					code.charAt(0) == "#" ? String.fromCharCode(code.charAt(1) == "x" ? parseInt(code.substring(2), 16) : parseInt(code.substring(1), 10)) : null;
				part[i] = of == null ? "&" + part[i] : of + String(part[i]).substring(end + 1);
			}
			return part.join("");
		}

		override public function cloneNode(deep:Boolean):XMLNode
		{
			var copy:XMLDocument = new XMLDocument();
			copy.xmlDecl = xmlDecl;
			copy.docTypeDecl = docTypeDecl;
			for (var i:int = 0; deep && i < childNodes.length; i++)
				copy.appendChild((childNodes[i] as XMLNode).cloneNode(true));
			return copy;
		}

		override public function toString():String
		{
			var out:String = (xmlDecl != null ? xmlDecl : "") + (docTypeDecl != null ? docTypeDecl : "");
			for (var i:int = 0; i < childNodes.length; i++)
				out += (childNodes[i] as XMLNode).toString();
			return out;
		}
	}
}
