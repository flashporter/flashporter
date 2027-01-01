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
		public static const VIDEO:int = 6;
		// PICTURE: what Flash makes of the character (its last byte in the file): a Shape, a static text, a morph
		public static const FORM_SHAPE:int = 0;
		public static const FORM_TEXT:int = 1;
		public static const FORM_MORPH:int = 2;
		public static const FORM_HIT:int = 3; // never seen (all alpha 0), only there for the pointer: its picture says where
		public static const FORM_AREA:int = 4; // where the pointer is on it, when its picture does not say it: below
		// its cells a pixel, how many across (0: the picture says it) and down, and a bit for each (null: all of them)
		public var areaScale:Number = 1;
		public var areaWidth:int = 0;
		public var areaHeight:int = 0;
		public var areaBits:ByteArray;

		public var id:int;
		public var end:uint = 0; // its record in the file: offset .. end
		public var offset:uint = 0;
		// Cropped pages: byte offsets and 9-bit dimensions packed separately.
		public var regions:Array;
		public var halfSize:Boolean = false; // A companion at half the scale of picture(), including a tiled overview.
		public var halfTiles:Boolean = false;
		private var _half:SwfCharacter;
		private var _reduced:Boolean = false;
		public var quarter:Boolean = false; // TILED: also has a prefiltered picture at 1/4 scale
		public var kind:int;
		// VIDEO: its frame n is the character base + n (tools/swftimeline), frameCount of them; width, height
		public var base:int = 0;
		public var frameCount:int = 0;
		// PICTURE: its top left corner and its pixels a SWF pixel; EDITTEXT: its box
		public var x:Number = 0;
		public var y:Number = 0;
		public var scale:Number = 1;
		public var form:int = FORM_SHAPE;
		public var width:Number = 0;
		public var height:Number = 0;
		// TIMELINE: its frames, and the frame labels. clips: some placement masks the ones above it
		// (asked for through frames: they can be gone, rest)
		private var _frames:SwfFrames;
		private var _asked:int = 0; // DisplayObject.layerFrame of the last time
		public var at:uint = 0; // where its record stays in the file, and its bytes (offset and end are 0 or another place once it was read)
		public var size0:uint = 0;
		private static var _open:Array = []; // the timelines whose frames are here

		public static function get openTimelines():int // (a test asks)
		{
			return _open.length;
		}

		public function get frames():SwfFrames
		{
			if (_frames == null && size0 != 0)
				SwfTimeline.readAgain(this);
			_asked = DisplayObject.layerFrame;
			return _frames;
		}

		public function opened(frames:SwfFrames):void
		{
			_frames = frames;
			_asked = DisplayObject.layerFrame;
			if (size0 != 0 && frames.length > 1) {
				_changing = true;
				_open.push(this);
				_changing = false;
			}
		}

		// THE FRAMES OF TIMELINES NOBODY PLAYS. A game that turns its clips into pictures as a level starts (Battle Panic: 200
		// clips, 30000 placements) never looks at them again (2026-12-24).
		// Those not asked for in the last `keep` frames go; asked for again they are read again (readAgain).
		// true: some went
		private static function rest(keep:int):Boolean
		{
			var n:int = 0;
			var had:int = _open.length;
			for (var i:int = 0; i < had; i++) {
				var c:SwfCharacter = _open[i];
				if (DisplayObject.layerFrame - c._asked > keep) {
					c._frames = null;
				} else {
					_open[n++] = c;
				}
			}
			_open.length = n;
			return n < had;
		}
		public var linked:Boolean = false; // SwfTimeline.create made an object of the program's own class for it
		private var _comesBack:int = 0; // 1 yes, 2 no, 0 not asked yet
		public var clips:Boolean = false;		// the sounds frames start: by frame (0-based), null or [[sound id, flags, loops]]
		// (BUTTON: null, or for the pointer leaving it, coming onto it, pressing it and letting it go: null or such a sound)
		public var sounds:Array;
		public var stream:int = 0; // TIMELINE: the frame its streamed sound begins on (SwfStream), 0: it has none
		public var labelNames:Array;
		public var labelFrames:Array;
		public var sceneNames:Array; // of the main timeline when it has more than one scene, and their first frames
		public var sceneFrames:Array;
		// BUTTON: [up, over, down, hit], each [SwfPlace]
		public var states:Array;
		// EDITTEXT, and a static text's characters (FORM_TEXT)
		public var sample:DisplayObject; // EDITTEXT: the field each new one starts as (SwfTimeline.textField)
		public var font:String;
		public var size:Number;
		public var color:uint;
		public var align:int;
		public var flags:int;
		public var leading:Number;
		public var text:String;

		// Shared by all instances. Retain at most 12 MiB of decoded 256-square
		// tiles, and always those that this frame or the one before drew: a scene of more than 48 (a room of Lume) dropped
		// each tile just before its next use and read all of them again in every frame, 1.2 s a frame (2026-12-22).
		// Dropping a reference leaves any queued draw commands intact.
		private static var pages:Array = [];
		private static var owners:Array = [];
		private static var indices:Array = [];
		private static var ages:Array = [];
		private static var drawn:Array = []; // DisplayObject.layerFrame of its last use
		private static var clock:uint = 0;
		private static var pixels:int = 0;
		private static var free:Array = [];
		private var slots:Array;
		private var resting:Array; // tiles dropped here whose textures are still on the GPU

		// the oldest tile goes; false: the picture shows all of them (those of the last `keep` frames before this one too)
		private static function evict(keep:int = 1):Boolean
		{
			var slot:int = -1;
			for (var i:int = 0; i < pages.length; i++)
				if (pages[i] != null && (slot < 0 || ages[i] < ages[slot]))
					slot = i;
			if (slot < 0 || DisplayObject.layerFrame - int(drawn[slot]) <= keep)
				return false;
			var old:SwfCharacter = owners[slot];
			old.slots[indices[slot]] = 0;
			var page:BitmapData = pages[slot];
			if (NativePicture.rest(page)) {
				if (old.resting == null)
					old.resting = [];
				old.resting[indices[slot]] = page;
			}
			pixels -= page.width * page.height;
			pages[slot] = null;
			owners[slot] = null;
			free.push(slot);
			evictions++;
			return true;
		}

		public function tile(index:int):BitmapData
		{
			if (slots == null)
				slots = [];
			var slot:int = int(slots[index]) - 1;
			if (slot < 0) {
				// Narrow edge tiles should only cost their decoded size.
				var page:BitmapData = resting != null ? resting[index] : null;
				if (page != null)
					resting[index] = null;
				else
					page = NativePicture.load(files() + "_" + index);
				NativePicture.piece(page);
				var cost:int = page.width * page.height;
				while (pixels > 0 && (pixels + cost > 3145728 || (free.length == 0 && pages.length >= 128)))
					if (!evict())
						break;
				_changing = true;
				slot = free.length > 0 ? int(free.pop()) : pages.length;
				pages[slot] = page;
				pixels += cost;
				owners[slot] = this;
				indices[slot] = index;
				slots[index] = slot + 1;
				_changing = false;
			}
			clock++;
			ages[slot] = clock;
			drawn[slot] = DisplayObject.layerFrame;
			return pages[slot];
		}

		// THE NEXT FRAMES' PICTURES: a film or a room shows many at once, and each is a file (SwfClip.look). They are told
		// here before their frame comes (NativePicture.soon). A second placement
		// can outlive an earlier queue entry even without a display eviction.
		// Suppress repeats only while the remaining 64-frame allowance covers
		// the full 50-frame lookahead (SwfClip.AHEAD). Never poll from a timer.
		// Reuse the two notification stamps. Speculation is still once
		// per eviction, even when a prior imminent notice has aged out.
		private static var evictions:uint = 1;
		private var _told:uint = 0;
		private var _likely:uint = 0;
		private var _looked:uint = 0;

		public function soon(likely:Boolean = false):void
		{
			announce(likely, false);
		}

		// A repeated placement confirms imminent pages. Sending the whole
		// speculative grid again can evict unrelated upcoming requests.
		public function announce(likely:Boolean, repeat:Boolean):void
		{
			if (likely) {
				if (_likely == evictions)
					return;
				_likely = evictions;
			} else {
				var notice:uint = NativePicture.hintStamp(_told, evictions);
				if (notice == 0)
					return;
				// Stamp before descending into nested clips (including cycles).
				_told = notice;
				_likely = evictions;
			}
			// (the one that the screen will show comes first: the copy, on a stage seen at half its size or less, @half_first)
			var copyFirst:Boolean = kind == PICTURE && halfSize && GraphicsRaster.shownScale() > 0 && GraphicsRaster.shownScale() <= 0.5;
			if ((!repeat || copyFirst) && halfSize && (_half == null || lost(_half._picture)))
				NativePicture.soon(files() + "_h", !copyFirst || likely);
			if (halfTiles && GraphicsRaster.shownScale() <= 0.5)
				halfGrid().announce(likely, repeat);
			if (kind == PICTURE) {
				if (lost(_picture) && !(repeat && copyFirst))
					NativePicture.soon(files(), copyFirst || likely);
			} else if (kind == TILED) {
				// Placement alone does not establish distant scale. Preserve
				// the first prediction, then renew only a sampled overview.
				if (quarter && _picture == null && (!repeat || _drawn != 0))
					NativePicture.soon(files(), likely);
				var n:int = ((int(width) + 255) >> 8) * ((int(height) + 255) >> 8);
				if (repeat && n > 8 && !_reduced)
					return;
				for (var i:int = 0; i < n; i++) {
					// A large grid usually shows only a few of its pages. Leave
					// room for placed pictures from the next scene. At stage
					// scale the reduced grid itself can be the placed picture.
					// Preserve its priority while full-size pages stay optional.
					if (away(i) && (regions == null || int(regions[i * 2 + 1]) != 0))
						NativePicture.soon(files() + "_" + i, likely || (n > 8 && !_reduced));
				}
			} else if (kind == TIMELINE) {
				if (frames.length > 0)
					placedOn(0, likely);
			} else if (kind == BUTTON) {
				placed(states[0], likely);
			}
		}

		// it was never read, or nothing of it is left but the object (@picture_gone)
		private static function lost(picture:BitmapData):Boolean { return picture == null || NativePicture.gone(picture); }

		// the tile must be read before it is shown
		private function away(i:int):Boolean
		{
			return (slots == null || int(slots[i]) == 0) && (resting == null || lost(resting[i]));
		}

		// An object of it was made: its pictures are read when the frame is drawn, one after another. A new room of Lume has 50 to
		// 120 of them, 1 to 2 seconds (Azahar, 2026-12-22): the other core begins now, at the last one
		public function now():void
		{
			if (halfSize && (_half == null || lost(_half._picture)))
				NativePicture.now(files() + "_h");
			if (halfTiles && GraphicsRaster.shownScale() <= 0.5)
				halfGrid().now();
			if (kind == PICTURE) {
				if (lost(_picture) && !(halfSize && GraphicsRaster.shownScale() > 0 && GraphicsRaster.shownScale() <= 0.5))
					NativePicture.now(files());
			} else if (kind == TILED) {
				var n:int = ((int(width) + 255) >> 8) * ((int(height) + 255) >> 8);
				for (var i:int = 0; i < n; i++) {
					if (away(i) && (regions == null || int(regions[i * 2 + 1]) != 0))
						NativePicture.now(files() + "_" + i);
				}
			}
		}

		// The exact clipped grid is known at draw time. Reorder only existing
		// requests and leave the first cold tile for the caller. Bound both
		// the scan and the number of path strings created on a busy frame.
		public function promoteVisible(left:int, right:int, top:int, bottom:int, cols:int):int
		{
			var count:int = 0, visited:int = 0;
			var first:Boolean = true;
			var prefix:String = null;
			for (var y:int = top; y <= bottom; y++) {
				for (var x:int = left; x <= right; x++) {
					if (++visited > 24 || count >= 6)
						return count;
					var cell:int = y * cols + x;
					if (!away(cell) || (regions != null && int(regions[cell * 2 + 1]) == 0))
						continue;
					if (first) {
						first = false;
						continue;
					}
					if (prefix == null)
						prefix = files() + "_";
					NativePicture.promote(prefix + cell);
					count++;
				}
			}
			return count;
		}

		private static function placed(places:Array, likely:Boolean):void
		{
			for (var i:int = 0; i < places.length; i++) {
				var c:SwfCharacter = SwfTimeline.character((places[i] as SwfPlace).id);
				if (c != null)
					c.soon(likely);
			}
		}

		private static var _head:SwfPlace;
		private function placedOn(frame:int, likely:Boolean):void
		{
			var all:SwfFrames = frames;
			if (_head == null)
				_head = new SwfPlace();
			var at:int = all.first(frame);
			for (var i:int = all.count(frame); i > 0; i--) {
				at = all.head(_head, at);
				var c:SwfCharacter = SwfTimeline.character(_head.id);
				if (c != null)
					c.soon(likely);
			}
		}

		// what the frames from..to - 1 (0-based) of this timeline place
		public function look(from:int, to:int):void
		{
			var notice:uint = NativePicture.hintStamp(_looked, evictions);
			if (notice == 0)
				return;
			for (var f:int = from; f < to; f++)
				placedOn(f, false);
			if (from <= 1 && to == frames.length)
				_looked = notice;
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
					var pre:ByteArray = expect > 0 ? NativeFile.readBytes(files() + "_" + index + ".mask") : null;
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
			var all:SwfFrames = frames;
			if (all.count(0) >= 8 || all.named || all.filtered)
				return false;
			var e:SwfPlace = new SwfPlace(), at:int = all.first(0);
			for (var i:int = all.count(0); i > 0; i--) {
				at = all.head(e, at);
				var c:SwfCharacter = SwfTimeline.character(e.id);
				if (c == null || !c.comesBack())
					return false;
			}
			return true;
		}

		private var _picture:BitmapData;

		// read once: every instance shows the same pixels (Embed_bitmapData makes a new copy at each call)
		// the filled rectangle the whole picture is, or null (DisplayObject.solidRect); read once from its pixels
		private var _solid:Array;
		private var _solidKnown:Boolean = false;
		public function isRect(r:Array):void { _solid = r; _solidKnown = true; } // the file says it: no pixels are read
		public function solidRect():Array
		{
			if (_solidKnown)
				return _solid;
			_solidKnown = true;
			var edges:int = 0, pw:Number = width, ph:Number = height;
			if (kind == TILED) {
				if (regions != null) // (a tile that is cropped or empty)
					for (var i:int = 0; i * 2 < regions.length; i++)
						if (regions[i * 2] != 0 || regions[i * 2 + 1] == 0)
							return null;
				var cols:int = (width + 255) >> 8, rows:int = (height + 255) >> 8;
				for (var n:int = 0; n < cols * rows; n++) {
					var col:int = n % cols, row:int = int(n / cols);
					var page:BitmapData = tile(n);
					if (page.width < Math.min(256, width - col * 256) || page.height < Math.min(256, height - row * 256))
						return null;
					var e:int = NativePicture.solidEdges(page);
					// an edge between two tiles is not one of the rectangle
					if (e < 0 || (col > 0 && (e & 3) != 0) || (row > 0 && (e & 12) != 0) || (col < cols - 1 && (e & 48) != 0) || (row < rows - 1 && (e & 192) != 0))
						return null;
					edges |= e;
				}
			} else {
				var bd:BitmapData = picture();
				edges = NativePicture.solidEdges(bd);
				if (edges < 0)
					return null;
				pw = bd.width;
				ph = bd.height;
			}
			// an outermost row or column that is covered less than half is not part of it
			_solid = [x + ((edges & 2) != 0 ? 1 : 0) / scale, y + ((edges & 8) != 0 ? 1 : 0) / scale,
				x + (pw - ((edges & 32) != 0 ? 1 : 0)) / scale, y + (ph - ((edges & 128) != 0 ? 1 : 0)) / scale];
			return _solid;
		}

		// its pictures' name in the game's files, without the tile's number: a loaded SWF's are in its own folder
		// (SwfTimeline.addMovie), named by the id in that SWF
		private function files():String
		{
			var path:String = SwfTimeline.folderOf(id) + (id & 0xFFFF);
			return _reduced ? path + "_h" : path;
		}

		// Give each resolution its own entry in the ordinary picture eviction list.
		public function halfGrid():SwfCharacter
		{
			if (_half == null) {
				_half = new SwfCharacter();
				_half.id = id;
				_half._reduced = true;
			}
			if (halfTiles && _half.width == 0) {
				_half.kind = TILED;
				_half.width = Math.ceil(width / 2);
				_half.height = Math.ceil(height / 2);
			}
			return _half;
		}

		public function halfPicture():BitmapData
		{
			return halfGrid().picture();
		}

		public function picture():BitmapData
		{
			if (_picture == null) {
				_picture = NativePicture.load(files());
				_changing = true;
				_kept.push(this);
				_changing = false;
			}
			_shown = _now;
			_drawn = DisplayObject.layerFrame;
			_rests = false;
			return _picture;
		}

		// THE PICTURES OF WHAT IS OVER. A picture stays with its character once it was shown, so a menu's 800 pictures were
		// still there when the game began, and a console with 64 MB had no room for it (Super Mario 63, 2026-12-22). Called
		// by the platform every SWEEP_FRAMES frames; low: little memory is free. Then the ones not shown for STALE calls
		// (about 4 seconds) go, and the oldest tiles above half of their room. Shown again they are read again
		private static const STALE:int = 8;
		private static var _kept:Array = [];
		private static var _now:int = 0;
		private var _shown:int = 0;
		private var _drawn:int = 0; // DisplayObject.layerFrame of its last use
		private var _rests:Boolean = false; // its pixels were given back since then (NativePicture.rest)
		private static var _changing:Boolean = false; // the lists are being written: urgent, called by an allocation there, leaves them

		// The program is about to end without memory (as3.h as3_gc_last_hook): every picture this frame has not drawn goes. A
		// room's first frame needs its own pictures while the last room's, seen a moment ago, are still there (Lume at 64 MB).
		// true: some went
		public static function urgent():Boolean
		{
			var some:Boolean = SwfTimeline.urgent();
			if (_changing)
				return some;
			if (rest(0))
				some = true;
			var n:int = 0;
			for (var i:int = 0; i < _kept.length; i++) {
				var c:SwfCharacter = _kept[i];
				if (c._drawn != DisplayObject.layerFrame && !c._rests) {
					some = true;
					c._rests = NativePicture.rest(c._picture);
					if (!c._rests) {
						c._picture = null;
						continue;
					}
				}
				_kept[n++] = c;
			}
			_kept.length = n;
			while (evict(0))
				some = true;
			if (some)
				evictions++;
			return some;
		}

		public static function sweep(low:Boolean, pressure:Boolean = false):void
		{
			_now++;
			if (!low)
				return;
			// Heavy transitions can allocate a whole scene in less than
			// eight sweeps. Retire unused pictures before a forced collection
			// has to spill live canvases to the card. Retain recent frames.
			var stale:int = pressure ? 2 : STALE;
			rest(pressure ? 64 : 240);
			var n:int = 0;
			for (var i:int = 0; i < _kept.length; i++) {
				var c:SwfCharacter = _kept[i];
				if (_now - c._shown > stale && !c._rests) {
					c._rests = NativePicture.rest(c._picture);
					if (!c._rests) {
						c._picture = null;
						continue;
					}
				}
				_kept[n++] = c;
			}
			if (n < _kept.length) {
				_kept.length = n;
				evictions++;
			}
			if (pressure) {
				while (pixels > 0 && evict(32)) {
				}
			}
			while (pixels > 3145728 / 2)
				if (!evict())
					break;
		}
	}
}
