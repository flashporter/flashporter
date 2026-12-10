package
{
	import flash.utils.ByteArray;

	// 2026-12-10 (tools/as2c/lang.py, port/lang, as3rt.c NativeText_lang): a game's texts by their place in the code,
	// "<Class>.<member>#<n>" (the n-th string literal of the member), never by what they say. tests/lang: en.json (the
	// console's wording of the game's own texts) and fr.json, the language the test main runs in; a text fr does not
	// name is en's, one neither names the code's. {"whole": ...} is the whole "+" chain the literal starts (a text made
	// at run time). A data file's texts by their XML path: port.py writes the French copy, as3_embed_path reads it.
	public class T_Lang
	{
		[Embed(source = "pics/lang.xml", mimeType = "application/octet-stream")] private static var File:Class;

		public static function run():void
		{
			for (var i:int = 0; i < 2; i++) {
				trace("PRESS SPACE"); // #1, en only: PRESS A (twice: the second from the cache)
				trace("Hello"); // #2, fr: Bonjour
			}
			trace("Hello"); // #3: named by no table: Hello
			var k:String = "Z";
			trace(" Jump: " + k + "!"); // #5 (the "Z" above is #4), fr {"whole"}: " Saut : A" (the "!" is #6)
			trace(T_LangOther.text()); // T_LangOther.text#1, fr: Autre
			var b:ByteArray = new File();
			var x:XML = new XML(b.readUTFBytes(b.length));
			trace(x.line[0] + " | " + x.line[1]); // Bonjour <toi> | World & you
			parts();
		}

		private static var calls:int = 0;

		private static function key():String
		{
			calls++;
			return "Z";
		}

		// a "whole" chain with parts that are not literals (NativeText.langParts): the table's {1}, {2} are those parts,
		// in the code's order, each worked out once ("calls 1"); "{{" is a "{", a {n} with no such part stays as it is
		public static function parts():void
		{
			var name:String = "Bob"; // #1
			trace("Hi, " + name + "! Press " + key() + " now"); // #2 fr {"whole": "{2} : {1}, appuie sur A {{ok} {9}"}
			trace("calls " + calls); // #5
			trace("Yo " + name); // #6, en {"whole": "Hey {1}"}, fr does not name it
		}
	}
}

class T_LangOther
{
	public static function text():String
	{
		return "Other";
	}
}
