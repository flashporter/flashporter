// flash.display.NativeWindow (Adobe AIR): stage.nativeWindow, the window the program runs in. ADAPTATION: a console has
// no windows. There is this one, as large as the stage, active and visible; what a program sets (a place, a size, a
// title) is kept and read back, and nothing on the screen changes, so no RESIZE or MOVE is sent. close() closes nothing.
package flash.display
{
	import flash.events.EventDispatcher;
	import flash.geom.Point;
	import flash.geom.Rectangle;

	public class NativeWindow extends EventDispatcher
	{
		private var _stage:Stage;
		private var _bounds:Rectangle;

		public var title:String = "";
		public var visible:Boolean = true;
		public var alwaysInFront:Boolean = false;
		public var minSize:Point = new Point(0, 0);
		public var maxSize:Point = new Point(4096, 4096);
		public var menu:Object = null;

		public function NativeWindow(owner:Stage = null)
		{
			super();
			_stage = owner;
			_bounds = new Rectangle(0, 0, owner != null ? owner.stageWidth : 0, owner != null ? owner.stageHeight : 0);
		}

		public static function get isSupported():Boolean { return false; } // another window cannot be opened
		public static function get supportsMenu():Boolean { return false; }
		public static function get supportsNotification():Boolean { return false; }
		public static function get supportsTransparency():Boolean { return false; }

		public function get stage():Stage { return _stage; }
		public function get active():Boolean { return true; }
		public function get closed():Boolean { return false; }
		public function get displayState():String { return "normal"; }
		public function get maximizable():Boolean { return false; }
		public function get minimizable():Boolean { return false; }
		public function get resizable():Boolean { return false; }
		public function get transparent():Boolean { return false; }
		public function get systemChrome():String { return "standard"; }
		public function get type():String { return "normal"; }

		public function get bounds():Rectangle { return _bounds.clone(); }
		public function set bounds(value:Rectangle):void { _bounds = value.clone(); }
		public function get x():Number { return _bounds.x; }
		public function set x(value:Number):void { _bounds.x = value; }
		public function get y():Number { return _bounds.y; }
		public function set y(value:Number):void { _bounds.y = value; }
		public function get width():Number { return _bounds.width; }
		public function set width(value:Number):void { _bounds.width = value; }
		public function get height():Number { return _bounds.height; }
		public function set height(value:Number):void { _bounds.height = value; }

		public function activate():void {}
		public function close():void {}
		public function maximize():void {}
		public function minimize():void {}
		public function restore():void {}
		public function orderToFront():Boolean { return true; }
		public function orderToBack():Boolean { return true; }
		public function startMove():Boolean { return false; }
		public function startResize(edgeOrCorner:String = "BR"):Boolean { return false; }
		public function notifyUser(type:String):void {}
	}
}
