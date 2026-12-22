// flash.ui.Multitouch (2026-12-23): inputMode took any text, mapTouchToMouse could not be set, supportedGestures was missing.
package {
	import flash.ui.Multitouch;
	import flash.ui.MultitouchInputMode;

	public class T_MultitouchModes {
		public static function run():void {
			trace(Multitouch.inputMode, Multitouch.mapTouchToMouse, Multitouch.supportedGestures);
			Multitouch.inputMode = MultitouchInputMode.TOUCH_POINT;
			trace(Multitouch.inputMode);
			try {
				Multitouch.inputMode = "touch";
			} catch (e:ArgumentError) {
				trace(e.errorID, Multitouch.inputMode);
			}
			Multitouch.mapTouchToMouse = false;
			trace(Multitouch.mapTouchToMouse);
			Multitouch.mapTouchToMouse = true;
			Multitouch.inputMode = MultitouchInputMode.GESTURE;
		}
	}
}
