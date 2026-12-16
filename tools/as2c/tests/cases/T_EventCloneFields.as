// 2026-12-16: an event that is dispatched a second time is cloned (EventDispatcher.dispatchEvent), and clone() passed
// only the constructor's arguments: what the runtime or the game set afterwards (MouseEvent.stageX, filled in by the
// port) was lost on the way (audit DR4).
package {
    import flash.events.ContextMenuEvent;
    import flash.events.Event;
    import flash.events.HTTPStatusEvent;
    import flash.events.MouseEvent;
    import flash.events.TouchEvent;
    import flash.events.TransformGestureEvent;

    public class T_EventCloneFields {
        public static function run():void {
            var m:MouseEvent = new MouseEvent(MouseEvent.CLICK, true, false, 3, 4);
            m.stageX = 30;
            m.stageY = 40;
            var mc:MouseEvent = m.clone() as MouseEvent;
            trace(mc.localX, mc.localY, mc.stageX, mc.stageY);

            var t:TouchEvent = new TouchEvent(TouchEvent.TOUCH_TAP);
            t.stageX = 5;
            t.stageY = 6;
            var tc:TouchEvent = t.clone() as TouchEvent;
            trace(tc.stageX, tc.stageY);

            var h:HTTPStatusEvent = new HTTPStatusEvent(HTTPStatusEvent.HTTP_STATUS, false, false, 404);
            h.responseURL = "http://example.com/a";
            h.responseHeaders = ["X"];
            var hc:HTTPStatusEvent = h.clone() as HTTPStatusEvent;
            trace(hc.status, hc.responseURL, hc.responseHeaders.length);

            var c:ContextMenuEvent = new ContextMenuEvent(ContextMenuEvent.MENU_SELECT);
            c.isMouseTargetInaccessible = true;
            trace((c.clone() as ContextMenuEvent).isMouseTargetInaccessible);

            var g:TransformGestureEvent = new TransformGestureEvent(TransformGestureEvent.GESTURE_SWIPE);
            g.velocity = 2.5;
            trace((g.clone() as TransformGestureEvent).velocity);
        }
    }
}
