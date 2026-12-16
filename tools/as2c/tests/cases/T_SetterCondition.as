package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08):
	// an assignment through a setter used as a condition, if (o.v = 5). The C setter returns nothing, so the
	// assignment's type is void, and as_bool read a void expression as false: the branch was never taken and a
	// while loop never ran. Flash: the condition is the assigned value (ASC warns, but compiles it).
	public class T_SetterCondition
	{
		private var _v:int = 0;
		public function get v():int { return _v; }
		public function set v(x:int):void { _v = x * 2; }
		private static var _s:String = "";
		public static function get s():String { return _s; }
		public static function set s(x:String):void { _s = x + "!"; }
		private static var n:int = 0;
		private static function step():int { n++; return n; }
		public static function run():void
		{
			var o:T_SetterCondition = new T_SetterCondition();
			if (o.v = 5) { trace("if", o.v); } else { trace("else", o.v); }
			if (o.v = 0) { trace("if", o.v); } else { trace("else", o.v); }
			trace(!(o.v = 3), (o.v = 4) ? "yes" : "no", o.v);
			var k:int = 3;
			var runs:int = 0;
			while (o.v = k) { runs++; k--; }
			trace(runs, o.v);
			if ((o.v = 1) && (s = "a")) { trace("and", o.v, s); }
			// the value before the setter's coercion (0.5, true; v stores int(0.5) * 2), and a call made once
			if (o.v = 0.5) { trace("half", o.v); }
			if (o.v = step()) { trace("step", o.v, n); }
			if (s = "") { trace("s if"); } else { trace("s else", s); }
		}
	}
}
