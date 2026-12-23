// flash.net.URLStream: the game's own files are read whole (complete at once); the network: IO_ERROR.
package flash.net
{
	import flash.errors.IOError;
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.HTTPStatusEvent;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.utils.ByteArray;
	import flash.utils.TimerQueue;

	public class URLStream extends EventDispatcher
	{
		private var _bytes:ByteArray; // null: no stream is open
		private var _endian:String = "bigEndian";
		private var _encoding:uint = 3;
		private var _loading:int = 0;
		private var _connected:Boolean = false;
		public var diskCacheEnabled:Boolean = true; // (there is no cache: the files are the game's own)

		public function get connected():Boolean { return _connected; }

		public function get endian():String { return _endian; }
		public function set endian(value:String):void
		{
			_endian = value;
			if (_bytes != null)
				_bytes.endian = value;
		}

		public function get objectEncoding():uint { return _encoding; }
		public function set objectEncoding(value:uint):void
		{
			_encoding = value;
			if (_bytes != null)
				_bytes.objectEncoding = value;
		}

		public function URLStream()
		{
			super();
		}

		public function load(request:URLRequest):void
		{
			// the file whole and binary: a text read stops at a NUL byte and changes what is not UTF-8
			var data:ByteArray = URLLoader.isLocal(request.url) ? NativeFile.readBytes(URLLoader.gameFile(request.url)) : null;
			var self:URLStream = this;
			var id:int = ++_loading;
			take(new ByteArray());
			_connected = false;
			TimerQueue.add(function():void {
				if (id != self._loading)
					return;
				if (data == null) {
					self.dispatchEvent(new HTTPStatusEvent(HTTPStatusEvent.HTTP_STATUS, false, false, 0));
					self.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2032: Stream Error. URL: " + request.url, 2032));
					return;
				}
				self.take(data);
				self._connected = true;
				self.dispatchEvent(new Event(Event.OPEN));
				if (id != self._loading)
					return;
				self.dispatchEvent(new ProgressEvent(ProgressEvent.PROGRESS, false, false, data.length, data.length));
				if (id != self._loading)
					return;
				self.dispatchEvent(new HTTPStatusEvent(HTTPStatusEvent.HTTP_STATUS, false, false, 200));
				if (id != self._loading)
					return;
				self.dispatchEvent(new Event(Event.COMPLETE));
			}, 0, [], false);
		}

		private function take(bytes:ByteArray):void
		{
			_bytes = bytes;
			_bytes.endian = _endian;
			_bytes.objectEncoding = _encoding;
			_bytes.position = 0;
		}

		private function open():ByteArray
		{
			if (_bytes == null)
				throw new IOError("Error #2029: This URLStream object does not have a stream opened.", 2029);
			return _bytes;
		}

		public function close():void
		{
			open();
			_loading++;
			_connected = false;
			_bytes = null;
		}

		public function get bytesAvailable():uint { return _bytes == null ? 0 : _bytes.bytesAvailable; }
		public function get length():Number { return _bytes == null ? 0 : _bytes.length; }
		public function get position():Number { return _bytes == null ? 0 : _bytes.position; }
		public function set position(value:Number):void { open().position = uint(value); }

		public function readBytes(bytes:ByteArray, offset:uint = 0, length:uint = 0):void { open().readBytes(bytes, offset, length); }
		public function readBoolean():Boolean { return open().readBoolean(); }
		public function readByte():int { return open().readByte(); }
		public function readUnsignedByte():uint { return open().readUnsignedByte(); }
		public function readShort():int { return open().readShort(); }
		public function readUnsignedShort():uint { return open().readUnsignedShort(); }
		public function readInt():int { return open().readInt(); }
		public function readUnsignedInt():uint { return open().readUnsignedInt(); }
		public function readFloat():Number { return open().readFloat(); }
		public function readDouble():Number { return open().readDouble(); }
		public function readUTF():String { return open().readUTF(); }
		public function readUTFBytes(length:uint):String { return open().readUTFBytes(length); }
		public function readMultiByte(length:uint, charSet:String):String { return open().readMultiByte(length, charSet); }
		public function readObject():* { return open().readObject(); }
	}
}
