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
		public static var symbolClass:Function; // (id:int):Class: the class a character is linked to, or null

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
			var path:String = "_swf/sound" + id + ".mp3";
			if (!SoundBackend.exists(path))
				path = "_swf/sound" + id + ".wav";
			s.loadEmbedded(path);
			var channel:SoundChannel = s.play(0, loops - 1);
			soundsStarted++;
			_voices[id] = [channel, getTimer(), s.length * loops];
		}

		// The AVM1 player already holds its clip timelines in C. Decode AS3 timelines
		// only when a button state or a linked symbol needs one.
		public static var deferTimelines:Boolean = false;
		private static var _source:ByteArray;
		private static var _videos:Array; // the characters of kind VIDEO
		private static var _characters:Array; // by character id
		private static const BLEND_MODES:Array = ["normal", "normal", "layer", "multiply", "screen", "lighten", "darken",
			"difference", "add", "subtract", "invert", "alpha", "erase", "overlay", "hardlight"];

		// Sprite's and SimpleButton's constructor: Flash makes a symbol's content while the class's native base is constructed, so it
		// is there when the class's own constructor goes on after super()
		public static function attach(target:DisplayObject):void
		{
			var id:int = symbolId(target);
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
			}
		}

		private static const FILE:String = "_swf/timeline.bin";

		// ADAPTATION: a block found no room in the console's memory: the file's bytes (Lume: 4.7 MB) go, and the characters
		// not read yet are read from the file one by one. True when they were there
		public static function urgent():Boolean
		{
			var some:Boolean = _source != null;
			_source = null;
			return some;
		}

		public static function character(id:int):SwfCharacter
		{
			if (_characters == null)
				load();
			var c:SwfCharacter = id >= 0 && id < _characters.length ? _characters[id] : null;
			if (c != null && c.offset != 0) {
				if (_source != null) {
					_source.position = c.offset;
					read(_source, c);
				} else {
					var part:ByteArray = new ByteArray();
					if (!NativeFile.readPart(FILE, c.offset, part, 0, c.end - c.offset))
						return null;
					c.end = part.length;
					read(part, c);
				}
				c.offset = 0;
			}
			return c;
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
				for each (var v:SwfCharacter in _videos)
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
			if (symbolCreate != null) {
				if (DisplayObject.adoptingInfo != null && symbolClass != null) // (a loaded SWF's document)
					DisplayObject.adoptingInfoClass = symbolClass(id);
				// (a class being made can make others before its own constructor runs: what waits for it stays)
				var waiting:DisplayObjectContainer = DisplayObject.adoptingParent;
				var waitingClass:Class = DisplayObject.adoptingParentClass;
				DisplayObject.adoptingParent = parent;
				DisplayObject.adoptingParentClass = symbolClass != null ? symbolClass(id) : null;
				try {
					linked = symbolCreate(id); // its constructor attaches the timeline
				} finally {
					DisplayObject.adoptingParent = waiting;
					DisplayObject.adoptingParentClass = waitingClass;
				}
			}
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

		private static function load():void
		{
			_characters = [];
			_videos = [];
			var data:ByteArray = NativeFile.readBytes(FILE);
			if (data == null || data.readUTFBytes(4) != "SWTL" || data.readUnsignedByte() != 2) {
				trace("SwfTimeline: no _swf/timeline.bin of version 2 in the game's files");
				return;
			}
			data.readUnsignedShort(); // the stage's width and height
			data.readUnsignedShort();
			var count:int = data.readUnsignedShort();
			for (var i:int = 0; i < count; i++) {
				var c:SwfCharacter = new SwfCharacter();
				c.id = data.readUnsignedShort();
				c.kind = data.readUnsignedByte();
				var size:uint = data.readUnsignedInt();
				var end:uint = data.position + size;
				c.end = end;
				if (c.kind == SwfCharacter.TILED && size > 16)
					c.regions = [];
				if (deferTimelines && (c.kind == SwfCharacter.TIMELINE || c.kind == SwfCharacter.TILED)) {
					_source = data;
					c.offset = data.position;
				} else {
					read(data, c);
				}
				// its file is read ahead, in frames with time to spare: the first show of a screen reads no file (Microputt's
				// score card: 17 pictures in one frame, 2026-12-18)
				if (c.kind == SwfCharacter.PICTURE && c.form != SwfCharacter.FORM_HIT)
					NativePicture.ahead("_swf/" + c.id);
				data.position = end;
				while (_characters.length <= c.id)
					_characters.push(null);
				_characters[c.id] = c;
				if (c.kind == SwfCharacter.VIDEO) {
					_videos.push(c);
					NativePicture.videoRoom("_swf/" + c.id + ".vid");
				}
			}
		}

		private static function read(data:ByteArray, c:SwfCharacter):void
		{
			var i:int, n:int;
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
				c.frames = [];
				c.taken = [];
				for (i = 0; i < n; i++) {
					var changed:Array = places(data);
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
					var start:Array = [data.readUnsignedShort(), data.readUnsignedByte(), data.readUnsignedShort()];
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
			} else if (c.kind == SwfCharacter.BUTTON) {
				c.states = [];
				for (i = 0; i < 4; i++)
					c.states.push(places(data));
			} else if (c.kind == SwfCharacter.VIDEO) {
				c.base = data.readUnsignedShort();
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

		private static function places(data:ByteArray):Array
		{
			var out:Array = [];
			var n:int = data.readUnsignedShort();
			for (var i:int = 0; i < n; i++) {
				var e:SwfPlace = new SwfPlace();
				e.depth = data.readUnsignedShort();
				e.id = data.readUnsignedShort();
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
