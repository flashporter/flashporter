package
{
	// 2026-12-21: the matcher called itself for every character, so a long text overflowed the stack
	// (/^a*$/ on 32768 characters crashed the PC program; the 3DS stack is 1 MB). Found by the audit of 2026-12-19;
	// no game showed it. The results are plain ECMA-262.
	public class T_RegExpLong
	{
		public static function run():void
		{
			var a:String = "a";
			while (a.length < 32768) {
				a += a;
			}
			trace(/^a*$/.test(a), /^a*b/.test(a), /a+?$/.exec(a)[0].length);
			trace(/^(?:a|b)*$/.test(a), /^(a)*$/.exec(a)[1], /^(?:ab?)+$/.test(a));
			trace(/^(?:aa)*?$/.test(a), /^(a|b)+c/.test(a), a.replace(/(aa)+/, "x"));
			trace((a + "b").match(/^[^b]*(b)/)[1], a.substr(0, 500).match(/a/g).length, a.substr(0, 500).replace(/a/g, "").length);
			trace(("x" + a).split(/x/)[1].length, /^(?=(a*))\1$/.test(a), /(?<=a)b/.test(a + "b"));
		}
	}
}
