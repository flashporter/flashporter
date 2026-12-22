// flash.net.XMLSocket: texts over a TCP connection, each ended by a zero byte (flash.net.Socket does the rest). A text that comes
// is a DataEvent "data"; the last one without its zero byte is not told.
package flash.net
{
	import flash.errors.IOError;
	import flash.events.DataEvent;
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.utils.ByteArray;

	public class XMLSocket extends EventDispatcher
	{
		private var _socket:Socket = new Socket();
		private var _part:ByteArray = new ByteArray(); // a text whose end has not come yet

		public function XMLSocket(host:String = null, port:int = 0)
		{
			super();
			_socket.addEventListener(Event.CONNECT, forward);
			_socket.addEventListener(Event.CLOSE, forward);
			_socket.addEventListener(IOErrorEvent.IO_ERROR, forward);
			_socket.addEventListener(ProgressEvent.SOCKET_DATA, take);
			if (host != null)
				connect(host, port);
		}

		private function forward(e:Event):void { dispatchEvent(e.clone()); }

		public function connect(host:String, port:int):void
		{
			_part.length = 0;
			_socket.connect(host, port);
		}

		private function take(e:ProgressEvent):void
		{
			while (_socket.bytesAvailable > 0) {
				var b:uint = _socket.readUnsignedByte();
				if (b != 0) {
					_part.writeByte(b);
					continue;
				}
				_part.position = 0;
				var text:String = _part.readUTFBytes(_part.length);
				_part.length = 0;
				dispatchEvent(new DataEvent(DataEvent.DATA, false, false, text));
			}
		}

		// a text or an XML, a zero byte after it
		public function send(object:*):void
		{
			_socket.writeUTFBytes(String(object));
			_socket.writeByte(0);
			_socket.flush();
		}

		public function close():void { _socket.close(); }
		public function get connected():Boolean { return _socket.connected; }
		public function get timeout():int { return _socket.timeout; }
		public function set timeout(value:int):void { _socket.timeout = value; }
	}
}
