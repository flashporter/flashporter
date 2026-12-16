package
{
	// RegExp(text) called as a function (2026-12-16): as2c read it as a cast of the String's characters to a
	// RegExp object, so the program crashed when it used the value (a segmentation fault in as3_is). Flash
	// makes a new RegExp from the text, like new RegExp(text, flags); RegExp(re) of a RegExp with no flags is
	// re itself (ECMA-262 15.10.3.1). Found with Ruffle's avm2/string_replace test, run the way SWFRecomp-CC
	// (github.com/PeerInfinity/SWFRecomp-CC) runs Ruffle's test corpus; no game showed it yet.
	// An untyped argument (a String in a `*` or Object variable) kept a checked cast and threw TypeError #1034;
	// Flash makes a RegExp of it too, and gives back a RegExp in such a variable as it is (avmplus
	// RegExpClass::call: "If pattern is RegExp and flags is undefined, return pattern unchanged").
	public class T_RegExpCall
	{
		public static function run():void
		{
			var r:RegExp = RegExp("(.)(.)");
			trace(r.source, r.global, "abc".replace(r, "$2$1"));
			var s:String = "b+";
			var g:RegExp = RegExp(s, "g");
			trace(g.source, g.global, "abbcbd".replace(g, "-"));
			var same:RegExp = /x/g;
			trace(RegExp(same) == same);
			var u:* = RegExp("n");
			trace(u is RegExp, "banana".replace(u, "N"));
			var text:* = "a+";
			var fromAny:RegExp = RegExp(text);
			var obj:Object = "b";
			var anyRe:* = same;
			trace(fromAny.source, "caab".replace(fromAny, "-"), RegExp(obj).source, RegExp(anyRe) == same);
		}
	}
}
