package
{
	// 2026-12-16, found by reading the translator (no game showed it yet): an E4X attribute is an XMLList in AS3,
	// and as2c holds it as its text. x.@a.length() took the String's length and called it: "call of a value that is
	// not a function" and undefined. `var l:XMLList = x.@a` cast the text to a list, and l.length() read a string
	// as a list (0 here).
	public class T_XmlAttrList
	{
		public static function run():void
		{
			var x:XML = <root a="1" empty="" b="two" null="n"><item id="7">one</item></root>;
			trace(x.@a.length(), x.@empty.length(), x.@missing.length(), x.@*.length());
			trace(x.attribute("b").length(), x.attribute("b"), x.item[0].@id.length(), x.item[0].@id);
			var name:String = "b";
			trace(x.@[name].length(), x.attribute(name) == "two");
			var star:String = "*";
			// a name known at run time; not null: Flash throws TypeError #1010 for attribute(null)
			// (avmplus Toplevel::ToAttributeName), it is not the attribute named "null"
			var nk:String = "null";
			var nl:XMLList = x.attribute(nk);
			var sl:XMLList = x.@[star];
			trace(x.@[star].length(), x.attribute(nk).length(), x.attribute(nk), nl.length(), sl.length());
			var l:XMLList = x.@b;
			trace(l.length(), l.toString(), l[0].name());
			var none:XMLList = x.@missing;
			trace(none.length(), none.toString() == "");
			var all:XMLList = x.@*;
			trace(all.length(), all[1].name(), all[2]);
			var n:int = 0;
			for each (var e:XML in x.@*) {
				n++;
			}
			trace(n, x.item.(@id.length() > 0).length());
		}
	}
}
