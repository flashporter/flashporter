package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08):
	// for (var i = <an E4X filter>...): the filter's loop, made before the value, was joined with commas into the
	// for's first clause, `for (_t1 = ..., for (...) {, ..., i = ...; i < 3; i++)`, which did not compile.
	public class T_ForVarFilter
	{
		public static function run():void
		{
			var x:XML = <a><b id="1"/><b id="2"/><b id="2"/></a>;
			for (var i:int = x.b.(@id == 1).length(); i < 3; i++)
				trace("i", i);
			var s:String = "";
			outer: for (var k:int = 0, n:int = x.b.(@id == 2).length(); k < n; k++)
			{
				if (k == 0)
					continue outer;
				s += k;
			}
			trace(s, k, n);
			// the condition needs a filter too: the loop's other form (for (first = true;; ))
			for (var j:int = x.b.(@id == 1).length(); j <= x.b.(@id == 2).length(); j++)
				trace("j", j);
		}
	}
}
