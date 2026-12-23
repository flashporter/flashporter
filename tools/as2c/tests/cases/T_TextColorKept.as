package
{
	import flash.text.TextField;
	import flash.text.TextFormat;

	// textColor set before the text (the usual order) is kept when the text is set: it is the default
	// format's color too, as in Flash. It was lost: the text drew black and textColor read back 0.
	public class T_TextColorKept
	{
		public static function run():void
		{
			var t:TextField = new TextField();
			t.textColor = 0xFF0000;
			t.text = "red";
			trace(t.textColor.toString(16), uint(t.getTextFormat().color).toString(16), uint(t.defaultTextFormat.color).toString(16));
			t.appendText(" more");
			trace(uint(t.getTextFormat(5, 6).color).toString(16));
			t.text = "again";
			trace(t.textColor.toString(16));
			var f:TextFormat = new TextFormat();
			f.color = 0x00FF00;
			t.defaultTextFormat = f;
			t.text = "green";
			trace(t.textColor.toString(16));
			var u:TextField = new TextField();
			u.text = "first";
			u.textColor = 0x0000FF;
			trace(u.textColor.toString(16), uint(u.getTextFormat().color).toString(16));
		}
	}
}
