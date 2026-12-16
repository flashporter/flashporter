package
{
	// E4X attributes reached by a name known at run time, and attribute nodes (XML_AUDIT X-01, the parts that
	// #92's static x.@a does not cover): o["@id"] looked for a child element named "@id" and found none,
	// delete x.@* deleted an attribute named "*", and the nodes of attributes() had no parent.
	public class T_XmlAttrDynamic
	{
		public static function run():void
		{
			var x:XML = <a id="42" k="v"><b/></a>;
			var o:Object = x;
			var id:String = "@id";
			trace(o[id]);
			trace(o[id].length(), o["@*"].length(), o["@none"].length());
			trace(o[id] == 42, o["@k"] == "v");
			trace(x.attributes()[0].parent() == x);
			delete x.@*;
			trace(x.toXMLString());
		}
	}
}
