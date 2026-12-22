// flash.net.NetConnection without a network (Demons vs Fairyland's GameTracker): nothing is thrown, the failure comes later
package {
	import flash.display.Stage;
	import flash.events.NetStatusEvent;
	import flash.net.NetConnection;
	import flash.net.Responder;
	import flash.utils.getTimer;

	public class T_NetConnection {
		public static function run():void {
			var net:NetConnection = new NetConnection();
			net.addEventListener(NetStatusEvent.NET_STATUS, function(e:NetStatusEvent):void { trace("event", e.info.code); });
			net.connect("http://example.com/gateway");
			trace(net.connected, net.uri);
			net.call("Service.method", new Responder(function(o:Object):void { trace("answer"); },
				function(o:Object):void { trace("no answer", o.level); }), 1, 2);
			net.call("Service.quiet", null);
			trace("called");
			var t0:int = getTimer();
			while (getTimer() < t0 + 5) {}
			new Stage().enterFrame();
			net.connect(null);
			trace(net.connected);
			net.close();
			trace(net.connected);
		}
	}
}
