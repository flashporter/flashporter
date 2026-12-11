// 2026-12-11: IOErrorEvent extended Event, not ErrorEvent: a listener typed (e:ErrorEvent) for IO_ERROR, which
// Flash allows, stopped with Error #1034 (Microputt's offline answer handler).
package {
    import flash.events.ErrorEvent;
    import flash.events.Event;
    import flash.events.EventDispatcher;
    import flash.events.IOErrorEvent;
    import flash.events.TextEvent;

    public class T_IOErrorEvent {
        public static function run():void {
            var from:EventDispatcher = new EventDispatcher();
            from.addEventListener(IOErrorEvent.IO_ERROR, function(e:ErrorEvent):void { trace("got", e.type, e.text, e.errorID); });
            from.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "offline", 2032));
            var made:Event = new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "x", 7);
            trace(made is ErrorEvent, made is TextEvent, made.clone() is IOErrorEvent, (made.clone() as ErrorEvent).errorID);
        }
    }
}
