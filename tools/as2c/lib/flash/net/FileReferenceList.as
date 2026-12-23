// flash.net.FileReferenceList: the console has no file dialog; browse ends as if the user pressed Cancel (Event.CANCEL), as
// FileReference's does: fileList stays empty.
package flash.net
{
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.utils.TimerQueue;

	public class FileReferenceList extends EventDispatcher
	{
		private var _fileList:Array;

		public function FileReferenceList()
		{
			super();
		}

		// the FileReferences chosen by the last browse, null before one
		public function get fileList():Array { return _fileList; }

		public function browse(typeFilter:Array = null):Boolean
		{
			for each (var filter:* in typeFilter) {
				if (!(filter is FileFilter))
					throw new ArgumentError("Error #2005: Parameter 0 is of the incorrect type. Should be type FileFilter.", 2005);
			}
			var self:FileReferenceList = this;
			TimerQueue.add(function():void { self.dispatchEvent(new Event(Event.CANCEL)); }, 0, [], false);
			return true;
		}
	}
}
