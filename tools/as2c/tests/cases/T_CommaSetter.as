package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08):
	// a comma expression whose last item assigns through a setter. The C setter returns nothing and the value
	// of the assignment is kept beside it; x_Comma passed on only the type, so the comma's value was lost:
	// r = (0, o.v = 5) stored 0. Flash: the value of a comma expression is its last item, here 5.
	public class T_CommaSetter
	{
		private var _v:int = 0;
		public function get v():int { return _v; }
		public function set v(x:int):void { _v = x * 2; }
		private static var n:int = 0;
		private static function step():int { n++; return n; }
		public static function run():void
		{
			var o:T_CommaSetter = new T_CommaSetter();
			var r:int = (0, o.v = 5);
			trace(r, o.v);
			var a:* = (step(), o.v = 7);
			trace(a, o.v, n);
			var s:String = "x" + (step(), o.v = 9);
			trace(s, o.v, n);
			(step(), o.v = 11);
			trace(o.v, n);
			// a value with an effect, or one that reads the property: evaluated once, before the setter
			n = 0;
			var q:int = (0, o.v = step());
			trace(q, o.v, n);
			var w:int = (0, o.v = o.v + 1);
			trace(w, o.v);
		}
	}
}
