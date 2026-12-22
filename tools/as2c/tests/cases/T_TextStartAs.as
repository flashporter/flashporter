package
{
	import flash.text.TextField;
	import flash.text.TextFormat;

	// 2026-12-22: a clip's text field starts as the first one of its character (SwfTimeline.textField, TextField.startAs): the
	// same text, formats and lines; what the program does with one changes neither the other nor the sample
	public class T_TextStartAs
	{
		private static function check(html:String):void
		{
			var sample:TextField = new TextField();
			var f:TextFormat = new TextFormat("Arial", 14, 0x102030);
			f.align = "center";
			sample.defaultTextFormat = f;
			sample.width = 90;
			sample.height = 40;
			sample.multiline = sample.wordWrap = sample.border = true;
			sample.selectable = false;
			sample.htmlText = html;
			sample.x = 7;
			var a:TextField = new TextField(), b:TextField = new TextField();
			a.startAs(sample);
			var html1:String = sample.htmlText;
			trace(a.htmlText == html1, a.numLines == sample.numLines, a.textWidth == sample.textWidth, a.width, a.x, a.border, a.selectable, a.wordWrap);
			a.setTextFormat(new TextFormat(null, 30, 0xFF0000));
			a.textColor = 0x00FF00;
			a.appendText(" more words here");
			b.startAs(sample);
			trace(sample.htmlText == html1, b.htmlText == html1, a.htmlText == html1, b.numLines == sample.numLines);
			b.text = "new";
			trace(b.getTextFormat().size, b.defaultTextFormat.align, sample.htmlText == html1);
		}

		public static function run():void
		{
			check("one two three four five six seven");
			check("one <font color='#FF0000' size='20'>two</font> three <b>four</b> five six");
			check("");
		}
	}
}
