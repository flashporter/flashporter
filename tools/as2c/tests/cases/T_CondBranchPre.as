package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08):
	// c ? <an E4X filter> : d. The filter's loop is written before the statement (x_Filter), and it ran there
	// whatever c was, so a call in its condition ran for the branch Flash does not take; the condition's own
	// statements came after the branches'. Flash evaluates the condition first, then only the branch it picks.
	public class T_CondBranchPre
	{
		private static var seen:int = 0;
		private static function look(id:String):Boolean { seen++; return id == "2"; }
		private static var order:String = "";
		private static var side:int = 0;
		private static function sideEffect():int { side++; return 9; }
		private static function mark(s:String, v:Boolean):Boolean { order += s; return v; }

		public static function run():void
		{
			var x:XML = <a><b id="1"/><b id="2"/><b id="2"/></a>;
			var c:Boolean = false;
			var k:int = c ? x.b.(look(@id)).length() : -1;
			trace(k, seen);
			c = true;
			k = c ? x.b.(look(@id)).length() : -1;
			trace(k, seen);
			var s:String = x.b.(mark("c", @id == "1")).length() > 0 ? "has " + x.b.(mark("a", @id == "2")).length() : "none";
			trace(s, order);
			trace(c ? "t" : x.b.(look(@id)).length(), seen);
			var u:* = !c ? 10 : (c ? x.b.(@id == "1").length() : 5);
			trace(u);
			// the branch values stay where they are: an earlier argument, an enclosing &&
			var m:int = 0;
			c = false;
			trace(m, c ? x.b.(look(@id)).length() : m++, m, seen);
			var ok:Boolean = false;
			var r:* = ok && (c ? x.b.(look(@id)).length() : sideEffect());
			trace(r, side, seen);
		}
	}
}
