// toLowerCase / toUpperCase map characters as Flash Player does (its Unicode 5.1 tables, Ruffle's avm2
// string_case test): İ is i, U+03A2 is ς, Ⴀ is ა, a character Unicode added later stays (Glagolitic),
// ß stays ß
package
{
	public class T_StringCaseFlash
	{
		private static function codes(s:String):String
		{
			var out:Array = [];
			for (var i:int = 0; i < s.length; i++)
				out.push(s.charCodeAt(i).toString(16));
			return out.join(" ");
		}

		public static function run():void
		{
			trace(codes("İ΢ႠⰀAb".toLowerCase()));
			trace(codes("ςϲᾀßⰰz".toUpperCase()));
			trace(codes("İ".toLocaleLowerCase()), codes("ς".toLocaleUpperCase()));
			var u:* = "İX";
			trace(codes(u.toLowerCase()));
			trace("Ünİ".toLowerCase() == "üni", "çşğ".toUpperCase());
		}
	}
}
