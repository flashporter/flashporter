// flash.display.FrameLabel: a frame label of a timeline (Scene.labels, MovieClip.currentScene; Shopping
// Cart Hero 3's MovieClipInstance.PlayLoop reads currentScene.labels[i].name and .frame). It sends "frameLabel" when the
// playhead of its clip enters its frame (MovieClip.runFrameScripts).
package flash.display
{
	import flash.events.EventDispatcher;

	public final class FrameLabel extends EventDispatcher
	{
		private var _name:String;
		private var _frame:int;

		public function FrameLabel(name:String, frame:int)
		{
			super();
			_name = name;
			_frame = frame;
		}

		public function get name():String { return _name; }
		public function get frame():int { return _frame; }
	}
}
