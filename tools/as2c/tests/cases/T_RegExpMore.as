package
{
	// 2026-12-21: what PCRE (Flash's RegExp) reads and ours did not: a named group is a property of the result, a class
	// name in a class ([[:alnum:]], used by a game's e-mail check), (?#comment), a class after a - in a class, the atomic
	// group and a++; and the backtracking of the matcher that no longer calls itself, form by form. The expected lines
	// were compared with Python's re (scratch run), not with Flash Player.
	public class T_RegExpMore
	{
		private static function show(re:RegExp, s:String):void
		{
			var m:Array = re.exec(s);
			trace(m == null ? "null" : m.index + ":" + m.join("|"));
		}

		public static function run():void
		{
			var m:Array = /(?P<year>\d+)-(?<month>\d+)/.exec("on 2026-12");
			trace(m.year, m.month, m[1], m.index);
			show(/^([[:alnum:]]+\.)*[[:alnum:]]+@/, "a.b1.c@x");
			show(/[[:^digit:][:space:]]+/, "12ab c3");
			show(/a(?#the first)b/, "ab");
			show(/[a-\d]+/, "z1-a");
			show(/(?>a+)b/, "aab");
			show(/(?>a+)ab/, "aab");
			show(/a++ab/, "aab");
			show(/x*+y/, "xxy");
			// greedy, lazy, counted, nested
			show(/a.*b/, "xaabcbz");
			show(/a.*?b/, "xaabcbz");
			show(/a{2,3}/, "aaaa");
			show(/a{2,3}?/, "aaaa");
			show(/(a{1,2}){2}/, "aaa");
			show(/(?:a{1,2}?){2}b/, "aaab");
			show(/(a|ab)(c|bcd)(d*)/, "abcd");
			show(/(a*)*/, "b");
			show(/(a*)+/, "aab");
			show(/(?:a?)*?b/, "aab");
			show(/(a+|b)*?c/, "aabac");
			show(/((a)|b)*/, "ab");
			show(/(x+x+)+y/, "xxxxxxxy");
			show(/(.*)(\d+)/, "ab123");
			show(/(.*?)(\d+)$/, "ab123");
			show(/(a)(?=b(c))/, "acabc");
			show(/a(?!b)(.)/, "abac");
			show(/(?<=\$)\d+/, "1 $25");
			show(/(?<!\$)\b\d+/, "$1 25");
			show(/(?<=ab|c)d/, "bdabd");
			show(/(?<=(a+))b/, "aab");
			show(/(['"]).*?\1/, "say 'a\"b' c");
			show(/(\w+) \1/i, "the Cat cat");
			show(/\bfoo\B/, "foo food");
			show(/^b$/m, "a\nb\nc");
			show(/(?:(a)|(b)|(c))+/, "abc");
			show(/(?=(a+))a*b\1/, "baaabac");
			show(/[^]a/, "\na");
			show(/a{0}b/, "ab");
			show(/(?:ab){2,}?c/, "xabababc");
			var g:RegExp = /a(b)?/g;
			show(g, "abaab");
			show(g, "abaab");
			show(g, "abaab");
			show(g, "abaab");
			trace("aaa".replace(/a*?/g, "-"), "abc".replace(/(?:)/g, "."), "a1b22".replace(/\d+/g, function(...r):String { return "<" + r[0].length + ">"; }));
		}
	}
}
