// flash.display.Scene: a timeline's scene with its frame labels (MovieClip.currentScene; the library has
// one scene per clip timeline: its labels and frame count).
package flash.display
{
	public class Scene
	{
		public var name:String;
		public var labels:Array;
		public var numFrames:int;

		public function Scene(name:String = "", labels:Array = null, numFrames:int = 0)
		{
			this.name = name;
			this.labels = labels != null ? labels : [];
			this.numFrames = numFrames;
		}
	}
}
