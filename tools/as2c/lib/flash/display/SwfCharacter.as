// One character of a SWF's timeline file (tools/swftimeline/README.md): a picture, a timeline, a button or an edit
// text, as SwfTimeline reads it from assets/_swf/timeline.bin.
package flash.display
{
	import flash.utils.ByteArray;
	public class SwfCharacter
	{
		public static const PICTURE:int = 1;
		public static const TIMELINE:int = 2;
		public static const BUTTON:int = 3;
		public static const EDITTEXT:int = 4;
		public static const TILED:int = 5;
		// PICTURE: what Flash makes of the character (its last byte in the file): a Shape, a static text, a morph
		public static const FORM_SHAPE:int = 0;
		public static const FORM_TEXT:int = 1;
		public static const FORM_MORPH:int = 2;

		public var id:int;
		public var offset:uint = 0;
		// Cropped pages: byte offsets and 9-bit dimensions packed separately.
		public var regions:Array;
		public var kind:int;
		// PICTURE: its top left corner and its pixels a SWF pixel; EDITTEXT: its box
		public var x:Number = 0;
		public var y:Number = 0;
		public var scale:Number = 1;
		public var form:int = FORM_SHAPE;
		public var width:Number = 0;
		public var height:Number = 0;
		// TIMELINE: a frame holds what changed since the frame before: frames[i] is [SwfPlace] it places or changes,
		// taken[i] is [int] the depths it takes away (version 2 of the file, tools/swftimeline/README.md); and the frame
		// labels. clips: some placement masks the ones above it
		public var frames:Array;
		public var taken:Array;
		public var linked:Boolean = false; // SwfTimeline.create made an object of the program's own class for it
		private var _comesBack:int = 0; // 1 yes, 2 no, 0 not asked yet
		public var clips:Boolean = false;		// the sounds frames start: by frame (0-based), null or [[sound id, flags, loops]]
		public var sounds:Array;
		public var labelNames:Array;
		public var labelFrames:Array;
		// BUTTON: [up, over, down, hit], each [SwfPlace]
		public var states:Array;
		// EDITTEXT, and a static text's characters (FORM_TEXT)
		public var font:String;
		public var size:Number;
		public var color:uint;
		public var align:int;
		public var flags:int;
		public var leading:Number;
		public var text:String;

		// Shared by all instances. Retain at most 12 MiB of decoded 256-square
		// tiles. Dropping a reference leaves any queued draw commands intact.
		private static var pages:Array = [];
		private static var owners:Array = [];
		private static var indices:Array = [];
		private static var ages:Array = [];
		private static var clock:uint = 0;
		private static var pixels:int = 0;
		private static var free:Array = [];
		private var slots:Array;

		private static function evict():void
		{
			var slot:int = -1;
			for (var i:int = 0; i < pages.length; i++)
				if (pages[i] != null && (slot < 0 || ages[i] < ages[slot]))
					slot = i;
			var old:SwfCharacter = owners[slot];
			old.slots[indices[slot]] = 0;
			var page:BitmapData = pages[slot];
			pixels -= page.width * page.height;
			pages[slot] = null;
			owners[slot] = null;
			free.push(slot);
		}

		public function tile(index:int):BitmapData
		{
			if (slots == null)
				slots = [];
			var slot:int = int(slots[index]) - 1;
			if (slot < 0) {
				// Narrow edge tiles should only cost their decoded size.
				var page:BitmapData = NativePicture.load(SwfTimeline.folderOf(id) + (id & 0xFFFF) + "_" + index);
				var cost:int = page.width * page.height;
				while (pixels > 0 && (pixels + cost > 3145728 || (free.length == 0 && pages.length >= 128)))
					evict();
				slot = free.length > 0 ? int(free.pop()) : pages.length;
				pages[slot] = page;
				pixels += cost;
				owners[slot] = this;
				indices[slot] = index;
				slots[index] = slot + 1;
			}
			clock++;
			ages[slot] = clock;
			return pages[slot];
		}

		// Collision can keep testing a page after its colour texture is evicted.
		// Independent ring of 64 masks, at most 512 KiB for 256-square pages.
		private static var masks:Array = [];
		private static var maskOwners:Array = [];
		private static var maskIndices:Array = [];
		private static var nextMask:int = 0;
		private var maskSlots:Array;

		public function tileHit(index:int, px:int, py:int, stride:int, rows:int = 0):Boolean
		{
			if (maskSlots == null)
				maskSlots = [];
			var slot:int = int(maskSlots[index]) - 1;
			if (slot < 0) {
				slot = nextMask;
				nextMask = (nextMask + 1) & 63;
				if (slot < masks.length) {
					var old:SwfCharacter = maskOwners[slot];
					old.maskSlots[maskIndices[slot]] = 0;
				}
				var pageSlot:int = slots != null ? int(slots[index]) - 1 : -1;
				if (pageSlot >= 0) {
					masks[slot] = NativePicture.alphaMask(pages[pageSlot]);
				} else {
					var expect:int = rows > 0 ? ((stride * rows + 7) >> 3) : 0;
					var pre:ByteArray = expect > 0 ? NativeFile.readBytes(SwfTimeline.folderOf(id) + (id & 0xFFFF) + "_" + index + ".mask") : null;
					if (pre != null && pre.length >= expect)
						masks[slot] = pre;
					else
						masks[slot] = NativePicture.alphaMask(tile(index));
				}
				maskOwners[slot] = this;
				maskIndices[slot] = index;
				maskSlots[index] = slot + 1;
			}
			var bits:ByteArray = masks[slot];
			var bit:int = py * stride + px;
			return (int(bits[bit >> 3]) & (1 << (bit & 7))) != 0;
		}

		// Is an object of this character, once made, the same as a new one when its frame shows it again? A picture is; so
		// is a clip of the timeline with one frame, no class, no names and no sounds, with nothing but such things in it
		// (a clip of several frames would have to start again). Few children: SwfClip keeps no pictures of it.
		public function comesBack():Boolean
		{
			if (_comesBack == 0)
				_comesBack = plain() ? 1 : 2;
			return _comesBack == 1;
		}

		private function plain():Boolean
		{
			if (kind == PICTURE || kind == TILED)
				return true;
			if (kind != TIMELINE || linked || clips || frames.length != 1 || (sounds != null && sounds[0] != null))
				return false;
			var places:Array = frames[0];
			if (places.length >= 8)
				return false;
			for (var i:int = 0; i < places.length; i++) {
				var e:SwfPlace = places[i];
				var c:SwfCharacter = SwfTimeline.character(e.id);
				if (e.name != null || c == null || !c.comesBack())
					return false;
			}
			return true;
		}

		private var _picture:BitmapData;

		// read once: every instance shows the same pixels (Embed_bitmapData makes a new copy at each call)
		public function picture():BitmapData
		{
			if (_picture == null)
				_picture = NativePicture.load(SwfTimeline.folderOf(id) + (id & 0xFFFF));
			return _picture;
		}
	}
}
