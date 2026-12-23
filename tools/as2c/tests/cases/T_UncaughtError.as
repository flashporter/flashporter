// flash.events.UncaughtErrorEvent and UncaughtErrorEvents (2026-12-23): loaderInfo.uncaughtErrorEvents was not there, a game with
// an error reporter did not translate. By the ActionScript reference the event carries what was thrown, goes to the program's
// loaderInfo.uncaughtErrorEvents when no code caught it, and the program goes on.
package {
	import flash.display.Loader;
	import flash.display.MovieClip;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.events.ErrorEvent;
	import flash.events.Event;
	import flash.events.UncaughtErrorEvent;
	import flash.events.UncaughtErrorEvents;
	import flash.utils.getTimer;
	import flash.utils.setTimeout;

	public class T_UncaughtError {
		public static function run():void {
			var e:UncaughtErrorEvent = new UncaughtErrorEvent();
			trace(e.type, e.bubbles, e.cancelable, e.error, e is ErrorEvent, UncaughtErrorEvent.UNCAUGHT_ERROR);
			trace((new UncaughtErrorEvent("x", false, false, 5).clone() as UncaughtErrorEvent).error);

			var stage:Stage = new Stage();
			var s:Sprite = new Sprite();
			stage.addChild(s);
			var events:UncaughtErrorEvents = s.loaderInfo.uncaughtErrorEvents;
			trace(events != null, events == stage.loaderInfo.uncaughtErrorEvents, new Loader().uncaughtErrorEvents is UncaughtErrorEvents);
			var caught:Function = function(u:UncaughtErrorEvent):void {
				u.preventDefault();
				trace("uncaught:", u.error is Error ? "Error " + (u.error as Error).message : u.error, u.target == events);
			};
			events.addEventListener(UncaughtErrorEvent.UNCAUGHT_ERROR, caught);

			// a listener, with others after it
			s.addEventListener("go", function(ev:Event):void { throw new Error("in a listener"); });
			s.addEventListener("go", function(ev:Event):void { trace("next listener"); throw "a string"; });
			s.dispatchEvent(new Event("go"));
			// one that is caught is not told
			s.addEventListener("quiet", function(ev:Event):void { try { throw new Error("mine"); } catch (m:Error) { trace("caught", m.message); } });
			s.dispatchEvent(new Event("quiet"));
			// a timer's function and a frame script
			setTimeout(function():void { throw 42; }, 1);
			var mc:MovieClip = new MovieClip();
			mc.addFrameScript(0, function():void { throw new Error("in a frame script"); });
			var t0:int = getTimer();
			while (getTimer() < t0 + 3) {}
			stage.enterFrame();
			// an error of the reporter itself ends the reporter only
			events.addEventListener(UncaughtErrorEvent.UNCAUGHT_ERROR, function(u:UncaughtErrorEvent):void { throw new Error("in the reporter"); });
			s.dispatchEvent(new Event("go"));
			trace("goes on");
		}
	}
}
