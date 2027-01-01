package
{
// Loops that walk a text (emit_opt.py hoist_texts, as3rt.h As3Text): the text is measured once. ASCII and not, short and
// long, surrogate pairs, backwards and jumping, past the end, a text that the loop changes, loops in loops, null.
public class T_TextLoop
{
	private static function build(n:int, extra:String):String
	{
		var s:String = "";
		for (var i:int = 0; i < n; i++)
			s += String.fromCharCode(97 + i % 26) + (i % 50 == 49 ? extra : "");
		return s;
	}

	private static function sum(s:String):Number
	{
		var n:Number = 0;
		for (var i:int = 0; i < s.length; i++)
			n = (n * 31 + s.charCodeAt(i)) % 1000003;
		return n;
	}

	private static function back(s:String):Number
	{
		var n:Number = 0, i:int = s.length;
		while (i-- > 0)
			n = (n * 31 + s.charCodeAt(i)) % 1000003;
		return n;
	}

	private static function jumps(s:String):Number
	{
		var n:Number = 0, at:int = 7;
		for (var i:uint = 0; i < 500; i++) {
			at = (at * 211 + 13) % 4000;
			var c:Number = s.charCodeAt(at);
			n = (n * 31 + (isNaN(c) ? 1 : c) + (s.charAt(at) == "" ? 5 : s.charAt(at).charCodeAt(0))) % 1000003;
		}
		return n;
	}

	private static function letters(s:String):String
	{
		var out:String = "", i:int = 0;
		do {
			if (s.charAt(i) != "b")
				out += s.charAt(i) + "|";
			i++;
		} while (i < s.length);
		return out;
	}

	private static function words(s:String):int
	{
		// loops in a loop over the same text, as a parser has them
		var i:int = 0, n:int = 0;
		while (i < s.length) {
			while (i < s.length && s.charAt(i) == " ")
				i++;
			if (i < s.length)
				n++;
			while (i < s.length && s.charAt(i) != " ")
				i++;
		}
		return n;
	}

	private static function trimmed(s:String):String
	{
		while (s.length > 0 && s.charAt(0) == " ")
			s = s.substr(1);
		return s;
	}

	private static function each(list:Array):String
	{
		var out:String = "";
		for each (var s:String in list)
			for (var i:int = 0; i < s.length; i++)
				out += s.charCodeAt(i) + ",";
		return out;
	}

	private static function thrown(f:Function):String
	{
		try { return String(f()); } catch (e:Error) { return "error " + e.errorID; }
		return "";
	}

	private static function ofNull(s:String):int
	{
		var n:int = 0;
		for (var i:int = 0; i < s.length; i++)
			n++;
		return n;
	}

	private static function letterOfNull(s:String):int
	{
		var n:int = 0;
		while (n < 3 && s.charAt(n) != "z")
			n++;
		return n;
	}

	public static function run():void
	{
		var a:String = build(3000, ""), u:String = build(3000, "é€"), w:String = build(200, "\uD83D\uDE00");
		trace(sum(""), sum("abc"), sum("é€"), sum(a), sum(u), sum(w));
		trace(back(""), back("abc"), back("é€"), back(a), back(u), back(w));
		trace(jumps(a), jumps(u), jumps(w), jumps("abcdefgh"), jumps("é€abcdefgh"));
		trace(letters(""), letters("abcé"), letters(u.substr(0, 120)).length);
		trace(words("  one two  three "), words(""), words(build(70, " ") + " é " + build(70, " x")));
		trace(trimmed("   x y"), trimmed("    ") == "");
		trace(each(["ab", "", "é", a.substr(0, 3)]));
		trace(thrown(function():int { return ofNull(null); }), thrown(function():int { return letterOfNull(null); }));
	}
}
}
