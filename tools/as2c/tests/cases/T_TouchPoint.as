package
{
	import flash.display.Sprite;
	import flash.events.TouchEvent;
	import flash.ui.Multitouch;
	import flash.ui.MultitouchInputMode;

	// 2026-12-22, Samorost 1: Starling with multitouchEnabled hears only TouchEvents; none came, and no touch reached the
	// game. They come in the mode "touchPoint", at the object and up to its parents, and in no other mode.
	public class T_TouchPoint
	{
		private static function heard(e:TouchEvent):void
		{
			trace(e.type, e.currentTarget.name, e.target.name, e.stageX, e.stageY, e.localX, e.localY, e.touchPointID, e.isPrimaryTouchPoint);
		}

		public static function run():void
		{
			var box:Sprite = new Sprite();
			var inner:Sprite = new Sprite();
			box.name = "box";
			inner.name = "inner";
			inner.x = 10;
			box.addChild(inner);
			box.addEventListener(TouchEvent.TOUCH_BEGIN, heard);
			inner.addEventListener(TouchEvent.TOUCH_BEGIN, heard);
			Multitouch.sendTouch(inner, "touchBegin", 15, 7);
			trace("asked");
			Multitouch.inputMode = MultitouchInputMode.TOUCH_POINT;
			Multitouch.sendTouch(inner, "touchBegin", 15, 7);
			Multitouch.inputMode = MultitouchInputMode.GESTURE;
		}
	}
}
