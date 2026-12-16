package {
	/** text and CDATA are child nodes of their own, in their place among the elements (XML_AUDIT X-03) */
	public class T_XmlTextNodes {
		public static function run():void {
			var x:XML = <a>one<b/>two</a>;
			trace(x.children().length(), x.text().length(), x.elements().length());
			trace(x.children()[0].nodeKind(), x.children()[1].nodeKind(), x.nodeKind());
			trace(x.text()[0], x.text()[1], x.text() == "onetwo");
			trace(x.toXMLString());
			trace(x.b.childIndex(), x.children()[2].childIndex());
			trace(x.children()[0].name(), x.children()[0].parent() == x);
			// an element with text only has one text child
			var s:XML = <s>hi</s>;
			trace(s.children().length(), s.text().length(), s.children()[0].nodeKind(), s.hasSimpleContent(), x.hasComplexContent());
			trace(s.toXMLString(), s.toString(), s.children()[0].childIndex());
			// CDATA is text
			var c:XML = new XML("<c><![CDATA[<b>]]><d/></c>");
			trace(c.children().length(), c.text()[0], c.children()[0].nodeKind());
			// appending keeps the order
			var e:XML = <e>first</e>;
			e.appendChild(<f/>);
			e.appendChild("last");
			trace(e.children().length(), e.toXMLString());
			// for each over children() sees the text
			var kinds:String = "";
			for each (var k:XML in x.children()) {
				kinds += k.nodeKind() + ",";
			}
			trace(kinds);
			// x.* and a copy
			trace(x.*.length(), x.copy().children().length(), x.copy().toXMLString() == x.toXMLString());
			// the element goes, the two texts stay
			delete e.f;
			trace(e.children().length(), e.toXMLString(), e.toString());
			// plain text is a text node
			var t:XML = new XML("hello");
			trace(t.nodeKind(), t.toXMLString(), t.toString());
			// a text node takes no child and no attribute (E4X 9.1.1.2)
			var tn:XML = x.children()[0];
			tn.z = "1";
			tn.@w = "2";
			trace(tn.toXMLString(), x.children().length(), tn.children().length());
			// appendChild moves a text node out of its parent, whose text goes with it
			var m:XML = <m>alpha<n/></m>;
			var o:XML = <o/>;
			o.appendChild(m.children()[0]);
			trace(m.text().length(), m.children().length(), o.toXMLString(), o.toString());
			var s2:XML = <s2>solo</s2>;
			o.appendChild(s2.children()[0]);
			trace(s2.toXMLString(), o.children().length(), o.toString());
			// delete on an XMLList item that is text
			var d:XML = <d>one<b/>two</d>;
			var kids:XMLList = d.children();
			delete kids[0];
			trace(kids.length(), d.children().length(), d.text(), d.toString() == d.toXMLString());
			// an attribute
			trace(<g h="1"/>.attributes()[0].nodeKind());
		}
	}
}
