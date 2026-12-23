package
{
	import flash.display.Sprite;

	// a Sprite with a w x h content at (0, 0), as a Sprite whose graphics drew a rectangle
	public class DispBox extends Sprite
	{
		private var w:Number;
		private var h:Number;

		public function DispBox(w:Number, h:Number)
		{
			super();
			this.w = w;
			this.h = h;
		}

		override public function contentRect():Array
		{
			return [0, 0, w, h];
		}

		// (the engine's classes with a box of their own give both: Sprite's reads its Graphics, not contentRect)
		override public function contentBox():Boolean
		{
			boxL = boxT = 0;
			boxR = w;
			boxB = h;
			return true;
		}
	}
}
