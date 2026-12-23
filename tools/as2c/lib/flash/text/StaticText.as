// flash.text.StaticText: a static text (DefineText) of a SWF's timeline. The asset step draws it as a picture
// (tools/swftimeline), so this is a SwfShape that also knows its characters.
// ADAPTATION: Flash's StaticText is a DisplayObject, not a Shape; here `is Shape` is true too.
package flash.text
{
	import flash.display.SwfCharacter;
	import flash.display.SwfShape;

	public class StaticText extends SwfShape
	{
		private var _text:String;

		public function StaticText(c:SwfCharacter)
		{
			super(c);
			_text = c.text == null ? "" : c.text;
		}

		override public function staticText():String { return _text; }

		// its characters, as the fonts' code tables give them; a new line of the text is "\n"
		public function get text():String
		{
			return _text;
		}

		override public function hitTestLocal(lx:Number, ly:Number):Boolean
		{
			return textAsBox ? contentHitTest(lx, ly) : super.hitTestLocal(lx, ly);
		}

		// the pointer is on a text in its whole box. ADAPTATION: Flash does so only for the texts made for its advanced text
		// rendering and asks for the letters' own outlines else; a stylus cannot hit those (T_TextTouch)
		override public function mouseHitTest(x:Number, y:Number):Boolean
		{
			return hitTestPoint(x, y);
		}
	}
}
