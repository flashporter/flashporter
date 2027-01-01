package
{
	// x.descendants(name) called as a method: it was read as a child element called "descendants" and then
	// called (TypeError #1009 at run time). x..name already gave the same list.
	public class T_XmlDescendantsCall
	{
		public static function run():void
		{
			var x:XML = <r><i n="a">x<i n="b"/></i><j><i n="c"/></j></r>;
			trace(x.descendants("i").length(), x..i.length());
			// x..@name: x's own attribute first, then those below it in the document's order; x..*.@name: only those below.
			// Demons vs Fairyland reads towerInvoc..@modificateur, which the element itself has: the tower's price rose once
			// and no more (2027-01-01)
			var t:XML = <t m="1.5"><a m="2"><b m="3"/>text</a><c/></t>;
			var own:Array = [];
			for each (var m:XML in t..@m) {
				own.push(m.toString());
			}
			trace(t..@m.length(), own.join(","), t..*.@m.length(), Number(t.c..@m), Number(t.a.b..@m));
			var names:Array = [];
			for each (var e:XML in x.descendants("i")) {
				names.push(e.@n);
			}
			trace(names.join(","));
			trace(x.descendants().length(), x.descendants("*").length(), x.descendants("none").length());
		}
	}
}
