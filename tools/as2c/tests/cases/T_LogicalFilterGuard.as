package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08,
	// left open by the c ? a : b fix): an E4X filter on the right of && or || has its loop written before the
	// statement (x_Filter), so it ran even when the left side decided the result, and a call in the filter ran
	// for a side Flash skips. A c ? a : b inside the skipped side moved its condition there too.
	public class T_LogicalFilterGuard
	{
		private static var seen:int = 0;
		private static function look(id:String):Boolean { seen++; return id == "2"; }
		private static function no():Boolean { return false; }
		private static function ok():Boolean { return true; }
		private static var side:int = 0;
		private static function sideEffect():int { side++; return 9; }

		public static function run():void
		{
			var x:XML = <a><b id="1"/><b id="2"/><b id="2"/></a>;
			var never:Boolean = false;
			var always:Boolean = true;
			var r:Boolean = never && x.b.(look(@id)).length() > 0;
			trace(r, seen);
			r = always || x.b.(look(@id)).length() > 0;
			trace(r, seen);
			r = always && x.b.(look(@id)).length() > 1;
			trace(r, seen);
			r = never || x.b.(look(@id)).length() > 5;
			trace(r, seen);
			// a value-returning && / ||
			var v:* = never && x.b.(look(@id)).length();
			trace(v, seen);
			v = 0 || x.b.(look(@id)).length();
			trace(v, seen);
			// in an if, a while and inside c ? a : b
			if (never && x.b.(look(@id)).length() > 0) {
				trace("wrong");
			}
			var i:int = 0;
			while (i < 2 && x.b.(look(@id)).length() > 0) {
				i++;
			}
			trace(i, seen);
			var c:* = never && (sideEffect() > 0 ? x.b.(look(@id)).length() : 1);
			trace(c, side, seen);
			// a condition with an effect: it runs once, and only the branch it picks
			var d:int = sideEffect() > 100 ? x.b.(look(@id)).length() : -1;
			trace(d, side, seen);
			// the maintainer's case: look must not run when no() is false (&&) or ok() is true (||)
			var y:XML = <r><item id="1"/><item id="2"/></r>;
			seen = 0;
			trace(no() && y.item.(look(@id)).length() > 0, seen);
			trace(ok() || y.item.(look(@id)).length() > 0, seen);
			trace(ok() && y.item.(look(@id)).length() > 0, seen);
		}
	}
}
