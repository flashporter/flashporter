package
{
	import flash.display.Sprite;

	public class UnderPointLeaf extends Sprite
	{
		public static var asked:int = 0;

		public function UnderPointLeaf()
		{
			graphics.beginFill(0xff);
			graphics.drawRect(0, 0, 10, 10);
		}

		override public function contentBox():Boolean
		{
			asked++;
			return super.contentBox();
		}
	}
}
