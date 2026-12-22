// flash.net.Socket: a TCP connection for binary data, over the console's Wi-Fi or the PC's network (flash/net_socket.c). It is
// looked at once a frame, before the frame's events.
// ADAPTATION: no socket policy file is asked for (Flash Player asks the server for one before it lets a web page's program
// connect), so a server that has none is not refused. The host's name is looked up at once: a slow name server holds the frame.
package flash.net
{
	import flash.errors.IOError;
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.utils.ByteArray;
	import flash.utils.TimerQueue;
	import flash.utils.getTimer;

	public class Socket extends EventDispatcher
	{
		private var _id:int = -1;         // NativeSocket's number
		private var _poll:uint = 0;       // TimerQueue's number while there is something to wait for
		private var _state:int = 3;       // as NativeSocket.state
		private var _since:int = 0;
		private var _host:String;
		private var _timeout:uint = 20000;
		private var _in:ByteArray = new ByteArray();      // what has come; its position: read up to there
		private var _out:ByteArray = new ByteArray();     // written, not flushed yet
		private var _sending:ByteArray = new ByteArray(); // flushed; up to _sent it has gone
		private var _sent:uint = 0;

		public function Socket(host:String = null, port:int = 0)
		{
			super();
			if (host != null)
				connect(host, port);
		}

		public function connect(host:String, port:int):void
		{
			if (port < 0 || port > 65535)
				throw new SecurityError("Error #2003: Invalid socket port number specified.", 2003);
			drop();
			_in.length = 0;
			_host = host != null ? host : "localhost";
			_since = getTimer();
			_id = NativeSocket.open(_host, port);
			_state = 0;
			var self:Socket = this;
			_poll = TimerQueue.add(function():void { self.poll(); }, 0, [], true);
		}

		// the connection is given back; what came can still be read
		private function drop():void
		{
			if (_poll != 0)
				TimerQueue.remove(_poll);
			_poll = 0;
			if (_id >= 0)
				NativeSocket.close(_id);
			_id = -1;
			_state = 3;
			_out.length = _sending.length = _sent = 0;
		}

		private function poll():void
		{
			var state:int = _id < 0 ? 3 : NativeSocket.state(_id);
			if (_state == 0) {
				if (state == 0 && getTimer() - _since < _timeout)
					return;
				if (state != 1) {
					drop();
					dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2031: Socket Error. URL: " + _host, 2031));
					return;
				}
				_state = 1;
				dispatchEvent(new Event(Event.CONNECT));
				return;
			}
			push();
			if (_in.position > 0 && _in.position == _in.length)
				_in.length = 0; // all read: from the beginning again
			var came:int = NativeSocket.receive(_id, _in);
			var id:int = _id;
			if (came > 0)
				dispatchEvent(new ProgressEvent(ProgressEvent.SOCKET_DATA, false, false, came, 0));
			// (a listener may have closed it, or connected again)
			if (id == _id && _id >= 0 && NativeSocket.state(_id) != 1) {
				drop();
				dispatchEvent(new Event(Event.CLOSE));
			}
		}

		private function push():void
		{
			if (_sent < _sending.length) {
				var n:int = NativeSocket.send(_id, _sending, _sent);
				if (n > 0)
					_sent += n;
			}
			if (_sent == _sending.length)
				_sending.length = _sent = 0;
		}

		// what was written goes now, as much as the connection takes, and the rest with the next frames
		public function flush():void
		{
			output();
			_sending.position = _sending.length;
			_sending.writeBytes(_out);
			_out.length = 0;
			push();
		}

		public function close():void
		{
			output();
			push();
			drop();
			_in.length = 0;
		}

		private static function notOpen():void
		{
			throw new IOError("Error #2002: Operation attempted on invalid socket.", 2002);
		}

		// what came before the other side closed the connection can be read after it
		private function input():ByteArray
		{
			if (_state != 1 && _in.bytesAvailable == 0)
				notOpen();
			return _in;
		}

		private function output():ByteArray
		{
			if (_state != 1)
				notOpen();
			return _out;
		}

		public function get connected():Boolean { return _state == 1; }
		public function get bytesAvailable():uint { return _in.bytesAvailable; }
		public function get bytesPending():uint { return _out.length + _sending.length - _sent; }
		public function get timeout():uint { return _timeout; }
		public function set timeout(value:uint):void { _timeout = value < 250 ? 250 : value; }

		public function get endian():String { return _in.endian; }
		public function set endian(value:String):void
		{
			_in.endian = value;
			_out.endian = value;
		}

		public function get objectEncoding():uint { return _in.objectEncoding; }
		public function set objectEncoding(value:uint):void
		{
			_in.objectEncoding = value;
			_out.objectEncoding = value;
		}

		public function readBoolean():Boolean { return input().readBoolean(); }
		public function readByte():int { return input().readByte(); }
		public function readUnsignedByte():uint { return input().readUnsignedByte(); }
		public function readShort():int { return input().readShort(); }
		public function readUnsignedShort():uint { return input().readUnsignedShort(); }
		public function readInt():int { return input().readInt(); }
		public function readUnsignedInt():uint { return input().readUnsignedInt(); }
		public function readFloat():Number { return input().readFloat(); }
		public function readDouble():Number { return input().readDouble(); }
		public function readUTF():String { return input().readUTF(); }
		public function readUTFBytes(length:uint):String { return input().readUTFBytes(length); }
		public function readMultiByte(length:uint, charSet:String):String { return input().readMultiByte(length, charSet); }
		public function readObject():* { return input().readObject(); }

		public function readBytes(bytes:ByteArray, offset:uint = 0, length:uint = 0):void { input().readBytes(bytes, offset, length); }

		public function writeBoolean(value:Boolean):void { output().writeBoolean(value); }
		public function writeByte(value:int):void { output().writeByte(value); }
		public function writeShort(value:int):void { output().writeShort(value); }
		public function writeInt(value:int):void { output().writeInt(value); }
		public function writeUnsignedInt(value:uint):void { output().writeUnsignedInt(value); }
		public function writeFloat(value:Number):void { output().writeFloat(value); }
		public function writeDouble(value:Number):void { output().writeDouble(value); }
		public function writeUTF(value:String):void { output().writeUTF(value); }
		public function writeUTFBytes(value:String):void { output().writeUTFBytes(value); }
		public function writeMultiByte(value:String, charSet:String):void { output().writeMultiByte(value, charSet); }
		public function writeObject(object:*):void { output().writeObject(object); }
		public function writeBytes(bytes:ByteArray, offset:uint = 0, length:uint = 0):void { output().writeBytes(bytes, offset, length); }
	}
}
