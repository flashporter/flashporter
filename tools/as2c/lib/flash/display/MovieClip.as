// flash.display.MovieClip: a MovieClip of a SWF symbol (port.json "timeline", SwfTimeline) plays its frames:
// it loops, and addFrameScript's functions run when the playhead enters their frame. A code-made MovieClip has
// one frame. A SWF loaded with Loader.loadBytes has
// its frame COUNT (from the SWF header) but nothing of its pictures or frame scripts: its playhead still
// moves one frame per stage frame while it plays, so a game that waits for a frame of it goes on.
// The Blocks Cometh starts a game only when its transition clip reaches frame 12 (titleScreen.update:
// mc.gotoAndPlay(0) ... mc.currentFrame == 12): with currentFrame always 1 the title screen never left
// (2026-11-21, a long run on the 3DS).
package flash.display
{
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.utils.TimerQueue;

	public dynamic class MovieClip extends Sprite
	{
		public var enabled:Boolean = true;
		public var nativeIsMovie:Boolean = false; // the AVM1 player's root: it hears these for the movie (as3/avm1.c)
		private static const MOVIE_HEARS:Array = ["mouseDown", "mouseUp", "mouseOver", "mouseOut"];
		private var _playing:Boolean = true;
		private var _frame:int = 1;
		private var _frames:int = 1;
		private var _onFrame:Boolean = false; // it was given a timeline
		private var _listed:Boolean = false;
		// the clips with more than one frame that play: Stage.enterFrame moves them (advanceAll)
		private static var _moving:Array = [];
		// those of them that are not on the stage, held weakly: the list kept a playing clip that the game had let go
		// alive for ever (a looping one) or until its last frame (audit OK11); Flash Player collects it. They play on
		// while something else holds them, after the clips on the stage. NativeWeak's cells; one whose clip is not off the
		// stage any more goes at the next advanceAll
		private static var _offStage:Array = [];
		private var _isOffStage:Boolean = false;
		private var _behind:int = 0; // the frames a clip off the stage has not moved while the collector did not know if it lives
		private static const CATCH_UP:int = 3; // of them at one frame
		private var _letGo:Boolean = false; // a timeline took it away (timelineLetsGo)
		private var _deadAt:int = 0; // the collection (NativeWeak.surelyAt()) that shows whether it is held; 0: nobody asks any more; -1: it left just now
		private static var _sureAt:int = 0; // NativeWeak.surelyAt() at the end of the last advanceAll
		private static const LET_GO_WAIT:int = 600; // frames, when no collection comes
		private static const LET_GO_ASK:int = 20; // after so many it asks for one (a quiet scene makes nothing: none came for minutes)
		private static const ASK_AGAIN:int = 300; // frames between two such questions: a collection costs time too
		private static var _askIn:int = 0;
		// a clip of a SWF symbol: what shows a frame's content, the labels, the frame scripts by frame
		private var _swfShow:Function;
		private var _swfDraw:Function;
		private var _swfQuiet:Boolean = false;
		private var _swfLook:Number = 0; // a number for what the frame shows, 0: its children must be asked
		private var _swfCount:int = 0; // the children that number stands for
		private var _labelNames:Array;
		private var _labelFrames:Array;
		private var _labelAt:int = 0; // the frame _labelNow is for, 0: none (games ask in every frame)
		private var _labelNow:String;
		private var _scripts:Object;
		private static var _due:Array = []; // frame scripts to run: their functions
		private static var _dueOf:Array = []; // the clip of each script in _due
		private static var _running:MovieClip; // the clip whose frame script runs
		private var _sentTo:int = 0; // the frame it is sent to by that script (0: none), and the state there
		private var _sentPlays:Boolean = false;
		private static var _enteredLabels:Array = []; // the FrameLabels with a "frameLabel" listener whose frames were entered
		private static var _round:int = 1; // of runFrameScripts
		private var _dueRound:int = 0; // == _round: a script of this clip has not run yet, it stays on its frame

		public function MovieClip()
		{
			super();
		}

		// the frame in the current scene
		// (0 for a clip that code makes with new MovieClip(), which has no timeline, also on the stage and after a goto: Flash Player 32)
		public function get currentFrame():int
		{
			if (_frame == 1 && _frames == 1 && !_onFrame && _swfShow == null && Object(this).constructor == MovieClip)
				return 0;
			return _sceneFrom == null || _sceneFrom.length < 2 ? _frame : _frame - _sceneFrom[sceneAt()] + 1;
		}
		public function get totalFrames():int { return _frames; }
		public function get framesLoaded():int { return _frames; }
		public function get isPlaying():Boolean { return _playing; }

		// Loader.loadBytes: the frame count of the SWF
		public function setTimeline(frames:int):void
		{
			_frames = frames > 1 ? frames : 1;
			_onFrame = true;
			_frame = 1;
			_scenes = null;
			_sceneFrom = [1];
			_labelAt = 0;
			moving();
		}

		// SwfClip: the clip is a symbol's, with frames of content (frame 1 is shown now)
		// sceneNames, sceneFrom: of a timeline with several scenes, their names and first frames
		public function setSwfTimeline(frames:int, labelNames:Array, labelFrames:Array, show:Function, sceneNames:Array = null,
			sceneFrom:Array = null):void
		{
			_frames = frames > 1 ? frames : 1;
			_onFrame = true;
			_frame = 1;
			_swfShow = show;
			_labelNames = labelNames;
			_labelFrames = labelFrames;
			_labelAt = 0;
			_scenes = null;
			_sceneNames = sceneNames;
			_sceneFrom = sceneFrom != null && sceneFrom.length > 1 ? sceneFrom : ONE_SCENE;
			show(1);
			moving();
		}

		private static const ONE_SCENE:Array = [1];
		private var _sceneNames:Array;

		// The Scenes, made when somebody asks for one (Shopping Cart Hero 3's PlayLoop reads currentScene.labels): five blocks
		// for each of the 2000 clips that Battle Panic keeps, and nobody asked. null: a clip the code made
		private function scenesNow():Array
		{
			if (_scenes != null || _sceneFrom == null)
				return _scenes;
			_scenes = [];
			for (var s:int = 0; s < _sceneFrom.length; s++) {
				var from:int = _sceneFrom[s];
				var end:int = s + 1 < _sceneFrom.length ? _sceneFrom[s + 1] : _frames + 1;
				var labels:Array = [];
				for (var li:int = 0; _labelNames != null && li < _labelNames.length; li++) {
					if (_labelFrames[li] >= from && _labelFrames[li] < end)
						labels.push(new FrameLabel(_labelNames[li], _labelFrames[li] - from + 1));
				}
				_scenes.push(new Scene(_sceneFrom.length > 1 ? _sceneNames[s] : "Scene 1", labels, end - from));
			}
			return _scenes;
		}

		// a clip of the timeline with no instance names: nothing in it is reached by the code, so its frame says what it
		// shows (SwfClip.draw)
		public function setSwfQuiet(quiet:Boolean):void
		{
			_swfQuiet = quiet;
		}

		override public function sigOf(h:Number):Number
		{
			// (not the frame's number: what a frame shows is the children. A clip that plays on and shows the same, GROW CUBE's
			// dragon, was another picture every frame)
			if (!_swfQuiet)
				return super.sigOf(h);
			if (pixelContent()) {
				sigBad = true;
				return h;
			}
			// pictures put there by the timeline and nothing else: the number stands for all of them (GROW CUBE: the walk over
			// 800 bricks and what is in them was 15% of a frame)
			if (_swfLook != 0 && numChildren == _swfCount)
				return sigBase(h * 0.97 + _swfLook);
			h = sigBase(h * 0.97 + numChildren * 1.9);
			return sigBad ? h : sigChildren(h);
		}

		// SwfClip.show: what the clip shows from now on
		public function setSwfLook(look:Number, count:int):void
		{
			_swfLook = look;
			_swfCount = count;
		}

		// SwfClip.draw: a clip that stays still is drawn as one picture (true: it drew itself)
		private var _swfDrop:Function;
		override protected function dropPictures():void
		{
			super.dropPictures();
			if (_swfDrop != null)
				_swfDrop();
		}

		public function setSwfDraw(draw:Function, drop:Function):void
		{
			_swfDrop = drop;
			_swfDraw = draw;
		}

		override public function renderTree(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			if (_swfDraw != null && !asMask && _swfDraw(target, m, ct))
				return;
			super.renderTree(target, m, ct);
		}

		// a symbol's clip has come to another frame
		private function entered(from:int):void
		{
			if (_swfShow == null || _frame == from)
				return;
			_swfShow(_frame);
			if (FrameLabel.listened) {
				for each (var label:FrameLabel in currentLabels) {
					if (label.frame == currentFrame && label.hasEventListener(Event.FRAME_LABEL))
						_enteredLabels.push(label);
				}
			}
			if (_scripts != null && _scripts[_frame] != null) {
				_due.push(_scripts[_frame]);
				_dueOf.push(this);
				_dueRound = _round;
			}
		}

		public static function runFrameScripts():void
		{
			// a frame's label is told before the frame's script runs
			while (_enteredLabels.length > 0)
				(_enteredLabels.shift() as FrameLabel).dispatchEvent(new Event(Event.FRAME_LABEL));
			// Flash Player: an error a frame script does not catch ends that script only, as a listener's (EventDispatcher).
			// GROW CUBE's sound menu opened with the sound off: its frame 1 goes to frame 7 and then asks for a button of
			// frame 1 (#1009). The game ended there (a person's play, 2026-12-17)
			while (_due.length > 0) {
				var clip:MovieClip = _dueOf.shift();
				_running = clip;
				clip._sentTo = 0;
				try {
					(_due.shift() as Function)();
				} catch (err:*) {
					NativeError.uncaught(err);
				}
				_running = null;
				if (clip._sentTo > 0)
					clip.goTo(clip._sentTo, clip._sentPlays);
			}
			_round++;
		}

		private function moving():void
		{
			var want:Boolean = _playing && _frames > 1;
			if (want && !_listed) {
				_moving.push(this);
				_listed = true;
			} else if (!want && _listed) {
				if (_isOffStage)
					_isOffStage = false;
				else
					_moving.splice(_moving.indexOf(this), 1);
				_listed = false;
			}
		}

		// the scene of the playhead's frame
		private function sceneAt():int
		{
			var s:int = _sceneFrom.length - 1;
			while (s > 0 && _sceneFrom[s] > _frame)
				s--;
			return s;
		}

		// the timeline's frame of a frame number or label. A number counts from the named scene's first frame, or the current
		// one's; a label is looked for in that scene, then (no scene was named) in the others
		private function frameOf(frame:Object, scene:String):int
		{
			var s:int = -1;
			if (scene != null) {
				for (var i:int = 0; scenesNow() != null && i < _scenes.length && s < 0; i++)
					if ((_scenes[i] as Scene).name == scene)
						s = i;
				if (s < 0)
					throw new ArgumentError("Error #2108: Scene " + scene + " was not found.", 2108);
			} else if (_sceneFrom != null && _sceneFrom.length > 1) {
				s = sceneAt();
			}
			var from:int = s < 0 ? 1 : _sceneFrom[s];
			var f:int = 1;
			if (!(frame is String))
				f = from - 1 + int(frame);
			else if (s >= 0 && labelIn(s, frame as String) > 0)
				f = from - 1 + labelIn(s, frame as String);
			else if (scene == null && _labelNames != null && _labelNames.indexOf(frame) >= 0)
				f = _labelFrames[_labelNames.indexOf(frame)];
			else if (String(int(frame)) == frame)
				f = from - 1 + int(frame);
			else
				f = from;
			return f < 1 ? 1 : (f > _frames ? _frames : f);
		}

		private function labelIn(s:int, name:String):int
		{
			for each (var label:FrameLabel in (scenesNow()[s] as Scene).labels)
				if (label.name == name)
					return label.frame;
			return 0;
		}

		// to the first frame of the next or the previous scene, playing or stopped as it was; at the last or first: nothing
		public function nextScene():void { toScene(1); }
		public function prevScene():void { toScene(-1); }
		private function toScene(by:int):void
		{
			if (_sceneFrom == null)
				return;
			var to:int = sceneAt() + by;
			if (to < 0 || to >= _sceneFrom.length)
				return;
			goTo(_sceneFrom[to], _playing);
		}

		public function play():void { _playing = true; moving(); }
		public function stop():void
		{
			_playing = false;
			moving();
			if (_swfStream != null)
				_swfStream.halt();
		}

		// the streamed sound of its timeline: it ends when the clip stops
		private var _swfStream:SwfStream;
		public function setSwfStream(stream:SwfStream):void { _swfStream = stream; }
		public function nextFrame():void { goTo(_frame < _frames ? _frame + 1 : _frame, false); }
		public function prevFrame():void { goTo(_frame > 1 ? _frame - 1 : _frame, false); }
		public function gotoAndStop(frame:Object, scene:String = null):void { goTo(frameOf(frame, scene), false); }
		public function gotoAndPlay(frame:Object, scene:String = null):void { goTo(frameOf(frame, scene), true); }

		// Flash Player: a clip that its own frame script sends to a frame goes there after the script, with the state of the
		// last goto, whatever stop() or play() the script calls after it; until then the script sees the frame it is on
		// (T_FrameScriptGoto: played in Adobe's Flash Player 32)
		private function goTo(frame:int, plays:Boolean):void
		{
			if (_running == this) {
				_sentTo = frame;
				_sentPlays = plays;
				return;
			}
			var was:int = _frame;
			_frame = frame;
			_playing = plays;
			moving();
			entered(was);
		}

		// once per stage frame, before ENTER_FRAME (Flash moves the playheads first). At the last frame the
		// clip stops: its frame scripts (a transition's stop() at the end) do not run here, and looping
		// played the frame a game waits for again: The Blocks Cometh's game screen started over every
		// 30 frames (titleScreen/BlocksGameScreen switch state at frame 12 of the transition).
		// a symbol's clip loops, as in Flash Player; a clip made at this frame moves from the next one on
		public static function advanceAll():void
		{
			var mc:MovieClip;
			var i:int;
			if (_askIn > 0)
				_askIn--;
			// a clip that left the stage goes to the weak list, one that came back to the ordered one
			var kept:int = 0;
			for (i = 0; i < _offStage.length; i++) {
				mc = NativeWeak.peek(_offStage[i]) as MovieClip;
				if (mc == null || !mc._isOffStage)
					continue;
				if (mc.nativeStage() != null) {
					mc._isOffStage = mc._letGo = false;
					_moving.push(mc);
				} else
					_offStage[kept++] = _offStage[i];
			}
			_offStage.length = kept;
			var there:int = _moving.length;
			for (i = 0; i < _moving.length && i < there; i++) {
				mc = _moving[i] as MovieClip;
				if (mc.nativeStage() == null) {
					mc.leaves();
					_moving.splice(i, 1);
					i--;
					there--;
					continue;
				}
				if (!mc.advance()) {
					_moving.splice(i, 1);
					i--;
					there--;
				}
			}
			// ADAPTATION: while an incremental collection marks, a clip it has not reached waits: to play it would keep it, and
			// all its children, alive (its children point to it), also when nothing else holds it. It catches up once it is
			// known to live (T_ClipOffStageDead)
			there = _moving.length;
			kept = _offStage.length;
			for (i = 0; i < kept; i++) {
				mc = NativeWeak.peek(_offStage[i]) as MovieClip;
				if (mc == null || !mc._isOffStage)
					continue;
				if (mc._dueRound != _round)
					mc._behind++;
				if (NativeWeak.reached(mc))
					mc.catchUp();
			}
			// what they made is off the stage too: not in the list that holds its clips
			for (i = _moving.length - 1; i >= there; i--) {
				mc = _moving[i] as MovieClip;
				if (mc.nativeStage() == null) {
					mc.leaves();
					_moving.splice(i, 1);
				}
			}
			_sureAt = NativeWeak.surelyAt();
		}

		// SwfClip: its timeline takes the object away (a call by the code, removeChild, is not this)
		public static function timelineLetsGo(o:DisplayObject):void
		{
			var mc:MovieClip = o as MovieClip;
			if (mc != null)
				mc._letGo = true;
		}

		// ADAPTATION: a scene that a timeline took away and whose own handler writes something of the scene to a name nobody declared is
		// held by that name alone, for ever or until chance ends it, and draws unseen. The name does not count in one collection
		// (as3/as3rt.c NativeWeak_globalAside). Only a name that has another object of such a scene than when it was looked at before: one
		// written once is the program's way to keep a clip (T_ClipLetGo)
		private static const LOOK_EVERY:int = 60; // frames
		private static var _lookIn:int = LOOK_EVERY;
		private static var _lookGap:int = LOOK_EVERY; // twice as long after each collection that was in vain
		private static var _looked:Object = {}; // name -> NativeWeak's cell of what it was
		private static var _restless:Object = {}; // the names that were seen to change so
		public static function lookAtGlobals():void
		{
			if (--_lookIn > 0)
				return;
			_lookIn = LOOK_EVERY;
			var all:Object = NativeWeak.globals();
			if (all == null)
				return;
			var some:Boolean = false, aside:Boolean = false;
			for (var name:String in all) {
				var by:DisplayObject = all[name] as DisplayObject;
				if (by == null || by.nativeStage() != null) {
					delete _looked[name];
					continue;
				}
				var was:Object = _looked[name] !== undefined ? NativeWeak.peek(_looked[name]) : all[name];
				_looked[name] = NativeWeak.cell(by);
				while (by != null && !(by is MovieClip && (by as MovieClip)._letGo))
					by = by._parent;
				if (by == null)
					continue;
				some = true;
				if (was != all[name])
					_restless[name] = true;
				if (_restless[name]) {
					NativeWeak.globalAside(name);
					aside = true;
				}
			}
			if (!some)
				_lookGap = LOOK_EVERY;
			else if (aside) {
				_lookIn = _lookGap;
				_lookGap = Math.min(_lookGap * 2, 60 * LOOK_EVERY);
			}
		}

		private function leaves():void
		{
			_isOffStage = true;
			_behind = 0;
			_deadAt = -1;
			_offStage.push(NativeWeak.cell(this));
		}

		// ADAPTATION: a clip that a timeline took away (itself, or with the clip it is in) does not begin again before a collection has
		// shown that something holds it: in Flash too it is the collector's matter whether a dead scene does. As long as its stay, it
		// began again at once and made its children anew, and one with a Timer lived for ever (T_ClipLetGo). One with frame scripts
		// does not begin again before it is on the stage: its code would start the scene once more, seen by nobody
		private function waitsForCollector():Boolean
		{
			if (_deadAt == 0 || _swfShow == null || _frame < _frames)
				return false;
			var by:DisplayObject = this;
			while (by != null && !(by is MovieClip && (by as MovieClip)._letGo))
				by = by._parent;
			if (by != null && _scripts != null) {
				_behind = 0;
				return true;
			}
			// a collection while advanceAll took it off its list says nothing: advanceAll's own variables held it (the last clip of
			// each group on the PC, two or three in the web build). One after that call counts
			if (by != null && _deadAt < 0) {
				if (_behind <= 1)
					return true;
				_deadAt = _sureAt;
			}
			if (by == null || _behind >= LET_GO_WAIT || NativeWeak.collections() >= _deadAt) {
				_deadAt = 0;
				return false;
			}
			if (_behind >= LET_GO_ASK && _askIn <= 0) {
				_askIn = ASK_AGAIN;
				NativeWeak.ask();
			}
			return true;
		}

		private function catchUp():void
		{
			for (var n:int = 0; n < CATCH_UP && _behind > 0 && _isOffStage && _dueRound != _round && !waitsForCollector(); n++) {
				_behind--;
				advance();
			}
		}

		// one frame on; false when the clip stopped at its last frame (then it is no longer listed)
		private function advance():Boolean
		{
			if (_swfShow != null) {
				// a clip made or sent to a frame since the last frame scripts: Flash runs the script of the frame it is on
				// before it moves on (it ran one frame late, when the frame's objects were gone)
				if (_dueRound == _round)
					return true;
				var was:int = _frame;
				_frame = was < _frames ? was + 1 : 1;
				entered(was);
				return true;
			}
			if (_frame < _frames)
				_frame++;
			if (_frame >= _frames) {
				_playing = false;
				_listed = false;
				_isOffStage = false;
				return false;
			}
			return true;
		}

		// a frame script (the timeline code of a compiled SWF). A clip of a SWF symbol keeps one per frame and runs it when
		// the playhead enters that frame; one for the frame it is on runs with the next frame scripts (runFrameScripts).
		// A code-made clip has one frame: only a frame 0 script counts, and it runs once after the current frame,
		// whether the clip plays or not; each call adds it again (audit YM4)
		public function addFrameScript(...args):void
		{
			for (var i:int = 0; i + 1 < args.length; i += 2) {
				if (_swfShow != null) {
					if (_scripts == null)
						_scripts = {};
					_scripts[int(args[i]) + 1] = args[i + 1];
					if (int(args[i]) + 1 == _frame && args[i + 1] is Function) {
						_due.push(args[i + 1]);
						_dueOf.push(this);
						_dueRound = _round;
					}
				} else if (int(args[i]) == 0 && args[i + 1] is Function) {
					_due.push(args[i + 1]);
					_dueOf.push(this);
				}
			}
		}

		// the label of the playhead's frame, or of the last labelled frame of the scene before it
		public function get currentLabel():String
		{
			if (_labelAt == _frame && _frame > 0)
				return _labelNow;
			var out:String = null;
			var best:int = _sceneFrom != null ? _sceneFrom[sceneAt()] : 0;
			for (var i:int = 0; _labelNames != null && i < _labelNames.length; i++) {
				if (_labelFrames[i] <= _frame && _labelFrames[i] >= best) {
					best = _labelFrames[i];
					out = _labelNames[i];
				}
			}
			_labelAt = _frame;
			_labelNow = out;
			return out;
		}

		// the FrameLabels of the scene; none: an empty Array, never null
		public function get currentLabels():Array
		{
			return scenesNow() != null ? currentScene.labels.concat() : [];
		}

		public function get currentFrameLabel():String
		{
			if (_labelNames == null || _labelFrames.indexOf(_frame) < 0)
				return null;
			return _labelNames[_labelFrames.indexOf(_frame)];
		}

		private var _scenes:Array;
		private var _sceneFrom:Array; // the first frame of each

		// a clip the code made has one scene without a name
		public function get currentScene():Scene
		{
			return scenesNow() != null ? _scenes[sceneAt()] : new Scene("", [], _frames);
		}

		public function get scenes():Array { return scenesNow() != null ? _scenes.concat() : [currentScene]; }
		public var trackAsMenu:Boolean = false;

		override public function nativeHears(own:Array = null):String
		{
			return super.nativeHears(nativeIsMovie ? MOVIE_HEARS : own);
		}
	}
}
