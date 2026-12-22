// flash.ui.Multitouch: the 3DS touch screen is one resistive point (no multi-touch, no gestures). A program that sets
// inputMode to "touchPoint" gets TouchEvents of that one point, and the MouseEvents too, as on a Flash device with a touch
// screen (Starling with multitouchEnabled listens to nothing else: Samorost 1). In the other modes only MouseEvents come.
// ADAPTATION: supportsTouchEvents stays false, so a program that asks first keeps to the mouse.
package flash.ui
{
	import flash.display.InteractiveObject;
	import flash.events.TouchEvent;
	import flash.geom.Point;

	public final class Multitouch
	{
		private static var _inputMode:String = MultitouchInputMode.GESTURE;
		public static const maxTouchPoints:int = 0;
		public static const supportsGestureEvents:Boolean = false;
		public static const supportsTouchEvents:Boolean = false;
		// ADAPTATION: kept only. The MouseEvents of a touch come also with false, where Flash sends the TouchEvents alone
		public static var mapTouchToMouse:Boolean = true;

		public static function get inputMode():String { return _inputMode; }
		public static function set inputMode(value:String):void
		{
			if (value != MultitouchInputMode.NONE && value != MultitouchInputMode.GESTURE && value != MultitouchInputMode.TOUCH_POINT)
				throw new ArgumentError("Error #2008: Parameter inputMode must be one of the accepted values.", 2008);
			_inputMode = value;
		}

		// the gestures of the machine: none, and null then
		public static function get supportedGestures():Vector.<String> { return null; }

		// the platform's stylus (platform/flash/flash_port.c), before the MouseEvent of the same step
		public static function sendTouch(target:InteractiveObject, type:String, x:Number, y:Number):void
		{
			if (_inputMode != MultitouchInputMode.TOUCH_POINT)
			{
				return;
			}
			var local:Point = target.globalToLocal(new Point(x, y));
			var e:TouchEvent = new TouchEvent(type, true, false, 0, true, local.x, local.y, 1, 1, 1);
			e.stageX = x;
			e.stageY = y;
			target.dispatchEvent(e);
		}
	}
}
