package
{
	// String.localeCompare was missing (2026-12-16): it gave undefined ("no such String method"), so a sort
	// by it kept the list as it was. Flash documents only the sign of the result; this test checks the sign.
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
		}
	}
}
