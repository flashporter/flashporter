package
{
	// XML == XML is E4X node equality (XML_AUDIT X-04; ECMA-357 [[Equals]], Ruffle e4x.rs E4XNode::equals):
	// the names, the attributes in any order, and the children in order. The port compared the text of two
	// simple elements and the markup of others, so a different name or attribute was equal and another
	// attribute order was not.
	public class T_XmlNodeEquals
	{
		public static function run():void
		{
			trace(<p>5</p> == <q>5</q>);
			trace(<a x="1">t</a> == <a x="2">t</a>);
			trace(<a p="1" q="2"><c/></a> == <a q="2" p="1"><c/></a>);
			trace(<a p="1">t</a> == <a p="1">t</a>);
			trace(<a p="1">t</a> == <a p="1" q="2">t</a>);
			trace(<a><b>1</b><c/></a> == <a><b>1</b><c/></a>);
			trace(<a><b>1</b><c/></a> == <a><c/><b>1</b></a>);
			trace(<a><b>1</b></a> == <a><b>2</b></a>);
			trace(<a>t</a> == <a>u</a>);
			var x:XML = <r><p n="1">5</p></r>;
			trace(x.p[0] == <p n="1">5</p>, x.p[0] != <p n="2">5</p>);
			trace(x.p[0] == "5", x.p[0].@n == 1);
		}
	}
}
