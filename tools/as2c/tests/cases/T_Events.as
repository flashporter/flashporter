package
{
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.KeyboardEvent;

	// flash.events written in AS3 (tools/as2c/lib/flash/events). Expected values: the Flash Player
	// rules (priority order, the listener list fixed when a dispatch starts, stopImmediatePropagation,
	// one registration per listener, re-dispatch clones the event).
	public class T_Events extends EventDispatcher
	{
		public var log:Array = [];

		public function onA(e:Event):void { log.push("a:" + e.type); }
		public function onB(e:Event):void { log.push("b"); removeEventListener("go", onA); addEventListener("go", onLate); }
		public function onLate(e:Event):void { log.push("late"); }
		public function onKey(e:KeyboardEvent):void { log.push("key" + e.keyCode + (e.target == this)); e.stopImmediatePropagation(); }

		public static function run():void
		{
			var t:T_Events = new T_Events();
			t.addEventListener("go", t.onA);
			t.addEventListener("go", t.onA); // the same listener again: still once
			t.addEventListener("go", t.onB, false, 5); // higher priority: first
			trace(t.hasEventListener("go"), t.hasEventListener("stop"));
			t.dispatchEvent(new Event("go"));
			trace(t.log);
			t.log = [];
			t.dispatchEvent(new Event("go"));
			trace(t.log);
			t.log = [];
			var count:int = 0;
			t.addEventListener(KeyboardEvent.KEY_DOWN, t.onKey);
			t.addEventListener(KeyboardEvent.KEY_DOWN, function(e:Event):void { count++; });
			var k:KeyboardEvent = new KeyboardEvent(KeyboardEvent.KEY_DOWN, true, false, 0, 65);
			trace(t.dispatchEvent(k), t.log, count);
			var again:Boolean = t.dispatchEvent(k); // its target is null again: the same event (T_EventTargetAfter)
			trace(again, (k.target == t), t.log.length);
			var c:Event = new Event("x", true, true);
			c.preventDefault();
			trace(c.isDefaultPrevented(), new Event("y").isDefaultPrevented(), Event.ENTER_FRAME, c);
			// 2026-12-19: Event.formatToString (Flixel's ComponentEvent / ScrollEvent toString; Relic of War)
			trace(new FormatEvent("x", true, false, 7).toString());
		}
	}
}

class FormatEvent extends Event
{
	public var n:int;

	public function FormatEvent(type:String, bubbles:Boolean, cancelable:Boolean, n:int)
	{
		super(type, bubbles, cancelable);
		this.n = n;
	}

	override public function toString():String
	{
		return formatToString("FormatEvent", "type", "bubbles", "cancelable", "eventPhase", "n");
	}
}
