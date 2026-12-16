package
{
	// An untyped Array's key (audit CODE_REVIEW_AS3_2026-12-08 L2): only a whole number written as such ("2") is
	// an index; "1.5", "01", true and null are names of dynamic properties, as in Flash. They read item 1 and
	// overwrote item 1 or 0. A Vector keeps reading any number text as an index.
	public class T_ArrayIndexText
	{
		public static function run():void
		{
			var a:* = [10, 20, 30];
			trace(a["1.5"], a["01"], a["1"]);
			a["1.5"] = "x";
			a["01"] = "y";
			a[true] = "z";
			a[null] = "n";
			trace(a.length, a, a["1.5"], a["01"], a["true"], a["null"]);
			a["2"] = 33;
			trace(a[2], "1.5" in a, "01" in a, "1" in a);
			var v:* = new Vector.<int>();
			v.push(1);
			v.push(2);
			trace(v["1"], v[0]);
		}
	}
}
