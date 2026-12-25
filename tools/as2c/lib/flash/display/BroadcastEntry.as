// One object in the list of those that listen for a broadcast event (DisplayObject.broadcast). It is held weakly when it has only weak
// listeners, and once it has left the stage or was in a container off it: Flash Player's list keeps no object alive.
package flash.display
{
	public class BroadcastEntry
	{
		public var behind:int = 0; // events it has not heard yet (off the stage, while a collection marks)
		private var _held:DisplayObject;
		private var _cell:*;
		private var _strong:Boolean = false;

		public function isFor(o:DisplayObject):Boolean
		{
			return _held != null ? _held == o : NativeWeak.peek(_cell) == o;
		}

		public function object():DisplayObject
		{
			return _held != null ? _held : NativeWeak.peek(_cell) as DisplayObject;
		}

		// strong: it has a listener that is not weak
		public function hold(o:DisplayObject, strong:Boolean):void
		{
			_strong = strong;
			keep(o, strong && (!o._wasShown || o.nativeStage() != null));
		}

		private function keep(o:DisplayObject, really:Boolean):void
		{
			if (!really && _cell == null)
				_cell = NativeWeak.cell(o);
			_held = really ? o : null;
		}

		// false: it is off the stage and only held weakly, so it may be dead
		public function onStage(o:DisplayObject):Boolean
		{
			if (o.nativeStage() != null) {
				o._wasShown = true;
				if (_strong && _held == null)
					_held = o;
				return true;
			}
			if (o._parent != null)
				o._wasShown = true;
			if (o._wasShown && _held != null)
				keep(o, false);
			return _held != null;
		}
	}
}
