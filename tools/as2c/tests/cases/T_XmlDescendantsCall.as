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
			var names:Array = [];
			for each (var e:XML in x.descendants("i")) {
				names.push(e.@n);
			}
			trace(names.join(","));
			trace(x.descendants().length(), x.descendants("*").length(), x.descendants("none").length());
		}
	}
}
