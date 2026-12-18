package
{
	// 2026-12-04: x.child(n)[i], x.n.length() and an XMLList used as one element make no list (emit.py xml_lists); an element
	// without children has a list of its own only once it gets one (as3rt.c xmlNoChildren); the reader's shorter ways
	public class T_XmlLists
	{
		private static function at(x:XML, n:String, i:int):String
		{
			var e:XML = x.child(n)[i];
			return e == null ? "none" : e.@id.toString();
		}

		private static function change(x:XML):String
		{
			x.appendChild(<a id="new"/>);
			return "a";
		}

		public static function run():void
		{
			var x:XML = <r><a id="1"/><b id="2">two</b><a id="3"><c/></a></r>;
			var i:int = 1;
			trace(x.child("*").length(), x.child("a").length(), x.a.length(), x.child("none").length(), x.children().length(), x.children()[0].children().length());
			trace(at(x, "*", 0), at(x, "*", 2), at(x, "*", 3), at(x, "a", 1), at(x, "a", 2), at(x, "a", -1), at(x, "b", 0), at(x, "1", 0), at(x, "1", 1));
			trace(x.child("*")[i].@id, x.child("*")[i++].toString(), i, x.children()[i].@id, x.a[1].c.length());
			trace(x.child(change(x))[2].@id, x.a.length(), x.child(change(x)).length());
			for (i = 0; i < x.child("a").length(); i++)
			{
				x.child("a")[i].@id = "n" + i;
			}
			trace(x.toXMLString());
			// two elements without children do not share what is put in one
			var p:XML = <p/>, q:XML = <q/>, copy:XML;
			p.appendChild(<k/>);
			trace(p.children().length(), q.children().length(), q.toXMLString(), p.toXMLString());
			copy = new XML(q);
			copy.appendChild(p);
			trace(q.children().length(), copy.k.length(), copy.p.length(), copy.p.k.length());
			p.k = "text";
			delete p.k;
			trace(p.children().length(), p.toXMLString());
			p.appendChild(<k>again</k>);
			trace(p.k, q.children().length());
			// the text of an element, with spaces, entities, comments, CDATA and several parts. Its children are four: the two texts
			// are nodes of their own between <i/> and <j/> (XML_AUDIT X-03, T_XmlTextNodes)
			var t:XML = new XML("<?xml version='1.0'?><!DOCTYPE t><!-- c --><t  one = '1'\ttwo=\"a &amp; b\">  first &lt; <i/>\n <!-- no --> second<![CDATA[<&>]]><?p i?><j\tx='&quot;'/></t>");
			trace("[" + t.text() + "]", t.@one, t.@two, t.children().length(), t.j.@x);
			trace(new XML("<e>\n\t </e>").toString().length);
			// markup that never ends is a TypeError in Flash; a half-read tree came back here before (XML_AUDIT X-06, T_XmlParseErrors)
			for each (var badText:String in ["<e a='1'", "<e>open", "<e><f>1</f"]) {
				try {
					trace("read", new XML(badText).toXMLString());
				} catch (xmlErr:TypeError) {
					trace("TypeError", xmlErr.errorID);
				}
			}
		}
	}
}
