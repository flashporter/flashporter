package flash.ui
{
	import flash.events.EventDispatcher;

	public final class ContextMenuItem extends EventDispatcher
	{
		public var caption:String;
		public var separatorBefore:Boolean;
		public var enabled:Boolean;
		public var visible:Boolean;

		public function ContextMenuItem(caption:String, separatorBefore:Boolean = false, enabled:Boolean = true, visible:Boolean = true)
		{
			super();
			this.caption = caption;
			this.separatorBefore = separatorBefore;
			this.enabled = enabled;
			this.visible = visible;
		}

		public function clone():ContextMenuItem
		{
			return new ContextMenuItem(caption, separatorBefore, enabled, visible);
		}
	}
}
