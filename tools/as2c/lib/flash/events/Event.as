// flash.events.Event in AS3. target / currentTarget / eventPhase are plain fields here (Flash: read
// only getters); EventDispatcher sets them.
package flash.events
{
	public class Event
	{
		public static const ACTIVATE:String = "activate";
		public static const ADDED:String = "added";
		public static const ADDED_TO_STAGE:String = "addedToStage";
		public static const CANCEL:String = "cancel";
		public static const CHANGE:String = "change";
		public static const CLEAR:String = "clear";
		public static const CLOSE:String = "close";
		public static const CLOSING:String = "closing";
		public static const EXITING:String = "exiting";
		public static const NETWORK_CHANGE:String = "networkChange";
		public static const USER_IDLE:String = "userIdle";
		public static const USER_PRESENT:String = "userPresent";
		public static const STANDARD_OUTPUT_CLOSE:String = "standardOutputClose";
		public static const STANDARD_ERROR_CLOSE:String = "standardErrorClose";
		public static const STANDARD_INPUT_CLOSE:String = "standardInputClose";
		public static const COMPLETE:String = "complete";
		public static const CONNECT:String = "connect";
		public static const CONTEXT3D_CREATE:String = "context3DCreate";
		public static const COPY:String = "copy";
		public static const CUT:String = "cut";
		public static const DEACTIVATE:String = "deactivate";
		public static const ENTER_FRAME:String = "enterFrame";
		public static const EXIT_FRAME:String = "exitFrame";
		public static const FRAME_CONSTRUCTED:String = "frameConstructed";
		public static const FRAME_LABEL:String = "frameLabel";
		public static const FULLSCREEN:String = "fullScreen";
		public static const ID3:String = "id3";
		public static const INIT:String = "init";
		public static const MOUSE_LEAVE:String = "mouseLeave";
		public static const OPEN:String = "open";
		public static const PASTE:String = "paste";
		public static const REMOVED:String = "removed";
		public static const REMOVED_FROM_STAGE:String = "removedFromStage";
		public static const RENDER:String = "render";
		public static const RESIZE:String = "resize";
		public static const SCROLL:String = "scroll";
		public static const SELECT:String = "select";
		public static const SELECT_ALL:String = "selectAll";
		public static const SOUND_COMPLETE:String = "soundComplete";
		public static const TAB_CHILDREN_CHANGE:String = "tabChildrenChange";
		public static const TAB_ENABLED_CHANGE:String = "tabEnabledChange";
		public static const TAB_INDEX_CHANGE:String = "tabIndexChange";
		public static const UNLOAD:String = "unload";
		public static const VIDEO_FRAME:String = "videoFrame";

		public var type:String;
		public var bubbles:Boolean;
		public var cancelable:Boolean;
		public var target:Object;
		public var currentTarget:Object;
		public var eventPhase:uint;
		public var immediateStopped:Boolean;
		public var propagationStopped:Boolean;
		private var _defaultPrevented:Boolean;

		public function Event(type:String, bubbles:Boolean = false, cancelable:Boolean = false)
		{
			this.type = type;
			this.bubbles = bubbles;
			this.cancelable = cancelable;
		}

		public function clone():Event
		{
			return new Event(type, bubbles, cancelable);
		}

		public function preventDefault():void
		{
			if (cancelable)
				_defaultPrevented = true;
		}

		public function isDefaultPrevented():Boolean
		{
			return _defaultPrevented;
		}

		public function stopPropagation():void
		{
			propagationStopped = true;
		}

		public function stopImmediatePropagation():void
		{
			propagationStopped = true;
			immediateStopped = true;
		}

		public function formatToString(className:String, ...args):String
		{
			var out:String = "[" + className;
			for (var i:int = 0; i < args.length; i++) {
				var name:String = String(args[i]);
				var v:* = this[name];
				out += " " + name + "=";
				if (v is String)
					out += "\"" + v + "\"";
				else
					out += String(v);
			}
			return out + "]";
		}

		public function toString():String
		{
			return formatToString("Event", "type", "bubbles", "cancelable", "eventPhase");
		}
	}
}
