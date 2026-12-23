package
{
	import flash.desktop.Clipboard;
	import flash.desktop.ClipboardFormats;
	import flash.events.SyncEvent;

	// 2026-12-23, found by scanning 128 games: `delete this` (Scylla Starfighter), `delete [list.splice(..)]` (Auditorium) were
	// places that could not be translated. The value is worked out, nothing is deleted, the answer is true.
	// And three classes of Flash that were not there (Caravaneer 2, 1066).
	public class T_DeleteValue
	{
		private var list:Array = [1, 2, 3, 4];

		private function cut():void
		{
			trace(delete [list.splice(0, 2)], list.join());
			trace(delete list.pop(), list.join());
			delete this;
			trace(list.join());
		}

		public static function run():void
		{
			new T_DeleteValue().cut();
			var c:Clipboard = Clipboard.generalClipboard;
			trace(c.hasFormat(ClipboardFormats.TEXT_FORMAT), c.setData(ClipboardFormats.TEXT_FORMAT, "copied"), c.getData("air:text"), c.formats);
			c.clear();
			trace(c.hasFormat(ClipboardFormats.TEXT_FORMAT));
			trace(new SyncEvent(SyncEvent.SYNC, false, false, [1]).clone().type);
		}
	}
}
