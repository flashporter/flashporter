// One character of a SWF's timeline file (tools/swftimeline/README.md): a picture, a timeline, a button or an edit
// text, as SwfTimeline reads it from assets/_swf/timeline.bin.
package flash.display
{
	public class SwfCharacter
	{
		public static const PICTURE:int = 1;
		public static const TIMELINE:int = 2;
		public static const BUTTON:int = 3;
		public static const EDITTEXT:int = 4;

		public var id:int;
		public var kind:int;
		// PICTURE: its top left corner and its pixels a SWF pixel; EDITTEXT: its box
		public var x:Number = 0;
		public var y:Number = 0;
		public var scale:Number = 1;
		public var width:Number = 0;
		public var height:Number = 0;
		// TIMELINE: a frame holds what changed since the frame before: frames[i] is [SwfPlace] it places or changes,
		// taken[i] is [int] the depths it takes away (version 2 of the file, tools/swftimeline/README.md); and the frame
		// labels. clips: some placement masks the ones above it
		public var frames:Array;
		public var taken:Array;
		public var clips:Boolean = false;		// the sounds frames start: by frame (0-based), null or [[sound id, flags, loops]]
		public var sounds:Array;
		public var labelNames:Array;
		public var labelFrames:Array;
		// BUTTON: [up, over, down, hit], each [SwfPlace]
		public var states:Array;
		// EDITTEXT
		public var font:String;
		public var size:Number;
		public var color:uint;
		public var align:int;
		public var flags:int;
		public var leading:Number;
		public var text:String;

		private var _picture:BitmapData;

		// read once: every instance shows the same pixels (Embed_bitmapData makes a new copy at each call)
		public function picture():BitmapData
		{
			if (_picture == null)
				_picture = NativePicture.load("_swf/" + id);
			return _picture;
		}
	}
}
