package flash.display
{
	import flash.accessibility.AccessibilityImplementation;
	import flash.events.Event;

	public class InteractiveObject extends DisplayObject
	{
		public var mouseEnabled:Boolean = true;
		public var doubleClickEnabled:Boolean = false;
		public var focusRect:Object;
		/* the right-click menu: the console has no right click (the menu is never shown) */
		public var contextMenu:Object;
		public var needsSoftKeyboard:Boolean = false;
		public var accessibilityImplementation:AccessibilityImplementation;

		public function InteractiveObject()
		{
			super();
		}

		// ---- the tab order: kept and told about, but the console has no Tab key that would go through it
		private var _tabEnabled:int = -1; // -1: nobody has set it, tabByItself says
		private var _tabIndex:int = -1;

		// an editable text, a button and a sprite in buttonMode are in the tab order unless they are told otherwise
		protected function tabByItself():Boolean
		{
			return false;
		}

		public function get tabEnabled():Boolean
		{
			return _tabEnabled < 0 ? tabByItself() : _tabEnabled == 1;
		}

		public function set tabEnabled(value:Boolean):void
		{
			var now:int = value ? 1 : 0;
			if (_tabEnabled == now)
				return;
			_tabEnabled = now;
			dispatchEvent(new Event(Event.TAB_ENABLED_CHANGE, true));
		}

		public function get tabIndex():int
		{
			return _tabIndex;
		}

		public function set tabIndex(value:int):void
		{
			if (_tabIndex == value)
				return;
			if (value < -1)
				throw new RangeError("Error #2027: Parameter tabIndex must be a non-negative number; got " + value + ".", 2027);
			_tabIndex = value;
			dispatchEvent(new Event(Event.TAB_INDEX_CHANGE, true));
		}
	}
}
