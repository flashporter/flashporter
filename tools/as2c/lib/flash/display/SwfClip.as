// The timeline of one Sprite or MovieClip made from a SWF symbol: it keeps the children a frame has placed and
// moves them to another frame. As Flash does: an object placed at the same depth by the same tag stays the same
// object; an instance name becomes a property of the clip; a removed child (also by the code) stays removed.
// ADAPTATION: a property the code has changed is set again when the timeline itself changes it (Flash gives up
// that object's placement to the code for good).
package flash.display
{
	import flash.text.TextField;

	public class SwfClip
	{
		private var _target:Sprite;
		private var _c:SwfCharacter;
		private var _shown:Array = []; // [SwfLive]

		public function SwfClip(target:Sprite, c:SwfCharacter)
		{
			_target = target;
			_c = c;
			if (target is MovieClip)
				(target as MovieClip).setSwfTimeline(c.frames.length, c.labelNames, c.labelFrames, show);
			else
				show(1);
		}

		public function show(frame:int):void
		{
			var entries:Array = _c.frames[frame - 1];
			var i:int, j:int;
			var live:SwfLive;
			var e:SwfPlace;
			for (i = _shown.length - 1; i >= 0; i--) {
				live = _shown[i];
				e = null;
				for (j = 0; j < entries.length; j++)
					if ((entries[j] as SwfPlace).depth == live.place.depth)
						e = entries[j];
				if (e == null || e.id != live.place.id || e.key != live.place.key) {
					remove(live);
					_shown.splice(i, 1);
				}
			}
			var clipTo:int = 0;
			var clip:DisplayObject = null;
			for (j = 0; j < entries.length; j++) {
				e = entries[j];
				live = null;
				for (i = 0; i < _shown.length; i++)
					if ((_shown[i] as SwfLive).place.depth == e.depth)
						live = _shown[i];
				if (live == null) {
					var made:DisplayObject = SwfTimeline.create(e.id);
					if (made == null)
						continue;
					live = new SwfLive();
					live.object = made;
					live.place = e;
					SwfTimeline.placeOn(made, e);
					insert(live);
					if (e.name != null) {
						made.name = e.name;
						if (_target is MovieClip || e.field in _target)
							_target[e.field] = made;
					}
				} else if (live.place != e) {
					SwfTimeline.moveOn(live.object, live.place, e);
					live.place = e;
				}
				if (e.depth > clipTo)
					clip = null;
				if (clip != null)
					live.object.mask = clip;
				if (e.clipDepth > 0) {
					clip = live.object;
					clipTo = e.clipDepth;
				}
			}
		}

		// above the timeline's objects of a lower depth, below what the code added on top
		private function insert(live:SwfLive):void
		{
			var at:int = -1;
			var below:int = -1;
			for (var i:int = 0; i < _shown.length; i++) {
				var other:SwfLive = _shown[i];
				if (other.object.parent != _target)
					continue;
				var index:int = _target.getChildIndex(other.object);
				if (other.place.depth > live.place.depth) {
					if (at < 0 || index < at)
						at = index;
				} else if (index > below) {
					below = index;
				}
			}
			_target.addChildAt(live.object, at >= 0 ? at : (below >= 0 ? below + 1 : (_shown.length == 0 ? _target.numChildren : 0)));
			_shown.push(live);
		}

		private function remove(live:SwfLive):void
		{
			if (live.object.parent == _target)
				_target.removeChild(live.object);
			var field:String = live.place.field;
			if (live.place.name != null && (_target is MovieClip || field in _target) && _target[field] == live.object)
				_target[field] = null;
		}
	}
}
