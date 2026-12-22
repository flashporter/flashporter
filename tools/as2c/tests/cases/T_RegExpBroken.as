package
{
	// 2026-12-21: a broken pattern was read as far as it went and matched ("(?<name" matched everything). Flash's
	// RegExp is PCRE: a pattern that does not compile makes a RegExp that never matches (avmplus RegExpObject), it
	// throws nothing. Not run in Flash Player here. Found by the audit of 2026-12-19; no game showed it.
	public class T_RegExpBroken
	{
		public static function run():void
		{
			var bad:Array = ["(?<name", "(?<1a>x)", "a(", "a(b", "a)", "[a", "[z-a]", "*a", "a**", "a|+", "a{3,1}", "a{70000}",
				"(?#a", "a\\", "[[:nope:]]"];
			for (var i:int = 0; i < bad.length; i++) {
				var re:RegExp = new RegExp(bad[i], "g");
				var s:String = "xa(b)a{3,1}*[z-a]\\";
				if (re.test(s) || re.exec(s) != null || s.search(re) != -1 || s.match(re).length != 0
						|| s.replace(re, "!") != s || s.split(re).length != 1) {
					trace("matches:", bad[i]);
				}
			}
			var one:RegExp = new RegExp("a(");
			trace(one.source, one.toString(), "a(".match(one), one.lastIndex);
			// these look odd and are fine
			trace("a{b".match(/a{b/)[0], "a]}".match(/a]}/)[0], "a{,3}".match(/a{,3}/)[0], "a-".match(/[a-]+/)[0], "x{".match(/x{/)[0]);
		}
	}
}
