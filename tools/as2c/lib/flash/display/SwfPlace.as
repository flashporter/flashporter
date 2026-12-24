// One placement on a frame of a SWF's timeline (SwfFrames.read) or in a button's state.
package flash.display
{
	public class SwfPlace
	{
		public static var made:int = 0; // how many there were (a test counts them)
		public var at:int = 0; // where it is in its timeline's bytes: the same place is the same placement
		public var depth:int;
		public var id:int;
		public var key:int; // the frame that placed the instance: another key at the same depth is another object
		public var a:Number;
		public var b:Number;
		public var c:Number;
		public var d:Number;
		public var tx:Number;
		public var ty:Number;
		public var color:Array; // [redMul, greenMul, blueMul, alphaMul, redOff, greenOff, blueOff, alphaOff] or null
		public var own:Array; // the Array color is, kept for the next placement read into this object
		public var name:String; // the instance name, or null
		public var field:String; // the property it is bound to
		public var clipDepth:int; // > 0: it masks the placements above it up to this depth
		public var blend:int; // PlaceObject3's blend mode, 0: normal
		public var hidden:Boolean; // PlaceObject3's visible field is 0
		public var filters:Array; // [BitmapFilter] or null; the same Array for the same filters (SwfTimeline.readFilters)

		public function SwfPlace()
		{
			made++;
		}
	}
}
