// flash.display.FrameLabel: a frame label of a timeline (Scene.labels, MovieClip.currentScene; Shopping
// Cart Hero 3's MovieClipInstance.PlayLoop reads currentScene.labels[i].name and .frame).
package flash.display
{
	public class FrameLabel
	{
		public var name:String;
		public var frame:int;

		public function FrameLabel(name:String, frame:int)
		{
			this.name = name;
			this.frame = frame;
		}
	}
}
