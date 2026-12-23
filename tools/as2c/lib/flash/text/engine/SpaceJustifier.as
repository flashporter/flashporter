// flash.text.engine.SpaceJustifier: a line is filled by wider spaces. ADAPTATION: the three spacings are kept only: a line breaks where its
// spaces have their own width, and they grow as much as the line needs.
package flash.text.engine
{
	public final class SpaceJustifier extends TextJustifier
	{
		public var letterSpacing:Boolean;
		public var minimumSpacing:Number = 0.5;
		public var optimumSpacing:Number = 1;
		public var maximumSpacing:Number = 1.5;

		public function SpaceJustifier(locale:String = "en", lineJustification:String = "unjustified", letterSpacing:Boolean = false)
		{
			super(locale, lineJustification);
			this.letterSpacing = letterSpacing;
		}

		override public function get everywhere():Boolean { return letterSpacing; }

		override public function clone():TextJustifier
		{
			var c:SpaceJustifier = new SpaceJustifier(locale, lineJustification, letterSpacing);
			c.minimumSpacing = minimumSpacing;
			c.optimumSpacing = optimumSpacing;
			c.maximumSpacing = maximumSpacing;
			return c;
		}
	}
}
