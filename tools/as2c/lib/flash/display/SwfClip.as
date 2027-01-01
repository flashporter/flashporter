// The timeline of one Sprite or MovieClip made from a SWF symbol: it keeps the children a frame has placed and
// moves them to another frame. As Flash does: an object placed at the same depth by the same tag stays the same
// object; an instance name becomes a property of the clip; a removed child (also by the code) stays removed.
// ADAPTATION: a property the code has changed is set again when the timeline itself changes it (Flash gives up
// that object's placement to the code for good).
// A frame of the file holds what changed since the frame before (SwfFrames): the next frame is
// made from the changes alone, any other frame (a jump, going back) from the changes of all frames up to it.
package flash.display
{
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Rectangle;
	import flash.text.TextField;

	public class SwfClip
	{
		// ADAPTATION: a clip of many children that are plain pictures or clips of pictures (GROW CUBE's cube: 800 bricks,
		// each a clip, walked and drawn one by one every frame: 11 frames a second in Azahar). Its children are cut into
		// runs of CHUNK; a run that looks the same for STILL draws in a row is drawn as ONE picture of itself, made at
		// the STILLth draw, until what it looks like changes (DisplayObject.sigOf is a number made of its children's
		// places, frames and colours, found again at every draw: far cheaper than drawing them). Text, bitmaps, vector
		// drawing, filters and the like among the children keep that run as it was (sigBad). A clip of the timeline
		// without instance names is taken to be what its frame says (MovieClip.setSwfQuiet): a program that moves a
		// picture inside such a clip through getChildAt does not see it move.
		public static const STILL:int = 4; // draws in a row: a picture costs a few draws of the children, walking them costs more every frame
		private static const BAKE_MIN:int = 8; // children: fewer are not worth a picture
		private static const CHUNK:int = 8; // children: a run with one clip that moves is walked whole, so it is short
		private static const BAKE_MAX:int = 600 * 600; // pixels of one picture
		private static const BAKE_SHOWN_MAX:int = 32768; // of one at full size on a stage that is seen at half its size or less (bake)
		private static const EMPTY:int = 3; // a picture this many times as large as what is drawn in it is mostly nothing: not made
		private static const EMPTY_SMALL:int = 64 * 64; // pixels: so small a one is made all the same
		private static const PAYS:int = 16; // draws a picture must serve to have been worth it
		private static const BACK_OFF:int = 30; // draws before a run that is not a picture is looked at again
		public static var bakes:int = 0; // how many pictures were made (a test counts them)
		public static var bakedPixels:int = 0; // and how large they were together

		private var _target:Sprite;
		private var _c:SwfCharacter;
		private var _shown:Array = []; // [SwfLive]
		private var _at:Array = []; // [SwfLive] by depth, null where there is none
		// ADAPTATION: Flash makes a new object each time a frame places one again. GROW CUBE's late game made 260 a frame so (a
		// star of two pictures in turn, 108 times; clips of one picture). A thing that is nothing but its character
		// (SwfCharacter.comesBack) waits here when its frame takes it, by depth, and comes back at that depth. A program that
		// kept one from getChildAt sees it again where Flash would have put another one like it. A picture that waits becomes
		// the one that is placed (each frame of a morph is a picture here, one object in Flash): so one waits for a depth,
		// not one for every picture that was ever there (Immortall's smoke: 21000 of them, 13 MB; 2026-12-24)
		private var _spare:Array; // [SwfLive] by depth, the others behind it (SwfLive.spare)
		private var _spares:int = 0;
		private static const SPARES:int = 64; // of one clip
		public static var cameBack:int = 0; // how many objects were not made again (a test counts them)
		private var _stream:SwfStream; // of a timeline with a streamed sound
		private var _changed:Boolean = false; // show() has placed, moved or taken something
		private var _frame:int = 0; // the frame the children show now (0: none yet)
		private var _chunks:Array; // [SwfChunk] of the children as they are numbered now
		private var _seenSx:Number = 0; // the scale the pictures were made at
		private var _seenSy:Number = 0;
		private var _baking:Boolean = false;

		public function SwfClip(target:Sprite, c:SwfCharacter)
		{
			_target = target;
			_c = c;
			if (target is MovieClip) {
				if (c.stream > 0)
					_stream = new SwfStream(target as MovieClip, c.id, c.stream);
				(target as MovieClip).setSwfTimeline(c.frames.length, c.labelNames, c.labelFrames, show, c.sceneNames, c.sceneFrames);
				(target as MovieClip).setSwfDraw(draw, dropPictures);
				(target as MovieClip).setSwfQuiet(!c.frames.named);
			} else {
				show(1);
			}
		}

		// MovieClip.renderTree: true when the clip has drawn its children (some as pictures)
		public function draw(target:BitmapData, m:Matrix, ct:ColorTransform):Boolean
		{
			var n:int = _target.numChildren;
			if (_baking || n < BAKE_MIN || DisplayObject.bakeOff)
				return false;
			var sx:Number = Math.sqrt(m.a * m.a + m.b * m.b);
			var sy:Number = Math.sqrt(m.c * m.c + m.d * m.d);
			if (sx < 0.05 || sy < 0.05 || sx > 4 || sy > 4 || _target.pixelContent()) {
				return false;
			}
			var count:int = (n + CHUNK - 1) / CHUNK;
			if (_chunks == null || Math.abs(sx / _seenSx - 1) > 0.02 || Math.abs(sy / _seenSy - 1) > 0.02) {
				// another scale: every picture is made again
				_chunks = [];
				_seenSx = sx;
				_seenSy = sy;
			}
			// More or fewer children (the game adds and takes people and effects at the end): the runs keep what they are,
			// a run whose children are other ones has another key and is made again by itself
			while (_chunks.length < count)
				_chunks.push(new SwfChunk());
			while (_chunks.length > count)
				_chunks.pop();
			var k:int;
			_target.keepsLayers();
			var above:String = DisplayObject.blendFromAbove;
			if (_target.blendMode != "normal" && _target.blendMode != "layer" && DisplayObject.blendDone != _target)
				DisplayObject.blendFromAbove = _target.blendMode;
			var mx:Matrix = DisplayObject._scratchMx;
			for (k = 0; k < count; k++) {
				var chunk:SwfChunk = _chunks[k];
				var from:int = k * CHUNK, to:int = Math.min(n, from + CHUNK);
				if (!picture(chunk, from, to, sx, sy, target == DisplayObject.layerTarget)) {
					_target.renderRange(target, m, ct, from, to);
					continue;
				}
				// the picture, at the clip's place: its pixels are sx, sy to a unit of the clip's space
				mx.a = m.a / (sx * chunk.less); mx.b = m.b / (sx * chunk.less); mx.c = m.c / (sy * chunk.less); mx.d = m.d / (sy * chunk.less);
				mx.tx = m.a * chunk.ox + m.c * chunk.oy + m.tx;
				mx.ty = m.b * chunk.ox + m.d * chunk.oy + m.ty;
				target.draw(chunk.picture, mx, ct, _target.drawBlend(), null, true);
			}
			DisplayObject.blendFromAbove = above;
			return true;
		}

		// MovieClip.dropPictures
		private function dropPictures():void
		{
			for each (var chunk:SwfChunk in _chunks) {
				chunk.picture = null;
				chunk.ready = false;
			}
		}

		// is the run from..to a picture now? Made when it has looked the same for STILL draws
		private function picture(chunk:SwfChunk, from:int, to:int, sx:Number, sy:Number, onStage:Boolean):Boolean
		{
			if (chunk.skip > 0) {
				chunk.skip--;
				return false;
			}
			DisplayObject.sigBad = false;
			var key:Number = _target.sigRange(to - from, from, to);
			if (DisplayObject.sigBad) {
				DisplayObject.sigBad = false;
				chunk.still = 0;
				chunk.ready = false;
				chunk.skip = BACK_OFF;
				return false;
			}
			if (!chunk.seen || !(key == chunk.key)) {
				if (chunk.ready)
					chunk.brief = chunk.served < PAYS ? chunk.brief + 1 : 0;
				chunk.seen = true;
				chunk.key = key;
				chunk.still = 1;
				chunk.ready = false;
				return false;
			}
			// a run that changes every few draws (an animation with held frames) was made again and again, each a new upload:
			// after three pictures that did not pay it must stand still for longer
			var need:int = chunk.brief < 3 ? STILL : STILL * 8;
			if (chunk.still < need)
				chunk.still++;
			if (chunk.still < need)
				return false;
			if (chunk.ready) {
				chunk.served++;
				return true;
			}
			if (DisplayObject.bakeBudget <= 0)
				return false; // the picture is made in one of the next frames; the children are drawn as they are till then
			return bake(chunk, from, to, sx, sy, onStage);
		}

		// the children drawn into a picture of their own: one pixel of room around them
		private function bake(chunk:SwfChunk, from:int, to:int, sx:Number, sy:Number, onStage:Boolean):Boolean
		{
			var b:Array = _target.rangeBounds(from, to);
			var w:int = 0, h:int = 0;
			// the picture begins on a whole pixel of the clip's scale: a child on a whole pixel is drawn into it at a whole
			// pixel too, a plain copy. At the place of the leftmost child it was drawn smoothed between two pixels, also the
			// stage-sized background of a Microputt hole that began 186.85 to its right: 60 ms in Azahar, and the picture
			// blurred (T_SwfTimeline "between pixels")
			var left:Number = 0, top:Number = 0;
			if (b != null) {
				left = Math.floor(b[0] * sx);
				top = Math.floor(b[1] * sy);
				w = Math.ceil(b[2] * sx) - left + 2;
				h = Math.ceil(b[3] * sy) - top + 2;
			}
			if (b == null || w * h > BAKE_MAX || (w * h > EMPTY_SMALL && w * h > EMPTY * drawnArea(from, to) * sx * sy)) {
				chunk.still = 0; // nothing to draw, or too large: it is walked, and looked at again later
				chunk.skip = BACK_OFF;
				return false;
			}
			// ADAPTATION: a large picture of the stage is not made finer than the screen shows it. The processor paints it, in one frame:
			// at half the size a quarter of the work, and of the texture (@children_large)
			chunk.less = 1;
			var shown:Number = GraphicsRaster.shownScale();
			if (onStage && shown > 0 && shown <= 0.5 && w * h > BAKE_SHOWN_MAX) {
				chunk.less = 0.5;
				sx *= 0.5;
				sy *= 0.5;
				left = Math.floor(b[0] * sx);
				top = Math.floor(b[1] * sy);
				w = Math.ceil(b[2] * sx) - left + 2;
				h = Math.ceil(b[3] * sy) - top + 2;
			}
			chunk.ox = (left - 1) / sx;
			chunk.oy = (top - 1) / sy;
			// the same bitmap again when it has the size (a new one is a new texture: cleared, uploaded, and a collection
			// later); one is made at most once a frame, and the frame before has been played (as DisplayObject._cacheBd)
			// (a bitmap that is a little larger does: its texture is the same, and the sizes of a run that animates differ by
			// a few pixels from one picture to the next; so the sizes are rounded up to 16)
			var made:BitmapData = chunk.picture;
			var again:Boolean = made != null && made.width >= w && made.height >= h && made.width * made.height <= 2 * w * h + 4096;
			var pw:int = again ? made.width : Math.ceil(w / 16) * 16, ph:int = again ? made.height : Math.ceil(h / 16) * 16;
			if (made != null) {
				if (again)
					made.fillRect(new Rectangle(0, 0, pw, ph), 0); // (its pixels can go here: asked for below)
				else
					made.dispose();
			}
			if (!NativePicture.roomFor(pw, ph)) {
				if (again)
					made.dispose();
				chunk.picture = null;
				chunk.still = 0;
				chunk.skip = BACK_OFF;
				return false;
			}
			if (!again)
				made = new BitmapData(pw, ph, true, 0);
			_baking = true;
			NativePicture.keepBegin();
			var above:String = DisplayObject.blendFromAbove;
			DisplayObject.blendFromAbove = null;
			_target.renderRange(made, new Matrix(sx, 0, 0, sy, -chunk.ox * sx, -chunk.oy * sy), null, from, to);
			DisplayObject.blendFromAbove = above;
			NativePicture.keepEnd(5, pw * ph, to - from);
			_baking = false;
			chunk.picture = made;
			chunk.ready = true;
			chunk.served = 0;
			DisplayObject.bakeBudget--;
			bakes++;
			bakedPixels += pw * ph;
			return true;
		}

		// the areas of the pictures in the run, added up, in the clip's units: two small things far apart are a large picture
		// of nothing (GROW CUBE: 544 x 524 pixels, 4 MB of texture, for 45,000 pixels: the memory ran full, and other
		// textures were uploaded again and again)
		private function drawnArea(from:int, to:int):Number
		{
			var sum:Number = 0;
			var open:Array = [];
			for (var i:int = from; i < to; i++)
				open.push(_target.getChildAt(i));
			while (open.length > 0) {
				var o:DisplayObject = open.pop();
				if (!o.visible || o.alpha <= 0 || o.isMaskObject())
					continue;
				if (o is DisplayObjectContainer && (o as DisplayObjectContainer).numChildren > 0) {
					var inner:DisplayObjectContainer = o as DisplayObjectContainer;
					for (i = 0; i < inner.numChildren; i++)
						open.push(inner.getChildAt(i));
					continue;
				}
				var r:Rectangle = o.getBounds(_target);
				sum += r.width * r.height;
			}
			return sum;
		}

		// placements are read into one object, which changes places with the one the shown object had (place): playing makes none.
		// Taken while in use, for an object made meanwhile can be a clip too
		private static var _read:SwfPlace;
		private static var _states:Array;

		public function show(frame:int):void
		{
			if (frame == _frame)
				return;
			var i:int, j:int, at:int;
			var live:SwfLive;
			var all:SwfFrames = _c.frames;
			var e:SwfPlace = _read != null ? _read : new SwfPlace();
			_read = null;
			var next:Boolean = frame == _frame + 1 && frame > 1;
			if (frame == _frame + 1) {
				// the next frame: its changes
				for (i = 0, j = all.gone(frame - 1); i < j; i++)
					take(all.goneDepth(frame - 1, i));
				at = all.first(frame - 1);
				for (j = all.count(frame - 1); j > 0; j--) {
					at = all.read(e, at);
					e = place(e);
				}
			} else {
				// any other frame: what all the frames up to it have placed, kept by depth
				// (where the placement is in the bytes, 0: nothing)
				var state:Array = _states != null ? _states : [];
				_states = null;
				for (var f:int = 0; f < frame; f++) {
					for (i = 0, j = all.gone(f); i < j; i++)
						state[all.goneDepth(f, i)] = 0;
					at = all.first(f);
					for (j = all.count(f); j > 0; j--) {
						var next1:int = all.head(e, at);
						state[e.depth] = at;
						at = next1;
					}
				}
				for (i = _shown.length - 1; i >= 0; i--) {
					live = _shown[i];
					at = int(state[live.place.depth]);
					if (at > 0)
						all.head(e, at);
					if (at == 0 || e.id != live.place.id || e.key != live.place.key)
						take(live.place.depth);
				}
				for (j = 0; j < state.length; j++) {
					at = int(state[j]);
					if (at > 0) {
						all.read(e, at);
						e = place(e);
					}
				}
				state.length = 0;
				_states = state;
			}
			_read = e;
			_frame = frame;
			if (_c.clips)
				mask();
			if (_changed) {
				_changed = false;
				if (_target is MovieClip)
					(_target as MovieClip).setSwfLook(onlyPictures() ? _c.id * 2.3 + frame * 0.0137 : 0, _shown.length);
			}
			var heard:Array = _c.sounds != null ? _c.sounds[frame - 1] : null;
			if (heard != null) {
				for (i = 0; i < heard.length; i++)
					SwfTimeline.startSound(heard[i][0], heard[i][1], heard[i][2]);
			}
			if (_stream != null)
				_stream.entered(frame, next);
			// Open upcoming character records gradually. A jump discards the
			// old range. Playback still opens the current frame synchronously.
			if (!next) {
				_lookTo = 0;
			} else {
				var from:int = _lookTo > frame ? _lookTo : frame;
				var to:int = frame + AHEAD;
				if (to > from + LOOK_BATCH)
					to = from + LOOK_BATCH;
				if (to > all.length)
					to = all.length;
				if (from < to)
					_c.look(from, to);
				_lookTo = to;
			}
		}

		private static const AHEAD:int = 50;
		private static const LOOK_BATCH:int = 4;
		private var _lookTo:int = 0;

		// are the things shown now all ones that never change by themselves?
		private function onlyPictures():Boolean
		{
			if (_c.clips)
				return false;
			for (var i:int = 0; i < _shown.length; i++)
				if (!comesBack((_shown[i] as SwfLive).place.id) || (_shown[i] as SwfLive).place.filters != null)
					return false; // (a filter reaches out of the picture's bounds: such a child is not put into one)
			return true;
		}

		// (a frame of an embedded video has no character of its own: Hack Slash Crawl, Bite Jacker)
		private static function comesBack(id:int):Boolean
		{
			var c:SwfCharacter = SwfTimeline.character(id);
			return c != null && c.comesBack();
		}

		// a placement that is new or changed: the object is made, or moved when it is the same one. e stays with the object; the
		// next placement can be read into what is returned
		private function place(e:SwfPlace):SwfPlace
		{
			var before:SwfPlace = null;
			var live:SwfLive = _at[e.depth];
			if (live != null && (e.id != live.place.id || e.key != live.place.key)) {
				take(e.depth);
				live = null;
			}
			if (live == null) {
				_changed = true;
				live = again(e);
				var made:DisplayObject;
				if (live != null) {
					made = live.object;
				} else {
					made = SwfTimeline.createPlaced(e, _target);
					if (made == null)
						return e;
					live = new SwfLive();
					live.object = made;
				}
				before = live.place;
				live.place = e;
				SwfTimeline.placeOn(made, e);
				if (e.clipDepth > 0)
					made.setMaskLayer();
				insert(live);
				_at[e.depth] = live;
				if (e.name != null) {
					made.name = e.name;
					if (_target is MovieClip || e.field in _target)
						_target[e.field] = made;
				}
			} else if (live.place.at != e.at) {
				_changed = true;
				before = live.place;
				SwfTimeline.moveOn(live.object, before, e);
				live.place = e;
			} else {
				return e;
			}
			return before != null ? before : new SwfPlace();
		}

		// the object at a depth goes
		private function take(depth:int):void
		{
			var live:SwfLive = _at[depth];
			if (live == null)
				return;
			_changed = true;
			live.object.mask = null;
			var mine:Boolean = live.object._parent == _target;
			remove(live);
			_shown.splice(_shown.indexOf(live), 1);
			_at[depth] = null;
			// (an object the program gave a listener or put somewhere else is the program's)
			if (mine && _spares < SPARES && live.place.name == null && live.place.clipDepth == 0 && live.object._parent == null &&
					!live.object.hasListeners() && comesBack(live.place.id)) {
				if (_spare == null)
					_spare = [];
				live.spare = _spare[depth];
				_spare[depth] = live;
				_spares++;
			}
		}

		// the object of this character that a frame took from this depth before, as it was when it was new; or null
		private function again(e:SwfPlace):SwfLive
		{
			if (_spare == null || e.name != null || e.clipDepth > 0)
				return null;
			var before:SwfLive = null;
			var like:SwfLive = null, beforeLike:SwfLive = null;
			for (var live:SwfLive = _spare[e.depth]; live != null; live = live.spare) {
				if (live.place.id == e.id)
					break;
				if (like == null && becomes(live.place.id, e.id)) {
					like = live;
					beforeLike = before;
				}
				before = live;
			}
			var other:Boolean = live == null;
			if (other) {
				live = like;
				before = beforeLike;
			}
			if (live == null)
				return null;
			if (before == null)
				_spare[e.depth] = live.spare;
			else
				before.spare = live.spare;
			live.spare = null;
			_spares--;
			if (live.object._parent != null || live.object.hasListeners())
				return null; // the program has taken it meanwhile
			if (other) {
				var c:SwfCharacter = SwfTimeline.character(e.id);
				if (c.kind == SwfCharacter.TILED || c.form != SwfCharacter.FORM_MORPH)
					c.now(); // (as SwfTimeline.create)
				(live.object as SwfShape).become(c);
			}
			live.object.asNew();
			cameBack++;
			return live;
		}

		// two pictures that are the same kind of object (SwfTimeline.create)
		private static function becomes(id:int, other:int):Boolean
		{
			var a:SwfCharacter = SwfTimeline.character(id), b:SwfCharacter = SwfTimeline.character(other);
			return a != null && b != null && (a.kind == SwfCharacter.PICTURE || a.kind == SwfCharacter.TILED) &&
				(b.kind == SwfCharacter.PICTURE || b.kind == SwfCharacter.TILED) && madeAs(a) == madeAs(b);
		}

		private static function madeAs(c:SwfCharacter):int
		{
			return c.kind == SwfCharacter.PICTURE && (c.form == SwfCharacter.FORM_TEXT || c.form == SwfCharacter.FORM_MORPH) ? c.form : 0;
		}

		// a placement masks the ones above it up to its clip depth
		private function mask():void
		{
			var clipTo:int = 0;
			var clip:DisplayObject = null;
			for (var d:int = 0; d < _at.length; d++) {
				var live:SwfLive = _at[d];
				if (live == null)
					continue;
				if (d > clipTo)
					clip = null;
				live.object.mask = clip;
				if (live.place.clipDepth > 0) {
					clip = live.object;
					clipTo = live.place.clipDepth;
				}
			}
		}

		// above the timeline's objects of a lower depth, below what the code added on top
		private function insert(live:SwfLive):void
		{
			// an object adopted by its parent while its constructor ran (DisplayObject.adoptingParent) is put in
			// its place here, with the events of addChildAt
			_target.detachTimeline(live.object);
			var depth:int = live.place.depth;
			var n:int = _shown.length;
			var lower:SwfLive = null; // the nearest below, the nearest above
			var upper:SwfLive = null;
			var count:int = 0;
			var i:int;
			var other:SwfLive;
			for (i = 0; i < n; i++) {
				other = _shown[i];
				var d:int = other.place.depth;
				if (d < depth) {
					count++;
					if (lower == null || d > lower.place.depth)
						lower = other;
				} else if (upper == null || d < upper.place.depth) {
					upper = other;
				}
			}
			// nothing but the timeline's objects here, in the order of their depths: its place is the number below it
			// (checked at both neighbours); this was a search of every child by getChildIndex, too slow for a clip of
			// hundreds (GROW CUBE's cube)
			if (_target.numChildren == n && (lower == null || _target.getChildAt(count - 1) == lower.object)
					&& (upper == null || _target.getChildAt(count) == upper.object)) {
				_target.addChildAt(live.object, count);
				_shown.push(live);
				return;
			}
			var at:int = -1;
			var below:int = -1;
			for (i = 0; i < n; i++) {
				other = _shown[i];
				if (other.object._parent != _target)
					continue;
				var index:int = _target.getChildIndex(other.object);
				if (other.place.depth > depth) {
					if (at < 0 || index < at)
						at = index;
				} else if (index > below) {
					below = index;
				}
			}
			_target.addChildAt(live.object, at >= 0 ? at : (below >= 0 ? below + 1 : (n == 0 ? _target.numChildren : 0)));
			_shown.push(live);
		}

		private function remove(live:SwfLive):void
		{
			if (live.object._parent == _target) {
				MovieClip.timelineLetsGo(live.object);
				_target.removeChild(live.object);
			}
			var field:String = live.place.field;
			if (live.place.name != null && (_target is MovieClip || field in _target) && _target[field] == live.object)
				_target[field] = null;
		}
	}
}
