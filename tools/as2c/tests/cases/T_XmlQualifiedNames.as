package {
	// E4X names with a namespace or a wildcard namespace: x.*::name, x..ns::name, x.@*::name, x..@[expr] and
	// x..@*::name. The parser stopped at `::` or `[` ("expected ')', found '::'"). As for x.ns::name, the
	// namespace is dropped; the elements here are all in the document's one default namespace, so the result is
	// Flash's
	public class T_XmlQualifiedNames {
		namespace shapes = "http://example.org/shapes";

		public static function run():void {
			XML.prettyPrinting = false;
			var xml:XML = <doc xmlns="http://example.org/shapes">
				<group id="g1"><box w="2"/><box w="3"/></group>
				<plain>text</plain>
			</doc>;
			trace(xml.*::plain.toString(), xml.*::plain.length());
			trace(xml..shapes::box.length(), xml..*::box.length());
			trace(xml.*::group.@*::id, xml.shapes::group.@[String("id")]);
			var attrName:String = "id";
			trace(xml..@[attrName], xml..@*::id);
		}
	}
}
