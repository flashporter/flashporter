package flash.events
{
	public class KeyboardEvent extends Event
	{
		public static const KEY_DOWN:String = "keyDown";
		public static const KEY_UP:String = "keyUp";

		public var charCode:uint;
		public var keyCode:uint;
		public var keyLocation:uint;
		public var ctrlKey:Boolean;
		public var altKey:Boolean;
		public var shiftKey:Boolean;

		public function KeyboardEvent(type:String, bubbles:Boolean = true, cancelable:Boolean = false, charCodeValue:uint = 0,
			keyCodeValue:uint = 0, keyLocationValue:uint = 0, ctrlKeyValue:Boolean = false, altKeyValue:Boolean = false, shiftKeyValue:Boolean = false)
		{
			super(type, bubbles, cancelable);
			charCode = charCodeValue;
			keyCode = keyCodeValue;
			keyLocation = keyLocationValue;
			ctrlKey = ctrlKeyValue;
			altKey = altKeyValue;
			shiftKey = shiftKeyValue;
		}

		// ADAPTATION: Flash redraws the screen now; the port draws every frame anyway
		public function updateAfterEvent():void
		{
		}

		override public function clone():Event
		{
			return new KeyboardEvent(type, bubbles, cancelable, charCode, keyCode, keyLocation, ctrlKey, altKey, shiftKey);
		}
	}
}
