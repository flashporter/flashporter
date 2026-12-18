package {
	// E4X `+` on XML and XMLList values: an XMLList of both sides (ECMA-357 11.4.1). It was a number addition cast
	// to a pointer, and `list1.item + list2.item` crashed (Ruffle's avm2/xml_list_concat)
	public class T_XmlListConcat {
		public static function run():void {
			XML.prettyPrinting = false;
			var test:XML = <root><list1><item>A</item><item>B</item></list1><list2><item>C</item></list2></root>;
			var list:XMLList = test.list1.item + test.list2.item;
			trace(list.length(), list.toXMLString().split("\n").join("|"));
			var a:XML = <a>1</a>;
			var b:XML = <b>2</b>;
			var ab:XMLList = a + b;
			trace(ab.length(), ab[1].name());
			var withList:XMLList = a + test.list2.item;
			trace(withList.length(), withList[1]);
			var listThenXml:XMLList = test.list1.item + b;
			trace(listThenXml.length(), listThenXml[2].name());
			var grow:XMLList = test.list1.item;
			grow += b;
			trace(grow.length());
			var ua:* = a, ub:* = b;
			var untyped:XMLList = ua + ub;
			trace(untyped.length());
			trace("text " + a + b);
			var none:XML = null;
			trace(none + a);
		}
	}
}
