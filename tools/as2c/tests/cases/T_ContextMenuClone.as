// flash.ui.ContextMenu (2026-12-23): clone() shared its entries with the original and forgot builtInItems, the entries had no
// clone(), and clipboardItems, clipboardMenu and link were missing. KeyboardType.
package {
	import flash.net.URLRequest;
	import flash.ui.ContextMenu;
	import flash.ui.ContextMenuBuiltInItems;
	import flash.ui.ContextMenuItem;
	import flash.ui.Keyboard;
	import flash.ui.KeyboardType;

	public class T_ContextMenuClone {
		public static function run():void {
			var m:ContextMenu = new ContextMenu();
			m.customItems.push(new ContextMenuItem("About", true, false));
			m.hideBuiltInItems();
			m.builtInItems.print = true;
			m.clipboardMenu = true;
			m.clipboardItems.copy = true;
			m.link = new URLRequest("a.html");
			var c:ContextMenu = m.clone();
			m.customItems[0].caption = "Changed";
			m.builtInItems.print = false;
			m.clipboardItems.copy = false;
			var item:ContextMenuItem = c.customItems[0];
			trace(c.customItems.length, item.caption, item.separatorBefore, item.enabled, item.visible);
			trace(c.builtInItems.print, c.builtInItems.zoom, c.clipboardMenu, c.clipboardItems.copy, c.clipboardItems.selectAll, c.link.url);
			var b:ContextMenuBuiltInItems = new ContextMenuBuiltInItems();
			b.save = false;
			trace(b.clone().save, b.clone().loop);
			trace(Keyboard.physicalKeyboardType == KeyboardType.NONE, KeyboardType.ALPHANUMERIC, KeyboardType.KEYPAD);
		}
	}
}
