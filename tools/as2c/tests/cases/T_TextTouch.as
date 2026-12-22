package
{
	import flash.display.SwfCharacter;
	import flash.display.SwfShape;
	import flash.text.StaticText;

	// a static text takes the pointer in its whole box, also between its letters; a shape only where it is painted. The
	// stylus on Lume's "Continue" was between two letters and nothing happened (2026-12-22)
	public class T_TextTouch
	{
		public static function run():void
		{
			var c:SwfCharacter = new SwfCharacter();
			c.id = 91;
			c.kind = SwfCharacter.TILED;
			c.width = 256;
			c.height = 10;
			c.regions = [0, 0]; // nothing painted in it
			c.text = "a b";
			var text:StaticText = new StaticText(c);
			var shape:SwfShape = new SwfShape(c);
			trace(text.mouseHitTest(5, 5), text.mouseHitTest(5, 11), text.mouseHitTest(NaN, 5));
			trace(shape.mouseHitTest(5, 5));
			trace(text.hitTestPoint(5, 5, true));
		}
	}
}
