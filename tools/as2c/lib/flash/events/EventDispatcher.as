// flash.events.EventDispatcher written in AS3 (as as3-js writes parts of playerglobal in AS3).
// Rules from the Flash Player documentation: a listener is added once per (type, listener,
// useCapture); higher priority first, then in the order added; a dispatch works on the list as it
// was when the dispatch started (a listener removed during it is still called, one added is not);
// stopImmediatePropagation stops the rest; a dispatched event that already has a target is cloned.
// Display list: the path is the target's parents (eventParent(), overridden by DisplayObject).
// Capture phase: the parents from the top down, their useCapture listeners; target phase: the
// target's other listeners; bubbling phase (event.bubbles): the parents from the bottom up, their
// other listeners. stopPropagation ends the dispatch after the current object.
package flash.events
{
	public class EventDispatcher implements IEventDispatcher
	{
		private var _listeners:Object = null;
		private var _dispatchTarget:Object;
		private static var _typeCounts:Object = {};

		public static function hasAnyListener(type:String):Boolean
		{
			return int(_typeCounts[type]) > 0;
		}

		public function EventDispatcher(target:IEventDispatcher = null)
		{
			_dispatchTarget = target;
		}

		public function addEventListener(type:String, listener:Function, useCapture:Boolean = false, priority:int = 0, useWeakReference:Boolean = false):void
		{
			// Flash Player: a null listener is an error, nothing is added (it was added and failed later)
			if (listener == null)
				throw new TypeError("Error #2007: Parameter listener must be non-null.", 2007);
			if (_listeners == null)
				_listeners = {};
			var list:Array = _listeners[type];
			if (list == null) {
				list = [];
				_listeners[type] = list;
			}
			for (var i:int = 0; i < list.length; i++) {
				var e:ListenerEntry = list[i];
				if (e.matches(listener) && e.useCapture == useCapture)
					return;
			}
			var at:int = list.length;
			while (at > 0 && (list[at - 1] as ListenerEntry).priority < priority)
				at--;
			// useWeakReference: the listener's object is not kept alive by this list (a method closure;
			// a function expression stays strong, as nothing else may hold it)
			var weak:* = useWeakReference || holdsMethodsWeakly() ? NativeWeak.hold(listener) : null;
			list.splice(at, 0, new ListenerEntry(listener, useCapture, priority, weak));
			_typeCounts[type] = int(_typeCounts[type]) + 1;
		}

		// ADAPTATION: the Stage keeps its METHOD listeners' objects weakly (Stage.as). Flixel 1's FlxButton
		// adds stage.addEventListener(MOUSE_UP, onMouseUp) and never removes it: every finished game state
		// stayed alive through its buttons' callbacks, with all its sprites (Canabalt: +4.6 MB every 1000
		// frames, OUT OF MEMORY after a few minutes on the 3DS; Flash had the memory to spare). An object
		// only the Stage's list holds is gone in Flash's terms too; its listener could only act on a dead state.
		public function holdsMethodsWeakly():Boolean
		{
			return false;
		}

		public function removeEventListener(type:String, listener:Function, useCapture:Boolean = false):void
		{
			if (listener == null)
				throw new TypeError("Error #2007: Parameter listener must be non-null.", 2007);
			if (_listeners == null)
				return;
			var list:Array = _listeners[type];
			if (list == null)
				return;
			for (var i:int = 0; i < list.length; i++) {
				var e:ListenerEntry = list[i];
				if (e.matches(listener) && e.useCapture == useCapture) {
					list.splice(i, 1);
					var cnt:int = int(_typeCounts[type]) - 1;
					_typeCounts[type] = cnt > 0 ? cnt : 0;
					return;
				}
			}
		}

		// the object above this one for capture and bubbling (DisplayObject: its parent)
		public function eventParent():EventDispatcher
		{
			return null;
		}

		// calls this object's listeners of one phase (capture = the useCapture ones)
		public function fireListeners(event:Event, capture:Boolean):void
		{
			if (_listeners == null)
				return;
			var list:Array = _listeners[event.type];
			if (list == null || list.length == 0)
				return;
			event.currentTarget = _dispatchTarget != null ? _dispatchTarget : this;
			if (list.length == 1) {
				// one listener: no copy of the list is needed for "the list as it was" (a copy for every
				// event was 3.9 MB in Snailiad's play, nearly all of an empty or a one-item list, audit 2026-11-26)
				fireOne(list, list[0], event, capture);
				return;
			}
			var now:Array = list.slice();
			for (var i:int = 0; i < now.length; i++) {
				var e:ListenerEntry = now[i];
				if (e.useCapture != capture)
					continue;
				var f:Function = e.fn();
				if (f == null) { // a weak listener whose object was collected
					var gone:int = list.indexOf(e);
					if (gone >= 0)
						list.splice(gone, 1);
					continue;
				}
				// Flash Player: an error a listener does not catch ends that listener only; the event goes on
				// to the next listeners and the program to its next frame (a null member read, TypeError #1009,
				// is the usual one: Anodyne updating an object it destroyed)
				try {
					f(event);
				} catch (err:*) {
					NativeError.uncaught(err);
				}
				if (event.immediateStopped)
					return;
			}
		}

		// fireListeners with a list of one: the same steps
		private function fireOne(list:Array, e:ListenerEntry, event:Event, capture:Boolean):void
		{
			if (e.useCapture != capture)
				return;
			var f:Function = e.fn();
			if (f == null) {
				var gone:int = list.indexOf(e);
				if (gone >= 0)
					list.splice(gone, 1);
				return;
			}
			try {
				f(event);
			} catch (err:*) {
				NativeError.uncaught(err);
			}
		}

		public function dispatchEvent(event:Event):Boolean
		{
			if (event == null) // Flash's error (it was #1009 from event.target: audit, T_AuditLib)
				throw new TypeError("Error #2007: Parameter event must be non-null.", 2007);
			if (event.target != null)
				event = event.clone();
			event.target = _dispatchTarget != null ? _dispatchTarget : this;
			var path:Array = [];
			for (var p:EventDispatcher = eventParent(); p != null; p = p.eventParent())
				path.push(p);
			var i:int;
			event.eventPhase = EventPhase.CAPTURING_PHASE;
			for (i = path.length - 1; i >= 0 && !event.propagationStopped; i--)
				(path[i] as EventDispatcher).fireListeners(event, true);
			if (!event.propagationStopped) {
				event.eventPhase = EventPhase.AT_TARGET;
				fireListeners(event, false);
			}
			if (event.bubbles) {
				event.eventPhase = EventPhase.BUBBLING_PHASE;
				for (i = 0; i < path.length && !event.propagationStopped; i++)
					(path[i] as EventDispatcher).fireListeners(event, false);
			}
			event.currentTarget = null;
			event.eventPhase = 0;
			return !event.isDefaultPrevented();
		}

		public function hasEventListener(type:String):Boolean
		{
			if (_listeners == null)
				return false;
			var list:Array = _listeners[type];
			return list != null && list.length > 0;
		}

		// what the player can do that this object would notice now, or null (Stage.nativeHearsInput). own: the kinds of which
		// kind that the class itself has added (TextField)
		private static const INPUT:Array = ["keyDown", "keyUp", "mouseDown", "mouseMove", "mouseUp", "click", "doubleClick", "mouseOver",
			"mouseOut", "rollOver", "rollOut", "mouseWheel", "touchBegin", "touchMove", "touchEnd", "touchTap"];

		public function nativeHears(own:Array = null):String
		{
			if (_listeners == null)
				return null;
			for (var i:int = 0; i < INPUT.length; i++) {
				var list:Array = _listeners[INPUT[i]];
				if (list != null && list.length > (own != null && own.indexOf(INPUT[i]) >= 0 ? 1 : 0))
					return INPUT[i];
			}
			return null;
		}

		// was a listener ever added to it
		public function hasListeners():Boolean
		{
			return _listeners != null;
		}

		public function hasStrongListener(type:String):Boolean
		{
			if (_listeners == null)
				return false;
			var list:Array = _listeners[type];
			if (list == null)
				return false;
			for (var i:int = 0; i < list.length; i++)
				if ((list[i] as ListenerEntry).weak == null)
					return true;
			return false;
		}

		public function willTrigger(type:String):Boolean
		{
			for (var d:EventDispatcher = this; d != null; d = d.eventParent())
				if (d.hasEventListener(type))
					return true;
			return false;
		}
	}
}
