// flash.display.SimpleButton written in AS3 (tools/as2c/lib). Rules from the Flash Player
// documentation:
// * the four states are DisplayObjects drawn in the button's space; they are NOT children of
//   the button in the display list (it is no container), so their own matrix is applied after
//   the button's;
// * hitTestState is the hit area for the mouse: where it is filled, not the box around it; with none the button is inactive (the
//   Flash Player docs: "the SimpleButton is inactive - it does not respond to user input
//   events"). hitTestPoint is the geometric test of the state drawn now (as Flash's is:
//   Ruffle tests the current state child there);
// * enabled = false: no mouse hit, and the up state is shown;
// * the state drawn: up (away), over (pointer over it), down (pressed over it); a missing
//   state falls back down -> over -> up, over -> up;
// * pressed and dragged off it: the over state while the button is held, down again when the pointer comes back, up when it is
//   released outside. A pointer that was pressed somewhere else does nothing here, unless trackAsMenu;
// * a button symbol's sounds (DefineButtonSound) start when the pointer comes onto it, presses it, lets it go on it and leaves
//   it, and not when it is dragged off, back on or released outside (the SWF specification names just those four changes);
// * the pointer events (ROLL_OVER / ROLL_OUT / MOUSE_DOWN / MOUSE_UP / CLICK, sent to the
//   button by the platform: platform/flash/flash_port.c) move it between them.
package flash.display
{
	import flash.events.Event;
	import flash.events.MouseEvent;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.media.SoundTransform;

	public class SimpleButton extends InteractiveObject
	{
		override protected function tabByItself():Boolean { return true; }
		public var upState:DisplayObject;
		public var overState:DisplayObject;
		public var downState:DisplayObject;
		public var hitTestState:DisplayObject;
		public var useHandCursor:Boolean = true;
		public var trackAsMenu:Boolean = false;
		private var _soundTransform:SoundTransform;

		private var _enabled:Boolean = true;
		// the pointer as the button's events have shown it
		private var over:Boolean = false;
		private var pressed:Boolean = false;
		private var held:Boolean = false; // it was pressed here and dragged off, not released yet
		private var _sounds:Array; // a button symbol's: SwfCharacter.sounds, or null
		private var _startSound:Function; // SwfTimeline.startSound (a game without a timeline links none of it)

		public function SimpleButton(upState:DisplayObject = null, overState:DisplayObject = null,
		                             downState:DisplayObject = null, hitTestState:DisplayObject = null)
		{
			super();
			this.upState = upState;
			this.overState = overState;
			this.downState = downState;
			this.hitTestState = hitTestState;
			// a button symbol's own class: its four states are there when the class's constructor goes on after super()
			if (upState == null && Sprite.swfAttach != null)
				Sprite.swfAttach(this);
		}

		public function get soundTransform():SoundTransform
		{
			return SoundTransform.copyOf(_soundTransform);
		}

		public function set soundTransform(value:SoundTransform):void
		{
			_soundTransform = SoundTransform.kept(value);
		}

		// a button shows the pointer on it without any listener (EventDispatcher.nativeHears)
		override public function nativeHears(own:Array = null):String
		{
			return _enabled && mouseEnabled && hitTestState != null ? "button" : super.nativeHears(own);
		}

		public function get enabled():Boolean
		{
			return _enabled;
		}

		// Flash sets a disabled button back to its up state (Ruffle: set_enabled)
		public function set enabled(value:Boolean):void
		{
			_enabled = value;
			if (!value) {
				over = false;
				pressed = false;
				letGo();
			}
		}

		// the sounds of the button symbol it is made from (SwfTimeline)
		public function setSwfSounds(sounds:Array, start:Function):void
		{
			_sounds = sounds;
			_startSound = start;
		}

		// the state drawn now
		private function currentState():DisplayObject
		{
			if (!_enabled)
				return upState;
			if (pressed)
				return downState != null ? downState : (overState != null ? overState : upState);
			if (over)
				return overState != null ? overState : upState;
			return upState;
		}

		// the state drawn now, in this button's space
		private function stateThrough(s:DisplayObject, m:Array):Array
		{
			return s == null ? null : s.boundsThrough(concatMatrix(s.localMatrix(), m));
		}

		// hitTestPoint is the geometric test of what is drawn now (DisplayObject.hitTestPoint);
		// test the current state's bounds so invisible (alpha=0) button shapes hit without allocating.
		override public function hitTestLocal(lx:Number, ly:Number):Boolean
		{
			var s:DisplayObject = currentState();
			return s != null && s.hitTestBoundsFromParent(lx, ly);
		}

		override public function hitTestPoint(x:Number, y:Number, shapeFlag:Boolean = false):Boolean
		{
			if (shapeFlag)
				return super.hitTestPoint(x, y, true);
			var b:Array = stateThrough(currentState(), concatenatedMatrix());
			return b != null && x >= b[0] && x < b[2] && y >= b[1] && y < b[3];
		}

		// what the mouse goes to (mouseTargetAt): the hit area, hitTestState, in this button's
		// space -- the states are not children of the button. No hitTestState: inactive
		override public function mouseHitTest(x:Number, y:Number):Boolean
		{
			if (!_enabled)
				return false;
			var h:DisplayObject = hitTestState;
			if (h == null || !h.visible)
				return false;
			if (!stageToLocalXY(x, y))
				return false;
			// (a hit area made of a static text is its box: StaticText.mouseHitTest)
			var was:Boolean = DisplayObject.textAsBox;
			DisplayObject.textAsBox = true;
			var hit:Boolean = h.hitTestFromParent(hitLocalX, hitLocalY);
			DisplayObject.textAsBox = was;
			return hit;
		}

		// the state's content and children count for the button's bounds, as a child's would
		override public function addBounds(a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			var s:DisplayObject = currentState();
			if (s != null)
				s.holder = this;
			if (s != null && s.visible)
				s.addBoundsAsChild(a, b, c, d, tx, ty);
		}

		// (holder: the state is no child, a change in it is one of the button's content all the same)
		override public function addPoints(to:Vector.<Number>, a:Number, b:Number, c:Number, d:Number, tx:Number, ty:Number):void
		{
			var s:DisplayObject = currentState();
			if (s == null)
				return;
			s.holder = this;
			if (s.visible)
				s.addPointsAsChild(to, a, b, c, d, tx, ty);
		}

		override public function renderContent(target:BitmapData, m:Matrix, ct:ColorTransform):void
		{
			var s:DisplayObject = currentState();
			var above:String = blendFromAbove;
			if (blendMode != "normal" && blendMode != "layer" && blendDone != this)
				blendFromAbove = blendMode;
			if (s != null && s.visible && s.alpha > 0) {
				var depth:int = DisplayObject._rDepth;
				var cm:Matrix = DisplayObject.renderScratchM(depth);
				var cct:ColorTransform = DisplayObject.renderScratchCT(depth);
				DisplayObject._rDepth = depth + 1;
				s.renderTree(target, s.matrixInTo(m, cm), s.childCTTo(ct, cct));
				DisplayObject._rDepth = depth;
			}
			blendFromAbove = above;
		}

		// The platform sends the pointer events at the object mouseTargetAt found (this
		// button): the state changes before the listeners run, as in Flash Player.
		override public function dispatchEvent(event:Event):Boolean
		{
			if (event is MouseEvent) {
				var was:int = pointerState();
				pointer((event as MouseEvent).type, (event as MouseEvent).buttonDown);
				if (_sounds != null)
					sound(was, pointerState());
			}
			return super.dispatchEvent(event);
		}

		// 0 the pointer is not on it, 1 on it, 2 pressed on it, 3 pressed on it and dragged off
		private function pointerState():int
		{
			return held ? 3 : pressed ? 2 : over ? 1 : 0;
		}

		private function sound(was:int, now:int):void
		{
			var which:int = was == 1 && now == 0 ? 0 : was == 0 && now == 1 ? 1 : was == 1 && now == 2 ? 2 : was == 2 && now == 1 ? 3 : -1;
			var s:Array = which < 0 ? null : _sounds[which];
			if (s != null)
				_startSound(s[0], s[1], s[2], _soundTransform);
		}

		private function pointer(type:String, pressedNow:Boolean):void
		{
			if (type == MouseEvent.ROLL_OVER || type == MouseEvent.MOUSE_OVER) {
				if (held || trackAsMenu && pressedNow) {
					over = pressed = pressedNow; // rolling back onto it with the button still down
					letGo();
				} else if (!pressedNow) {
					over = true;
				}
			} else if (type == MouseEvent.ROLL_OUT || type == MouseEvent.MOUSE_OUT) {
				if (pressed && pressedNow && !trackAsMenu && nativeStage() != null) {
					if (!held)
						nativeStage().addEventListener(MouseEvent.MOUSE_UP, releasedOutside);
					held = true;
				}
				over = held;
				pressed = false;
			} else if (type == MouseEvent.MOUSE_DOWN) {
				pressed = true;
			} else if (type == MouseEvent.MOUSE_UP) {
				pressed = false;
			} else if (type == MouseEvent.CLICK || type == MouseEvent.DOUBLE_CLICK) {
				pressed = false;
				over = true; // a click only comes when the pointer went down and up on it
			}
		}

		private function letGo():void
		{
			if (held && nativeStage() != null)
				nativeStage().removeEventListener(MouseEvent.MOUSE_UP, releasedOutside);
			held = false;
		}

		private function releasedOutside(e:MouseEvent):void
		{
			(e.currentTarget as DisplayObject).removeEventListener(MouseEvent.MOUSE_UP, releasedOutside);
			if (held)
				over = false;
			held = false;
		}
	}
}
