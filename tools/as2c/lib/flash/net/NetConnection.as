// flash.net.NetConnection: ADAPTATION: a game on the console has no server to talk to. connect(null) is the local connection
// Flash has too; every other one fails as it does on a computer without a network: a later NetStatusEvent, no exception.
package flash.net
{
	import flash.events.EventDispatcher;
	import flash.events.NetStatusEvent;
	import flash.utils.TimerQueue;

	public class NetConnection extends EventDispatcher
	{
		public static var defaultObjectEncoding:uint = 3;

		public var client:Object;
		public var objectEncoding:uint = 3;
		public var proxyType:String = "none";
		public var maxPeerConnections:uint = 8;
		private var _connected:Boolean = false;
		private var _uri:String;

		public function NetConnection()
		{
			super();
			client = this;
		}

		public function get connected():Boolean
		{
			return _connected;
		}

		public function get uri():String
		{
			return _uri;
		}

		public function connect(command:String, ...args):void
		{
			_uri = command;
			_connected = command == null;
			if (_connected)
				status("NetConnection.Connect.Success", "status");
			else if (command.toLowerCase().indexOf("http") != 0) // over HTTP nothing is sent before the first call
				status("NetConnection.Connect.Failed", "error");
		}

		public function call(command:String, responder:Responder, ...args):void
		{
			status("NetConnection.Call.Failed", "error");
			if (responder != null)
				TimerQueue.add(function():void {
					responder.failed({code: "NetConnection.Call.Failed", level: "error"});
				}, 0, [], false);
		}

		public function close():void
		{
			if (_connected)
				status("NetConnection.Connect.Closed", "status");
			_connected = false;
		}

		public function addHeader(operation:String, mustUnderstand:Boolean = false, param:Object = null):void {}

		private function status(code:String, level:String):void
		{
			TimerQueue.add(function():void {
				dispatchEvent(new NetStatusEvent(NetStatusEvent.NET_STATUS, false, false, {code: code, level: level}));
			}, 0, [], false);
		}
	}
}
