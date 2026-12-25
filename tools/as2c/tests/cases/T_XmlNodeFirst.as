// 2026-12-25: firstChild and lastChild of a flash.xml.XMLNode can be written (public variables in Flash's own class); they were read
// only here and the C did not compile (spill.localisation.Language of a Box2D game: its exportXML).
package {
	import flash.xml.XMLNode;

	public class T_XmlNodeFirst {
		public static function run():void {
			var name:XMLNode = new XMLNode(1, "display_name");
			trace(name.hasChildNodes(), name.firstChild == null, name.toString());
			name.firstChild = new XMLNode(3, "English");
			trace(name.hasChildNodes(), name.firstChild.nodeValue, name.toString());
			var list:XMLNode = new XMLNode(1, "list");
			list.appendChild(name);
			list.appendChild(new XMLNode(1, "b"));
			trace(list.firstChild == name, list.lastChild.nodeName, list.childNodes.length);
			trace(list.toString());
			name.firstChild = null;
			trace(list.toString());
		}
	}
}
