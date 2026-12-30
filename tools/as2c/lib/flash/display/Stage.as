// flash.display.Stage written in AS3 (tools/as2c/lib). The 3DS / PC main loop calls enterFrame()
// once per frame: Event.ENTER_FRAME is a broadcast event (DisplayObject.broadcast), it goes to
// every display object that listens for it, on the stage or not; then EXIT_FRAME.
package flash.display
{
	import flash.events.Event;
	import flash.events.FocusEvent;
	import flash.events.StageVideoAvailabilityEvent;
	import flash.media.StageVideo;
	import flash.media.StageVideoAvailability;
	import flash.utils.TimerQueue;

	public class Stage extends DisplayObjectContainer
	{
		// none: StageVideo. A listener that asks is told so with the next frame
		public function get stageVideos():Vector.<StageVideo> { return new Vector.<StageVideo>(); }

		override public function addEventListener(type:String, listener:Function, useCapture:Boolean = false, priority:int = 0,
			useWeakReference:Boolean = false):void
		{
			super.addEventListener(type, listener, useCapture, priority, useWeakReference);
			if (type == StageVideoAvailabilityEvent.STAGE_VIDEO_AVAILABILITY) {
				var self:Stage = this;
				TimerQueue.add(function():void {
					self.dispatchEvent(new StageVideoAvailabilityEvent(type, false, false, StageVideoAvailability.UNAVAILABLE));
				}, 0, [], false);
			}
		}

		public var stageWidth:int;
		public var stageHeight:int;
		public var frameRate:Number = 30;
		public var color:uint = 0xFFFFFF;
		public var scaleMode:String = "showAll";
		public var align:String = "";
		public var quality:String = "high";
		public var displayState:String = "normal";
		public var stageFocusRect:Boolean = true;
		public var fullScreenWidth:int = 400;
		public var fullScreenHeight:int = 240;
		public var fullScreenSourceRect:Object;
		public var mouseChildrenEnabled:Boolean = true;
		public var mouseLock:Boolean = false;
		public var showDefaultContextMenu:Boolean = true;
		public var allowsFullScreen:Boolean = false;
		public var allowsFullScreenInteractive:Boolean = false;
		public var contentsScaleFactor:Number = 1;
		public var orientation:String = "default";
		public var deviceOrientation:String = "default";
		public var autoOrients:Boolean = false;
		public var softKeyboardRect:Object;
		public var wmodeGPU:Boolean = false;
		public var colorCorrection:String = "default";
		public var colorCorrectionSupport:String = "unsupported";
		public var stage3Ds:Vector.<Stage3D> = new Vector.<Stage3D>();

		public function Stage(width:int = 400, height:int = 240)
		{
			super();
			stageWidth = width;
			stageHeight = height;
			// Flash Player offers four Stage3D slots (stage.stage3Ds[0..3]); a context is made
			// by Stage3D.requestContext3D. Slot 0 is the primary hardware-accelerated context.
			for (var s:int = 0; s < 4; s++) {
				stage3Ds.push(new Stage3D(s));
			}
			// the SWF's size (its LoaderInfo, shared by the program's objects): it was 0 x 0, and a game that
			// lays itself out by loaderInfo.width did so for nothing (code scan KS-69)
			loaderInfo.width = width;
			loaderInfo.height = height;
		}

		private var _focus:InteractiveObject;

		public function get focus():InteractiveObject
		{
			return _focus;
		}

		// the object that had the focus is told so, then the one that has it now: through their parents, each with the other as
		// relatedObject; focus is the new one already (as OpenFL's Stage does it: MIT, docs/OPENFL_LICENSE.txt)
		public function set focus(value:InteractiveObject):void
		{
			var was:InteractiveObject = _focus;
			if (value == was)
				return;
			_focus = value;
			if (was != null)
				was.dispatchEvent(new FocusEvent(FocusEvent.FOCUS_OUT, true, false, value));
			if (value != null)
				value.dispatchEvent(new FocusEvent(FocusEvent.FOCUS_IN, true, false, was));
		}

		private var window:NativeWindow;

		// Adobe AIR: the program's window (NativeWindow)
		public function get nativeWindow():NativeWindow
		{
			if (window == null)
				window = new NativeWindow(this);
			return window;
		}

		// EventDispatcher.holdsMethodsWeakly: the Stage keeps its method listeners' objects weakly (ADAPTATION)
		override public function holdsMethodsWeakly():Boolean
		{
			return true;
		}

		private var invalidated:Boolean = false;

		// Flash Player's frame: ENTER_FRAME, FRAME_CONSTRUCTED, (frame scripts), EXIT_FRAME, then RENDER
		// when invalidate() was called since the last frame (audit AUD-040: the last two were never sent)
		private var loadTold:Boolean = false; // the SWF's own load events went out (after its first frame)

		// could the player do something now that the program would notice: a listener or a button on the stage, or the program
		// has asked for the pointer since the last question. null: it goes on in the same way whatever the player does, so
		// it may be made ahead of the screen (platform/3ds/framelead.h)
		public function nativeHearsInput():String
		{
			var read:Boolean = DisplayObject.pointerRead;
			DisplayObject.pointerRead = false;
			return read ? "pointer" : nativeHears();
		}

		public function enterFrame():void
		{
			if (Stage3D.waiting) {
				Stage3D.makeAsked();
			}
			MovieClip.advanceAll();
			NativeWeak.lookedAt();
			Sprite.followDrag();
			DisplayObject.broadcast(Event.ENTER_FRAME);
			DisplayObject.broadcast(Event.FRAME_CONSTRUCTED);
			MovieClip.runFrameScripts(); // of the clips made since the last frame
			TimerQueue.tick();
			DisplayObject.broadcast(Event.EXIT_FRAME);
			if (invalidated) {
				invalidated = false;
				DisplayObject.broadcast(Event.RENDER);
			}
			if (!loadTold) {
				loadTold = true;
				loaderInfo.tellLoaded();
			}
			MovieClip.lookAtGlobals();
		}

		// the console's HOME menu / sleep (platform/flash/main_3ds.c Flash_active): Event.DEACTIVATE and
		// Event.ACTIVATE to every listener, as Flash Player does when its window loses and gets the focus
		// (audit OT-09, 2026-11-25: the games' focus listeners never ran)
		public function setActive(on:Boolean):void
		{
			DisplayObject.broadcast(on ? Event.ACTIVATE : Event.DEACTIVATE);
		}

		public function invalidate():void
		{
			invalidated = true;
		}
	}
}
