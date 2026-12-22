// flash.ui.ContextMenuClipboardItems: which of a text's entries the menu can use (ContextMenu.clipboardItems).
package flash.ui
{
	public final class ContextMenuClipboardItems
	{
		public var copy:Boolean = false;
		public var cut:Boolean = false;
		public var paste:Boolean = false;
		public var clear:Boolean = false;
		public var selectAll:Boolean = true;

		public function clone():ContextMenuClipboardItems
		{
			var c:ContextMenuClipboardItems = new ContextMenuClipboardItems();
			c.copy = copy;
			c.cut = cut;
			c.paste = paste;
			c.clear = clear;
			c.selectAll = selectAll;
			return c;
		}
	}
}
