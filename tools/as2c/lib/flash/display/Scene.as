// flash.display.Scene: a timeline's scene with its frame labels (MovieClip.currentScene). A SWF's main timeline has the scenes
// of its DefineSceneAndFrameLabelData; every other clip has one.
package flash.display
{
	public final class Scene
	{
		private var _name:String;
		private var _labels:Array;
		private var _numFrames:int;

		public function Scene(name:String = "", labels:Array = null, numFrames:int = 0)
		{
			_name = name;
			_labels = labels != null ? labels : [];
			_numFrames = numFrames;
		}

		public function get name():String { return _name; }
		// FrameLabels, their frames counted from the scene's first
		public function get labels():Array { return _labels; }
		public function get numFrames():int { return _numFrames; }
	}
}
