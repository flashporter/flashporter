// flash.text.engine.EastAsianJustifier: a line is filled between all its characters.
package flash.text.engine
{
	public final class EastAsianJustifier extends TextJustifier
	{
		public var justificationStyle:String;
		public var composeTrailingIdeographicSpaces:Boolean = false;

		public function EastAsianJustifier(locale:String = "ja", lineJustification:String = "allButLast", justificationStyle:String = "pushInKinsoku")
		{
			super(locale, lineJustification);
			this.justificationStyle = justificationStyle;
		}

		override public function get everywhere():Boolean { return true; }
		override public function clone():TextJustifier { return new EastAsianJustifier(locale, lineJustification, justificationStyle); }
	}
}
