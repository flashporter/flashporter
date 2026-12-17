package {
	// `namespace ns = "uri";` and `use namespace ns;` in a function body, as at file or class level: the parse
	// stopped at the name ("expected ';'"). The name stands for its URI, and `obj.ns::name` reads `obj.name`
	public class T_NamespaceInFunction {
		public static function run():void {
			namespace local_ns = "http://example.com/local";
			use namespace local_ns;
			var q:QName = new QName(local_ns, "item");
			trace(q.uri, q.localName);
			var o:Object = {item: 5};
			trace(o.local_ns::item);
			namespace bare_ns
			trace("after");
		}
	}
}
