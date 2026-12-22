// flash.net.LocalConnection: there is no other SWF on the console to talk to; connect works, send
// reaches nobody (Flash: a StatusEvent with level "error").
package flash.net
{
	import flash.display.LoaderInfo;
	import flash.events.EventDispatcher;
	import flash.events.StatusEvent;
	import flash.utils.TimerQueue;

	public class LocalConnection extends EventDispatcher
	{
		public var client:Object;
		public var isPerUser:Boolean = false;
		public static const isSupported:Boolean = true;

		public function LocalConnection()
		{
			super();
			client = this;
		}

		public function get domain():String
		{
			var host:String = LoaderInfo.gameHost();
			return host == "" ? "localhost" : host;
		}

		public function allowDomain(...domains):void {}
		public function allowInsecureDomain(...domains):void {}
		public function connect(connectionName:String):void {}
		public function close():void {}

		public function send(connectionName:String, methodName:String, ...args):void
		{
			var self:LocalConnection = this;
			TimerQueue.add(function():void {
				self.dispatchEvent(new StatusEvent(StatusEvent.STATUS, false, false, null, "error"));
			}, 0, [], false);
		}
	}
}
