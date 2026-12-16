// flash.display.Stage written in AS3 (tools/as2c/lib). The 3DS / PC main loop calls enterFrame()
// once per frame: Event.ENTER_FRAME is a broadcast event (DisplayObject.broadcast), it goes to
// every display object that listens for it, on the stage or not; then EXIT_FRAME.
package flash.display
{
	import flash.events.Event;
	import flash.utils.TimerQueue;

	public class Stage extends DisplayObjectContainer
	{
		public var stageWidth:int;
		public var stageHeight:int;
		public var frameRate:Number = 30;
		public var color:uint = 0xFFFFFF;
		public var scaleMode:String = "showAll";
		public var align:String = "";
		public var quality:String = "high";
		public var displayState:String = "normal";
		public var focus:InteractiveObject;
		public var stageFocusRect:Boolean = true;
		public var fullScreenWidth:int = 400;
		public var fullScreenHeight:int = 240;
		public var fullScreenSourceRect:Object;
		public var mouseChildrenEnabled:Boolean = true;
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
			// one Stage3D slot, as Starling's Stage.stage3Ds[0] expects (the 3D context is made by
			// Stage3D.requestContext3D)
			stage3Ds.push(new Stage3D());
			// the SWF's size (its LoaderInfo, shared by the program's objects): it was 0 x 0, and a game that
			// lays itself out by loaderInfo.width did so for nothing (code scan KS-69)
			loaderInfo.width = width;
			loaderInfo.height = height;
		}

		// EventDispatcher.holdsMethodsWeakly: the Stage keeps its method listeners' objects weakly (ADAPTATION)
		override public function holdsMethodsWeakly():Boolean
		{
			return true;
		}

		private var invalidated:Boolean = false;

		// Flash Player's frame: ENTER_FRAME, FRAME_CONSTRUCTED, (frame scripts), EXIT_FRAME, then RENDER
		// when invalidate() was called since the last frame (audit AUD-040: the last two were never sent)
		public function enterFrame():void
		{
			Sprite.followDrag(); // a sprite in startDrag goes where the pointer is now
			MovieClip.runFrameScripts(); // of the clips made since the last frame
			MovieClip.advanceAll();
			MovieClip.runFrameScripts();
			DisplayObject.broadcast(Event.ENTER_FRAME);
			DisplayObject.broadcast(Event.FRAME_CONSTRUCTED);
			TimerQueue.tick();
			DisplayObject.broadcast(Event.EXIT_FRAME);
			if (invalidated) {
				invalidated = false;
				DisplayObject.broadcast(Event.RENDER);
			}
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
