package
{
	// 2026-12-23: a String's method on an untyped value is remembered by its place in the program (as3rt.c string_site; Hack Slash
	// Crawl's entity.etype.substr(0, 3)). One place that sees Strings, objects and other arguments in turn must stay right.
	public class T_StringSite
	{
		private static function cut(o:*, a:*, b:*):*
		{
			return o.substr(a, b);
		}

		private static function find(o:*, what:*, from:*):*
		{
			return o.indexOf(what, from);
		}

		public static function run():void
		{
			var own:Object = {substr: function(a:*, b:*):String { return "own " + a + b; }};
			var each:Array = ["mob_rat", own, "vfx", "", "mob_pc", own];
			for each (var o:* in each)
			{
				trace(cut(o, 0, 3), cut(o, "1", 2), cut(o, -2, 2), cut(o, 1.9, 2.9));
			}
			trace(cut("abcdef", 2, 3), cut("abcdef", null, 2), cut("abcdef", NaN, 1));
			var lists:Array = ["banana", ["a", "n", 7], "", [null, "n"]];
			for each (o in lists)
			{
				trace(find(o, "n", 0), find(o, "n", 3), find(o, 7, 0), find(o, null, 0));
			}
			var s:* = "a,b,c";
			trace(s.split(",").length, s.split(",", 2).length, s.charAt(2), s.charAt(), s.charCodeAt(0), s.charCodeAt(99), s.substring(3, 1));
			String.prototype.substr = function(a:*, b:*):String { return "proto"; };
			trace(cut("mob_rat", 0, 3));
		}
	}
}
