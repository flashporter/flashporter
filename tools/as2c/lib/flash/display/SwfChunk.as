// A run of a SWF clip's children that is drawn as one picture while it looks the same (SwfClip.draw).
package flash.display
{
	public class SwfChunk
	{
		public var served:int = 0; // draws of the picture since it was made
		public var brief:int = 0; // pictures in a row that changed too soon (SwfClip.PAYS)
		public var key:Number = 0; // what the children looked like at the last draws (DisplayObject.sigOf)
		public var seen:Boolean = false;
		public var still:int = 0; // draws in a row that looked the same
		public var skip:int = 0; // draws before it is looked at again (what is in it cannot be a picture)
		public var picture:BitmapData; // the bitmap of the picture; kept, and made again into the same bitmap
		public var ready:Boolean = false; // it shows the children as they are now
		public var ox:Number = 0; // the picture's top left corner in the clip's space
		public var oy:Number = 0;
		public var less:Number = 1; // the picture's pixels for one of the clip's scale: 0.5 where the screen shows no more (SwfClip.bake)
	}
}
