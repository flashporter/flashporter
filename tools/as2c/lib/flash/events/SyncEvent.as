// SyncEvent: a SharedObject shared over a server changed. ADAPTATION: there is no server here, so none is ever sent
package flash.events
{
	public class SyncEvent extends Event
	{
		public static const SYNC:String = "sync";

		public var changeList:Array;

		public function SyncEvent(type:String, bubbles:Boolean = false, cancelable:Boolean = false, changeList:Array = null)
		{
			super(type, bubbles, cancelable);
			this.changeList = changeList;
		}

		override public function clone():Event
		{
			return new SyncEvent(type, bubbles, cancelable, changeList);
		}
	}
}
