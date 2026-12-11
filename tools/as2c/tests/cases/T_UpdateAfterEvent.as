// 2026-12-11: TimerEvent, MouseEvent and KeyboardEvent had no updateAfterEvent: Naya's Quest calls it in
// its timer, and every call warned "no such method". It asks Flash to redraw now; the port draws every
// frame anyway, so it does nothing.
package {
	import flash.events.Event;
	import flash.events.KeyboardEvent;
	import flash.events.MouseEvent;
	import flash.events.TimerEvent;

	public class T_UpdateAfterEvent {
		public static function run():void {
			var timer:TimerEvent = new TimerEvent(TimerEvent.TIMER);
			timer.updateAfterEvent();
			new MouseEvent(MouseEvent.CLICK).updateAfterEvent();
			new KeyboardEvent(KeyboardEvent.KEY_DOWN).updateAfterEvent();
			var event:Event = timer;
			TimerEvent(event).updateAfterEvent();
			var events:Array = [timer, new MouseEvent(MouseEvent.CLICK), new KeyboardEvent(KeyboardEvent.KEY_DOWN)];
			for each (var any:* in events)
				trace(any["updateAfterEvent"] is Function);
			trace("done", timer.type);
		}
	}
}
