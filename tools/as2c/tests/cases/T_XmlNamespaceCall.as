package {
	/** 2026-12-18, Big Pixel Racing's SVGParser: an Inkscape file. `svg.namespace()` is the default namespace's URI,
	 * `svg.namespace("sodipodi")` the one of a prefix, and `node.attribute(new QName(thatNamespace, "type"))` the attribute
	 * `sodipodi:type`. The translator read `namespace` as a child element of that name and called it as a function. */
	public class T_XmlNamespaceCall {
		public static function run():void {
			var svg:XML = new XML('<svg xmlns="http://www.w3.org/2000/svg" xmlns:sodipodi="http://sodipodi.example/dtd" xmlns:ink="http://ink.example">' +
				'<path d="M 0,0 L 1,1" id="a"/><path d="M 5,5" id="b" sodipodi:type="arc"/><g><path d="M 9,9" id="c" type="plain"/></g></svg>');
			var ns:Namespace = svg.namespace();
			var sod:Namespace = svg.namespace("sodipodi");
			trace(ns);
			trace(sod);
			trace(svg.namespace("nothing") == null);
			var q:QName = new QName(sod, "type");
			var second:XML = null;
			for each (var p:XML in svg..ns::path) {
				trace(p.@id, "[" + p.attribute(q) + "]", "[" + p.attribute("type") + "]");
				if (p.@id == "b")
					second = p;
			}
			var other:QName = new QName("http://ink.example", "type");
			trace("[" + second.attribute(other) + "]", "[" + second.attribute(new QName("", "id")) + "]");
		}
	}
}
