// Declaration of the engine's language tables (as3/as3rt.c NativeText_lang; port/lang, tools/as2c/lang.py): as2c
// turns a text a table names by its id into NativeText.lang(id, text): the chosen language's text for the id, else
// the console's English (port/lang/en.json), else text. A "whole" text of a "+" chain with parts that are not
// literals becomes NativeText.langParts(id, [the chain's parts], "LVL..."): the table's {1}, {2}... are those parts.
package
{
	public class NativeText
	{
		public static function lang(id:String, text:String):String { return text; }
		public static function langParts(id:String, parts:*, mask:String):String { return String(parts); }
	}
}
