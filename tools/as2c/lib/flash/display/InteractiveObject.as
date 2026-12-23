package flash.display
{
	import flash.accessibility.AccessibilityImplementation;

	public class InteractiveObject extends DisplayObject
	{
		public var mouseEnabled:Boolean = true;
		public var doubleClickEnabled:Boolean = false;
		public var tabEnabled:Boolean = false;
		public var tabIndex:int = -1;
		public var focusRect:Object;
		/* the right-click menu: the console has no right click (the menu is never shown) */
		public var contextMenu:Object;
		public var needsSoftKeyboard:Boolean = false;
		public var accessibilityImplementation:AccessibilityImplementation;

		public function InteractiveObject()
		{
			super();
		}
	}
}
