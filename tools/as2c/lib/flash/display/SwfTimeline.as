// The sprites, buttons and text fields a SWF was built with (tools/swftimeline writes assets/_swf/ for port.json
// "timeline"). tools/port.py generates the class SwfSymbols, which sets symbolId and symbolCreate from the SWF's
// SymbolClass table and hooks attach into Sprite's constructor: a game without a timeline links none of this.
package flash.display
{
	import flash.filters.BevelFilter;
	import flash.filters.BitmapFilter;
	import flash.filters.BlurFilter;
	import flash.filters.ColorMatrixFilter;
	import flash.filters.ConvolutionFilter;
	import flash.filters.DropShadowFilter;
	import flash.filters.GlowFilter;
	import flash.filters.GradientBevelFilter;
	import flash.filters.GradientGlowFilter;
	import flash.geom.ColorTransform;
	import flash.media.Sound;
	import flash.media.SoundBackend;
	import flash.media.SoundChannel;
	import flash.media.SoundTransform;
	import flash.text.StaticText;
	import flash.text.TextField;
	import flash.utils.getTimer;
	import flash.text.TextFormat;
	import flash.utils.ByteArray;

	public class SwfTimeline
	{
		public static var symbolId:Function; // (o:Object):int: the character an object's class is linked to, or -1
		public static var symbolCreate:Function; // (id:int):DisplayObject: an object of the linked class, or null
		public static var symbolClass:Function; // (id:int):Class: the class a character is linked to, or null

		// A SWF the game loads (port.json "translated": {"movies"}) has its own timeline, exported by tools/port.py
		// to its own folder, and its own character ids. Movie n's character id is n * MOVIE + the id in its SWF:
		// movie 0 is the game's own SWF (port.json "timeline"), whose ids stay as they are.
		public static const MOVIE:int = 65536;
		// all null until the first addMovie: the game's SwfSymbols sets symbolId from outside the class, which does
		// not run its static initialiser first, so nothing here may count on one
		private static var _folders:Array; // by movie: where its timeline.bin, pictures and sounds are
		private static var _sets:Array; // by movie: its characters by id in its SWF (null: not read yet)
		private static var _sources:Array; // by movie: its timeline.bin while timelines are read on use
		private static var _videoSets:Array; // by movie: its characters of kind VIDEO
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
				_videoSets = [null];
				_movieIds = [];
				_movieCreates = [null];
			}
			if (movie < 1 || (movie < _folders.length && _folders[movie] != null))
				return;
			while (_folders.length <= movie) {
				_folders.push(null);
				_sets.push(null);
				_sources.push(null);
				_videoSets.push(null);
				_movieCreates.push(null);
			}
			_folders[movie] = folder;
			_movieCreates[movie] = create;
			if (idOf != null) // (null, as create: a SWF without linked classes, one an AS2 game loads)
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

		// the sounds that frames (StartSound) and buttons (DefineButtonSound) start: the sound's number -> [its channel, the getTimer() it began, ms it lasts]
		private static var _voices:Object = {};
		public static var soundsStarted:int = 0; // how many starts there were (a test counts them)

		// a frame that starts a sound is entered: flags 1 stops the sound, 2 does not start it while it plays.
		// transform: a button's own soundTransform
		public static function startSound(id:int, flags:int, loops:int, transform:SoundTransform = null):void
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
			var channel:SoundChannel = s.play(0, loops - 1, transform);
			soundsStarted++;
			_voices[id] = [channel, getTimer(), s.length * loops];
		}

		public static var streamsStarted:int = 0; // how many times a streamed sound began (a test counts them)
		public static var streamedFrom:Number = 0; // the milliseconds into it the last one began at

		// the streamed sound of a timeline from here on, or null (SwfStream)
		public static function startStream(id:int, from:Number):SoundChannel
		{
			var s:Sound = new Sound();
			var path:String = folderOf(id) + "soundstream_" + (id & 0xFFFF) + ".mp3";
			s.loadEmbedded(path);
			if (SoundBackend.exists(path) && from >= s.length)
				return null; // these frames are after its end
			streamsStarted++;
			streamedFrom = from;
			return s.play(from);
		}


		// A timeline is read when it is first shown (character). All of them at once were 13 MB of objects in Battle Panic before
		// its first frame, half of it never shown (2026-12-24).
		private static var _source:ByteArray;
		private static var _videos:Array; // the characters of kind VIDEO
		private static var _characters:Array; // by character id (the game's own SWF: movie 0)
		private static const BLEND_MODES:Array = ["normal", "normal", "layer", "multiply", "screen", "lighten", "darken",
			"difference", "add", "subtract", "invert", "alpha", "erase", "overlay", "hardlight"];

		// Sprite's and SimpleButton's constructor: Flash makes a symbol's content while the class's native base is constructed, so it
		// is there when the class's own constructor goes on after super()
		public static function attach(target:DisplayObject):void
		{
			var id:int = idOf(target);
			if (id < 0)
				return;
			var c:SwfCharacter = character(id);
			if (c != null && c.kind == SwfCharacter.TIMELINE)
				new SwfClip(target as Sprite, c);
			else if (c != null && c.kind == SwfCharacter.BUTTON && target is SimpleButton) {
				var b:SimpleButton = target as SimpleButton;
				b.upState = state(c.states[0]);
				b.overState = state(c.states[1]);
				b.downState = state(c.states[2]);
				b.hitTestState = state(c.states[3]);
				if (c.sounds != null)
					b.setSwfSounds(c.sounds, startSound);
			}
		}

		// ADAPTATION: a block found no room in the console's memory: the file's bytes (Lume: 4.7 MB) go, and the characters
		// not read yet are read from the file one by one. True when they were there
		public static function urgent():Boolean
		{
			var some:Boolean = _source != null;
			_source = null;
			for (var m:int = 1; _sources != null && m < _sources.length; m++)
				if (_sources[m] != null) {
					some = true;
					_sources[m] = null;
				}
			return some;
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
			if (c != null && c.offset != 0)
				open(c, source);
			return c == null || c.offset != 0 ? null : c; // (its record could not be read)
		}

		// a timeline whose frames went (SwfCharacter.rest) is asked for them
		public static function readAgain(c:SwfCharacter):void
		{
			var movie:int = c.id >> 16;
			c.offset = c.at;
			c.end = c.at + c.size0;
			open(c, movie == 0 ? _source : _sources[movie]);
		}

		// a character's record is read: out of the file's bytes, or out of the file
		private static function open(c:SwfCharacter, source:ByteArray):void
		{
			if (source != null) {
				source.position = c.offset;
				read(source, c);
			} else {
				var part:ByteArray = new ByteArray(); // (urgent let the file's bytes go)
				if (!NativeFile.readPart(folderOf(c.id) + "timeline.bin", c.offset, part, 0, c.end - c.offset))
					return;
				c.end = part.length;
				read(part, c);
			}
			c.offset = 0;
		}

		// the character will be shown within seconds, or likely some time (SwfCharacter.soon)
		public static function soon(id:int, likely:Boolean):void
		{
			var c:SwfCharacter = character(id);
			if (c != null)
				c.soon(likely);
		}

		// parent: the container the timeline places the object in. A linked class's constructor sees it as its
		// parent (DisplayObject.adoptingParent; Flash attaches a timeline's object before its constructor runs;
		// 2026-12-19: Hack Slash Crawl's loadbar read MovieClip(parent).loaderInfo in its constructor)
		public static function create(id:int, parent:DisplayObjectContainer = null):DisplayObject
		{
			var c:SwfCharacter = character(id);
			if (c != null && c.kind == SwfCharacter.VIDEO)
				return new SwfVideo(c, 0);
			if (c == null)
				for each (var v:SwfCharacter in videosOf(id))
					if (id >= v.base && id < v.base + v.frameCount)
						return new SwfVideo(v, id - v.base);
			if (c == null || c.kind == 0) // unsupported character, no timeline data
				return null;
			if (c.kind == SwfCharacter.PICTURE && c.form == SwfCharacter.FORM_TEXT)
				return new StaticText(c);
			if (c.kind == SwfCharacter.PICTURE && c.form == SwfCharacter.FORM_MORPH)
				return new MorphShape(c);
			if (c.kind == SwfCharacter.PICTURE || c.kind == SwfCharacter.TILED) {
				c.now();
				return new SwfShape(c);
			}
			if (c.kind == SwfCharacter.EDITTEXT)
				return textField(c);
			var linked:DisplayObject = null;
			// a loaded SWF's characters (addMovie) are made by its own wrapper class, which gives no class for an id
			var make:Function = id < MOVIE ? symbolCreate : (_movieCreates != null && (id >> 16) < _movieCreates.length ? _movieCreates[id >> 16] : null);
			var classOf:Function = id < MOVIE ? symbolClass : null;
			if (make != null) {
				if (DisplayObject.adoptingInfo != null && classOf != null) // (a loaded SWF's document)
					DisplayObject.adoptingInfoClass = classOf(id);
				// (a class being made can make others before its own constructor runs: what waits for it stays)
				var waiting:DisplayObjectContainer = DisplayObject.adoptingParent;
				var waitingClass:Class = DisplayObject.adoptingParentClass;
				DisplayObject.adoptingParent = parent;
				DisplayObject.adoptingParentClass = classOf != null ? classOf(id) : null;
				try {
					linked = make(id); // its constructor attaches the timeline
				} finally {
					DisplayObject.adoptingParent = waiting;
					DisplayObject.adoptingParentClass = waitingClass;
				}
			}
			if (linked != null) {
				c.linked = true;
				return linked;
			}
			if (c.kind == SwfCharacter.BUTTON) {
				var b:SimpleButton = new SimpleButton(state(c.states[0]), state(c.states[1]), state(c.states[2]), state(c.states[3]));
				if (c.sounds != null)
					b.setSwfSounds(c.sounds, startSound);
				return b;
			}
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
				var o:DisplayObject = create(e.id, s);
				if (o == null)
					continue;
				placeOn(o, e);
				s.addChild(o);
			}
			return s;
		}

		private static function textField(c:SwfCharacter):TextField
		{
			if (c.sample == null)
				c.sample = firstTextField(c);
			var t:TextField = new TextField();
			t.startAs(c.sample as TextField);
			return t;
		}

		private static function firstTextField(c:SwfCharacter):TextField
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
			if (e.hidden)
				o.visible = false;
			if (e.filters != null)
				o.filters = ownFilters(e.filters);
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
			if (e.hidden != before.hidden)
				o.visible = !e.hidden;
			if (e.filters != before.filters)
				o.filters = ownFilters(e.filters);
		}

		// an object's own copies: a program may change them (o.filters[0].blurX)
		private static function ownFilters(filters:Array):Array
		{
			var out:Array = [];
			for (var i:int = 0; filters != null && i < filters.length; i++)
				out.push((filters[i] as BitmapFilter).clone());
			return out;
		}

		private static var _filterSets:Object; // the filters read so far, by their bytes: a clip that moves under the same
		// glow has it in each of its places, and one that stays the same is not set again (moveOn)

		public static function readFilters(data:ByteArray):Array
		{
			var n:int = data.readUnsignedByte(), key:String = String(n);
			var out:Array = [];
			for (var i:int = 0; i < n; i++) {
				var kind:int = data.readUnsignedByte(), quality:int = data.readUnsignedByte(), flags:int = data.readUnsignedByte();
				var colors:int = data.readUnsignedByte(), numbers:int = data.readUnsignedByte(), k:int;
				var color:Array = [], alpha:Array = [], ratio:Array = [], v:Array = [];
				for (k = 0; k < colors; k++) {
					color.push(data.readUnsignedInt());
					alpha.push(data.readFloat());
					ratio.push(data.readUnsignedByte());
				}
				for (k = 0; k < numbers; k++)
					v.push(data.readFloat());
				key += "|" + [kind, quality, flags, color, alpha, ratio, v].join(";");
				var inner:Boolean = (flags & 1) != 0, knockout:Boolean = (flags & 2) != 0;
				var type:String = (flags & 8) != 0 ? "full" : (inner ? "inner" : "outer");
				if (kind == 0)
					out.push(new DropShadowFilter(v[0], v[1], color[0], alpha[0], v[2], v[3], v[4], quality, inner, knockout, (flags & 4) != 0));
				else if (kind == 1)
					out.push(new BlurFilter(v[0], v[1], quality));
				else if (kind == 2)
					out.push(new GlowFilter(color[0], alpha[0], v[0], v[1], v[2], quality, inner, knockout));
				else if (kind == 3)
					out.push(new BevelFilter(v[0], v[1], color[0], alpha[0], color[1], alpha[1], v[2], v[3], v[4], quality, type, knockout));
				else if (kind == 4)
					out.push(new GradientGlowFilter(v[0], v[1], color, alpha, ratio, v[2], v[3], v[4], quality, type, knockout));
				else if (kind == 5)
					out.push(new ConvolutionFilter(v[0], v[1], v.slice(4), v[2], v[3], (flags & 2) != 0, inner, color[0], alpha[0]));
				else if (kind == 6)
					out.push(new ColorMatrixFilter(v));
				else if (kind == 7)
					out.push(new GradientBevelFilter(v[0], v[1], color, alpha, ratio, v[2], v[3], v[4], quality, type, knockout));
			}
			if (_filterSets == null)
				_filterSets = {}; // (not where it is declared: see _folders)
			if (_filterSets[key] == null)
				_filterSets[key] = out;
			return _filterSets[key];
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
			var videos:Array = [];
			if (movie == 0)
				_videos = videos;
			else
				_videoSets[movie] = videos;
			var folder:String = folderOf(movie * MOVIE);
			var file:String = folder + "timeline.bin";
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
				c.end = end;
				if (c.kind == SwfCharacter.TILED && size > 16)
					c.regions = [];
				if (c.kind == SwfCharacter.TIMELINE || c.kind == SwfCharacter.TILED) {
					if (movie == 0)
						_source = data;
					else
						_sources[movie] = data;
					c.offset = data.position;
					if (c.kind == SwfCharacter.TIMELINE) {
						c.at = c.offset;
						c.size0 = size;
					}
				} else {
					read(data, c);
				}
				// its file is read ahead, in frames with time to spare: the first show of a screen reads no file (Microputt's
				// score card: 17 pictures in one frame, 2026-12-18)
				if (c.kind == SwfCharacter.PICTURE && c.form != SwfCharacter.FORM_HIT)
					NativePicture.ahead(folder + own);
				data.position = end;
				while (set.length <= own)
					set.push(null);
				set[own] = c;
				if (c.kind == SwfCharacter.VIDEO) {
					videos.push(c);
					NativePicture.videoRoom(folder + own + ".vid");
				}
			}
			return set;
		}

		// the characters of kind VIDEO of the movie a character id belongs to
		private static function videosOf(id:int):Array
		{
			var movie:int = id >> 16; // (MOVIE)
			if (movie == 0)
				return _videos;
			return _videoSets != null && movie < _videoSets.length ? _videoSets[movie] : null;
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
				if (data.position < c.end) {
					c.form = data.readUnsignedByte();
					if (c.form == SwfCharacter.FORM_TEXT) {
						c.text = data.readUTF();
					} else if (c.form == SwfCharacter.FORM_AREA) {
						c.areaScale = data.readFloat();
						c.areaWidth = data.readUnsignedShort();
						c.areaHeight = data.readUnsignedShort();
						if (data.readUnsignedByte() == 0) {
							c.areaBits = new ByteArray();
							data.readBytes(c.areaBits, 0, (c.areaWidth * c.areaHeight + 7) >> 3);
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
				var frames:SwfFrames = new SwfFrames(data, n, base);
				c.clips = frames.clips;
				c.sounds = [];
				var heard:int = data.readUnsignedShort();
				for (i = 0; i < n; i++)
					c.sounds.push(null);
				for (i = 0; i < heard; i++) {
					var at:int = data.readUnsignedShort() - 1;
					var start:Array = [base + data.readUnsignedShort(), data.readUnsignedByte(), data.readUnsignedShort()];
					if (start[1] & 4) {
						c.stream = at + 1;
						continue;
					}
					if (c.sounds[at] == null)
						c.sounds[at] = [];
					c.sounds[at].push(start);
				}
				if (data.position < c.end) {
					c.sceneNames = [];
					c.sceneFrames = [];
					for (i = data.readUnsignedShort(); i > 0; i--) {
						c.sceneFrames.push(data.readUnsignedShort());
						c.sceneNames.push(data.readUTF());
					}
				}
				c.opened(frames); // (last: from here on they can go again)
			} else if (c.kind == SwfCharacter.BUTTON) {
				c.states = [];
				for (i = 0; i < 4; i++)
					c.states.push(places(data, base));
				if (data.position < c.end) {
					c.sounds = [];
					for (i = 0; i < 4; i++) {
						var sound:int = data.readUnsignedShort();
						var how:Array = [base + sound, data.readUnsignedByte(), data.readUnsignedShort()];
						c.sounds.push(sound == 0 ? null : how);
					}
				}
			} else if (c.kind == SwfCharacter.VIDEO) {
				c.base = base + data.readUnsignedShort();
				c.frameCount = data.readUnsignedShort();
				c.width = data.readUnsignedShort();
				c.height = data.readUnsignedShort();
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
				e.hidden = (flags & 16) != 0;
				if (flags & 32)
					e.filters = readFilters(data);
				out.push(e);
			}
			return out;
		}
	}
}
