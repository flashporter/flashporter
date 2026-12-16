package
{
	// String.split with a RegExp (2026-12-16), two differences from Flash found with Ruffle's avm2/string_split
	// test, run the way SWFRecomp-CC (github.com/PeerInfinity/SWFRecomp-CC) runs Ruffle's test corpus; no game
	// showed them yet:
	// 1. a RegExp in an untyped variable (var re = /b+/) was read as its "/b+/" text: "abbabc".split(re) was
	//    ["abbabc"], Flash gives ["a", "a", "c"].
	// 2. a match of nothing split between characters: Flash stops at the first match that ends where the
	//    last piece ends, so "abc".split(/x*/) is ["abc"]. The limit stops the captures of one match but not
	//    the scan (Flash returns 6 pieces for a limit of 5 below). The expected lines are Ruffle's golden
	//    output of the same calls; SWFRecomp-CC's avm2_regexp.c (MIT) follows the same rule and checks it
	//    against Flash Player 32.
	// 3. (review, 2026-12-16) avmplus RegExpObject::split, the split of Flash Player's AVM2, stops at ANY match of
	//    nothing when the source is not empty, also one past the start: "abc".split(/(?=b)/) and "abc".split(/$/)
	//    are ["abc"] (the scan above gave ["a", "bc"] and ["abc", ""]). And StringClass::_split returns [""] for
	//    an empty String before it looks at the RegExp: "".split(/.*/) has one piece (it gave []).
	public class T_SplitRegExp
	{
		public static function run():void
		{
			var regex:* = /b+/;
			trace("abbabc".split(regex));
			var all:Object = /.*/;
			trace("cccc".split(all).length, "cccc".split(all));
			var o:* = "abbabc";
			trace(o.split(regex), o.split("b"), o.split(null).length);
			trace("ąąbąą".split(/b/));
			trace("abba".split(/(b(b))/));
			trace("aął".split(/(?:)/));
			trace("aąbcde".split(/f*/));
			trace("aąbaababa".split(/b/, 3));
			trace("aąbbaabbabbabbabbabba".split(/(b(b))/, 5));
			trace("a,b,,c".split(/,/), "abc".split(new RegExp("")), "a1b2".split(/\d/));
			var notRe:* = ",";
			trace("x,y".split(notRe), "x,y".split(notRe, 1));
			var u:* = undefined;
			var nl:* = null;
			trace("a,b".split(u).length, "anullb".split(nl));
			trace("abc".split(/(?=b)/), "abc".split(/$/).length, "".split(/.*/).length, "".split(/a/).length, "a b".split(/\b/).length);
		}
	}
}
