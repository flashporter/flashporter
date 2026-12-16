// flash.ui.Multitouch: the 3DS touch screen is one resistive point (no multi-touch, no gestures);
// touch input comes as MouseEvent (what Flash does when touch events are not supported). inputMode keeps
// Flash's default, "gesture", and nothing reads it: no TouchEvent or gesture event comes in any mode (audit YM6).
package flash.ui
{
	public final class Multitouch
	{
		public static var inputMode:String = "gesture";
		public static const maxTouchPoints:int = 0;
		public static const supportsGestureEvents:Boolean = false;
		public static const supportsTouchEvents:Boolean = false;
		public static const mapTouchToMouse:Boolean = true;
	}
}
