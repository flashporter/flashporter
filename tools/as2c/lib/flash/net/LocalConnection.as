// flash.net.LocalConnection: from one connection of the program to another one. There is no other program on the console to talk
// to: a send to a name that nobody here has connected reaches nobody (Flash: a StatusEvent with level "error").
package flash.net
{
	import flash.display.LoaderInfo;
	import flash.events.AsyncErrorEvent;
	import flash.events.EventDispatcher;
	import flash.events.StatusEvent;
	import flash.utils.ByteArray;
	import flash.utils.TimerQueue;

	public class LocalConnection extends EventDispatcher
	{
		private static var _connected:Object = {}; // by full name

		private var _client:Object;
		private var _name:String; // the name it is connected under, null: it is not
		public var isPerUser:Boolean = false;
		public static const isSupported:Boolean = true;

		public function LocalConnection()
		{
			super();
			_client = this;
		}

		// whose methods the other side calls
		public function get client():Object { return _client; }
		public function set client(value:Object):void
		{
			if (value == null)
				throw new TypeError("Error #2007: Parameter client must be non-null.", 2007);
			_client = value;
		}

		public function get domain():String
		{
			var host:String = LoaderInfo.gameHost();
			return host == "" ? "localhost" : host;
		}

		public function allowDomain(...domains):void {}
		public function allowInsecureDomain(...domains):void {}

		private static function check(name:String, value:String):void
		{
			if (value == null)
				throw new TypeError("Error #2007: Parameter " + name + " must be non-null.", 2007);
			if (value == "")
				throw new ArgumentError("Error #2085: Parameter " + name + " must be non-empty string.", 2085);
		}

		// a name is of the program's own domain, one that begins with "_" of none
		private function full(name:String):String
		{
			return name.charAt(0) == "_" || name.indexOf(":") >= 0 ? name.toLowerCase() : domain + ":" + name.toLowerCase();
		}

		public function connect(connectionName:String):void
		{
			check("connectionName", connectionName);
			if (_name != null || _connected[full(connectionName)] != null)
				throw new ArgumentError("Error #2082: Connect failed because the object is already connected.", 2082);
			_name = full(connectionName);
			_connected[_name] = this;
		}

		public function close():void
		{
			if (_name == null)
				throw new ArgumentError("Error #2083: Close failed because the object is not connected.", 2083);
			delete _connected[_name];
			_name = null;
		}

		// the other side has it with the next frame; what is sent is a copy, as it was at the call
		public function send(connectionName:String, methodName:String, ...args):void
		{
			check("connectionName", connectionName);
			check("methodName", methodName);
			var sent:ByteArray = new ByteArray();
			sent.writeObject(args);
			sent.position = 0;
			var self:LocalConnection = this;
			var name:String = full(connectionName);
			TimerQueue.add(function():void {
				var to:LocalConnection = _connected[name];
				self.dispatchEvent(new StatusEvent(StatusEvent.STATUS, false, false, null, to == null ? "error" : "status"));
				if (to != null)
					to.take(methodName, sent.readObject() as Array);
			}, 0, [], false);
		}

		private function take(methodName:String, args:Array):void
		{
			var error:Error;
			try {
				if (_client.hasOwnProperty(methodName) && _client[methodName] is Function) {
					(_client[methodName] as Function).apply(_client, args);
					return;
				}
				error = new ReferenceError("Error #1069: Property " + methodName + " not found on " + _client + " and there is no default value.", 1069);
			} catch (e:Error) {
				error = e;
			}
			dispatchEvent(new AsyncErrorEvent(AsyncErrorEvent.ASYNC_ERROR, false, false,
				"Error #2095: flash.net.LocalConnection was unable to invoke callback " + methodName + ".", error));
		}
	}
}
