// an object a SwfClip shows, and the placement it shows it by
package flash.display
{
	public class SwfLive
	{
		public var object:DisplayObject;
		public var place:SwfPlace;
		public var spare:SwfLive; // the next one that waits to come back at this depth (SwfClip.take)
	}
}
