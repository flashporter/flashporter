// flash.net.FileReferenceList (2026-12-23): the class was not there and a program with a "choose files" button did not translate.
// There is no file dialog: the program hears Event.CANCEL after the call, as from FileReference.
package {
	import flash.display.Stage;
	import flash.events.Event;
	import flash.net.FileFilter;
	import flash.net.FileReferenceList;
	import flash.utils.getTimer;

	public class T_FileReferenceList {
		public static function run():void {
			var list:FileReferenceList = new FileReferenceList();
			trace(list.fileList);
			list.addEventListener(Event.SELECT, function(e:Event):void { trace("select"); });
			list.addEventListener(Event.CANCEL, function(e:Event):void { trace("cancel", e.target == list, list.fileList); });
			trace(list.browse([new FileFilter("Pictures", "*.png;*.jpg")]));
			trace("called");
			var t0:int = getTimer();
			while (getTimer() < t0 + 3) {}
			new Stage().enterFrame();
			try {
				list.browse(["*.png"]);
			} catch (e:ArgumentError) {
				trace(e.errorID);
			}
		}
	}
}
