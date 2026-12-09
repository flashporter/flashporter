package
{
	// a font made with the code points of the text (tools/port.py convert_font, format 2) is looked
	// up by code point, not by UTF-8 byte, and a code point it does not hold gives 0, not a wrong glyph
	import flash.text.TextField;
	import flash.text.TextRender;

	public class T_TextChars
	{
		public static function run():void
		{
			trace(TextRender.advanceText("system", 16, "é"));      // in the test font (run_tests.py)
			trace(TextRender.advanceText("system", 16, "ş"));      // not in it
			trace(TextRender.advanceText("system", 16, "café"));   // c a f + é
			var t:TextField = new TextField();
			t.text = "café";
			trace(t.text.length);                                 // characters: c a f + é = 4, as Flash
		}
	}
}
