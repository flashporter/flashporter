package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_B 2026-12-08,
	// parse.py:122-124): a block comment that holds a line break did not count as one, so `return /*` and a
	// value on the next line returned the value, and `a /* ... */ ++ b` was read as a++ rather than ++b.
	// ECMAScript (and so AS3) treats a comment with a line break as a line break: a statement that cannot go on
	// over one ends there.
	public class T_BlockCommentLine
	{
		private static function r():*
		{
			return /* the value
			*/ 1;
		}

		private static function s():*
		{
			return /* on one line */ 2;
		}

		public static function run():void
		{
			trace(r(), s());
			var a:int = 1;
			var b:int = 1;
			a /*
			*/ ++
			b;
			trace(a, b);
		}
	}
}
