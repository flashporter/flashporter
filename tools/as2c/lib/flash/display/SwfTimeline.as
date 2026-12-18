// The sprites, buttons and text fields a SWF was built with (tools/swftimeline writes assets/_swf/ for port.json
// "timeline"). tools/port.py generates the class SwfSymbols, which sets symbolId and symbolCreate from the SWF's
// SymbolClass table and hooks attach into Sprite's constructor: a game without a timeline links none of this.
package flash.display
{
	import flash.geom.ColorTransform;
	import flash.media.Sound;
	import flash.media.SoundBackend;
	import flash.media.SoundChannel;
	import flash.text.StaticText;
	import flash.text.TextField;
	import flash.utils.getTimer;
	import flash.text.TextFormat;
	import flash.utils.ByteArray;

	public class SwfTimeline
	{
		public static var symbolId:Function; // (o:Object):int: the character an object's class is linked to, or -1
		public static var symbolCreate:Function; // (id:int):DisplayObject: an object of the linked class, or null

		// A SWF the game loads (port.json "translated": {"movies"}) has its own timeline, exported by tools/port.py
		// to its own folder, and its own character ids. Movie n's character id is n * MOVIE + the id in its SWF:
		// movie 0 is the game's own SWF (port.json "timeline"), whose ids stay as they are.
		public static const MOVIE:int = 65536;
		// all null until the first addMovie: the game's SwfSymbols sets symbolId from outside the class, which does
		// not run its static initialiser first, so nothing here may count on one
		private static var _folders:Array; // by movie: where its timeline.bin, pictures and sounds are
		private static var _sets:Array; // by movie: its characters by id in its SWF (null: not read yet)
		private static var _sources:Array; // by movie: its timeline.bin while timelines are read on use
		private static var _movieIds:Array; // (o:Object):int of each loaded movie's linked classes, or -1
		private static var _movieCreates:Array; // by movie: (id:int):DisplayObject, as symbolCreate

		// the wrapper class port.py writes for a loaded SWF (LoadedMovie_<url>) calls this before its first object
		// is made; idOf and create take and give ids with the movie's part (MOVIE * movie)
		public static function addMovie(movie:int, folder:String, idOf:Function, create:Function):void
		{
			if (_folders == null) {
				_folders = ["_swf/"];
				_sets = [null];
				_sources = [null];
				_movieIds = [];
				_movieCreates = [null];
			}
			if (movie < 1 || (movie < _folders.length && _folders[movie] != null))
				return;
			while (_folders.length <= movie) {
				_folders.push(null);
				_sets.push(null);
				_sources.push(null);
				_movieCreates.push(null);
			}
			_folders[movie] = folder;
			_movieCreates[movie] = create;
			_movieIds.push(idOf);
			if (Sprite.swfAttach == null)
				Sprite.swfAttach = attach;
		}

		// where the files of the movie a character id belongs to are ("_swf/" for the game's own SWF)
		public static function folderOf(id:int):String
		{
			var movie:int = id >> 16; // (MOVIE)
			return movie > 0 && _folders != null && movie < _folders.length && _folders[movie] != null ? _folders[movie] : "_swf/";
		}

		// the character an object's class is linked to, in the game's SWF or in a loaded one, or -1
		public static function idOf(o:Object):int
		{
			var id:int = symbolId != null ? symbolId(o) : -1;
			for (var i:int = 0; id < 0 && _movieIds != null && i < _movieIds.length; i++)
				id = _movieIds[i](o);
			return id;
		}

		// the sounds frames start (StartSound): the sound's number -> [its channel, the getTimer() it began, ms it lasts]
		private static var _voices:Object = {};
		public static var soundsStarted:int = 0; // how many starts there were (a test counts them)

		// a frame that starts a sound is entered: flags 1 stops the sound, 2 does not start it while it plays
		public static function startSound(id:int, flags:int, loops:int):void
		{
			var voice:Array = _voices[id];
			if ((flags & 1) != 0) {
				if (voice != null && voice[0] != null)
					(voice[0] as SoundChannel).stop();
				_voices[id] = null;
				return;
			}
			if ((flags & 2) != 0 && voice != null && getTimer() < voice[1] + voice[2])
				return;
			var s:Sound = new Sound();
			var folder:String = folderOf(id), own:int = id & 0xFFFF;
			var path:String = folder + "sound" + own + ".mp3";
			if (!SoundBackend.exists(path))
				path = folder + "sound" + own + ".wav";
			s.loadEmbedded(path);
			var channel:SoundChannel = s.play(0, loops - 1);
			soundsStarted++;
			_voices[id] = [channel, getTimer(), s.length * loops];
		}

		// The AVM1 player already holds its clip timelines in C. Decode AS3 timelines
		// only when a button state or a linked symbol needs one.
		public static var deferTimelines:Boolean = false;
		private static var _source:ByteArray;
		private static var _characters:Array; // by character id (the game's own SWF: movie 0)
		private static const BLEND_MODES:Array = ["normal", "normal", "layer", "multiply", "screen", "lighten", "darken",
			"difference", "add", "subtract", "invert", "alpha", "erase", "overlay", "hardlight"];

		// Sprite's constructor: Flash makes a symbol's content while the class's native base is constructed, so it
		// is there when the class's own constructor goes on after super()
		public static function attach(target:Sprite):void
		{
			var id:int = idOf(target);
			if (id < 0)
				return;
			var c:SwfCharacter = character(id);
			if (c != null && c.kind == SwfCharacter.TIMELINE)
				new SwfClip(target, c);
		}

		public static function character(id:int):SwfCharacter
		{
			if (id < 0)
				return null;
			var movie:int = id >> 16, own:int = id & 0xFFFF; // (MOVIE)
			var set:Array, source:ByteArray;
			if (movie == 0) {
				if (_characters == null)
					_characters = load(0);
				set = _characters;
				source = _source;
			} else {
				if (_folders == null || movie >= _folders.length || _folders[movie] == null)
					return null;
				if (_sets[movie] == null)
					_sets[movie] = load(movie);
				set = _sets[movie];
				source = _sources[movie];
			}
			var c:SwfCharacter = own < set.length ? set[own] : null;
			if (c != null && c.offset != 0) {
				source.position = c.offset;
				read(source, c);
				c.offset = 0;
			}
			return c;
		}

		public static function create(id:int):DisplayObject
		{
			var c:SwfCharacter = character(id);
			if (c == null || c.kind == 0) // unsupported character, no timeline data
				return null;
			if (c.kind == SwfCharacter.PICTURE && c.form == SwfCharacter.FORM_TEXT)
				return new StaticText(c);
			if (c.kind == SwfCharacter.PICTURE && c.form == SwfCharacter.FORM_MORPH)
				return new MorphShape(c);
			if (c.kind == SwfCharacter.PICTURE || c.kind == SwfCharacter.TILED)
				return new SwfShape(c);
			if (c.kind == SwfCharacter.EDITTEXT)
				return textField(c);
			var make:Function = id < MOVIE ? symbolCreate : (_movieCreates != null && (id >> 16) < _movieCreates.length ? _movieCreates[id >> 16] : null);
			var linked:DisplayObject = make != null ? make(id) : null; // its constructor attaches the timeline
			if (linked != null) {
				c.linked = true;
				return linked;
			}
			if (c.kind == SwfCharacter.BUTTON)
				return new SimpleButton(state(c.states[0]), state(c.states[1]), state(c.states[2]), state(c.states[3]));
			var clip:MovieClip = new MovieClip();
			new SwfClip(clip, c);
			return clip;
		}

		private static function state(places:Array):DisplayObject
		{
			if (places.length == 0)
				return null;
			var s:Sprite = new Sprite();
			for (var i:int = 0; i < places.length; i++) {
				var e:SwfPlace = places[i];
				var o:DisplayObject = create(e.id);
				if (o == null)
					continue;
				placeOn(o, e);
				s.addChild(o);
			}
			return s;
		}

		private static function textField(c:SwfCharacter):TextField
		{
			var t:TextField = new TextField();
			var align:String = c.align == 1 ? "right" : (c.align == 2 ? "center" : (c.align == 3 ? "justify" : "left"));
			var format:TextFormat = new TextFormat(c.font, c.size, c.color);
			format.align = align;
			format.leading = c.leading;
			format.bold = (c.flags & 128) != 0;
			format.italic = (c.flags & 256) != 0;
			t.defaultTextFormat = format;
			t.width = c.width;
			t.height = c.height;
			t.multiline = (c.flags & 1) != 0;
			t.wordWrap = (c.flags & 2) != 0;
			t.displayAsPassword = (c.flags & 4) != 0;
			t.selectable = (c.flags & 8) != 0;
			t.embedFonts = (c.flags & 32) != 0;
			t.border = (c.flags & 64) != 0;
			if ((c.flags & 16) != 0)
				t.htmlText = c.text;
			else
				t.text = c.text;
			t.x = c.x;
			t.y = c.y;
			return t;
		}

		// the placement's transform and colour; a text field's own place is its box's corner
		public static function placeOn(o:DisplayObject, e:SwfPlace):void
		{
			transformOn(o, e);
			if (e.color != null)
				o.setOwnColorTransform(e.color);
			if (e.blend > 0)
				o.blendMode = BLEND_MODES[e.blend];
		}

		public static function moveOn(o:DisplayObject, before:SwfPlace, e:SwfPlace):void
		{
			if (e.a != before.a || e.b != before.b || e.c != before.c || e.d != before.d || e.tx != before.tx || e.ty != before.ty)
				transformOn(o, e);
			var c:Array = e.color, was:Array = before.color;
			if (c == null && was != null)
				o.setOwnColorTransform([1, 1, 1, 1, 0, 0, 0, 0]);
			else if (c != null && (was == null || !sameColor(c, was)))
				o.setOwnColorTransform(c);
			if (e.blend != before.blend)
				o.blendMode = BLEND_MODES[e.blend];
		}

		// (they were compared as texts: 16 numbers written out for every object that fades, a few milliseconds a frame)
		private static function sameColor(a:Array, b:Array):Boolean
		{
			if (a == b)
				return true;
			for (var i:int = 0; i < 8; i++)
				if (a[i] != b[i])
					return false;
			return true;
		}

		private static function transformOn(o:DisplayObject, e:SwfPlace):void
		{
			var x:Number = e.tx, y:Number = e.ty;
			if (o is TextField) {
				var box:SwfCharacter = character(e.id);
				x += e.a * box.x + e.c * box.y;
				y += e.b * box.x + e.d * box.y;
			}
			o.x = x;
			o.y = y;
			o.setMatrix2x2(e.a, e.b, e.c, e.d);
		}

		// movie 0: the game's own SWF; another: a loaded one (addMovie), whose ids get its part (MOVIE * movie)
		private static function load(movie:int):Array
		{
			var set:Array = [];
			var file:String = folderOf(movie * MOVIE) + "timeline.bin";
			var data:ByteArray = NativeFile.readBytes(file);
			if (data == null || data.readUTFBytes(4) != "SWTL" || data.readUnsignedByte() != 2) {
				trace("SwfTimeline: no " + file + " of version 2 in the game's files");
				return set;
			}
			data.readUnsignedShort(); // the stage's width and height
			data.readUnsignedShort();
			var count:int = data.readUnsignedShort();
			for (var i:int = 0; i < count; i++) {
				var c:SwfCharacter = new SwfCharacter();
				var own:int = data.readUnsignedShort();
				c.id = movie * MOVIE + own;
				c.kind = data.readUnsignedByte();
				var size:uint = data.readUnsignedInt();
				var end:uint = data.position + size;
				if (c.kind == SwfCharacter.TILED && size > 16)
					c.regions = [];
				if (deferTimelines && (c.kind == SwfCharacter.TIMELINE || c.kind == SwfCharacter.TILED)) {
					if (movie == 0)
						_source = data;
					else
						_sources[movie] = data;
					c.offset = data.position;
				} else {
					read(data, c);
					if (c.kind == SwfCharacter.PICTURE && data.position < end) {
						c.form = data.readUnsignedByte();
						if (c.form == SwfCharacter.FORM_TEXT)
							c.text = data.readUTF();
					}
				}
				data.position = end;
				while (set.length <= own)
					set.push(null);
				set[own] = c;
			}
			return set;
		}

		private static function read(data:ByteArray, c:SwfCharacter):void
		{
			var i:int, n:int;
			var base:int = c.id - (c.id & 0xFFFF); // a loaded movie's part of its ids
			if (c.kind == SwfCharacter.PICTURE || c.kind == SwfCharacter.TILED) {
				c.x = data.readFloat();
				c.y = data.readFloat();
				c.scale = data.readFloat();
				if (c.kind == SwfCharacter.TILED) {
					c.width = data.readUnsignedShort();
					c.height = data.readUnsignedShort();
					if (c.regions != null) {
						n = ((int(c.width) + 255) >> 8) * ((int(c.height) + 255) >> 8);
						for (i = 0; i < n; i++) {
							var offset:int = data.readUnsignedShort();
							var tw:int = data.readUnsignedShort();
							var th:int = data.readUnsignedShort();
							c.regions.push(offset);
							c.regions.push(tw | (th << 9));
						}
					}
				}
			} else if (c.kind == SwfCharacter.TIMELINE) {
				n = data.readUnsignedShort();
				var labels:int = data.readUnsignedShort();
				c.labelNames = [];
				c.labelFrames = [];
				for (i = 0; i < labels; i++) {
					c.labelFrames.push(data.readUnsignedShort());
					c.labelNames.push(data.readUTF());
				}
				c.frames = [];
				c.taken = [];
				for (i = 0; i < n; i++) {
					var changed:Array = places(data, base);
					c.frames.push(changed);
					for (var j:int = 0; j < changed.length; j++)
						if ((changed[j] as SwfPlace).clipDepth > 0)
							c.clips = true;
					var gone:Array = [];
					var m:int = data.readUnsignedShort();
					for (var k:int = 0; k < m; k++)
						gone.push(data.readUnsignedShort());
					c.taken.push(gone);
				}
				c.sounds = [];
				var heard:int = data.readUnsignedShort();
				for (i = 0; i < n; i++)
					c.sounds.push(null);
				for (i = 0; i < heard; i++) {
					var at:int = data.readUnsignedShort() - 1;
					var start:Array = [base + data.readUnsignedShort(), data.readUnsignedByte(), data.readUnsignedShort()];
					if (c.sounds[at] == null)
						c.sounds[at] = [];
					c.sounds[at].push(start);
				}
			} else if (c.kind == SwfCharacter.BUTTON) {
				c.states = [];
				for (i = 0; i < 4; i++)
					c.states.push(places(data, base));
			} else if (c.kind == SwfCharacter.EDITTEXT) {
				c.x = data.readFloat();
				c.y = data.readFloat();
				c.width = data.readFloat();
				c.height = data.readFloat();
				c.font = data.readUTF();
				c.size = data.readFloat();
				c.color = data.readUnsignedInt() & 0xFFFFFF;
				c.align = data.readUnsignedByte();
				c.flags = data.readUnsignedShort();
				c.leading = data.readFloat();
				c.text = data.readUTF();
			}
		}

		private static function places(data:ByteArray, base:int):Array
		{
			var out:Array = [];
			var n:int = data.readUnsignedShort();
			for (var i:int = 0; i < n; i++) {
				var e:SwfPlace = new SwfPlace();
				e.depth = data.readUnsignedShort();
				e.id = base + data.readUnsignedShort();
				e.key = data.readUnsignedShort();
				e.a = data.readFloat();
				e.b = data.readFloat();
				e.c = data.readFloat();
				e.d = data.readFloat();
				e.tx = data.readFloat();
				e.ty = data.readFloat();
				var flags:int = data.readUnsignedByte();
				if (flags & 1) {
					e.color = [];
					for (var k:int = 0; k < 8; k++)
						e.color.push(data.readFloat());
				}
				if (flags & 2) {
					e.name = data.readUTF();
					e.field = data.readUTF();
				}
				if (flags & 4)
					e.clipDepth = data.readUnsignedShort();
				if (flags & 8)
					e.blend = data.readUnsignedByte();
				out.push(e);
			}
			return out;
		}
	}
}
