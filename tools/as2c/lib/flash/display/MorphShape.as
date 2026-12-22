// flash.display.MorphShape: a morph shape (DefineMorphShape) of a SWF's timeline, the picture the asset step drew
// of it at the ratio it is placed with (tools/swftimeline).
// ADAPTATION: Flash's MorphShape is a DisplayObject, not a Shape; here `is Shape` is true too.
package flash.display
{
	public class MorphShape extends SwfShape
	{
		public function MorphShape(c:SwfCharacter)
		{
			super(c);
		}

		override public function solidRect():Array { return null; }
	}
}
