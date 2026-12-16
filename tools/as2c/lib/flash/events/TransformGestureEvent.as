// flash.events.TransformGestureEvent (multitouch gestures): the console's touch screen sends mouse
// events, never gestures, whatever Multitouch.inputMode says.
package flash.events
{
	public class TransformGestureEvent extends Event
	{
		public static const GESTURE_PAN:String = "gesturePan";
		public static const GESTURE_ROTATE:String = "gestureRotate";
		public static const GESTURE_SWIPE:String = "gestureSwipe";
		public static const GESTURE_ZOOM:String = "gestureZoom";
		public static const GESTURE_DIRECTIONAL_TAP:String = "gestureDirectionalTap";

		public var phase:String;
		public var localX:Number;
		public var localY:Number;
		public var scaleX:Number;
		public var scaleY:Number;
		public var rotation:Number;
		public var offsetX:Number;
		public var offsetY:Number;
		public var velocity:Number = 0;

		public function TransformGestureEvent(type:String, bubbles:Boolean = true, cancelable:Boolean = false, phase:String = null,
			localX:Number = 0, localY:Number = 0, scaleX:Number = 1.0, scaleY:Number = 1.0, rotation:Number = 0, offsetX:Number = 0, offsetY:Number = 0)
		{
			super(type, bubbles, cancelable);
			this.phase = phase;
			this.localX = localX;
			this.localY = localY;
			this.scaleX = scaleX;
			this.scaleY = scaleY;
			this.rotation = rotation;
			this.offsetX = offsetX;
			this.offsetY = offsetY;
		}

		override public function clone():Event
		{
			// the fields the constructor does not take, or they are lost when an event is dispatched again (audit DR4)
			var e:TransformGestureEvent = new TransformGestureEvent(type, bubbles, cancelable, phase, localX, localY, scaleX, scaleY, rotation, offsetX, offsetY);
			e.velocity = velocity;
			return e;
		}
	}
}
