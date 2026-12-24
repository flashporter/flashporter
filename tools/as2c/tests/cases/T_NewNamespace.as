package {
	/** 2026-12-24: `new Namespace(...)` was "unknown class" and gave undefined. A Namespace is its URI here (T_XmlNamespaceCall). The
	 * URIs are those of OpenFL's NamespaceTest (tests/utils/src, MIT), which its CI runs in Adobe AIR as well; it has the prefixes too,
	 * which are not kept here. */
	public class T_NewNamespace {
		public static function run():void {
			var a:Namespace = new Namespace("http://example.com/");
			trace(a, a.uri);
			var b:Namespace = new Namespace("example", "http://example.com/");
			trace(b.uri, new Namespace(null, "urn:x"), "[" + new Namespace() + "]");
			trace(new Namespace(b), new Namespace(new QName("urn:q", "name")), new Namespace("abc", new QName("urn:q", "name")));
			trace(new Namespace(123.4, 567.8), a == b);
			var x:XML = <svg xmlns:s="http://example.com/"><g s:type="layer" type="plain"/></svg>;
			trace(x.g[0].attribute(new QName(a, "type")), x.g[0].attribute("type"), x.namespace("s") == a);
		}
	}
}
