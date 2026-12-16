package flash.events
{
	public class TouchEvent extends Event
	{
		public static const TOUCH_BEGIN:String = "touchBegin";
		public static const TOUCH_END:String = "touchEnd";
		public static const TOUCH_MOVE:String = "touchMove";
		public static const TOUCH_OUT:String = "touchOut";
		public static const TOUCH_OVER:String = "touchOver";
		public static const TOUCH_ROLL_OUT:String = "touchRollOut";
		public static const TOUCH_ROLL_OVER:String = "touchRollOver";
		public static const TOUCH_TAP:String = "touchTap";

		public var touchPointID:int;
		public var isPrimaryTouchPoint:Boolean;
		public var localX:Number;
		public var localY:Number;
		public var stageX:Number;
		public var stageY:Number;
		public var sizeX:Number;
		public var sizeY:Number;
		public var pressure:Number;
		public var relatedObject:Object;
		public var ctrlKey:Boolean;
		public var altKey:Boolean;
		public var shiftKey:Boolean;

		public function TouchEvent(type:String, bubbles:Boolean = true, cancelable:Boolean = false, touchPointID:int = 0, isPrimaryTouchPoint:Boolean = false,
			localX:Number = NaN, localY:Number = NaN, sizeX:Number = NaN, sizeY:Number = NaN, pressure:Number = NaN, relatedObject:Object = null,
			ctrlKey:Boolean = false, altKey:Boolean = false, shiftKey:Boolean = false)
		{
			super(type, bubbles, cancelable);
			this.touchPointID = touchPointID;
			this.isPrimaryTouchPoint = isPrimaryTouchPoint;
			this.localX = localX;
			this.localY = localY;
			this.sizeX = sizeX;
			this.sizeY = sizeY;
			this.pressure = pressure;
			this.relatedObject = relatedObject;
			this.ctrlKey = ctrlKey;
			this.altKey = altKey;
			this.shiftKey = shiftKey;
		}

		override public function clone():Event
		{
			// the fields the constructor does not take, or they are lost when an event is dispatched again (audit DR4)
			var e:TouchEvent = new TouchEvent(type, bubbles, cancelable, touchPointID, isPrimaryTouchPoint, localX, localY, sizeX, sizeY, pressure, relatedObject, ctrlKey, altKey, shiftKey);
			e.stageX = stageX;
			e.stageY = stageY;
			return e;
		}
	}
}
