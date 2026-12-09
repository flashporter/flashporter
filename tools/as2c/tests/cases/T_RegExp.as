package
{
	public class T_RegExp
	{
		public static function run():void
		{
			// The expected lines come from ECMA-262 (3rd ed.), the spec AS3's RegExp follows; they were
			// not checked in Flash Player (there is none on this machine).
			// [] matches nothing; [^] matches any character (ECMA-262 15.10.2.11)
			trace("abc".match(/[]/));
			trace("abc".match(/[^]/));
			trace("abc".replace(/[]/g, "-"));
			// [\b] is the backspace character inside a class (15.10.2.19)
			trace(("\u0008x").match(/[\b]/) != null, "x".match(/[\b]/) != null);
			trace(("\u0008x").replace(/[\b]/, "B"));
			// \s has every Unicode space separator (ES3 WhiteSpace: <USP>)
			trace("\u2003".match(/\s/) != null, "a".match(/\s/) != null);
			trace("\u2000\u2001\u2002\u2003\u200A\u202F\u205F\u3000\u1680".replace(/\s/g, "_"));
			// a String pattern is a RegExp for match/search, literal for replace/split
			trace("abc".match("[a-c]"));
			trace("a1b".search("\\d"));
			trace("abc".match("x"));
			trace("abc".replace("b", function(m:String, i:int, s:String):String { return "[" + m + i + "]"; }));
			trace("abc".replace("", function(m:String, i:int, s:String):String { return "<" + m + i + s.length + ">"; })); // an empty pattern: the function at 0
			trace("a.b".split(".").join("|"));
			// exec's result carries index and input (RF-38)
			var m:Array = /b/.exec("abc");
			trace(m.index, m.input);
			// a String pattern is literal: no /pattern/flags reading
			trace("x/a/y".replace("/a/", "-"));
			// \cA is the control character (ES3 CharacterEscape)
			trace(String.fromCharCode(1).match(/\cA/) != null, String.fromCharCode(2).match(/\cB/) != null, "c".match(/\c/) != null);
			// i folds Latin-1 letters in a class too
			trace("é".match(/[É]/i) != null, "É".match(/[é]/i) != null);
			// \012 is an octal escape (the line feed), \0 the NUL
			trace(String.fromCharCode(10).match(/\012/) != null, String.fromCharCode(0).match(/\0/) != null);
			// a String searchValue: $$ $& $` $' (no capture groups)
			trace("abc".replace("b", "[$&]"), "abc".replace("b", "$$"), "abc".replace("b", "<$`>"), "abc".replace("b", "<$'>"));
			// Latin Extended-A folding (Turkish letters): ğ/Ğ and ş/Ş match; ı/I do not (Unicode's default)
			trace("ğ".match(/Ğ/i) != null, "ş".match(/Ş/i) != null, "ı".match(/I/i) != null);
			trace("ā".match(/[Ā]/i) != null);
			// a range that does not fold as a whole: [@-Z] takes z, not _ (64..122 folded)
			trace("_".match(/[@-Z]/i) != null, "z".match(/[@-Z]/i) != null, "ą".match(/[Ā-Ą]/i) != null);
			// a backreference under i folds too
			var br:RegExp = /(é)\1/i;
			trace(br.test("éÉ"), /(a)\1/i.test("aA"));
			// the whole BMP table: Greek and Cyrillic too
			trace("σ".match(/Σ/i) != null, "ж".match(/Ж/i) != null, "ς".match(/Σ/i) != null);
			// a malformed \x / \u is an identity escape; \c without a letter is the two characters
			trace("x1".match(/\x1/) != null, "A".match(/\x41/) != null, "u12".match(/\u12/) != null);
			trace((String.fromCharCode(92) + "c").match(/\c/) != null, "c".match(/\c/) != null);
			// a global match with nothing matched is an empty Array, not null
			trace("abc".match(/x/g).length, "abc".match(/x/g) != null);
			// flags with a RegExp argument: Error #1100
			try {
				new RegExp(/a/, "g");
				trace("no error");
			} catch (e:Error) {
				trace("flags error", e.errorID);
			}
			// a group inside a quantifier is reset at each iteration (ECMA-262 15.10.2.5's own example)
			var rep:Array = /(z)((a+)?(b+)?(c))*/.exec("zaacbbbcac");
			trace(rep[2], rep[3], rep[4], rep[5]);
		}
	}
}
