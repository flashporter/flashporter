package flash.ui
{
	public final class ContextMenuBuiltInItems
	{
		public var forwardAndBack:Boolean = true;
		public var loop:Boolean = true;
		public var play:Boolean = true;
		public var print:Boolean = true;
		public var quality:Boolean = true;
		public var rewind:Boolean = true;
		public var save:Boolean = true;
		public var zoom:Boolean = true;

		public function ContextMenuBuiltInItems()
		{
		}

		public function clone():ContextMenuBuiltInItems
		{
			var c:ContextMenuBuiltInItems = new ContextMenuBuiltInItems();
			c.forwardAndBack = forwardAndBack;
			c.loop = loop;
			c.play = play;
			c.print = print;
			c.quality = quality;
			c.rewind = rewind;
			c.save = save;
			c.zoom = zoom;
			return c;
		}
	}
}
