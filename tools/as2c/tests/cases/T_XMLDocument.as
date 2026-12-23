// flash.xml (2026-12-23): XMLDocument and XMLNodeType were missing, and an XMLNode had no siblings, no insertBefore, removeNode or
// cloneNode; appendChild left the node in its old place too.
package {
	import flash.xml.XMLDocument;
	import flash.xml.XMLNode;
	import flash.xml.XMLNodeType;

	public class T_XMLDocument {
		private static function error(text:String):void {
			try {
				new XMLDocument(text);
				trace("no error");
			} catch (e:Error) {
				trace(e.errorID);
			}
		}

		public static function run():void {
			var d:XMLDocument = new XMLDocument();
			d.ignoreWhite = true;
			d.parseXML("<?xml version='1.0'?>\n<!DOCTYPE map [<!ELEMENT a (b)>]>\n<map name=\"a &amp; b\">\n  <a id='first' x = '1'/>\n" +
				"  <!-- not here > -->\n  <b>text &lt;&#65;&#x42;&gt;</b>\n  <c><![CDATA[<raw>]]></c>\n</map>");
			trace(d.xmlDecl, d.docTypeDecl);
			var map:XMLNode = d.firstChild;
			trace(map.nodeName, map.nodeType == XMLNodeType.ELEMENT_NODE, map.attributes.name, map.childNodes.length);
			var names:Array = [];
			for (var n:XMLNode = map.firstChild; n != null; n = n.nextSibling)
				names.push(n.nodeName);
			for (n = map.lastChild; n != null; n = n.previousSibling)
				names.push(n.nodeName);
			trace(names);
			trace(map.childNodes[1].firstChild.nodeValue, map.childNodes[1].firstChild.nodeType, map.childNodes[2].firstChild.nodeValue);
			trace(d.idMap.first == map.firstChild, d.idMap.first.attributes.x);
			trace(map);

			// moving, removing, copying
			var a:XMLNode = map.childNodes[0], b:XMLNode = map.childNodes[1], c:XMLNode = map.childNodes[2];
			map.insertBefore(c, a);
			trace(map.childNodes.length, a.previousSibling == c, b.nextSibling, c.previousSibling);
			c.appendChild(a);
			trace(map.childNodes.length, a.parentNode == c, c.nextSibling == b, b.previousSibling == c);
			var copy:XMLNode = c.cloneNode(true);
			c.removeNode();
			trace(map.childNodes.length, c.parentNode, b.previousSibling, copy, c.cloneNode(false));
			copy.lastChild.attributes.x = 2;
			trace(a.attributes.x);
			map.appendChild(d.createElement("d"));
			map.lastChild.appendChild(d.createTextNode("<>"));
			trace(d);

			var s:XMLNode = new XMLDocument("<s:Envelope xmlns:s=\"urn:soap\" xmlns=\"urn:own\"><s:Body><x/></s:Body></s:Envelope>").firstChild;
			var x:XMLNode = s.firstChild.firstChild;
			trace(s.prefix, s.localName, s.namespaceURI, x.prefix == "", x.namespaceURI, x.getPrefixForNamespace("urn:soap"), x.getNamespaceForPrefix("z"));
			trace(new XMLDocument("<a> <b/> </a>").firstChild.childNodes.length);
			error("<a><b></a></b>");
			error("<a>");
			error("<a x=1/>");
			error("<a x='1/>");
			error("<a><!-- </a>");
			error("");
		}
	}
}
