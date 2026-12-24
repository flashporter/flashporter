package
{
	import flash.text.TextField;
	import flash.text.TextFormat;

	// 2026-12-24: a text field rounds the numbers of its format, a half to the even one, and its size is 1 or more; the letter spacing
	// stays as it is. A size of 12.7 was drawn as 12. Read from Flash Player 32.
	public class T_TextFormatWhole
	{
		public static function run():void
		{
			var t:TextField = new TextField(), f:TextFormat = new TextFormat();
			for each (var size:Number in [12.4, 12.5, 12.7, 13.5, 0, -3])
			{
				f.size = size;
				t.defaultTextFormat = f;
				trace(size, t.defaultTextFormat.size);
			}
			for each (var v:Number in [2.5, 3.5, -2.5, -3.5, 2.4, -4])
			{
				f.leading = f.indent = f.leftMargin = f.blockIndent = v;
				t.defaultTextFormat = f;
				var g:TextFormat = t.defaultTextFormat;
				trace(v, g.leading, g.indent, g.leftMargin, g.blockIndent);
			}
			f.letterSpacing = 0.25;
			t.defaultTextFormat = f;
			trace(t.defaultTextFormat.letterSpacing);
		}
	}
}
