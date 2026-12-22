// flash.net.LocalConnection inside one program (2026-12-23): connect did nothing, a send never arrived, and a second connect
// under the same name, which programs use to see whether they run twice, was no error.
package {
	import flash.display.Stage;
	import flash.events.AsyncErrorEvent;
	import flash.events.StatusEvent;
	import flash.net.LocalConnection;
	import flash.utils.getTimer;

	public class T_LocalConnection {
		private static var stage:Stage = new Stage();

		public function hello(name:String, list:Array, more:Object):void {
			trace("hello", name, list.length, list[1], more.x);
		}

		public function broken():void {
			throw new RangeError("not here");
		}

		private static function frame():void {
			var t0:int = getTimer();
			while (getTimer() < t0 + 3) {}
			stage.enterFrame();
		}

		private static function error(f:Function):void {
			try {
				f();
				trace("no error");
			} catch (e:Error) {
				trace(e is ArgumentError ? "ArgumentError" : e is TypeError ? "TypeError" : "Error", e.errorID);
			}
		}

		public static function run():void {
			var receiver:LocalConnection = new LocalConnection();
			receiver.client = new T_LocalConnection();
			receiver.addEventListener(AsyncErrorEvent.ASYNC_ERROR, function(e:AsyncErrorEvent):void {
				trace("asyncError", e.error is RangeError, e.error is ReferenceError);
			});
			var sender:LocalConnection = new LocalConnection();
			sender.addEventListener(StatusEvent.STATUS, function(e:StatusEvent):void { trace("status", e.level); });

			sender.send("Game", "hello", "nobody", [], {});
			frame();
			receiver.connect("Game");
			var list:Array = [1, 2];
			sender.send("game", "hello", "you", list, {x: 5});
			list[1] = 3;
			trace("sent");
			frame();
			sender.send("localhost:Game", "noSuchMethod");
			frame();
			sender.send("Game", "broken");
			frame();
			error(function():void { receiver.connect("other"); });
			error(function():void { new LocalConnection().connect("Game"); });
			error(function():void { sender.close(); });
			error(function():void { sender.connect(""); });
			error(function():void { sender.connect(null); });
			error(function():void { sender.send("Game", null); });
			error(function():void { sender.client = null; });
			receiver.close();
			sender.send("Game", "hello", "closed", [], {});
			frame();
			receiver.connect("_all");
			sender.send("_all", "hello", "everyone", [7, 8], {x: null});
			frame();
			receiver.close();
		}
	}
}
