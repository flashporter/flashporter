package {
	import flash.events.Event;
	import flash.events.EventDispatcher;

	/** 2026-12-24: an event kept its target after it was dispatched. OpenFL's test_target (tests/eventdispatcher/src/EventTest.hx,
	 * MIT) has null for Flash, and OpenFL's CI runs in Adobe AIR as well. The second dispatch sends the same event again, no copy. */
	public class T_EventTargetAfter {
		public static function run():void {
			var a:EventDispatcher = new EventDispatcher(), b:EventDispatcher = new EventDispatcher(), kept:Event, times:int = 0;
			a.addEventListener("x", function(e:Event):void {
				trace("in", e.target == a, e.currentTarget == a);
				kept = e;
				if (times++ == 0)
					b.dispatchEvent(e); // it has a target now: a copy goes to b
				trace("still", e.target == a);
			});
			b.addEventListener("x", function(e:Event):void { trace("b", e.target == b, e == kept); });
			var e:Event = new Event("x");
			trace(e.target);
			a.dispatchEvent(e);
			trace(e.target, e.currentTarget, kept == e);
			b.dispatchEvent(e);
		}
	}
}
