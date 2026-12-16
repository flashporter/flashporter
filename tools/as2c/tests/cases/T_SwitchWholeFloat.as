package
{
	// 2026-12-16, found by reading the translator (no game showed it yet; audit CODE_REVIEW_TOOLS_C 2026-12-08):
	// a switch on an int or uint whose cases are whole numbers written as 1.0, 1e3 or 2. took the plain C switch
	// with the literal's text, and `case 1.0:` is not a C integer constant (gcc: "case label does not reduce to
	// an integer constant"). A case of 1e999 (Infinity) stopped the tool (int(inf)). Flash compares with ===:
	// 1 === 1.0, and no int equals Infinity. 1e999 itself was written as C text past a double (MSVC refuses it).
	public class T_SwitchWholeFloat
	{
		private static function name(i:int):String
		{
			switch (i)
			{
				case 1.0: return "one";
				case 1e3: return "thousand";
				case 2.: return "two";
				default: return "other";
			}
		}

		private static function big(u:uint):String
		{
			switch (u)
			{
				case 1e999: return "inf";
				case 7: return "seven";
			}
			return "none";
		}

		public static function run():void
		{
			trace(name(1), name(1000), name(2), name(3));
			trace(big(7), big(8));
			var inf:Number = 1e999;
			trace(inf, -1e999, inf == Infinity);
		}
	}
}
