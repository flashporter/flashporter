package
{
	import flash.text.TextField;

	// 2026-12-24: width and height of a turned TextField are its box's on the parent, those of a mirrored one are not negative. Flash
	// Player 32 gives 104.2 62.4 (twips) and 200 (the recording text-fields of swf2es, pull request 294).
	public class T_TextTurnedSize
	{
		public static function run():void
		{
			var t:TextField = new TextField();
			t.width = 100;
			t.height = 30;
			t.rotation = 20;
			trace(Math.round(t.width), Math.round(t.height));
			t.rotation = 0;
			t.scaleX = -2;
			trace(t.width, t.height);
			t.width = 50;
			trace(t.width, t.scaleX);
		}
	}
}
