// The frames of one timeline, as they are in the file (tools/swftimeline/README.md): bytes, read where they are when a clip
// shows a frame. A frame holds what changed since the frame before: the placements, then the depths it takes away.
// Every placement was an object with its colour in an Array, every frame two Arrays more: 170000 blocks of the 23 MB that
// Battle Panic's battle keeps, looked at by every collection, 170 ms each (Azahar, 64 MB, 2026-12-24; T_SwfTimeline).
package flash.display
{
	import flash.utils.ByteArray;

	public class SwfFrames
	{
		public var length:int = 0;
		public var clips:Boolean = false; // some placement masks the ones above it
		public var named:Boolean = false; // some placement gives its object an instance name
		public var filtered:Boolean = false; // some placement has filters

		private var _base:int; // a loaded movie's part of the character ids
		private var _bytes:ByteArray = new ByteArray();
		private var _at:Vector.<int>; // by frame: where its placements are (their number first), and the depths it takes
		private var _gone:Vector.<int>;
		// the placements with a name, in their order, and which name and field each has: _names[2 * i], _names[2 * i + 1]
		private var _named:Vector.<int>;
		private var _which:Vector.<int>;
		private var _names:Array;

		// the placements with filters, in their order: the filters of each and where its bytes go on
		private var _filtered:Vector.<int>;
		private var _after:Vector.<int>;
		private var _filters:Array;

		private static const HEAD:int = 30; // bytes before a placement's flags

		// n frames from data's position on, which goes to their end
		public function SwfFrames(data:ByteArray, n:int, base:int)
		{
			length = n;
			_base = base;
			_at = new Vector.<int>(n);
			_gone = new Vector.<int>(n);
			var start:int = data.position;
			for (var i:int = 0; i < n; i++) {
				_at[i] = data.position - start;
				var k:int;
				for (k = data.readUnsignedShort(); k > 0; k--) {
					var at:int = data.position - start;
					data.position += HEAD;
					var flags:int = data.readUnsignedByte();
					if (flags & 1)
						data.position += 32;
					if (flags & 2)
						name(at, data.readUTF(), data.readUTF());
					if ((flags & 4) && data.readUnsignedShort() > 0)
						clips = true;
					if (flags & 8)
						data.position += 1;
					if (flags & 32) {
						if (!filtered) {
							filtered = true;
							_filtered = new Vector.<int>();
							_after = new Vector.<int>();
							_filters = [];
						}
						_filtered.push(at);
						// Index the record without building its colour arrays, filters
						// or string key until the placement is actually read. Each
						// colour has RGB, alpha and ratio (4 + 4 + 1 bytes).
						_filters.push(null);
						for (var left:int = data.readUnsignedByte(); left > 0; left--) {
							data.position += 3; // kind, quality, flags
							var colours:int = data.readUnsignedByte();
							var numbers:int = data.readUnsignedByte();
							data.position += colours * 9 + numbers * 4;
						}
						_after.push(data.position - start);
					}
				}
				_gone[i] = data.position - start;
				k = data.readUnsignedShort();
				data.position += 2 * k;
			}
			var end:int = data.position;
			data.position = start;
			if (end > start)
				data.readBytes(_bytes, 0, end - start);
			data.position = end;
		}

		private function name(at:int, name:String, field:String):void
		{
			if (!named) {
				named = true;
				_named = new Vector.<int>();
				_which = new Vector.<int>();
				_names = [];
			}
			var i:int = 0;
			while (i < _names.length && (_names[i] != name || _names[i + 1] != field))
				i += 2;
			if (i == _names.length) {
				_names.push(name);
				_names.push(field);
			}
			_named.push(at);
			_which.push(i);
		}

		// how many placements frame i (0-based) has, and where the first is
		public function count(i:int):int
		{
			_bytes.position = _at[i];
			return _bytes.readUnsignedShort();
		}

		public function first(i:int):int
		{
			return _at[i] + 2;
		}

		// how many depths frame i takes away, and the k-th of them
		public function gone(i:int):int
		{
			_bytes.position = _gone[i];
			return _bytes.readUnsignedShort();
		}

		public function goneDepth(i:int, k:int):int
		{
			_bytes.position = _gone[i] + 2 + 2 * k;
			return _bytes.readUnsignedShort();
		}

		// the placement at `at` into e, all of it or only depth, id and key (head); where the next one is. (The place is given at
		// every call: an object made meanwhile can be a clip of this very timeline)
		public function read(e:SwfPlace, at:int):int
		{
			var b:ByteArray = _bytes;
			b.position = at;
			e.at = at;
			e.depth = b.readUnsignedShort();
			e.id = _base + b.readUnsignedShort();
			e.key = b.readUnsignedShort();
			e.a = b.readFloat();
			e.b = b.readFloat();
			e.c = b.readFloat();
			e.d = b.readFloat();
			e.tx = b.readFloat();
			e.ty = b.readFloat();
			var flags:int = b.readUnsignedByte();
			if (flags & 1) {
				if (e.own == null)
					e.own = [1, 1, 1, 1, 0, 0, 0, 0];
				for (var k:int = 0; k < 8; k++)
					e.own[k] = b.readFloat();
				e.color = e.own;
			} else {
				e.color = null;
			}
			e.name = e.field = null;
			if (flags & 2) {
				skipText(b);
				skipText(b);
				k = _which[find(_named, at)];
				e.name = _names[k];
				e.field = _names[k + 1];
			}
			e.clipDepth = flags & 4 ? b.readUnsignedShort() : 0;
			e.blend = flags & 8 ? b.readUnsignedByte() : 0;
			e.hidden = (flags & 16) != 0;
			e.filters = null;
			if (flags & 32) {
				k = find(_filtered, at);
				if (_filters[k] == null)
					_filters[k] = SwfTimeline.readFilters(b);
				e.filters = _filters[k];
				return _after[k];
			}
			return b.position;
		}

		public function head(e:SwfPlace, at:int):int
		{
			var b:ByteArray = _bytes;
			b.position = at;
			e.at = at;
			e.depth = b.readUnsignedShort();
			e.id = _base + b.readUnsignedShort();
			e.key = b.readUnsignedShort();
			b.position = at + HEAD;
			var flags:int = b.readUnsignedByte();
			if (flags & 1)
				b.position += 32;
			if (flags & 2) {
				skipText(b);
				skipText(b);
			}
			if (flags & 32)
				return _after[find(_filtered, at)];
			return b.position + (flags & 4 ? 2 : 0) + (flags & 8 ? 1 : 0);
		}

		private static function skipText(b:ByteArray):void
		{
			var bytes:int = b.readUnsignedShort();
			b.position += bytes;
		}

		private static function find(places:Vector.<int>, at:int):int
		{
			var lo:int = 0, hi:int = places.length - 1;
			while (lo < hi) {
				var mid:int = (lo + hi) >> 1;
				if (places[mid] < at)
					lo = mid + 1;
				else
					hi = mid;
			}
			return lo;
		}
	}
}
