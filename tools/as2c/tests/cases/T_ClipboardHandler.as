package {
	import flash.desktop.Clipboard;
	import flash.desktop.ClipboardFormats;

	/** 2026-12-24: Clipboard.setDataHandler was missing. OpenFL has it (src/openfl/desktop/Clipboard.hx) and only tests that it is
	 * there; when the function is called is Adobe's reference: when the data is first read, once. */
	public class T_ClipboardHandler {
		public static function run():void {
			var c:Clipboard = Clipboard.generalClipboard, calls:int = 0;
			c.clear();
			trace(c.setDataHandler(ClipboardFormats.TEXT_FORMAT, function():Object { calls++; return "made"; }));
			trace(c.hasFormat(ClipboardFormats.TEXT_FORMAT), c.formats.length, calls);
			trace(c.getData(ClipboardFormats.TEXT_FORMAT), c.getData(ClipboardFormats.TEXT_FORMAT), calls, c.formats.length);
			c.setDataHandler(ClipboardFormats.TEXT_FORMAT, function():Object { return "again"; });
			trace(c.getData(ClipboardFormats.TEXT_FORMAT));
			c.setDataHandler(ClipboardFormats.TEXT_FORMAT, function():Object { return "never"; });
			c.setData(ClipboardFormats.TEXT_FORMAT, "set");
			trace(c.getData(ClipboardFormats.TEXT_FORMAT));
			c.setDataHandler(ClipboardFormats.TEXT_FORMAT, function():Object { return "never"; });
			c.clearData(ClipboardFormats.TEXT_FORMAT);
			trace(c.hasFormat(ClipboardFormats.TEXT_FORMAT), c.getData(ClipboardFormats.TEXT_FORMAT));
		}
	}
}
