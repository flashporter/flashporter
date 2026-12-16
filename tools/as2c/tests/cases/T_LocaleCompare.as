package
{
	// String.localeCompare was missing (2026-12-16): it gave undefined ("no such String method"), so a sort
	// by it kept the list as it was. Then (review of the same day) it gave only -1, 0 or 1, where Flash Player
	// returns the difference of the first two UTF-16 units that differ, else -1, 0 or 1 by length (avmplus
	// core/StringObject.cpp String::Compare). The exact values are ones recorded from Flash Player in Ruffle's
	// tests (avm2/string_locale_compare; from_avmplus ecma3/String/localeCompare_rt: "h" against "H" 32, against
	// "hello" -1, against "flash" 2); "o" against null (1, SWF 11 and later compare with "null": only the sign
	// is recorded there) and the two emoji (11) follow the same rule from the avmplus source.
	public class T_LocaleCompare
	{
		public static function run():void
		{
			var s:String = "apple";
			trace(s.localeCompare("banana") < 0, s.localeCompare("apple") == 0, "pear".localeCompare("peach") > 0);
			trace("a".localeCompare("ab") < 0, "".localeCompare("a") < 0, "u".localeCompare() < 0, "z".localeCompare() > 0);
			var names:Array = ["pear", "apple", "fig"];
			names.sort(function (a:String, b:String):int { return a.localeCompare(b); });
			trace(names);
			var u:* = "kiwi";
			trace(u.localeCompare("kiwi"), typeof s.localeCompare("x"));
			var h:String = "h";
			trace(h.localeCompare("H"), h.localeCompare("hello"), h.localeCompare("flash"), "".localeCompare(""));
			trace("aaaaaa".localeCompare("aaaazz"), "aaaazz".localeCompare("aaaaaa"), "aaaaa".localeCompare("aaaaaa"), "aaaaaaa".localeCompare("aaaaaz"));
			trace("aaaaａａ".localeCompare("aaaazz"), "😋".localeCompare("a"), "😋".localeCompare("😀"), "abc".localeCompare(), "undefined".localeCompare());
			trace("null".localeCompare(null), "o".localeCompare(null), u.localeCompare("kiwis"), u.localeCompare("Kiwi"));
		}
	}
}
