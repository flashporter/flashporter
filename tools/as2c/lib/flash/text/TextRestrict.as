// The restrict rule of an input TextField. Moved out of TextField.as unchanged (audit SM1, 2026-12-16).
package flash.text
{
	public class TextRestrict
	{
		// restrict: the characters allowed, ranges "a-z"; ^ first: all but them; \ escapes
		public static function allows(restrict:String, s:String):Boolean
		{
			if (restrict == null || restrict.length == 0)
				return true;
			var pat:String = restrict;
			var negate:Boolean = pat.charAt(0) == "^";
			if (negate)
				pat = pat.substring(1);
			for (var i:int = 0; i < s.length; i++) {
				if (allowedOne(s.charAt(i), pat) == negate)
					return false;
			}
			return true;
		}

		private static function allowedOne(ch:String, pat:String):Boolean
		{
			for (var k:int = 0; k < pat.length; k++) {
				var c:String = pat.charAt(k);
				if (c == "\\" && k + 1 < pat.length) {
					k++;
					if (pat.charAt(k) == ch)
						return true;
				} else if (k + 2 < pat.length && pat.charAt(k + 1) == "-") {
					if (ch >= c && ch <= pat.charAt(k + 2))
						return true;
					k += 2;
				} else if (c == ch) {
					return true;
				}
			}
			return false;
		}
	}
}
