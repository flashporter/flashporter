// flash.ui.ContextMenu: the right-click menu. The console has no right click: a menu is built and
// kept, never shown, its events never sent.
package flash.ui
{
	import flash.events.EventDispatcher;
	import flash.net.URLRequest;

	public final class ContextMenu extends EventDispatcher
	{
		public var customItems:Array = [];
		public var builtInItems:ContextMenuBuiltInItems = new ContextMenuBuiltInItems();
		public var items:Array = [];
		public var clipboardItems:ContextMenuClipboardItems = new ContextMenuClipboardItems();
		public var clipboardMenu:Boolean = false;
		public var link:URLRequest = null;

		public function ContextMenu()
		{
			super();
		}

		public static function get isSupported():Boolean { return false; }

		public function hideBuiltInItems():void
		{
			builtInItems.forwardAndBack = builtInItems.loop = builtInItems.play = builtInItems.print = false;
			builtInItems.quality = builtInItems.rewind = builtInItems.save = builtInItems.zoom = false;
		}

		public function clone():ContextMenu
		{
			var c:ContextMenu = new ContextMenu();
			// its own entries, so a change to the copy does not reach this menu
			for each (var item:ContextMenuItem in customItems)
				c.customItems.push(item.clone());
			c.builtInItems = builtInItems.clone();
			c.clipboardItems = clipboardItems.clone();
			c.clipboardMenu = clipboardMenu;
			c.link = link;
			return c;
		}
	}
}
